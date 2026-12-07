#include "SFolioCanvas.h"

#include "FolioAccessibility.h"
#include "FolioAsyncUpdate.h"
#include "FolioDocumentPath.h"
#include "FolioInsights.h"

#include "FolioModule.h"
#include "FolioRenderInterface.h"
#include "FolioLayerStack.h"
#include "RenderGraphBuilder.h"
#include "RenderUtils.h"
#include "RHIStaticStates.h"
#include "FolioInvalidation.h"
#include "FolioResolveShader.h"
#include "FolioInput.h"
#include "FolioUiSounds.h"
#include "FolioRmlUi.h"
#include "FolioThreading.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/InputSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

/** What a canvas keeps of the text its last surface held back. */
struct FFolioRetainedText
{
	TArray<FFolioRenderInterface::FDeferredField> Runs;
};

struct FFolioPaintCache
{
	FFolioRenderInterface::FPaintRecord Record;
};

namespace
{
	TArray<SFolioCanvas*> LiveCanvases;

	TAutoConsoleVariable<bool> CVarPaintReplay(
		TEXT("folio.Paint.Replay"), true,
		TEXT("Hand an unchanged document's last paint to Slate again instead of drawing it. Off draws every "
			"document every frame Slate paints it, which is what to compare against if one shows a stale frame."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarPaintSingleElement(
		TEXT("folio.Paint.SingleElement"), false,
		TEXT("Experimental. Records a screen document's draws and hands Slate one element that draws them on the "
			"render thread, instead of one element per draw."),
		ECVF_Default);

	/**
	 * Slate keeps only a weak pointer to a custom element, and the render thread draws up to a frame behind. So
	 * every element handed over is kept here, on the game thread, for a few frames after its last use: its draws
	 * hold texture references that have to be released on the game thread, and the canvas may be gone by then.
	 */
	TArray<TPair<uint64, TSharedPtr<ICustomSlateElement, ESPMode::ThreadSafe>>> HeldScreenElements;

	void HoldScreenElement(const TSharedPtr<ICustomSlateElement, ESPMode::ThreadSafe>& Element)
	{
		HeldScreenElements.RemoveAll([](const auto& Held) { return GFrameCounter - Held.Key > 3; });
		for (auto& Held : HeldScreenElements)
		{
			if (Held.Value == Element)
			{
				Held.Key = GFrameCounter;
				return;
			}
		}
		HeldScreenElements.Emplace(GFrameCounter, Element);
	}

	/** A recorded document, drawn into Slate's output where the widget is. */
	class FFolioScreenElement : public ICustomSlateElement
	{
	public:
		FFolioScreenElement(TArray<FFolioDraw>&& InDraws, const FVector2f InScale, const FVector2f InOffset,
			const FSlateRect& InClip)
			: Draws(MoveTemp(InDraws)), Scale(InScale), Offset(InOffset), Clip(InClip)
		{
			for (const FFolioDraw& Draw : Draws)
			{
				bNeedsStencil = bNeedsStencil || Draw.bMasked
					|| (Draw.Kind != FFolioDraw::EKind::Geometry && Draw.Kind != FFolioDraw::EKind::Field);
			}
		}

		virtual void Draw_RenderThread(FRDGBuilder& GraphBuilder, const FDrawPassInputs& Inputs) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ScreenElement);

			FRDGTextureRef Output = Inputs.OutputTexture;
			if (!Output || Draws.IsEmpty())
			{
				return;
			}

			const FIntPoint Size = Output->Desc.Extent;
			const FVector2f At = Offset + Inputs.ElementsOffset;
			FIntRect Bounds(FMath::FloorToInt(Clip.Left + Inputs.ElementsOffset.X),
				FMath::FloorToInt(Clip.Top + Inputs.ElementsOffset.Y),
				FMath::CeilToInt(Clip.Right + Inputs.ElementsOffset.X),
				FMath::CeilToInt(Clip.Bottom + Inputs.ElementsOffset.Y));
			Bounds.Clip(FIntRect(FIntPoint::ZeroValue, Size));
			if (Bounds.Area() <= 0)
			{
				return;
			}

			FFolioUIParameters* Parameters = GraphBuilder.AllocParameters<FFolioUIParameters>();
			Parameters->UISampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Parameters->UITexture = GWhiteTexture->TextureRHI;
			Parameters->ClipTransform = FVector4f(2.0f * Scale.X / Size.X, -2.0f * Scale.Y / Size.Y,
				2.0f * At.X / Size.X - 1.0f, 1.0f - 2.0f * At.Y / Size.Y);
			Parameters->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
			if (bNeedsStencil)
			{
				const FRDGTextureDesc StencilDesc = FRDGTextureDesc::Create2D(Size, PF_DepthStencil,
					FClearValueBinding::DepthZero, TexCreate_DepthStencilTargetable);
				FRDGTextureRef Stencil = GraphBuilder.CreateTexture(StencilDesc, TEXT("FolioScreenStencil"));
				Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(Stencil,
					ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::EClear,
					FExclusiveDepthStencil::DepthNop_StencilWrite);
			}

			GraphBuilder.AddPass(RDG_EVENT_NAME("FolioScreen"), Parameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull,
				[Parameters, Size, At, Bounds, Scale = Scale, Draws = &Draws](FRHICommandList& RHICmdList)
				{
					Folio::DrawRecorded(RHICmdList, *Parameters, *Draws, FIntRect(FIntPoint::ZeroValue, Size), Scale, At,
						Bounds, /*bAlwaysScissor*/ true, /*bSequentialMasks*/ true,
						/*bSlateGamma*/ true);
				});
		}

		/** Read by the render thread while HeldScreenElements keeps the element alive. */
		TArray<FFolioDraw> Draws;
		FVector2f Scale;
		FVector2f Offset;
		FSlateRect Clip;
		bool bNeedsStencil = false;
	};

	TAutoConsoleVariable<int32> CVarNativeText(
		TEXT("folio.Supersample.NativeText"), 1,
		TEXT("Whether a supersampled document draws its text at the screen's own resolution rather "
			"than through the supersampled target. Glyphs are distance fields and are sharp at any "
			"size already, so the round trip only softens them. Zero draws everything through the "
			"target, which is what to compare against if text looks wrong."),
		ECVF_Default);

#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<bool> CVarForceNonInteractive(
		TEXT("folio.Input.ForceNonInteractive"), false,
		TEXT("Makes every screen document non-interactive, whatever its host or markup asks. If input "
			"still goes missing after alt-tab with this on, something other than Folio is taking focus."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			for (SFolioCanvas* Canvas : LiveCanvases)
			{
				Canvas->RefreshInteractive();
			}
		}),
		ECVF_Default);
#endif

	bool IsForcedNonInteractive()
	{
#if !UE_BUILD_SHIPPING
		return CVarForceNonInteractive.GetValueOnGameThread();
#else
		return false;
#endif
	}
}

const TArray<SFolioCanvas*>& SFolioCanvas::GetLiveCanvases()
{
	return LiveCanvases;
}

SFolioCanvas::SFolioCanvas()
	: AccessibleChildren(this)
{
}

void SFolioCanvas::Construct(const FArguments& InArgs)
{
	DesiredSize = InArgs._DesiredSize;

	LiveCanvases.AddUnique(this);
	SetCanTick(true);
	SetInteractive(InArgs._Interactive);
	SetPassThroughEmptySpace(InArgs._PassThroughEmptySpace);
	SetScale(InArgs._ScaleFollow, InArgs._Scale, InArgs._MinScale, InArgs._MaxScale);

	SetSupersample(InArgs._Supersample);
	UpdateThread = InArgs._UpdateThread;

	// A player who swaps between the pad and the keyboard expects the document to be ready for
	// whichever they just picked up, without a press that only serves to wake it.
	LastDevice = FFolioModule::Get().GetInputDevice();
	DeviceChanged = FFolioModule::Get().OnInputDeviceChanged().AddSPLambda(this,
		[this](const Folio::EInputDevice Device) { OnDeviceChanged(Device); });

	// A context needs a size before it will lay anything out, and the real one only arrives with the
	// first geometry. Starting at the requested desired size means a document loaded now is laid out
	// sensibly rather than into a zero-sized viewport.
	ContextSize = FIntPoint(FMath::RoundToInt(DesiredSize.X), FMath::RoundToInt(DesiredSize.Y));

	if (!Host.Create(TEXT("screen"), ContextSize))
	{
		return;
	}

	SetSizeToContent(InArgs._SizeToContent, InArgs._MaxContentWidth);

	// Sounds are the canvas's rather than the host's: a world-space document has no UI audio of its own
	// and would not want the same events. The listener holds the document, so it lets go while the
	// document is still alive and attaches to the new one afterwards.
	//
	// The accessibility tree observes the elements of the document being closed, so it has to let go
	// here for the same reason: on the next load those elements are freed.
	Host.OnDocumentClosing = [this]
	{
		Sounds.Detach();

		if (Accessibility.IsValid())
		{
			Accessibility->Clear();
			AccessibleChildren.Empty();
		}
	};
	Host.OnDocumentLoaded = [this](Rml::ElementDocument* Loaded)
	{
		Sounds.Attach(Loaded);
		ReadDocumentInteractive();
	};

	// Slate caches draw elements for a non-volatile widget inside an invalidation root, so a paint has
	// to be asked for rather than assumed. Outside one this costs nothing and Slate paints regardless.
	Host.OnDirty = [this] { Invalidate(EInvalidateWidgetReason::Paint); };

	if (!InArgs._DocumentPath.IsEmpty())
	{
		Host.LoadDocument(InArgs._DocumentPath);
	}
}

SFolioCanvas::~SFolioCanvas()
{
	FOLIO_RML_SCOPE();

	LiveCanvases.RemoveSingleSwap(this);
	FFolioModule::Get().OnInputDeviceChanged().Remove(DeviceChanged);
	Sounds.Detach();
	Host.Destroy();
}

void SFolioCanvas::SetInteractive(const bool bInInteractive)
{
	bHostInteractive = bInInteractive;
	RefreshInteractive();
}

void SFolioCanvas::SetDebuggerHold(const bool bHold)
{
	bDebuggerHold = bHold;
	RefreshInteractive();
}

void SFolioCanvas::ReadDocumentInteractive()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_ReadDocumentInteractive);

	bDocumentInteractive = true;

	FString Value;
	if (UFolioDocumentPathLibrary::GetDocumentMeta(Host.GetDocumentPath(), TEXT("folio-interactive"), Value))
	{
		if (Value.Equals(TEXT("false"), ESearchCase::IgnoreCase))
		{
			bDocumentInteractive = false;
		}
		else if (!Value.Equals(TEXT("true"), ESearchCase::IgnoreCase))
		{
			UE_LOG(LogFolio, Warning, TEXT("'%s' declares folio-interactive '%s', which is not true or false. Ignoring it."),
				*Host.GetDocumentPath(), *Value);
		}
	}

	RefreshInteractive();
}

void SFolioCanvas::RefreshInteractive()
{
	bInteractive = bDebuggerHold || (bHostInteractive && bDocumentInteractive && !IsForcedNonInteractive());

	// Hit-test invisible rather than merely unfocusable: the mouse has to reach the game behind a HUD
	// as well, and a leaf widget that answers a hit test still swallows a click it does nothing with.
	SetVisibility(bInteractive ? EVisibility::Visible : EVisibility::HitTestInvisible);

	if (!bInteractive && FSlateApplication::IsInitialized())
	{
		// Whatever focus it already had has to go, or the widget stays the focus target until
		// something else claims it and the game keeps missing input.
		FSlateApplication::Get().ForEachUser([this](FSlateUser& User)
		{
			if (User.GetFocusedWidget().Get() == this)
			{
				User.ClearFocus(EFocusCause::SetDirectly);
			}
		});
	}
}

void SFolioCanvas::LoadDocument(const FString& RelativePath)
{
	Host.LoadDocument(RelativePath);
}

void SFolioCanvas::ReloadDocument()
{
	Host.ReloadDocument();
}

void SFolioCanvas::ReloadStyleSheets()
{
	Host.ReloadStyleSheets();
}

void SFolioCanvas::MarkDirty(const TCHAR* Reason)
{
	Host.MarkDirty(Reason);
}

bool SFolioCanvas::BindObjectModel(const FString& ModelName, UObject* Source, const bool bPollEveryFrame)
{
	return Host.BindObjectModel(ModelName, Source, bPollEveryFrame);
}

bool SFolioCanvas::RouteGamepadKeyDown(const FKeyEvent& KeyEvent)
{
	return OnKeyDown(FGeometry(), KeyEvent).IsEventHandled();
}

bool SFolioCanvas::RouteGamepadKeyUp(const FKeyEvent& KeyEvent)
{
	return OnKeyUp(FGeometry(), KeyEvent).IsEventHandled();
}

bool SFolioCanvas::RouteGamepadAnalog(const FAnalogInputEvent& AnalogEvent)
{
	return OnAnalogValueChanged(FGeometry(), AnalogEvent).IsEventHandled();
}







void SFolioCanvas::SetScale(const float InFollow, const float InScale, const float InMinScale,
	const float InMaxScale)
{
	ScaleFollow = InFollow;
	Scale = InScale;
	MinScale = InMinScale;
	MaxScale = InMaxScale;
}

void SFolioCanvas::GetScaleReport(FIntPoint& OutContextSize, float& OutDpRatio,
	float& OutContextToLocal) const
{
	const FGeometry& Geometry = GetTickSpaceGeometry();
	OutContextSize = ContextSize;
	OutDpRatio = ScaleFor(Geometry);
	OutContextToLocal = ContextToLocal(Geometry);
}

void SFolioCanvas::SetSupersample(const int32 InSamples)
{
	const int32 Wanted = FMath::Clamp(InSamples, 1, 4);
	if (Wanted == Supersample)
	{
		return;
	}

	Supersample = Wanted;

	// Dropped rather than resized: the next paint makes one the right size, and holding a target that
	// nothing is going to draw into is a target the pool cannot have back.
	Target.Reset();
	Resolved.Reset();
	TargetBrush = FSlateBrush();
	bSurfaceValid = false;
}

UTextureRenderTarget2D* SFolioCanvas::MakeTarget(const FIntPoint Size)
{
	// Scoped because this is not supposed to happen every frame. A sample count change or a resize
	// makes one; a canvas making one every paint is a bug, and this is where it shows.
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_AllocateSurface);
	SCOPE_CYCLE_COUNTER(STAT_FolioAllocateTarget);

	const float Megabytes = float(Size.X) * float(Size.Y) * 4.0f / (1024.0f * 1024.0f);

	UE_LOG(LogFolio, Verbose, TEXT("allocating a %dx%d surface target (%.1f MB)"),
		Size.X, Size.Y, Megabytes);

	// Said once, loudly, because the cost is quadratic in the sample count and in the resolution, and
	// every layer the document pushes is another one of these. What it looks like from outside is the
	// operating system warning about memory while the frame rate collapses.
	static bool bWarned = false;
	if (Megabytes > 96.0f && !bWarned)
	{
		bWarned = true;
		UE_LOG(LogFolio, Warning,
			TEXT("a supersampled document wants a %dx%d target, which is %.0f MB - and every layer it "
				"pushes for a shadow or a filter is another. Two samples each way is the one worth "
				"paying for; four is sixteen times the pixels for an edge nobody sees."),
			Size.X, Size.Y, Megabytes);
	}

	UTextureRenderTarget2D* Fresh = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
	Fresh->RenderTargetFormat = RTF_RGBA8;
	Fresh->ClearColor = FLinearColor::Transparent;
	Fresh->bAutoGenerateMips = false;
	Fresh->InitAutoFormat(Size.X, Size.Y);
	Fresh->UpdateResourceImmediate(true);
	return Fresh;
}

bool SFolioCanvas::SupersamplingNow() const
{
	return Supersample > 1;
}

float SFolioCanvas::ContextToLocal(const FGeometry& AllottedGeometry) const
{
	// RmlUi has already turned dp into context units by the time anything is drawn, so a context unit
	// is a pixel and Slate must not scale it again. Applying Slate's scale on top is what squares the
	// ratio: a 452dp card lands at 452 x scale x scale pixels, which is right at 1080p and wrong
	// everywhere else.
	return AllottedGeometry.Scale > KINDA_SMALL_NUMBER ? 1.0f / AllottedGeometry.Scale : 1.0f;
}

float SFolioCanvas::ScaleFor(const FGeometry& AllottedGeometry) const
{
	// Not touched by the sample count. Supersampling is a denser target for the same document, so the
	// layout, the glyph atlas and the hit testing are the ones an unsupersampled document has.
	return Folio::ScaleRatio(AllottedGeometry.Scale, ScaleFollow, Scale, MinScale, MaxScale);
}

namespace
{
	/** Room to measure in when nothing limits the width. Large enough for any real line of UI text. */
	constexpr int32 MeasureExtent = 8192;
}

void SFolioCanvas::SetSizeToContent(const bool bInSizeToContent, const float InMaxContentWidth)
{
	MaxContentWidth = FMath::Max(0.0f, InMaxContentWidth);

	if (bInSizeToContent != bSizeToContent)
	{
		bSizeToContent = bInSizeToContent;
		ContentDesiredSize.Reset();
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	Host.SetSizeToContent(bSizeToContent);
}

void SFolioCanvas::SetDesiredSize(const FVector2D InDesiredSize)
{
	if (InDesiredSize != DesiredSize)
	{
		DesiredSize = InDesiredSize;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

bool SFolioCanvas::GetElementAbsoluteRect(const FString& ElementId, FVector2D& OutTopLeft, FVector2D& OutSize) const
{
	Rml::ElementDocument* Document = Host.GetDocument();
	Rml::Element* Element = Document ? Document->GetElementById(Folio::ToRmlString(ElementId)) : nullptr;
	if (!Element || !Host.IsLaidOut())
	{
		return false;
	}

	const FGeometry& Geometry = GetTickSpaceGeometry();
	const float ToLocal = ContextToLocal(Geometry);
	const Rml::Vector2f Offset = Element->GetAbsoluteOffset(Rml::BoxArea::Border);
	const Rml::Vector2f Size = Element->GetBox().GetSize(Rml::BoxArea::Border);

	OutTopLeft = Geometry.LocalToAbsolute(FVector2D(Offset.x * ToLocal, Offset.y * ToLocal));
	OutSize = Geometry.LocalToAbsolute(FVector2D((Offset.x + Size.x) * ToLocal, (Offset.y + Size.y) * ToLocal)) - OutTopLeft;
	return true;
}

void SFolioCanvas::UpdateContentSize(const FGeometry& AllottedGeometry)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioCanvas::UpdateContentSize);

	const FVector2f Content = Host.GetContentSize();
	if (Content.X <= 0.0f && Content.Y <= 0.0f)
	{
		return;
	}

	// Rounded up, so the body never wraps for want of a fraction of a pixel.
	const FIntPoint Pixels(FMath::Max(1, FMath::CeilToInt(Content.X)), FMath::Max(1, FMath::CeilToInt(Content.Y)));
	ContextSize = Pixels;

	const FVector2D Local = FVector2D(Pixels) * ContextToLocal(AllottedGeometry);
	if (!ContentDesiredSize.IsSet() || !ContentDesiredSize->Equals(Local, 0.01))
	{
		ContentDesiredSize = Local;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SFolioCanvas::UpdateContextSize(const FGeometry& AllottedGeometry)
{
	// Pixels, because that is what a context unit is. The dp ratio is carried separately and RmlUi
	// applies it to dp lengths itself. Screen pixels whatever the sample count: what supersampling
	// makes bigger is the target, not the document.
	const FVector2f Pixels = AllottedGeometry.GetLocalSize() * AllottedGeometry.Scale;

	// Measured in a context wider than the content, so the body's shrink-to-fit width is what it wants
	// rather than what the slot gives. What is drawn and hit tested is the content, set after the update.
	if (bSizeToContent)
	{
		const int32 Width = MaxContentWidth > 0.0f
			? FMath::Max(1, FMath::CeilToInt(MaxContentWidth * ScaleFor(AllottedGeometry)))
			: MeasureExtent;
		Host.SetSize(FIntPoint(Width, MeasureExtent));
		return;
	}

	ContextSize = FIntPoint(FMath::Max(1, FMath::RoundToInt(Pixels.X)),
		FMath::Max(1, FMath::RoundToInt(Pixels.Y)));
	Host.SetSize(ContextSize);
}

void SFolioCanvas::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_CanvasTick);

	SPanel::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	FOLIO_RML_SCOPE();

	if (!Host.IsValid())
	{
		return;
	}

	// Ticked from SFolioMirror on the movie player's thread, everything that reaches into Slate's focus
	// or a bound UObject waits for the game thread. The document's own motion carries on.
	const bool bGameThread = IsInGameThread();

	if (bGameThread)
	{
		KeepFocus();
	}

	UpdateContextSize(AllottedGeometry);

	// Before the context update, so a value read this frame lays out this frame.
	if (bGameThread)
	{
		Host.TickDataModels();
	}

	if (bFilterAnimating)
	{
		Host.MarkDirty(TEXT("animated shader filter"));
	}

	// A held stick becomes repeated presses here, where there is a clock. Suppressed while a text field
	// has focus, for the same reason letters are not directions there.
	if (bGameThread && !IsTakingText())
	{
		if (const Rml::Input::KeyIdentifier Nav = Analog.Advance(InDeltaTime);
			Nav != Rml::Input::KI_UNKNOWN)
		{
			SendNavigation(Nav, 0);
		}
	}

	// Slate's layout scale is Unreal's UI scaling, which is what dp units resolve against. The render
	// scale is separate: it is how much one rendered pixel is worth in document units.
	const float RenderScale =
		AllottedGeometry.GetAccumulatedRenderTransform().GetMatrix().GetScale().GetVector().GetMax();

	// The render scale is not touched by the sample count. A background's antialiasing skirt is part of
	// the document's geometry, so keeping it a screen pixel wide is what makes the geometry identical
	// however densely it is rasterised - and it is what stops supersampling ever looking harder than
	// not supersampling, since the samples then add to the skirt rather than replacing it.
	const float DpRatio = ScaleFor(AllottedGeometry);
	const float DocumentRenderScale = RenderScale * ContextToLocal(AllottedGeometry);

	// Off the game thread, the update this tick draws ran on the worker during the world tick, and this
	// frame's is asked for to run during the next. Not until the document has laid out once, so it never
	// opens on a blank frame.
	bool bUpdated;
	if (bGameThread && Folio::Async::UsesWorker(UpdateThread) && Host.IsLaidOut())
	{
		bUpdated = Host.TakeRequestedUpdate();
		Host.RequestUpdate(InDeltaTime, DpRatio, DocumentRenderScale);
		Folio::Async::NoteRequest();

		if (bUpdated)
		{
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	else
	{
		bUpdated = Host.Update(InDeltaTime, DpRatio, DocumentRenderScale);
	}

	if (bSizeToContent)
	{
		UpdateContentSize(AllottedGeometry);
	}

	// After the update, and again every frame. A document focused before it has been laid out once has
	// nothing to give focus to: what is navigable is a computed value, so until then RmlUi finds no tab
	// element at all and the first press of a direction is spent arriving.
	//
	// Not conditional on holding Slate focus. A screen that has only just come up has often not been
	// handed it yet, and every one of those was a screen the player had to press a direction at before
	// anything on it lit up.
	if (bInteractive && bGameThread)
	{
		FocusFirstElement();
	}

	if (bGameThread)
	{
		UpdateAccessibility(bUpdated, AllottedGeometry);
	}

	// A supersampled surface reads this to decide whether the target it already has is still this
	// document, so a frame that changed nothing does not rasterise it again.
	if (bUpdated)
	{
		bSurfaceDirty = true;
	}
}


FVector2D SFolioCanvas::ComputeDesiredSize(float) const
{
	return bSizeToContent && ContentDesiredSize.IsSet() ? ContentDesiredSize.GetValue() : DesiredSize;
}

//
// Accessibility. Everything here is inert until a screen reader turns on.
//

FChildren* SFolioCanvas::GetChildren()
{
	return &AccessibleChildren;
}

void SFolioCanvas::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	if (AccessibleChildren.Num() == 0)
	{
		return;
	}

	// One child, the document itself, filling the canvas. Everything below it is placed by that widget
	// against the offsets the document laid out at.
	const TSharedRef<SWidget>& Root = AccessibleChildren[0];
	if (ArrangedChildren.Accepts(Root->GetVisibility()))
	{
		ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Root,
			FVector2D(AllottedGeometry.GetLocalSize()), FSlateLayoutTransform()));
	}
}

void SFolioCanvas::UpdateAccessibility(const bool bDocumentChanged, const FGeometry& AllottedGeometry)
{
	if (!FFolioAccessibilityTree::IsWanted())
	{
		if (Accessibility.IsValid())
		{
			Accessibility.Reset();
			AccessibleChildren.Empty();
			AccessibilityScale = 0.0f;
			Invalidate(EInvalidateWidgetReason::ChildOrder);
		}

		return;
	}

	// Nothing to describe until the document has been through a layout: an element with no computed
	// box is one with no name, no state and no position.
	if (!Host.IsLaidOut())
	{
		return;
	}

	if (!Accessibility.IsValid())
	{
		Accessibility = MakeUnique<FFolioAccessibilityTree>();
		Accessibility->OnChanged = FSimpleDelegate::CreateSP(this, &SFolioCanvas::OnAccessibilityChanged);
	}

	// A context unit is a pixel of the context, and a supersampled context has more of them per Slate
	// unit than the screen does. Proxies are placed on screen, so they follow the screen.
	const float ProxyScale = ContextToLocal(AllottedGeometry) / float(Supersample);

	if (bDocumentChanged || Accessibility->IsEmpty() || ProxyScale != AccessibilityScale)
	{
		// Forced when there is nothing yet or the whole thing has moved, and rate limited otherwise -
		// a document that changed has usually not changed what it means, and the tree decides that.
		const bool bForce = Accessibility->IsEmpty() || ProxyScale != AccessibilityScale;

		AccessibilityScale = ProxyScale;
		Accessibility->Refresh(Host.GetDocument(), ProxyScale, bForce);

		// Only when the root widget itself is a different one. Detaching and reattaching the same
		// widget would tell the platform its parent had changed on every frame the document moved.
		const TSharedPtr<SFolioAccessibleElement> Root = Accessibility->GetRoot();
		const bool bAlreadyThere = AccessibleChildren.Num() == (Root.IsValid() ? 1 : 0)
			&& (!Root.IsValid() || &AccessibleChildren[0].Get() == Root.Get());

		if (!bAlreadyThere)
		{
			AccessibleChildren.Empty();
			if (Root.IsValid())
			{
				AccessibleChildren.Add(Root.ToSharedRef());
			}

			Invalidate(EInvalidateWidgetReason::ChildOrder);
		}
	}

	// Every frame rather than only on a change: focus moves without the document changing shape, and
	// this is what makes navigating a menu say what was navigated onto.
	Accessibility->SyncFocus(Host.GetContext());
	Accessibility->SyncEditing(Host.GetContext());
}

void SFolioCanvas::OnAccessibilityChanged()
{
	MarkDirty(TEXT("screen reader"));
}

void SFolioCanvas::DescribeAccessibility(TArray<FString>& Out) const
{
	if (Accessibility.IsValid())
	{
		Accessibility->Describe(Out);
	}
}

int32 SFolioCanvas::PaintAccessibility(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& CullingRect, FSlateWindowElementList& OutDrawElements, const int32 LayerId,
	const FWidgetStyle& InWidgetStyle, const bool bParentEnabled) const
{
	if (AccessibleChildren.Num() == 0)
	{
		return LayerId;
	}

	// The proxies emit no geometry. This is here because Slate records a widget's bounds when it is
	// painted, and those bounds are what the platform hit tests and what a screen reader's cursor
	// follows: a proxy that is never painted is a control at the origin, one pixel across.
	FArrangedChildren Arranged(EVisibility::All);
	ArrangeChildren(AllottedGeometry, Arranged);

	return PaintArrangedChildren(Args, Arranged, AllottedGeometry, CullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);
}

int32 SFolioCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect,
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FWidgetStyle& InWidgetStyle,
	const bool bParentEnabled) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_Render);
	SCOPE_CYCLE_COUNTER(STAT_FolioRender);

	FOLIO_RML_SCOPE();

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return LayerId;
	}

	// Nothing to draw until it has been laid out once. RmlUi's defaults are not the author's - a body
	// with no background rule computed yet is opaque white - so painting a document on the frame it
	// loaded would be a frame of the wrong thing.
	if (!Host.IsLaidOut())
	{
		return LayerId;
	}

	// A diagnostic for a white frame as a screen opens. Slate ticks before it paints, so a document
	// is always laid out by its first paint and the guard above cannot be what is showing; if
	// dropping the first painted frames removes the flash it is the content of those frames, and if
	// it does not the flash is not coming from this widget at all.
	{
		static const IConsoleVariable* SkipVar =
			IConsoleManager::Get().FindConsoleVariable(TEXT("folio.SkipFirstPaints"));

		const int32 Skip = SkipVar ? SkipVar->GetInt() : 0;
		if (Skip > 0 && PaintsSoFar < Skip)
		{
			++PaintsSoFar;
			return LayerId;
		}
	}

	FFolioRenderInterface* Renderer = FFolioModule::Get().GetRenderInterface();
	if (!Renderer)
	{
		return LayerId;
	}

	// RmlUi emits geometry in context units, and the context is sized in dp rather than in Slate's
	// local units. Those agree only while dp follows Slate's own scale, so the draw goes through a
	// child geometry that carries the difference. Without it a document lands short of the bottom
	// right on a window Slate scales down, and past it on one Slate scales up.
	const FGeometry Paint = AllottedGeometry.MakeChild(FVector2D(ContextSize),
		FSlateLayoutTransform(ContextToLocal(AllottedGeometry)));

	/*
	 * Supersampled: the document is drawn into a target of its own and that target is drawn to the
	 * screen, filtered down. Four samples an edge instead of one, which is the only thing that helps
	 * a shallow diagonal.
	 *
	 * The document itself is untouched by it - laid out, shaped and hit-tested in screen pixels - and
	 * only the target it lands in is denser. Text goes further and skips the target altogether: see
	 * DrawDeferredFields.
	 */
	// Off the game thread the document draws straight to the screen: the supersampling target is a
	// UObject made and resolved on the game thread.
	const bool bGameThread = IsInGameThread();
	if (SupersamplingNow() && bGameThread)
	{
		const FIntPoint TargetSize(ContextSize.X * Supersample, ContextSize.Y * Supersample);

		if (!Target.IsValid() || Target->SizeX != TargetSize.X || Target->SizeY != TargetSize.Y)
		{
			bSurfaceValid = false;
			Target.Reset(MakeTarget(TargetSize));

			// One sample per pixel, which is what the screen takes. The document is drawn into the big
			// one and averaged into this, rather than left for the composite's sampler to shrink.
			Resolved.Reset(MakeTarget(ContextSize));

			// The brush caches its resource, so it is rebuilt with the target rather than repointed.
			TargetBrush = FSlateBrush();
			TargetBrush.SetResourceObject(Resolved.Get());
			TargetBrush.ImageSize = FVector2D(ContextSize);
			TargetBrush.DrawAs = ESlateBrushDrawType::Image;

		}

		// Every paint, on the game thread. A handle to a render target goes stale when the resource
		// behind it is recreated - which a resize, a device loss or a level change all do - and a
		// stale one draws nothing at all. Resolving a brush that has not changed is a lookup.
		TargetHandle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(TargetBrush);

		if (!TargetHandle.IsValid())
		{
			// Better a hard edge than an empty screen.
			static bool bWarned = false;
			if (!bWarned)
			{
				bWarned = true;
				UE_LOG(LogFolio, Warning,
					TEXT("supersampling has no drawable handle for its render target, so the document "
						"is being drawn directly. Set Supersample to 1 to silence this."));
			}
		}

		const bool bNativeText = CVarNativeText.GetValueOnGameThread() != 0;

		/*
		 * A document that has not changed is already in the target, and rasterising it again would
		 * cost the sample count squared for the same picture. So a clean frame composites what is
		 * there and redraws only the text, which was never in the target to begin with.
		 *
		 * This is what makes a supersampled screen affordable while it sits still: the cost is the
		 * frame it changes on, not every frame it is up.
		 */
		const bool bReuse = bSurfaceValid && !bSurfaceDirty && Resolved.IsValid()
			&& Folio::InvalidationEnabled();

		if (TargetHandle.IsValid()
			&& (bReuse || Renderer->BeginSurface(ContextSize, Target.Get(), Supersample, bNativeText)))
		{
			if (!bReuse)
			{
				Renderer->TakeAnimatedFilterDrawn();
				Context->Render();
				bFilterAnimating = Renderer->TakeAnimatedFilterDrawn();

				NativeTextRuns = Renderer->NumDeferredFields();
				Renderer->EndSurface();

				// The box filter, done here rather than left to the composite's sampler, which only
				// averages the whole block when the quad happens to land exactly on the texel grid.
				Folio::ResolveSupersample(Target.Get(), Resolved.Get(), Supersample);

				bSurfaceValid = true;
				bSurfaceDirty = false;
			}

			const FVector2f Size = AllottedGeometry.GetLocalSize();
			const FSlateRenderTransform& ToWindow = AllottedGeometry.GetAccumulatedRenderTransform();

			const FVector2f Corners[4] = {
				FVector2f(0.0f, 0.0f), FVector2f(Size.X, 0.0f),
				FVector2f(Size.X, Size.Y), FVector2f(0.0f, Size.Y),
			};

			// One texel to one pixel, so the composite is a copy rather than a second resample. Only
			// while the widget is axis-aligned: a rotated one has no pixel grid to snap to, and is
			// being resampled by the rotation anyway.
			float RowAX, RowAY, RowBX, RowBY;
			ToWindow.GetMatrix().GetMatrix(RowAX, RowAY, RowBX, RowBY);
			const bool bSnap = FMath::IsNearlyZero(RowAY) && FMath::IsNearlyZero(RowBX);

			TArray<FSlateVertex> Quad;
			Quad.SetNumUninitialized(4);

			for (int32 Index = 0; Index < 4; ++Index)
			{
				FSlateVertex& Vertex = Quad[Index];
				Vertex = FSlateVertex();
				Vertex.Position = FVector2f(TransformPoint(ToWindow, Corners[Index]));

				if (bSnap)
				{
					Vertex.Position = FVector2f(FMath::RoundToFloat(Vertex.Position.X),
						FMath::RoundToFloat(Vertex.Position.Y));
				}
				Vertex.TexCoords[0] = Index == 1 || Index == 2 ? 1.0f : 0.0f;
				Vertex.TexCoords[1] = Index >= 2 ? 1.0f : 0.0f;
				Vertex.TexCoords[2] = 1.0f;
				Vertex.TexCoords[3] = 1.0f;
				Vertex.MaterialTexCoords = FVector2f(Vertex.TexCoords[0], Vertex.TexCoords[1]);
				Vertex.Color = FColor(255, 255, 255, 255);
			}

			static const TArray<SlateIndex> Indices = { 0, 1, 2, 0, 2, 3 };

			// Custom vertices rather than a box, which resolves the target on the render thread and
			// asks there for a frame time it has no business knowing. Premultiplied, because that is
			// how the document composited into the target.
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, TargetHandle, Quad, Indices,
				nullptr, 0, 0, ESlateDrawEffect::PreMultipliedAlpha);

			// Over the composite, through the same geometry the direct path draws with, so the text is
			// the text an unsupersampled document would have drawn. Kept, because a frame that reuses
			// the target has no render to hold text back for it.
			if (!RetainedText.IsValid())
			{
				RetainedText = MakeShared<FFolioRetainedText>();
			}

			const int32 Highest = bReuse
				? Renderer->DrawFieldRuns(RetainedText->Runs, OutDrawElements, Paint, LayerId + 1)
				: Renderer->DrawDeferredFields(OutDrawElements, Paint, LayerId + 1, &RetainedText->Runs);

			// Above the text, like the direct path puts it above the document: the proxies draw nothing,
			// but Slate records the bounds a screen reader's cursor follows when it paints them.
			PaintAccessibility(Args, AllottedGeometry, CullingRect, OutDrawElements, Highest + 1,
				InWidgetStyle, bParentEnabled);

			return Highest + 1;
		}
	}

	NativeTextRuns = 0;
	bSurfaceValid = false;

	if (!PaintCache.IsValid())
	{
		PaintCache = MakeShared<FFolioPaintCache>();
	}

	if (bGameThread && CVarPaintSingleElement.GetValueOnGameThread()
		&& PaintSingleElement(Paint, CullingRect, OutDrawElements, LayerId, ContextSize))
	{
		PaintAccessibility(Args, AllottedGeometry, CullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
		return LayerId;
	}

	// Slate paints every frame unless global invalidation is on, while the document only changes when it
	// updates. In between, the last paint is the picture, so it goes to Slate again as it was.
	const uint64 Revision = Host.GetRenderRevision();
	const bool bReplay = bGameThread && CVarPaintReplay.GetValueOnGameThread() && Folio::InvalidationEnabled()
		&& !bFilterAnimating && Renderer->CanReplay(PaintCache->Record, Revision, Paint, ContextSize, 1.0f);

	int32 Highest;
	if (bReplay)
	{
		Highest = Renderer->ReplayPaint(PaintCache->Record, OutDrawElements, LayerId);
	}
	else
	{
		Renderer->BeginFrame(OutDrawElements, Paint, LayerId, ContextSize);
		const bool bSettling = PaintCache->Record.LastPaintRevision == Revision;
		Renderer->RecordPaint(bGameThread && bSettling ? &PaintCache->Record : nullptr, Revision);
		Renderer->TakeAnimatedFilterDrawn();
		Context->Render();
		bFilterAnimating = Renderer->TakeAnimatedFilterDrawn();
		Renderer->EndFrame();
		Highest = Renderer->GetMaxLayerId();
	}
	PaintCache->Record.LastPaintRevision = Revision;

	if (bGameThread)
	{
		PaintAccessibility(Args, AllottedGeometry, CullingRect, OutDrawElements, LayerId, InWidgetStyle,
			bParentEnabled);
	}

	return FMath::Max(LayerId, Highest);
}

namespace
{
	bool IsSameScreenTransform(const FSlateRenderTransform& Left, const FSlateRenderTransform& Right)
	{
		float A0, A1, A2, A3, B0, B1, B2, B3;
		Left.GetMatrix().GetMatrix(A0, A1, A2, A3);
		Right.GetMatrix().GetMatrix(B0, B1, B2, B3);
		return A0 == B0 && A1 == B1 && A2 == B2 && A3 == B3 && Left.GetTranslation() == Right.GetTranslation();
	}
}

bool SFolioCanvas::PaintSingleElement(const FGeometry& Paint, const FSlateRect& CullingRect,
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FIntPoint InContextSize) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_PaintSingleElement);

	FFolioRenderInterface* Renderer = FFolioModule::Get().GetRenderInterface();
	Rml::Context* Context = Host.GetContext();
	if (!Renderer || !Context)
	{
		return false;
	}

	// Scale and translation only: the recorded geometry is placed by a scale and an offset on the render thread.
	const FSlateRenderTransform& ToWindow = Paint.GetAccumulatedRenderTransform();
	float A, B, C, D;
	ToWindow.GetMatrix().GetMatrix(A, B, C, D);
	if (B != 0.0f || C != 0.0f)
	{
		return false;
	}

	const void* Document = Host.GetDocument();
	if (Document && Document == ScreenUnsupportedDocument)
	{
		return false;
	}

	const uint64 Revision = Host.GetRenderRevision();
	const bool bReuse = ScreenElement.IsValid() && CVarPaintReplay.GetValueOnGameThread() && Folio::InvalidationEnabled()
		&& !bFilterAnimating && ScreenRevision == Revision && ScreenSize == InContextSize && ScreenClip == CullingRect
		&& IsSameScreenTransform(ScreenTransform, ToWindow);
	if (!bReuse)
	{
		FFolioDrawList List;
		List.SetDecodeSrgb(false);
		Renderer->BeginRecording(List, InContextSize, /*bQuiet*/ true);
		Renderer->TakeAnimatedFilterDrawn();
		Context->Render();
		bFilterAnimating = Renderer->TakeAnimatedFilterDrawn();
		const bool bLossy = Renderer->WasRecordingLossy();
		Renderer->EndFrame();

		// A box-shadow renders its texture through a layer the first time it is drawn, which the per-draw path
		// does, so a lossy recording is tried again. A document lossy every time keeps the per-draw path.
		if (bLossy)
		{
			if (++ScreenLossyCount >= 3)
			{
				ScreenUnsupportedDocument = Document;
			}
			ScreenElement.Reset();
			return false;
		}
		ScreenLossyCount = 0;

		ScreenElement = MakeShared<FFolioScreenElement, ESPMode::ThreadSafe>(MoveTemp(List.GetDraws()), FVector2f(A, D),
			FVector2f(ToWindow.GetTranslation()), CullingRect);
		ScreenRevision = Revision;
		ScreenSize = InContextSize;
		ScreenClip = CullingRect;
		ScreenTransform = ToWindow;
	}

	HoldScreenElement(ScreenElement);
	FSlateDrawElement::MakeCustom(OutDrawElements, LayerId, ScreenElement);
	return true;
}

//
// Input
//

FVector2f SFolioCanvas::ToContextSpace(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const
{
	// The context is sized in pixels, and Slate's local space is pixels over Slate's own scale.
	const FVector2f Local = FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	return Local * MyGeometry.Scale;
}

FReply SFolioCanvas::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return FReply::Unhandled();
	}

	// Only a real move counts, and taking the device back from a pad takes a deliberate one.
	//
	// A stationary mouse resends its position every frame, and a game running CommonUI's analog
	// cursor has the stick driving the pointer as well, so a single non-zero delta is not evidence
	// that anyone touched a mouse. Distance since the last pad input is. Any gamepad key resets it.
	if (const FVector2f Delta = MouseEvent.GetCursorDelta(); !Delta.IsNearlyZero())
	{
		if (FFolioModule::Get().GetInputDevice() == Folio::EInputDevice::Gamepad)
		{
			MouseTravel += Delta.Size();
			if (MouseTravel >= 24.0f)
			{
				NoteDevice(Folio::EInputDevice::Mouse);
			}
		}
		else
		{
			NoteDevice(Folio::EInputDevice::Mouse);
		}
	}

	// The pointer steers only while the pointer is what the player is holding. Anything else and the
	// move is dropped before RmlUi sees it, so no hover can exist on a pad or a keyboard at all:
	// there is one highlight on screen, it is the focus ring, and it is the thing confirm presses.
	// A real move takes the device back a few lines above and this stops applying on the same event.
	if (FFolioModule::Get().GetInputDevice() != Folio::EInputDevice::Mouse)
	{
		return FReply::Unhandled();
	}

	const FVector2f Local = ToContextSpace(MyGeometry, MouseEvent);
	const FIntPoint Position(FMath::RoundToInt(Local.X), FMath::RoundToInt(Local.Y));
	const int32 Modifiers = Folio::ToRmlModifiers(MouseEvent.GetModifierKeys());

	// A viewport with the mouse captured delivers a move event every frame whether the cursor moved or
	// not, so this is what decides whether a document can ever be idle. Compared in the coordinates
	// RmlUi would receive rather than by cursor delta, because a document moving under a stationary
	// cursor is a real move and a stationary cursor over a moving document is not a new event.
	if (LastMousePosition.IsSet() && LastMousePosition.GetValue() == Position
		&& LastMouseModifiers == Modifiers)
	{
		return FReply::Unhandled();
	}

	LastMousePosition = Position;
	LastMouseModifiers = Modifiers;

	MarkDirty(TEXT("mouse move"));
	Context->ProcessMouseMove(Position.X, Position.Y, Modifiers);
	Host.GetRawInput().PointerMove(*Context, Local, MouseEvent.GetModifierKeys());

	return FReply::Unhandled();
}

FReply SFolioCanvas::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("mouse down"));

	const int32 Button = Folio::ToRmlMouseButton(MouseEvent.GetEffectingButton());
	Rml::Context* Context = Host.GetContext();
	if (!Context || Button < 0)
	{
		return FReply::Unhandled();
	}

	NoteDevice(Folio::EInputDevice::Mouse);

	// RmlUi resolves a click against the element under the cursor, and it only knows where
	// that is from the last move. A click without a preceding move over the widget - which is
	// what a synthetic or teleported cursor produces - would otherwise hit whatever was last
	// hovered.
	const FVector2f Local = ToContextSpace(MyGeometry, MouseEvent);
	const int32 Modifiers = Folio::ToRmlModifiers(MouseEvent.GetModifierKeys());
	Context->ProcessMouseMove(FMath::RoundToInt(Local.X), FMath::RoundToInt(Local.Y), Modifiers);
	const bool bHitNothing = Context->ProcessMouseButtonDown(Button, Modifiers);
	Host.GetRawInput().PointerButton(*Context, Local, MouseEvent.GetEffectingButton(), /*bDown*/ true,
		bDoubleClicking, MouseEvent.GetModifierKeys());

	// A release that went to the game under capture never comes back here, so a stale entry is cleared
	// on the next press this canvas claims.
	const FKey Pressed = MouseEvent.GetEffectingButton();
	if (bPassThroughEmptySpace && bHitNothing)
	{
		PassedPresses.Add(Pressed);
		return FReply::Unhandled();
	}
	PassedPresses.Remove(Pressed);

	/*
	 * A right click, as its own event.
	 *
	 * RmlUi has no context menu event, and the button is a parameter of `mousedown` - which a data
	 * expression cannot read, so `data-event-mousedown` fires for the left button as well and there
	 * is no way to tell them apart in markup. `rightclick` and `middleclick` give the other two
	 * buttons somewhere to bind that a left click will never reach.
	 */
	if (Button == 1 || Button == 2)
	{
		if (Rml::Element* Hovered = Context->GetHoverElement())
		{
			Hovered->DispatchEvent(Button == 1 ? "rightclick" : "middleclick", Rml::Dictionary());
		}
	}

	// Capturing keeps the release paired with the press even if the cursor leaves, and taking
	// keyboard focus is what lets a text field receive characters.
	return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
}

FReply SFolioCanvas::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	TGuardValue<bool> Double(bDoubleClicking, true);
	return OnMouseButtonDown(MyGeometry, MouseEvent);
}

FReply SFolioCanvas::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("mouse up"));

	const int32 Button = Folio::ToRmlMouseButton(MouseEvent.GetEffectingButton());
	Rml::Context* Context = Host.GetContext();
	if (!Context || Button < 0)
	{
		return FReply::Unhandled();
	}

	const FVector2f Local = ToContextSpace(MyGeometry, MouseEvent);
	const int32 Modifiers = Folio::ToRmlModifiers(MouseEvent.GetModifierKeys());
	Context->ProcessMouseMove(FMath::RoundToInt(Local.X), FMath::RoundToInt(Local.Y), Modifiers);
	Context->ProcessMouseButtonUp(Button, Modifiers);
	Host.GetRawInput().PointerButton(*Context, Local, MouseEvent.GetEffectingButton(), /*bDown*/ false,
		/*bDoubleClick*/ false, MouseEvent.GetModifierKeys());

	if (PassedPresses.Remove(MouseEvent.GetEffectingButton()) > 0)
	{
		return FReply::Unhandled();
	}

	return FReply::Handled().ReleaseMouseCapture();
}

FReply SFolioCanvas::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("mouse wheel"));

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return FReply::Unhandled();
	}

	if (Host.GetRawInput().PointerWheel(*Context, ToContextSpace(MyGeometry, MouseEvent), MouseEvent.GetWheelDelta(),
		MouseEvent.GetModifierKeys()))
	{
		return FReply::Handled();
	}

	// RmlUi scrolls by lines with positive meaning down, which is the opposite sign to Slate.
	const bool bHandled = !Context->ProcessMouseWheel(-MouseEvent.GetWheelDelta(),
		Folio::ToRmlModifiers(MouseEvent.GetModifierKeys()));

	if (bPassThroughEmptySpace)
	{
		return bHandled || Context->IsMouseInteracting() ? FReply::Handled() : FReply::Unhandled();
	}

	return bHandled ? FReply::Handled() : FReply::Unhandled();
}

void SFolioCanvas::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("mouse leave"));

	if (Rml::Context* Context = Host.GetContext())
	{
		// Without this the last hovered element keeps :hover indefinitely.
		Context->ProcessMouseLeave();
	}
	Host.GetRawInput().PointerLeave();

	SPanel::OnMouseLeave(MouseEvent);
}

FReply SFolioCanvas::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioCanvas::OnKeyDown);

	// The console owns the keyboard while it is up, whoever holds focus.
	if (Folio::IsConsoleOpen())
	{
		return FReply::Unhandled();
	}

	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("key down"));

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return FReply::Unhandled();
	}

	// A pad press means the pointer is not what is being used, whatever the cursor has been doing.
	if (KeyEvent.GetKey().IsGamepadKey())
	{
		MouseTravel = 0.0f;
	}

	NoteDevice(Folio::DeviceForKey(KeyEvent.GetKey()));

	if (Host.GetRawInput().Key(*Context, KeyEvent, /*bDown*/ true))
	{
		RawKeys.Add(KeyEvent.GetKey());
		return FReply::Handled();
	}

	const int32 Modifiers = Folio::ToRmlModifiers(KeyEvent.GetModifierKeys());
	const bool bClaimed = ClaimsKey(KeyEvent.GetKey());

	// The literal key first, so a text field still receives W as a letter. Only when nothing is
	// taking text does a letter get to mean a direction, which is what lets the arrows, WASD and
	// IJKL all navigate at once without any of them breaking typing.
	//
	// Before anything RmlUi might do with it: the game asked for this key outright. A field being
	// typed into is the exception, and only for the keyboard - a pad button is never a character, so
	// a game key on one still arrives while a name is being entered.
	const bool bTyping = IsTakingText() && !KeyEvent.GetKey().IsGamepadKey();
	if (!bTyping && GameKeys.Contains(KeyEvent.GetKey()))
	{
		OnUnclaimedKey.ExecuteIfBound(KeyEvent.GetKey());
		return FReply::Handled();
	}

	if (const Rml::Input::KeyIdentifier Key = Folio::ToRmlKey(KeyEvent.GetKey());
		Key != Rml::Input::KI_UNKNOWN)
	{
		// An arrow with navigation switched off still belongs to a text field, and nowhere else.
		const bool bArrow = Key == Rml::Input::KI_UP || Key == Rml::Input::KI_DOWN
			|| Key == Rml::Input::KI_LEFT || Key == Rml::Input::KI_RIGHT;
		if (bArrow && !Folio::ArrowsNavigate() && !IsTakingText())
		{
			return FReply::Unhandled();
		}

		const Rml::Element* Before = Context->GetFocusElement();
		bool bConsumed = !Context->ProcessKeyDown(Key, Modifiers);
		bConsumed |= bArrow && !IsTakingText() && Folio::WrapNavigation(*Context, Key, Before);

		// Escape falls through by default, because it is how a document that has gone wrong gets
		// closed and how PIE gets stopped. A game that has bound the back action has said it will
		// handle it, so it stops here - otherwise closing a page and ending the session are the same
		// keystroke.
		bool bTookBack = false;
		if (Key == Rml::Input::KI_ESCAPE)
		{
			/*
			 * A focused text field stops every key it has no use for, escape among them, so being
			 * consumed there says nothing about whether anything acted on it. Taken at its word, a
			 * screen that opens with the caret in a field can never be left.
			 */
			if (bConsumed && !IsTakingText())
			{
				// Something in the document closed itself, which is the only back this side of the
				// boundary knows the outcome of. The rest is the game's to report.
				Folio::OnUiSound().Broadcast(Folio::EUiSound::Back);
			}
			else if (OnBack.IsBound())
			{
				OnBack.Execute();
				bTookBack = true;
			}
		}

		return bConsumed || bClaimed || bTookBack ? FReply::Handled() : FReply::Unhandled();
	}

	if (IsTakingText())
	{
		return FReply::Unhandled();
	}

	int32 Extra = 0;
	if (const Rml::Input::KeyIdentifier Nav = Folio::ToNavigationKey(KeyEvent.GetKey(), Extra);
		Nav != Rml::Input::KI_UNKNOWN)
	{
		const bool bHeld = Folio::IsHeldNavigationKey(Nav);
		SendNavigation(Nav, Modifiers | Extra, !bHeld);
		if (bHeld)
		{
			HeldNavigation.Add(KeyEvent.GetKey(), Nav);
		}
		return FReply::Handled();
	}

	if (!bClaimed)
	{
		OnUnclaimedKey.ExecuteIfBound(KeyEvent.GetKey());
	}

	return bClaimed ? FReply::Handled() : FReply::Unhandled();
}

bool SFolioCanvas::ClaimsKey(const FKey& Key) const
{
	if (GameKeys.Contains(Key))
	{
		return true;
	}

	// Two keys always escape, whatever has focus. The console is how a document that has gone wrong
	// gets closed, and Escape is how PIE gets stopped when the console cannot be opened.
	if (Key == EKeys::Escape)
	{
		return false;
	}

	if (const UInputSettings* Settings = UInputSettings::GetInputSettings())
	{
		if (Settings->ConsoleKeys.Contains(Key))
		{
			return false;
		}
	}

	// A focused text field owns the keyboard outright: a letter is a letter, not a movement key.
	// RmlUi delivers characters through ProcessTextInput rather than ProcessKeyDown, so the press
	// itself reads as unconsumed and would otherwise walk the character while a name is typed.
	if (IsTakingText())
	{
		return true;
	}

	// Otherwise only navigation. RmlUi reports a direction it could not act on - already at the edge
	// of a list - as unconsumed, and letting that through turns the pawn behind the menu. Worse, in a
	// CommonUI project the game receiving input makes the action router reapply its input config,
	// which reassigns focus away from the document, and then no further input arrives at all.
	return Folio::ActionForKey(Key) != EFolioNavAction::None;
}

FReply SFolioCanvas::OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& AnalogEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("analog"));

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return FReply::Unhandled();
	}

	// An axis the game claimed is the game's alone: it moves nothing here and goes on to the widgets above.
	if (GameKeys.Contains(AnalogEvent.GetKey()))
	{
		return FReply::Unhandled();
	}

	if (Host.GetRawInput().Analog(*Context, AnalogEvent.GetKey(), AnalogEvent.GetAnalogValue()))
	{
		if (FMath::Abs(AnalogEvent.GetAnalogValue()) >= Folio::FAnalogNavigator::Deadzone)
		{
			NoteDevice(Folio::EInputDevice::Gamepad);
		}
		Analog.Reset();
		return FReply::Handled();
	}

	// Only recorded here. A stick reports a position every frame, so turning it into presses is
	// Tick's job, where there is a clock to measure the repeat against.
	Analog.SetAxis(AnalogEvent.GetKey(), AnalogEvent.GetAnalogValue());

	if (FMath::Abs(AnalogEvent.GetAnalogValue()) >= Folio::FAnalogNavigator::Deadzone)
	{
		NoteDevice(Folio::EInputDevice::Gamepad);
	}

	return FReply::Unhandled();
}

FCursorReply SFolioCanvas::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	if (Rml::Context* Context = Host.GetContext())
	{
		if (const TOptional<EMouseCursor::Type> Cursor = const_cast<FFolioDocumentHost&>(Host).GetRawInput().GetCursor(*Context))
		{
			return FCursorReply::Cursor(Cursor.GetValue());
		}
	}
	return SPanel::OnCursorQuery(MyGeometry, CursorEvent);
}

FReply SFolioCanvas::OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& FocusEvent)
{
	FOLIO_RML_SCOPE();

	MarkDirty(TEXT("focus received"));
	FocusFirstElement();

	return SPanel::OnFocusReceived(MyGeometry, FocusEvent);
}

void SFolioCanvas::OnDeviceChanged(const Folio::EInputDevice Device)
{
	const Folio::EInputDevice Previous = LastDevice;
	LastDevice = Device;

	Rml::Context* Context = Host.GetContext();
	Rml::ElementDocument* Document = Host.GetDocument();

	if (!bInteractive || !Context || !Document)
	{
		return;
	}

	if (Device != Folio::EInputDevice::Mouse)
	{
		// The cursor has not moved, so RmlUi still holds a hover chain and the element under the
		// pointer keeps its highlight. Two lit controls and only one of them is the one a confirm
		// will press.
		//
		// The last position is kept deliberately. Clearing it would let the next resend of a
		// stationary cursor through the move filter, and RmlUi would put the hover straight back on
		// the element this just took it off. Only a move to somewhere else brings it back.
		Context->ProcessMouseLeave();
	}

	// Coming off the mouse, whatever holds focus was focused by a click, which means focused
	// invisibly. Re-focusing it visibly needs a blur first: RmlUi sends no focus event when the
	// element is already the focused one, and the visible flag rides on that event.
	if (Previous == Folio::EInputDevice::Mouse && Device != Folio::EInputDevice::Mouse)
	{
		Rml::Element* Focused = Context->GetFocusElement();

		const bool bReal = Focused && Focused != Document && Focused != Context->GetRootElement();

		// Not a field being typed into. Blurring one to light its ring would move the caret, and a
		// player typing already knows where they are.
		const bool bTyping = bReal
			&& (Focused->GetTagName() == "input" || Focused->GetTagName() == "textarea");

		if (bReal && !bTyping)
		{
			Document->Focus();
			Focused->Focus(true);
		}
	}

	if (Previous == Folio::EInputDevice::Mouse || Previous == Folio::EInputDevice::Unknown)
	{
		FocusFirstElement();
	}

	MarkDirty(TEXT("input device changed"));
}

void SFolioCanvas::FocusFirstElement()
{
	Rml::Context* Context = Host.GetContext();
	Rml::ElementDocument* Document = Host.GetDocument();

	if (!bInteractive || !Context || !Document)
	{
		return;
	}

	// Only when nothing in the document holds focus. A player halfway down a list who picks up the
	// pad has not asked to start again, and a text field being typed into least of all.
	//
	// Something that cannot take focus itself does not count as holding it. RmlUi hands focus up to
	// the parent when the element that had it is hidden, so a data binding closing a row leaves it on
	// a container nothing can be navigated from - which is how a dialogue's answers come up unlit
	// until a direction press starts again from the top.
	const Rml::Element* Focus = Context->GetFocusElement();
	const bool bHeld = Focus && Focus != Document && Focus != Context->GetRootElement()
		&& Focus->GetComputedValues().tab_index() == Rml::Style::TabIndex::Auto;

	if (bHeld)
	{
		return;
	}

	// Visibly, unless the player is on a mouse: the ring is how anyone navigating knows where they
	// are, and a document that focuses invisibly reads as one that has not focused at all.
	const bool bVisible = FFolioModule::Get().GetInputDevice() != Folio::EInputDevice::Mouse;

	if (Rml::Element* First = Document->FindNextTabElement(Document, /*forward*/ true))
	{
		First->Focus(bVisible);
		MarkDirty(TEXT("first focus"));
	}
}

void SFolioCanvas::KeepFocus()
{
	if (!WantsFocus() || !FSlateApplication::IsInitialized() || HasAnyUserFocus().IsSet())
	{
		return;
	}

	// The console focuses the viewport widget for itself. Taking that back on the next tick leaves it
	// open with nothing able to be typed into it.
	if (Folio::IsConsoleOpen())
	{
		return;
	}

	// A document in front of this one that also asked for focus keeps it. Both are only ever up
	// together while one of them is stepping back to the other, and the one in front is the one the
	// player is answering.
	for (const SFolioCanvas* Canvas : LiveCanvases)
	{
		if (Canvas != this && Canvas->WantsFocus() && Canvas->HasAnyUserFocus().IsSet())
		{
			return;
		}
	}

	FSlateApplication::Get().SetAllUserFocus(SharedThis(this), EFocusCause::SetDirectly);
}

void SFolioCanvas::OnFocusLost(const FFocusEvent& FocusEvent)
{
	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("focus lost"));

	// A stick held while focus moves elsewhere would otherwise keep repeating into this document.
	Analog.Reset();

	// The release goes to whoever has focus now. Dropped rather than sent: a click the player never finished
	// is not one to make for them.
	HeldNavigation.Reset();
	SPanel::OnFocusLost(FocusEvent);
}

bool SFolioCanvas::SendNavigation(const Rml::Input::KeyIdentifier Key, const int32 Modifiers, const bool bRelease)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioCanvas::SendNavigation);

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return false;
	}

	// Navigating is a statement that the mouse is not what is steering. RmlUi recomputes the hover
	// chain only when the pointer moves, so without this the last hovered element keeps its
	// highlight for as long as the cursor sits still, even once the page it belonged to is hidden.
	// Two lit controls, and the stale one is the one that catches the eye.
	Context->ProcessMouseLeave();

	// Down and up together. RmlUi navigates on the press, but an element left thinking a key is
	// still held misbehaves the next time the same key arrives.
	const Rml::Element* Before = Context->GetFocusElement();

	bool bConsumed = !Context->ProcessKeyDown(Key, Modifiers);
	bConsumed |= Folio::WrapNavigation(*Context, Key, Before);
	if (bRelease)
	{
		Context->ProcessKeyUp(Key, Modifiers);
	}

	static const IConsoleVariable* TraceVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("folio.Input.Trace"));

	if (TraceVar && TraceVar->GetInt() != 0)
	{
		const Rml::Element* After = Context->GetFocusElement();
		UE_LOG(LogFolio, Display, TEXT("input trace: nav %d focus %s -> %s%s"),
			static_cast<int32>(Key),
			Before ? *Folio::ToFString(Before->GetAddress(false, false)) : TEXT("none"),
			After ? *Folio::ToFString(After->GetAddress(false, false)) : TEXT("none"),
			bConsumed ? TEXT(" consumed") : TEXT(""));
	}

	// Nothing in the document wanted the back action, so the game gets told. A modal that closed
	// itself has consumed it and this does not fire.
	if (Key == Rml::Input::KI_ESCAPE)
	{
		// A field being typed into consumes it without acting on it, so its answer is not one
		if (bConsumed && !IsTakingText())
		{
			Folio::OnUiSound().Broadcast(Folio::EUiSound::Back);
		}
		else
		{
			OnBack.ExecuteIfBound();
		}
	}

	return bConsumed;
}


Folio::EInputDevice SFolioCanvas::GetLastInputDevice() const
{
	return FFolioModule::Get().GetInputDevice();
}

void SFolioCanvas::NoteDevice(const Folio::EInputDevice Device)
{
	// Held by the module, not here: two documents open at once must not disagree about whether to
	// draw a keyboard prompt, and only one of them receives the key that changed it.
	FFolioModule::Get().SetInputDevice(Device);
}


FReply SFolioCanvas::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioCanvas::OnKeyUp);

	// The console owns the keyboard while it is up, whoever holds focus.
	if (Folio::IsConsoleOpen())
	{
		return FReply::Unhandled();
	}

	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("key up"));

	Rml::Context* Context = Host.GetContext();

	// A release follows its press, so a key the page took is released to the page even if focus moved meanwhile.
	if (RawKeys.Remove(KeyEvent.GetKey()) > 0)
	{
		if (Context)
		{
			Host.GetRawInput().Key(*Context, KeyEvent, /*bDown*/ false);
		}
		return FReply::Handled();
	}

	if (Rml::Input::KeyIdentifier Held; HeldNavigation.RemoveAndCopyValue(KeyEvent.GetKey(), Held))
	{
		if (Context)
		{
			Context->ProcessKeyUp(Held, Folio::ToRmlModifiers(KeyEvent.GetModifierKeys()));
		}
		return FReply::Handled();
	}

	const Rml::Input::KeyIdentifier Key = Folio::ToRmlKey(KeyEvent.GetKey());
	if (!Context || Key == Rml::Input::KI_UNKNOWN)
	{
		// Paired with the press: a release reaching the game after its press did not leaves
		// Enhanced Input holding an action down that nothing will ever complete.
		return ClaimsKey(KeyEvent.GetKey()) ? FReply::Handled() : FReply::Unhandled();
	}

	Context->ProcessKeyUp(Key, Folio::ToRmlModifiers(KeyEvent.GetModifierKeys()));
	return FReply::Handled();
}

FReply SFolioCanvas::OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& CharacterEvent)
{
	// The console owns the keyboard while it is up, whoever holds focus.
	if (Folio::IsConsoleOpen())
	{
		return FReply::Unhandled();
	}

	// Input changes something by definition, even when RmlUi decides not to act on it: a focus ring,
	// a hover state, a caret position. Marked here rather than beside each Process call so a handler
	// added later cannot forget.
	MarkDirty(TEXT("text input"));

	Rml::Context* Context = Host.GetContext();
	if (!Context)
	{
		return FReply::Unhandled();
	}

	if (Host.GetRawInput().Char(*Context, CharacterEvent))
	{
		return FReply::Handled();
	}

	const TCHAR Character = CharacterEvent.GetCharacter();
	if (Character < TEXT(' '))
	{
		// Control characters arrive as key events instead; passing them here would insert
		// them into text fields literally.
		return FReply::Unhandled();
	}

	Context->ProcessTextInput(static_cast<Rml::Character>(Character));
	return FReply::Handled();
}

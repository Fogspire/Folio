#include "FolioWidget.h"

#include "FolioModule.h"
#include "FolioRmlUi.h"

#include "FolioCore/FolioTextElement.h"
#include "FolioTextures.h"
#include "FolioThreading.h"
#include "SFolioCanvas.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Transform.h>
#include <RmlUi/Core/TransformPrimitive.h>

#include "Async/Async.h"
#include "Blueprint/SlateBlueprintLibrary.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "Folio"

namespace
{
	template <typename FunctionType>
	void RunOnGameThread(FunctionType&& Function)
	{
		if (IsInGameThread())
		{
			Function();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, MoveTemp(Function));
		}
	}
}

TSharedRef<SWidget> UFolioWidget::RebuildWidget()
{
	// A designer preview has no RmlUi and must not try to build one: the module reports its own
	// failure, and a null widget here keeps the palette usable either way.
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		return SNullWidget::NullWidget;
	}

	// Built with no document on purpose. A document resolves its bindings as it loads, so every model
	// has to exist first; passing the path here would load it before ApplyBindings could run and every
	// binding would render as literal braces.
	Canvas = SNew(SFolioCanvas)
		.DesiredSize(DesiredSize)
		.Interactive(bInteractive)
		.PassThroughEmptySpace(bPassThroughEmptySpace)
		.ScaleFollow(ScaleFollow)
		.Scale(Scale)
		.MinScale(MinScale)
		.MaxScale(MaxScale)
		.Supersample(Supersample)
		.SizeToContent(bSizeToContent)
		.MaxContentWidth(MaxContentWidth)
		.UpdateThread(UpdateThread);

	// Once a canvas exists there is something to filter against. Dropped in ReleaseSlateResources,
	// which is also where the canvas goes.
	if (!RevealHandle.IsValid() && FFolioModule::IsAvailable())
	{
		RevealHandle = FFolioModule::Get().OnTextRevealed().AddUObject(this, &UFolioWidget::HandleTextRevealed);
	}

	Canvas->OnBack.BindWeakLambda(this, [this] { OnBack.Broadcast(); });
	Canvas->OnUnclaimedKey.BindWeakLambda(this, [this](const FKey Key) { OnUnclaimedKey.Broadcast(Key); });

	TWeakObjectPtr<UFolioWidget> WeakThis(this);
	// Both can fire from a worker-thread update, and Blueprint delegates belong on the game thread.
	Canvas->GetHost().OnMachineStateChanged = [WeakThis](const FString& Machine, const FString& From, const FString& To)
	{
		RunOnGameThread([WeakThis, Machine, From, To]
		{
			if (UFolioWidget* Widget = WeakThis.Get())
			{
				Widget->OnMachineStateChanged.Broadcast(Machine, From, To);
			}
		});
	};
	Canvas->GetHost().OnDocumentHidden = [WeakThis]
	{
		RunOnGameThread([WeakThis]
		{
			if (UFolioWidget* Widget = WeakThis.Get())
			{
				Widget->HandleDocumentHidden();
			}
		});
	};

	for (const FKey& Key : ClaimedKeys)
	{
		Canvas->ClaimKey(Key);
	}

	ApplyBindings();
	Canvas->LoadDocument(DocumentPath);

	return Canvas.ToSharedRef();
}

void UFolioWidget::ApplyBindings()
{
	if (!Canvas.IsValid())
	{
		return;
	}

	for (const FFolioViewModelBinding& Binding : Bindings)
	{
		if (Binding.Source && !Canvas->HasObjectModel(Binding.ModelName))
		{
			Canvas->BindObjectModel(Binding.ModelName, Binding.Source, Binding.bPollEveryFrame);
		}
	}
}

void UFolioWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	/*
	 * UWidget pushes its own Visibility onto the canvas here, which puts hit testing back on a document
	 * that must not take the mouse. The symptom is the game losing the mouse for good the first time the
	 * viewport's capture goes: a readout that answers a hit test swallows the click that would give the
	 * capture back, so alt-tabbing away is enough to end mouse look until the level is restarted.
	 *
	 * Only the visible case, so a document hidden or collapsed by whatever hosts it stays that way.
	 */
	if (Canvas.IsValid() && !Canvas->IsInteractive() && Canvas->GetVisibility() == EVisibility::Visible)
	{
		Canvas->SetVisibility(EVisibility::HitTestInvisible);
	}
}

void UFolioWidget::ReleaseSlateResources(const bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	if (RevealHandle.IsValid() && FFolioModule::IsAvailable())
	{
		FFolioModule::Get().OnTextRevealed().Remove(RevealHandle);
	}
	RevealHandle.Reset();

	Canvas.Reset();

	for (const FName Name : OwnedTextures)
	{
		Folio::UnregisterTexture(Name);
	}

	OwnedTextures.Reset();
}

void UFolioWidget::LoadDocument(const FString& InDocumentPath)
{
	DocumentPath = InDocumentPath;

	if (Canvas.IsValid())
	{
		Canvas->LoadDocument(InDocumentPath);
	}
}

bool UFolioWidget::BindViewModel(const FString& ModelName, UObject* Source, const bool bPollEveryFrame)
{
	FOLIO_RML_SCOPE();

	if (ModelName.IsEmpty() || !Source)
	{
		return false;
	}

	// Recorded rather than only applied, so a rebuild - which a designer preview, a re-add to the
	// viewport or a hot reload all cause - puts the same models back.
	const int32 Existing = Bindings.IndexOfByPredicate(
		[&ModelName](const FFolioViewModelBinding& Binding) { return Binding.ModelName.Equals(ModelName, ESearchCase::CaseSensitive); });

	FFolioViewModelBinding Binding;
	Binding.ModelName = ModelName;
	Binding.Source = Source;
	Binding.bPollEveryFrame = bPollEveryFrame;

	if (Existing != INDEX_NONE)
	{
		Bindings[Existing] = MoveTemp(Binding);
	}
	else
	{
		Bindings.Add(MoveTemp(Binding));
	}

	if (!Canvas.IsValid())
	{
		// The widget has not been built yet, which is the ordinary case from OnInitialized.
		// RebuildWidget applies this before it loads the document.
		return true;
	}

	const bool bDocumentAlreadyUp = Canvas->GetDocument() != nullptr;
	ApplyBindings();

	if (bDocumentAlreadyUp)
	{
		// The document resolved its bindings without this model, and RmlUi gives no way to attach one
		// afterwards. Rebuilding is what makes it visible, and doing it here rather than reporting it
		// means the call does what it says whenever it is made.
		UE_LOG(LogFolio, Log,
			TEXT("BindViewModel('%s') arrived after '%s' had loaded, so the document is being rebuilt. ")
			TEXT("Bind before the document loads to avoid it."),
			*ModelName, *DocumentPath);

		Canvas->ReloadDocument();
	}

	return true;
}

bool UFolioWidget::SetElementProperty(const FString& ElementId, const FString& Property, const FString& Value)
{
	FOLIO_RML_SCOPE();

	if (!Canvas.IsValid())
	{
		return false;
	}

	Rml::ElementDocument* Document = Canvas->GetDocument();
	if (!Document)
	{
		return false;
	}

	Rml::Element* Element = Document->GetElementById(Folio::ToRmlString(ElementId));
	if (!Element)
	{
		return false;
	}

	Element->SetProperty(Folio::ToRmlString(Property), Folio::ToRmlString(Value));
	Canvas->MarkDirty(TEXT("element property"));

	return true;
}

bool UFolioWidget::SetMachineBool(const FString& Machine, const FString& Input, const bool bValue)
{
	return Canvas.IsValid() && Canvas->GetHost().SetMachineInput(Machine, Input, bValue ? TEXT("true") : TEXT("false"));
}

bool UFolioWidget::SetMachineNumber(const FString& Machine, const FString& Input, const float Value)
{
	return Canvas.IsValid() && Canvas->GetHost().SetMachineInput(Machine, Input, FString::SanitizeFloat(Value));
}

bool UFolioWidget::SetMachineEnum(const FString& Machine, const FString& Input, const FString& Value)
{
	return Canvas.IsValid() && Canvas->GetHost().SetMachineInput(Machine, Input, Value);
}

bool UFolioWidget::FireMachineTrigger(const FString& Machine, const FString& Trigger)
{
	return Canvas.IsValid() && Canvas->GetHost().FireMachineTrigger(Machine, Trigger);
}

void UFolioWidget::HideDocument(const bool bRemoveWhenHidden)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioWidget::HideDocument);

	bRemoveWhenDocumentHidden = bRemoveWhenHidden;
	if (Canvas.IsValid())
	{
		Canvas->GetHost().HideDocument();
	}
	else if (bRemoveWhenHidden)
	{
		RemoveFromParent();
	}
}

void UFolioWidget::ShowDocument()
{
	bRemoveWhenDocumentHidden = false;
	if (Canvas.IsValid())
	{
		Canvas->GetHost().ShowDocument();
	}
}

void UFolioWidget::HandleDocumentHidden()
{
	OnDocumentHidden.Broadcast();
	if (bRemoveWhenDocumentHidden)
	{
		bRemoveWhenDocumentHidden = false;
		RemoveFromParent();
	}
}

FString UFolioWidget::GetMachineState(const FString& Machine) const
{
	return Canvas.IsValid() ? Canvas->GetHost().GetMachineState(Machine) : FString();
}

Rml::Element* UFolioWidget::ResolveElement(const FString& ElementId) const
{
	if (!Canvas.IsValid())
	{
		return nullptr;
	}

	Rml::ElementDocument* Document = Canvas->GetDocument();
	return Document ? Document->GetElementById(Folio::ToRmlString(ElementId)) : nullptr;
}

bool UFolioWidget::SetElementMarkup(const FString& ElementId, const FString& Markup)
{
	FOLIO_RML_SCOPE();

	Folio::Text::FElementRichText* Text = Folio::Text::AsRichText(ResolveElement(ElementId));
	if (!Text)
	{
		return false;
	}

	Text->SetMarkup(Folio::ToRmlString(Markup));

	// Play rather than leaving it to the next update: a line handed over while the previous one was
	// still typing would otherwise carry on from where that one had got to.
	Text->Play();

	Canvas->MarkDirty(TEXT("text markup"));
	return true;
}

struct FFolioResolvedElements
{
	TMap<FString, Rml::ObserverPtr<Rml::Element>> ById;
	const Rml::ElementDocument* Document = nullptr;
};

bool UFolioWidget::SetElementTransform(const FString& ElementId, const FVector2D ElementTranslation, const FVector2D ElementScale,
	const bool bTranslationInPercent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Folio_SetElementTransform);
	FOLIO_RML_SCOPE();

	Rml::ElementDocument* Document = Canvas.IsValid() ? Canvas->GetDocument() : nullptr;
	if (!Document)
	{
		return false;
	}

	if (!ResolvedElements.IsValid())
	{
		ResolvedElements = MakeShared<FFolioResolvedElements>();
	}
	if (ResolvedElements->Document != Document)
	{
		ResolvedElements->ById.Reset();
		ResolvedElements->Document = Document;
	}

	Rml::ObserverPtr<Rml::Element>& Cached = ResolvedElements->ById.FindOrAdd(ElementId);
	if (!Cached)
	{
		Rml::Element* Found = Document->GetElementById(Folio::ToRmlString(ElementId));
		if (!Found)
		{
			ResolvedElements->ById.Remove(ElementId);
			return false;
		}
		Cached = Found->GetObserverPtr();
	}

	const Rml::Unit Unit = bTranslationInPercent ? Rml::Unit::PERCENT : Rml::Unit::PX;
	Cached->SetProperty(Rml::PropertyId::Transform, Rml::Transform::MakeProperty({
		Rml::Transforms::Translate2D(float(ElementTranslation.X), float(ElementTranslation.Y), Unit),
		Rml::Transforms::Scale2D(float(ElementScale.X), float(ElementScale.Y)) }));

	Canvas->MarkDirty(TEXT("element transform"));
	return true;
}

bool UFolioWidget::SkipElementReveal(const FString& ElementId)
{
	FOLIO_RML_SCOPE();

	Folio::Text::FElementRichText* Text = Folio::Text::AsRichText(ResolveElement(ElementId));
	if (!Text)
	{
		return false;
	}

	Text->Skip();
	Canvas->MarkDirty(TEXT("text skip"));
	return true;
}

bool UFolioWidget::IsElementRevealing(const FString& ElementId) const
{
	FOLIO_RML_SCOPE();

	const Folio::Text::FElementRichText* Text = Folio::Text::AsRichText(ResolveElement(ElementId));
	return Text != nullptr && Text->IsRevealing();
}

float UFolioWidget::GetElementRevealDuration(const FString& ElementId) const
{
	FOLIO_RML_SCOPE();

	const Folio::Text::FElementRichText* Text = Folio::Text::AsRichText(ResolveElement(ElementId));
	return Text ? Text->GetDuration() : 0.f;
}

void UFolioWidget::HandleTextRevealed(Rml::Element* Element)
{
	// Every widget in the process hears every line, so the one that owns this element is the only
	// one that reports it.
	if (!Element || !Canvas.IsValid() || Element->GetOwnerDocument() != Canvas->GetDocument())
	{
		return;
	}

	OnTextRevealed.Broadcast(Folio::ToFString(Element->GetId()));
}

void UFolioWidget::RegisterTexture(const FName Name, UTexture* Texture)
{
	if (Name.IsNone())
	{
		return;
	}

	Folio::RegisterTexture(Name, Texture);
	OwnedTextures.Add(Name);
}

void UFolioWidget::UnregisterTexture(const FName Name)
{
	Folio::UnregisterTexture(Name);
	OwnedTextures.Remove(Name);
}

void UFolioWidget::ApplyScale()
{
	if (Canvas.IsValid())
	{
		Canvas->SetScale(ScaleFollow, Scale, MinScale, MaxScale);
		Canvas->SetSupersample(Supersample);
		Canvas->SetUpdateThread(UpdateThread);
	}
}

void UFolioWidget::SetUpdateThread(const EFolioUpdateThread InUpdateThread)
{
	UpdateThread = InUpdateThread;

	if (Canvas.IsValid())
	{
		Canvas->SetUpdateThread(InUpdateThread);
	}
}

void UFolioWidget::SetInteractive(const bool bInInteractive)
{
	FOLIO_RML_SCOPE();

	bInteractive = bInInteractive;

	if (Canvas.IsValid())
	{
		Canvas->SetInteractive(bInInteractive);
	}
}

void UFolioWidget::SetPassThroughEmptySpace(const bool bInPassThrough)
{
	bPassThroughEmptySpace = bInPassThrough;

	if (Canvas.IsValid())
	{
		Canvas->SetPassThroughEmptySpace(bInPassThrough);
	}
}

void UFolioWidget::ClaimKey(const FKey Key)
{
	ClaimedKeys.AddUnique(Key);

	if (Canvas.IsValid())
	{
		Canvas->ClaimKey(Key);
	}
}

void UFolioWidget::ReleaseKey(const FKey Key)
{
	ClaimedKeys.Remove(Key);

	if (Canvas.IsValid())
	{
		Canvas->ReleaseKey(Key);
	}
}

void UFolioWidget::SetDesiredSize(const FVector2D InDesiredSize)
{
	DesiredSize = InDesiredSize;

	if (Canvas.IsValid())
	{
		Canvas->SetDesiredSize(DesiredSize);
	}
}

void UFolioWidget::SetSizeToContent(const bool bInSizeToContent, const float InMaxContentWidth)
{
	bSizeToContent = bInSizeToContent;
	MaxContentWidth = FMath::Max(0.0f, InMaxContentWidth);

	if (Canvas.IsValid())
	{
		Canvas->SetSizeToContent(bSizeToContent, MaxContentWidth);
	}
}

bool UFolioWidget::GetElementRect(const FString& ElementId, FVector2D& TopLeft, FVector2D& RectSize) const
{
	FOLIO_RML_SCOPE();

	TopLeft = FVector2D::ZeroVector;
	RectSize = FVector2D::ZeroVector;

	FVector2D AbsoluteTopLeft;
	FVector2D AbsoluteSize;
	if (!Canvas.IsValid() || !Canvas->GetElementAbsoluteRect(ElementId, AbsoluteTopLeft, AbsoluteSize))
	{
		return false;
	}

	FVector2D ViewportTopLeft;
	FVector2D ViewportBottomRight;
	FVector2D Unused;
	USlateBlueprintLibrary::AbsoluteToViewport(this, AbsoluteTopLeft, ViewportTopLeft, Unused);
	USlateBlueprintLibrary::AbsoluteToViewport(this, AbsoluteTopLeft + AbsoluteSize, ViewportBottomRight, Unused);

	TopLeft = ViewportTopLeft;
	RectSize = ViewportBottomRight - ViewportTopLeft;
	return true;
}

bool UFolioWidget::ScrollElement(const FString& ElementId, const float Fraction)
{
	FOLIO_RML_SCOPE();

	Rml::ElementDocument* Document = Canvas.IsValid() ? Canvas->GetDocument() : nullptr;
	if (!Document)
	{
		return false;
	}

	Rml::Element* Element = Document->GetElementById(Folio::ToRmlString(ElementId));
	if (!Element)
	{
		return false;
	}

	const float Range = Element->GetScrollHeight() - Element->GetClientHeight();
	Element->SetScrollTop(FMath::Clamp(Fraction, 0.0f, 1.0f) * FMath::Max(Range, 0.0f));

	// Scrolling changes nothing RmlUi reports to the invalidation path, so a settled document would not redraw.
	Canvas->MarkDirty(TEXT("scroll"));
	return true;
}

bool UFolioWidget::FocusElement(const FString& ElementId, const bool bVisible)
{
	FOLIO_RML_SCOPE();

	if (!Canvas.IsValid())
	{
		return false;
	}

	Rml::ElementDocument* Document = Canvas->GetDocument();
	if (!Document)
	{
		return false;
	}

	Rml::Element* Element = Document->GetElementById(Folio::ToRmlString(ElementId));
	return Element && Element->Focus(bVisible);
}

void UFolioWidget::TakeFocus()
{
	if (Canvas.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocus(Canvas, EFocusCause::SetDirectly);
	}
}

void UFolioWidget::SetKeepFocus(const bool bKeepFocus)
{
	if (Canvas.IsValid())
	{
		Canvas->SetKeepFocus(bKeepFocus);
	}
}

#if WITH_EDITOR
const FText UFolioWidget::GetPaletteCategory()
{
	return LOCTEXT("FolioPaletteCategory", "Folio");
}
#endif

#undef LOCTEXT_NAMESPACE

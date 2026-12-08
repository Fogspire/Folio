#include "FolioWebElement.h"

#include "FolioWebBridge.h"

#include "FolioDocumentHost.h"
#include "FolioInputDevice.h"
#include "FolioRmlUi.h"
#include "FolioTextures.h"
#include "FolioThreading.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IWebBrowserDialog.h"
#include "IWebBrowserSingleton.h"
#include "IWebBrowserWindow.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "Textures/SlateShaderResource.h"
#include "WebBrowserModule.h"
#include "UObject/Package.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/Input.h>
#include <RmlUi/Core/Mesh.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderBox.h>
#include <RmlUi/Core/RenderManager.h>

DEFINE_LOG_CATEGORY_STATIC(LogFolioWeb, Log, All);

namespace
{
	TArray<FFolioWebElement*>& LiveElements()
	{
		static TArray<FFolioWebElement*> Elements;
		return Elements;
	}

	int32 NextId = 1;

	TUniquePtr<Rml::ElementInstancer>& Instancer()
	{
		static TUniquePtr<Rml::ElementInstancer> Owned;
		return Owned;
	}

	FTSTicker::FDelegateHandle Ticker;

	/** Pad cursor speed across the page, in content pixels a second at full deflection. */
	constexpr float CursorSpeed = 900.0f;
	constexpr float StickDeadzone = 0.15f;
	/** Wheel lines a second from the right stick at full deflection. */
	constexpr float ScrollSpeed = 14.0f;

	/**
	 * Reports what was right-clicked through the bridge and keeps Chromium's own menu away. Bubbles from
	 * the window, so a page that draws its own menu has already called preventDefault and keeps it.
	 */
	const TCHAR* ContextMenuScript = TEXT(R"JS(
(function () {
	if (window.__folioWeb) { return; }
	window.__folioWeb = true;
	window.addEventListener('contextmenu', function (e) {
		if (e.defaultPrevented) { return; }
		var bridge = window.ue && (window.ue.folioweb || window.ue.FolioWeb);
		var report = bridge && (bridge.contextmenu || bridge.ContextMenu);
		if (!report) { return; }
		e.preventDefault();
		var el = e.target && e.target.nodeType === 1 ? e.target : (e.target && e.target.parentElement);
		var link = el && el.closest ? el.closest('a[href]') : null;
		var image = el && el.closest ? el.closest('img') : null;
		var field = el && (/^(INPUT|TEXTAREA)$/).test(el.tagName) ? el : null;
		var editable = !!(el && (el.isContentEditable || (field && !field.readOnly && !field.disabled)));
		var selection = '';
		if (field && typeof field.selectionStart === 'number') {
			selection = field.value.substring(field.selectionStart, field.selectionEnd);
		} else if (window.getSelection) {
			selection = String(window.getSelection());
		}
		report.call(bridge, link ? link.href : '', image ? (image.currentSrc || image.src || '') : '', selection, editable);
	});
})();
)JS");

	Rml::String Escape(const FString& Text)
	{
		FString Out = Text;
		Out.ReplaceInline(TEXT("&"), TEXT("&amp;"));
		Out.ReplaceInline(TEXT("<"), TEXT("&lt;"));
		Out.ReplaceInline(TEXT(">"), TEXT("&gt;"));
		Out.ReplaceInline(TEXT("\""), TEXT("&quot;"));
		return Folio::ToRmlString(Out);
	}

	bool IsConsoleKey(const FKey& Key)
	{
		const UInputSettings* Settings = UInputSettings::GetInputSettings();
		return Settings && Settings->ConsoleKeys.Contains(Key);
	}

	FModifierKeysState NoModifiers()
	{
		return FModifierKeysState();
	}

	/** The window Chromium takes its device scale from, so pages render at the monitor's DPI. */
	TSharedPtr<SWindow> FindParentWindow()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return nullptr;
		}
		if (GEngine && GEngine->GameViewport)
		{
			if (TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow())
			{
				return Window;
			}
		}
		if (TSharedPtr<SWindow> Active = FSlateApplication::Get().GetActiveTopLevelRegularWindow())
		{
			return Active;
		}
		const TArray<TSharedRef<SWindow>> Windows = FSlateApplication::Get().GetTopLevelWindows();
		return Windows.Num() > 0 ? TSharedPtr<SWindow>(Windows[0]) : nullptr;
	}

	/** Copies a Chromium frame into a render target the element draws. Runs on the render thread. */
	void CopyFrame(FSlateShaderResource* Source, UTextureRenderTarget2D* Target)
	{
		if (!Source || !Target)
		{
			return;
		}
		FTextureResource* Destination = Target->GetResource();
		ENQUEUE_RENDER_COMMAND(FolioWebCopyFrame)(
			[Source, Destination](FRHICommandListImmediate& RHICmdList)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FolioWeb::CopyFrame);

				// Chromium's frames are always Slate's own RHI textures, whichever paint path made them.
				if (!Destination || Source->GetType() != ESlateShaderResource::NativeTexture)
				{
					return;
				}
				FRHITexture* From = static_cast<TSlateTexture<FTextureRHIRef>*>(Source)->GetTypedResource();
				FRHITexture* To = Destination->GetTextureRHI();
				if (!From || !To)
				{
					return;
				}

				const FIntVector FromSize = From->GetSizeXYZ();
				const FIntVector ToSize = To->GetSizeXYZ();
				FRHICopyTextureInfo Info;
				Info.Size = FIntVector(FMath::Min(FromSize.X, ToSize.X), FMath::Min(FromSize.Y, ToSize.Y), 1);
				if (Info.Size.X <= 0 || Info.Size.Y <= 0)
				{
					return;
				}

				RHICmdList.Transition({
					FRHITransitionInfo(From, ERHIAccess::Unknown, ERHIAccess::CopySrc),
					FRHITransitionInfo(To, ERHIAccess::Unknown, ERHIAccess::CopyDest) });
				RHICmdList.CopyTexture(From, To, Info);
				RHICmdList.Transition({
					FRHITransitionInfo(From, ERHIAccess::CopySrc, ERHIAccess::SRVMask),
					FRHITransitionInfo(To, ERHIAccess::CopyDest, ERHIAccess::SRVMask) });
			});
	}

	/** Makes or resizes a target. True when it had to change, so the name is registered again. */
	bool EnsureTarget(TStrongObjectPtr<UTextureRenderTarget2D>& Target, const FIntPoint Size, const bool bTransparent)
	{
		if (Size.X <= 0 || Size.Y <= 0)
		{
			return false;
		}
		if (!Target.IsValid())
		{
			UTextureRenderTarget2D* Made = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
			Made->ClearColor = bTransparent ? FLinearColor::Transparent : FLinearColor::White;
			// sRGB, as Folio's own images are, so a page's colours match the rest of the document.
			Made->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, /*bInForceLinearGamma*/ false);
			Made->UpdateResourceImmediate(true);
			Target.Reset(Made);
			return true;
		}
		if (Target->SizeX != Size.X || Target->SizeY != Size.Y)
		{
			Target->ResizeTarget(Size.X, Size.Y);
			return true;
		}
		return false;
	}
}

FFolioWebElement::FFolioWebElement(const Rml::String& Tag)
	: Rml::Element(Tag)
	, Id(NextId++)
{
	PageTextureName = FName(*FString::Printf(TEXT("web/%d"), Id));
	PopupTextureName = FName(*FString::Printf(TEXT("web/%d/popup"), Id));

	Folio::RegisterRawInputElement(this, this);
	LiveElements().Add(this);

	AddEventListener(Rml::EventId::Click, this);
	AddEventListener(Rml::EventId::Keydown, this);
	AddEventListener(Rml::EventId::Blur, this);

	if (IsInGameThread())
	{
		Bridge.Reset(NewObject<UFolioWebBridge>());
		Bridge->Owner = this;
	}
}

FFolioWebElement::~FFolioWebElement()
{
	RemoveEventListener(Rml::EventId::Click, this);
	RemoveEventListener(Rml::EventId::Keydown, this);
	RemoveEventListener(Rml::EventId::Blur, this);

	LiveElements().RemoveSingleSwap(this);
	Folio::UnregisterRawInputElement(this);

	CloseBrowser();

	if (Bridge.IsValid())
	{
		Bridge->Owner = nullptr;
	}
	Folio::UnregisterTexture(PageTextureName);
	Folio::UnregisterTexture(PopupTextureName);
}

void FFolioWebElement::TickAll(const float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioWeb::TickAll);

	if (LiveElements().IsEmpty())
	{
		return;
	}

	FOLIO_RML_SCOPE();
	// Copied, because a tick can raise an event whose handler closes the document holding the element.
	const TArray<FFolioWebElement*> Elements = LiveElements();
	for (FFolioWebElement* Element : Elements)
	{
		if (LiveElements().Contains(Element))
		{
			Element->Tick(DeltaSeconds);
		}
	}
}

void FFolioWebElement::Register()
{
	if (Instancer().IsValid())
	{
		return;
	}
	Instancer().Reset(new Rml::ElementInstancerGeneric<FFolioWebElement>());
	Rml::Factory::RegisterElementInstancer("web", Instancer().Get());

	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](const float DeltaSeconds)
	{
		TickAll(DeltaSeconds);
		return true;
	}));
}

void FFolioWebElement::ReleaseInstancer()
{
	Instancer().Reset();
}

void FFolioWebElement::CloseAll()
{
	if (Ticker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset();
	}

	FOLIO_RML_SCOPE();
	for (FFolioWebElement* Element : LiveElements())
	{
		Element->CloseBrowser();
	}
}

void FFolioWebElement::Tick(const float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioWeb::Tick);

	Rml::ElementDocument* Document = GetOwnerDocument();
	if (!GetContext() || !Document || !IsVisible(/*include_ancestors*/ true) || BoxSize.X < 1.0f || BoxSize.Y < 1.0f)
	{
		// Not sizing the page is what hides it: Chromium stops painting a page it is not told about.
		return;
	}

	if (!EnsureBrowser())
	{
		return;
	}

	if (bNavigatePending)
	{
		bNavigatePending = false;
		Browser->LoadURL(PendingUrl);
	}

	if (!PendingAction.empty())
	{
		const Rml::String Action = MoveTemp(PendingAction);
		PendingAction.clear();
		RunAction(Action);
	}

	UpdateViewport();
	TickPadCursor(DeltaSeconds);

	if (bFramePending)
	{
		bFramePending = false;
		CopyFrames();
	}
}

bool FFolioWebElement::EnsureBrowser()
{
	if (Browser.IsValid())
	{
		return true;
	}
	if (PendingUrl.IsEmpty() || !IsInGameThread())
	{
		return false;
	}

	IWebBrowserModule* Module = FModuleManager::Get().ModuleExists(TEXT("WebBrowser"))
		? FModuleManager::LoadModulePtr<IWebBrowserModule>(TEXT("WebBrowser"))
		: nullptr;
	IWebBrowserSingleton* Singleton = Module && Module->IsWebModuleAvailable() ? Module->GetSingleton() : nullptr;
	if (!Singleton)
	{
		if (!bReportedMissingModule)
		{
			bReportedMissingModule = true;
			UE_LOG(LogFolioWeb, Warning,
				TEXT("<web> cannot show '%s': the WebBrowser module is not part of this build. Add \"WebBrowser\" to ")
				TEXT("your game module's dependencies (it adds Chromium, about 200 MB, to a packaged game)."),
				*PendingUrl);
		}
		return false;
	}

	const bool bTransparent = HasAttribute("transparent")
		&& GetAttribute<Rml::String>("transparent", "") != "false";

	FCreateBrowserWindowSettings Settings;
	Settings.InitialURL = PendingUrl;
	Settings.bUseTransparency = bTransparent;
	Settings.BackgroundColor = bTransparent ? FColor(0, 0, 0, 0) : FColor::White;
	Settings.BrowserFrameRate = FMath::Clamp(GetAttribute<int>("fps", 60), 1, 120);
	Settings.bThumbMouseButtonNavigation = true;
	Settings.bShowErrorMessage = true;

	// One shared profile, so a sign-in on one page holds on the next and across sessions.
	FBrowserContextSettings Context(TEXT("folio"));
	Context.CookieStorageLocation = FPaths::Combine(Singleton->ApplicationCacheDir(), TEXT("folio"));
	Context.bPersistSessionCookies = true;
	Settings.Context = Context;

	Browser = Singleton->CreateBrowserWindow(Settings);
	if (!Browser.IsValid())
	{
		UE_LOG(LogFolioWeb, Warning, TEXT("<web> could not create a page for '%s'."), *PendingUrl);
		PendingUrl.Reset();
		return false;
	}
	bNavigatePending = false;

	Browser->SetParentWindow(FindParentWindow());
	if (Bridge.IsValid())
	{
		Browser->BindUObject(TEXT("folioweb"), Bridge.Get(), /*bIsPermanent*/ true);
	}
	if (FSlateApplication::IsInitialized())
	{
		Browser->BindInputMethodSystem(FSlateApplication::Get().GetTextInputMethodSystem());
	}
	BindBrowserEvents();
	if (bEngaged)
	{
		Browser->OnFocus(true, false);
	}
	return true;
}

void FFolioWebElement::BindBrowserEvents()
{
	Browser->OnNeedsRedraw().AddLambda([this]()
	{
		bFramePending = true;
	});

	Browser->OnDocumentStateChanged().AddLambda([this](const EWebBrowserDocumentState State)
	{
		if (State != EWebBrowserDocumentState::Completed && State != EWebBrowserDocumentState::Error)
		{
			return;
		}
		InjectScript();

		FOLIO_RML_SCOPE();
		Rml::Dictionary Parameters;
		Parameters["url"] = Folio::ToRmlString(Browser->GetUrl());
		Parameters["ok"] = State == EWebBrowserDocumentState::Completed;
		DispatchEvent("webload", Parameters);
		MarkHostDirty(TEXT("web load"));
	});

	Browser->OnUrlChanged().AddLambda([this](const FString& Url)
	{
		FOLIO_RML_SCOPE();
		Rml::Dictionary Parameters;
		Parameters["url"] = Folio::ToRmlString(Url);
		DispatchEvent("weburl", Parameters);
	});

	Browser->OnTitleChanged().AddLambda([this](const FString& Title)
	{
		FOLIO_RML_SCOPE();
		Rml::Dictionary Parameters;
		Parameters["title"] = Folio::ToRmlString(Title);
		DispatchEvent("webtitle", Parameters);
	});

	// A link or script asking for a new window opens here instead: a game has nowhere to put a second one.
	Browser->OnBeforePopup().BindLambda([this](const FString Url, const FString Frame)
	{
		PendingUrl = Url;
		bNavigatePending = true;
		return true;
	});

	Browser->OnSuppressContextMenu().BindLambda([]()
	{
		return true;
	});

	Browser->OnShowDialog().BindLambda([this](const TWeakPtr<IWebBrowserDialog>& InDialog)
	{
		const TSharedPtr<IWebBrowserDialog> Pinned = InDialog.Pin();
		if (!Pinned.IsValid())
		{
			return EWebBrowserDialogEventResponse::Unhandled;
		}
		FOLIO_RML_SCOPE();
		OpenDialog(Pinned);
		return EWebBrowserDialogEventResponse::Handled;
	});

	Browser->OnDismissAllDialogs().BindLambda([this]()
	{
		if (Dialog.IsValid())
		{
			Dialog.Reset();
			FOLIO_RML_SCOPE();
			CloseOverlay(/*bRefocus*/ true);
		}
	});

	Browser->OnShowPopup().AddLambda([this](const FIntRect& Rect)
	{
		PopupRect = Rect;
		bPopupShown = true;
		bGeometryDirty = true;
		bFramePending = true;
	});

	Browser->OnDismissPopup().AddLambda([this]()
	{
		bPopupShown = false;
		bGeometryDirty = true;
		MarkHostDirty(TEXT("web popup closed"));
	});

	// Escape the page did not use hands control back to the document. Any other key it did not use is
	// dropped rather than sent back round, so a key typed into a page never also moves focus behind it.
	Browser->OnUnhandledKeyDown().BindLambda([this](const FKeyEvent& KeyEvent)
	{
		if (KeyEvent.GetKey() == EKeys::Escape)
		{
			FOLIO_RML_SCOPE();
			SetEngaged(false);
		}
		return true;
	});
	Browser->OnUnhandledKeyUp().BindLambda([](const FKeyEvent&) { return true; });
	Browser->OnUnhandledKeyChar().BindLambda([](const FCharacterEvent&) { return true; });
}

void FFolioWebElement::CloseBrowser()
{
	if (!Browser.IsValid())
	{
		return;
	}
	if (Dialog.IsValid())
	{
		Dialog->Continue(false);
		Dialog.Reset();
	}
	Browser->UnbindInputMethodSystem();
	if (Bridge.IsValid())
	{
		Browser->UnbindUObject(TEXT("folioweb"), Bridge.Get(), true);
	}
	Browser->OnNeedsRedraw().Clear();
	Browser->OnDocumentStateChanged().Clear();
	Browser->OnUrlChanged().Clear();
	Browser->OnTitleChanged().Clear();
	Browser->OnShowPopup().Clear();
	Browser->OnDismissPopup().Clear();
	Browser->OnBeforePopup().Unbind();
	Browser->OnSuppressContextMenu().Unbind();
	Browser->OnShowDialog().Unbind();
	Browser->OnDismissAllDialogs().Unbind();
	Browser->OnUnhandledKeyDown().Unbind();
	Browser->OnUnhandledKeyUp().Unbind();
	Browser->OnUnhandledKeyChar().Unbind();
	Browser->CloseBrowser(/*bForce*/ true);
	Browser.Reset();
}

void FFolioWebElement::UpdateViewport()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioWeb::UpdateViewport);

	const TSharedPtr<SWindow> Parent = Browser->GetParentWindow();
	DeviceScale = Parent.IsValid() && Parent->GetNativeWindow().IsValid()
		? Parent->GetNativeWindow()->GetDPIScaleFactor()
		: 1.0f;

	const float Zoom = FMath::Clamp(GetAttribute<float>("zoom", 1.0f), 0.25f, 8.0f);
	const FIntPoint Size(
		FMath::Max(1, FMath::RoundToInt(BoxSize.X / (DeviceScale * Zoom))),
		FMath::Max(1, FMath::RoundToInt(BoxSize.Y / (DeviceScale * Zoom))));

	// Every frame, not only on a change: it is how Chromium knows the page is still on screen.
	Browser->SetViewportSize(Size);

	if (Size != PageSize)
	{
		PageSize = Size;
		bGeometryDirty = true;
		bFramePending = true;
	}
}

void FFolioWebElement::CopyFrames()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioWeb::CopyFrames);

	const bool bTransparent = HasAttribute("transparent");
	const FIntPoint Pixels(
		FMath::RoundToInt(PageSize.X * DeviceScale),
		FMath::RoundToInt(PageSize.Y * DeviceScale));

	if (EnsureTarget(PageTarget, Pixels, bTransparent))
	{
		Folio::RegisterTexture(PageTextureName, PageTarget.Get(), /*bPremultiplied*/ true);
		bPageTextureDirty = true;
	}
	CopyFrame(Browser->GetTexture(/*bIsPopup*/ false), PageTarget.Get());

	if (bPopupShown)
	{
		const FIntPoint PopupPixels(
			FMath::RoundToInt(PopupRect.Width() * DeviceScale),
			FMath::RoundToInt(PopupRect.Height() * DeviceScale));
		if (EnsureTarget(PopupTarget, PopupPixels, /*bTransparent*/ false))
		{
			Folio::RegisterTexture(PopupTextureName, PopupTarget.Get(), /*bPremultiplied*/ true);
			bPopupTextureDirty = true;
		}
		CopyFrame(Browser->GetTexture(/*bIsPopup*/ true), PopupTarget.Get());
	}

	MarkHostDirty(TEXT("web frame"));
}

void FFolioWebElement::MarkHostDirty(const TCHAR* Reason)
{
	if (FFolioDocumentHost* Host = FFolioDocumentHost::FindHost(GetContext()))
	{
		Host->MarkDirty(Reason);
	}
}

//
// Drawing
//

void FFolioWebElement::OnAttributeChange(const Rml::ElementAttributes& Changed)
{
	Rml::Element::OnAttributeChange(Changed);

	if (Changed.find("src") != Changed.end())
	{
		const FString Url = Folio::ToFString(GetAttribute<Rml::String>("src", ""));
		if (!Url.IsEmpty() && Url != PendingUrl)
		{
			PendingUrl = Url;
			bNavigatePending = Browser.IsValid();
		}
	}
}

void FFolioWebElement::OnResize()
{
	Rml::Element::OnResize();
	const Rml::Vector2f Size = GetBox().GetSize(Rml::BoxArea::Content);
	BoxSize = FVector2f(Size.x, Size.y);
	bGeometryDirty = true;
}

void FFolioWebElement::OnPropertyChange(const Rml::PropertyIdSet& Changed)
{
	Rml::Element::OnPropertyChange(Changed);
	if (Changed.Contains(Rml::PropertyId::Opacity))
	{
		bGeometryDirty = true;
	}
}

void FFolioWebElement::OnRender()
{
	Rml::RenderManager* Manager = GetRenderManager();
	if (!Manager || !PageTarget.IsValid())
	{
		return;
	}

	if (bPageTextureDirty)
	{
		bPageTextureDirty = false;
		PageTexture = Manager->LoadTexture(Folio::ToRmlString(FString(Folio::TextureScheme) + PageTextureName.ToString()));
		bGeometryDirty = true;
	}
	if (bPopupShown && PopupTarget.IsValid() && bPopupTextureDirty)
	{
		bPopupTextureDirty = false;
		PopupTexture = Manager->LoadTexture(Folio::ToRmlString(FString(Folio::TextureScheme) + PopupTextureName.ToString()));
		bGeometryDirty = true;
	}

	if (bGeometryDirty)
	{
		bGeometryDirty = false;

		const Rml::ComputedValues& Computed = GetComputedValues();
		const Rml::ColourbPremultiplied Colour = Rml::Colourb(255, 255, 255, 255).ToPremultiplied(Computed.opacity());
		const Rml::RenderBox Box = GetRenderBox(Rml::BoxArea::Content);

		Rml::Mesh Page;
		Rml::MeshUtilities::GenerateQuad(Page, Box.GetFillOffset(), Box.GetFillSize(), Colour,
			Rml::Vector2f(0.0f, 0.0f), Rml::Vector2f(1.0f, 1.0f));
		PageQuad = Manager->MakeGeometry(std::move(Page));

		PopupQuad = Rml::Geometry();
		if (bPopupShown && PageSize.X > 0 && PageSize.Y > 0)
		{
			const Rml::Vector2f Scale(BoxSize.X / PageSize.X, BoxSize.Y / PageSize.Y);
			const Rml::Vector2f At = Box.GetFillOffset() + Rml::Vector2f(PopupRect.Min.X, PopupRect.Min.Y) * Scale;
			const Rml::Vector2f Size = Rml::Vector2f(PopupRect.Width(), PopupRect.Height()) * Scale;
			Rml::Mesh Popup;
			Rml::MeshUtilities::GenerateQuad(Popup, At, Size, Colour, Rml::Vector2f(0.0f, 0.0f), Rml::Vector2f(1.0f, 1.0f));
			PopupQuad = Manager->MakeGeometry(std::move(Popup));
		}
	}

	const Rml::Vector2f Origin = GetAbsoluteOffset(Rml::BoxArea::Border);
	if (PageQuad)
	{
		PageQuad.Render(Origin, PageTexture);
	}
	if (bPopupShown && PopupQuad)
	{
		PopupQuad.Render(Origin, PopupTexture);
	}
}

//
// Pointer
//

FVector2f FFolioWebElement::ToPage(const FVector2f Local) const
{
	if (BoxSize.X <= 0.0f || BoxSize.Y <= 0.0f)
	{
		return Local;
	}
	return FVector2f(Local.X * PageSize.X / BoxSize.X, Local.Y * PageSize.Y / BoxSize.Y);
}

FGeometry FFolioWebElement::PageGeometry() const
{
	return FGeometry::MakeRoot(FVector2f(PageSize), FSlateLayoutTransform());
}

FPointerEvent FFolioWebElement::PagePointer(const FVector2f Local, const FKey Effecting, const float WheelDelta,
	const FModifierKeysState& Modifiers) const
{
	const FVector2f At = ToPage(Local);
	return FPointerEvent(0, 0, At, At, PressedButtons, Effecting, WheelDelta, Modifiers);
}

void FFolioWebElement::OnRawPointerMove(const FVector2f Local, const FModifierKeysState& Modifiers)
{
	PointerLocal = Local;
	if (Browser.IsValid())
	{
		Browser->OnMouseMove(PageGeometry(), PagePointer(Local, EKeys::Invalid, 0.0f, Modifiers), false);
	}
}

void FFolioWebElement::OnRawPointerButton(const FVector2f Local, const FKey Button, const bool bDown,
	const bool bDoubleClick, const FModifierKeysState& Modifiers)
{
	PointerLocal = Local;

	// A click outside an open menu dismisses it and goes no further, as a desktop menu does.
	if (bDown && Overlay && !Dialog.IsValid())
	{
		CloseOverlay(/*bRefocus*/ true);
		return;
	}

	if (bDown)
	{
		Focus();
		SetEngaged(true);
		PressedButtons.Add(Button);
		if (Button == EKeys::RightMouseButton)
		{
			MenuAt = Local;
		}
	}
	else
	{
		PressedButtons.Remove(Button);
	}

	if (!Browser.IsValid())
	{
		return;
	}
	const FPointerEvent Event = PagePointer(Local, Button, 0.0f, Modifiers);
	if (!bDown)
	{
		Browser->OnMouseButtonUp(PageGeometry(), Event, false);
	}
	else if (bDoubleClick)
	{
		Browser->OnMouseButtonDoubleClick(PageGeometry(), Event, false);
	}
	else
	{
		Browser->OnMouseButtonDown(PageGeometry(), Event, false);
	}
}

void FFolioWebElement::OnRawPointerWheel(const FVector2f Local, const float Delta, const FModifierKeysState& Modifiers)
{
	if (Browser.IsValid())
	{
		Browser->OnMouseWheel(PageGeometry(), PagePointer(Local, EKeys::Invalid, Delta, Modifiers), false);
	}
}

void FFolioWebElement::OnRawPointerLeave()
{
	if (Browser.IsValid())
	{
		Browser->OnMouseLeave(PagePointer(PointerLocal, EKeys::Invalid, 0.0f, NoModifiers()));
	}
}

EMouseCursor::Type FFolioWebElement::GetRawCursor() const
{
	if (!Browser.IsValid())
	{
		return EMouseCursor::Default;
	}
	return Browser->OnCursorQuery(PageGeometry(), PagePointer(PointerLocal, EKeys::Invalid, 0.0f, NoModifiers()))
		.GetCursorType();
}

//
// Keyboard and pad
//

void FFolioWebElement::SetEngaged(const bool bInEngaged)
{
	if (bEngaged == bInEngaged)
	{
		return;
	}
	bEngaged = bInEngaged;
	SetClass("is-engaged", bEngaged);

	if (Browser.IsValid())
	{
		Browser->OnFocus(bEngaged, false);
	}
	if (!bEngaged)
	{
		MoveStick = FVector2f::ZeroVector;
		ScrollStick = FVector2f::ZeroVector;
		for (const FKey& Button : PressedButtons.Array())
		{
			SendClick(Button, /*bDown*/ false);
		}
	}
	PlaceCursor();
	MarkHostDirty(TEXT("web engaged"));
}

bool FFolioWebElement::IsOnPad() const
{
	return Folio::IsGamepadInput();
}

bool FFolioWebElement::OnRawKey(const FKeyEvent& KeyEvent, const bool bDown)
{
	const FKey Key = KeyEvent.GetKey();
	if (IsConsoleKey(Key))
	{
		return false;
	}

	if (!bEngaged)
	{
		if (bDown && (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom))
		{
			SetEngaged(true);
			return true;
		}
		return false;
	}

	if (Key.IsGamepadKey())
	{
		if (Key == EKeys::Gamepad_FaceButton_Bottom)
		{
			SendClick(EKeys::LeftMouseButton, bDown);
		}
		else if (Key == EKeys::Gamepad_FaceButton_Left)
		{
			if (bDown)
			{
				MenuAt = PadCursor;
			}
			SendClick(EKeys::RightMouseButton, bDown);
		}
		else if (Key == EKeys::Gamepad_FaceButton_Right && bDown)
		{
			SetEngaged(false);
		}
		else if (Key == EKeys::Gamepad_LeftShoulder && bDown && Browser.IsValid() && Browser->CanGoBack())
		{
			Browser->GoBack();
		}
		else if (Key == EKeys::Gamepad_RightShoulder && bDown && Browser.IsValid() && Browser->CanGoForward())
		{
			Browser->GoForward();
		}
		else if (bDown)
		{
			const FKey Arrow = Key == EKeys::Gamepad_DPad_Up ? EKeys::Up
				: Key == EKeys::Gamepad_DPad_Down ? EKeys::Down
				: Key == EKeys::Gamepad_DPad_Left ? EKeys::Left
				: Key == EKeys::Gamepad_DPad_Right ? EKeys::Right
				: EKeys::Invalid;
			if (Arrow.IsValid())
			{
				SendKey(Arrow, NoModifiers());
			}
		}
		return true;
	}

	if (!Browser.IsValid())
	{
		return true;
	}
	if (bDown)
	{
		Browser->OnKeyDown(KeyEvent);
	}
	else
	{
		Browser->OnKeyUp(KeyEvent);
	}
	return true;
}

bool FFolioWebElement::OnRawChar(const FCharacterEvent& CharacterEvent)
{
	if (!bEngaged)
	{
		return false;
	}
	if (Browser.IsValid())
	{
		Browser->OnKeyChar(CharacterEvent);
	}
	return true;
}

bool FFolioWebElement::OnRawAnalog(const FKey Key, const float Value)
{
	if (!bEngaged)
	{
		return false;
	}
	if (Key == EKeys::Gamepad_LeftX)
	{
		MoveStick.X = Value;
	}
	else if (Key == EKeys::Gamepad_LeftY)
	{
		MoveStick.Y = Value;
	}
	else if (Key == EKeys::Gamepad_RightX)
	{
		ScrollStick.X = Value;
	}
	else if (Key == EKeys::Gamepad_RightY)
	{
		ScrollStick.Y = Value;
	}
	else
	{
		return false;
	}
	return true;
}

void FFolioWebElement::SendClick(const FKey Button, const bool bDown, const bool bDoubleClick)
{
	OnRawPointerButton(PadCursor.X >= 0.0f ? PadCursor : PointerLocal, Button, bDown, bDoubleClick, NoModifiers());
}

void FFolioWebElement::SendKey(const FKey Key, const FModifierKeysState& Modifiers)
{
	if (!Browser.IsValid())
	{
		return;
	}
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Key, KeyCode, CharCode);
	const uint32 Code = KeyCode ? *KeyCode : (CharCode ? *CharCode : 0);
	const uint32 Character = CharCode ? *CharCode : 0;

	Browser->OnKeyDown(FKeyEvent(Key, Modifiers, 0, false, Character, Code));
	Browser->OnKeyUp(FKeyEvent(Key, Modifiers, 0, false, Character, Code));
}

void FFolioWebElement::SendShortcut(const FKey Key)
{
	// The platform's own editing shortcut, which Chromium turns into cut, copy, paste or select all.
#if PLATFORM_MAC
	const FModifierKeysState Modifiers(false, false, false, false, false, false, true, false, false);
#else
	const FModifierKeysState Modifiers(false, false, true, false, false, false, false, false, false);
#endif
	if (Browser.IsValid())
	{
		Browser->OnFocus(true, false);
	}
	SendKey(Key, Modifiers);
}

void FFolioWebElement::TickPadCursor(const float DeltaSeconds)
{
	const bool bWanted = bEngaged && IsOnPad() && !Overlay;
	if (!bWanted)
	{
		if (Cursor && Cursor->IsVisible())
		{
			PlaceCursor();
		}
		return;
	}

	if (PadCursor.X < 0.0f)
	{
		PadCursor = BoxSize * 0.5f;
		OnRawPointerMove(PadCursor, NoModifiers());
		PlaceCursor();
	}

	const auto Shape = [](const float Value)
	{
		const float Magnitude = FMath::Abs(Value);
		if (Magnitude < StickDeadzone)
		{
			return 0.0f;
		}
		const float Scaled = (Magnitude - StickDeadzone) / (1.0f - StickDeadzone);
		return FMath::Sign(Value) * Scaled * Scaled;
	};

	// Stick up is positive and the page runs down.
	const FVector2f Move(Shape(MoveStick.X), -Shape(MoveStick.Y));
	if (!Move.IsNearlyZero())
	{
		PadCursor += Move * CursorSpeed * DeltaSeconds;
		PadCursor.X = FMath::Clamp(PadCursor.X, 0.0f, BoxSize.X - 1.0f);
		PadCursor.Y = FMath::Clamp(PadCursor.Y, 0.0f, BoxSize.Y - 1.0f);
		OnRawPointerMove(PadCursor, NoModifiers());
		PlaceCursor();
	}

	const float Scroll = Shape(ScrollStick.Y);
	if (!FMath::IsNearlyZero(Scroll))
	{
		OnRawPointerWheel(PadCursor, Scroll * ScrollSpeed * DeltaSeconds, NoModifiers());
	}
}

void FFolioWebElement::PlaceCursor()
{
	const bool bShow = bEngaged && IsOnPad() && !Overlay && PadCursor.X >= 0.0f;
	if (!bShow)
	{
		if (Cursor)
		{
			Cursor->SetProperty("visibility", "hidden");
		}
		return;
	}

	if (!Cursor)
	{
		Rml::ElementDocument* Document = GetOwnerDocument();
		if (!Document)
		{
			return;
		}
		Rml::ElementPtr Made = Document->CreateElement("div");
		Made->SetClass("web-cursor", true);
		Cursor = AppendChild(std::move(Made));
	}

	Cursor->SetProperty("visibility", "visible");
	Cursor->SetProperty("left", Rml::String(TCHAR_TO_UTF8(*FString::Printf(TEXT("%.1fpx"), PadCursor.X))));
	Cursor->SetProperty("top", Rml::String(TCHAR_TO_UTF8(*FString::Printf(TEXT("%.1fpx"), PadCursor.Y))));
	MarkHostDirty(TEXT("web cursor"));
}

//
// Menu and dialogs
//

void FFolioWebElement::InjectScript()
{
	if (Browser.IsValid())
	{
		Browser->ExecuteJavascript(ContextMenuScript);
	}
}

Rml::Element* FFolioWebElement::AppendOverlay(const Rml::String& ClassNames, const Rml::String& InnerRml)
{
	Rml::ElementDocument* Document = GetOwnerDocument();
	if (!Document)
	{
		return nullptr;
	}
	Rml::ElementPtr Made = Document->CreateElement("div");
	Made->SetAttribute("class", ClassNames);
	Made->SetInnerRML(InnerRml);
	return AppendChild(std::move(Made));
}

void FFolioWebElement::ShowContextMenu(const FString& Link, const FString& Image, const FString& Selection,
	const bool bEditable)
{
	FOLIO_RML_SCOPE();

	if (Dialog.IsValid() || !GetOwnerDocument())
	{
		return;
	}
	CloseOverlay(/*bRefocus*/ false);

	MenuLink = Link;
	MenuImage = Image;
	MenuSelection = Selection;

	struct FItem
	{
		const char* Action;
		const TCHAR* Label;
		bool bEnabled;
	};
	TArray<TArray<FItem>> Groups;

	const bool bBack = Browser.IsValid() && Browser->CanGoBack();
	const bool bForward = Browser.IsValid() && Browser->CanGoForward();

	if (!Link.IsEmpty())
	{
		Groups.Add({ { "openlink", TEXT("Open Link"), true }, { "copylink", TEXT("Copy Link Address"), true } });
	}
	if (!Image.IsEmpty())
	{
		Groups.Add({ { "openimage", TEXT("Open Image"), true }, { "copyimage", TEXT("Copy Image Address"), true } });
	}
	if (bEditable)
	{
		const bool bSelected = !Selection.IsEmpty();
		Groups.Add({ { "cut", TEXT("Cut"), bSelected }, { "copy", TEXT("Copy"), bSelected },
			{ "paste", TEXT("Paste"), true }, { "selectall", TEXT("Select All"), true } });
	}
	else if (!Selection.IsEmpty())
	{
		Groups.Add({ { "copy", TEXT("Copy"), true }, { "selectall", TEXT("Select All"), true } });
	}
	if (Link.IsEmpty() && Image.IsEmpty() && !bEditable && Selection.IsEmpty())
	{
		Groups.Add({ { "back", TEXT("Back"), bBack }, { "forward", TEXT("Forward"), bForward },
			{ "reload", TEXT("Reload"), true }, { "selectall", TEXT("Select All"), true } });
	}

	Rml::String Inner;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		if (GroupIndex > 0)
		{
			Inner += "<div class=\"web-menu-separator\"/>";
		}
		for (const FItem& Item : Groups[GroupIndex])
		{
			const Rml::String Label = Escape(Item.Label);
			Inner += Item.bEnabled
				? "<div class=\"web-menu-item focusable\" web-action=\"" + Rml::String(Item.Action) + "\" folio-label=\"" + Label + "\">" + Label + "</div>"
				: "<div class=\"web-menu-item is-disabled\">" + Label + "</div>";
		}
	}

	Overlay = AppendOverlay("web-menu", Inner);
	if (!Overlay)
	{
		return;
	}

	// Opens toward the room it has, so a menu near an edge stays on the page.
	const FVector2f At = MenuAt;
	const auto Pixels = [](const float Value)
	{
		return Rml::String(TCHAR_TO_UTF8(*FString::Printf(TEXT("%.1fpx"), Value)));
	};
	if (At.X > BoxSize.X * 0.6f)
	{
		Overlay->SetProperty("right", Pixels(BoxSize.X - At.X));
	}
	else
	{
		Overlay->SetProperty("left", Pixels(At.X));
	}
	if (At.Y > BoxSize.Y * 0.6f)
	{
		Overlay->SetProperty("bottom", Pixels(BoxSize.Y - At.Y));
	}
	else
	{
		Overlay->SetProperty("top", Pixels(At.Y));
	}

	bEngageAfterOverlay = true;
	SetEngaged(false);
	Rml::ElementList Items;
	Overlay->GetElementsByClassName(Items, "focusable");
	if (!Items.empty())
	{
		Items[0]->Focus(/*focus_visible*/ IsOnPad());
	}
	PlaceCursor();
	MarkHostDirty(TEXT("web menu"));
}

void FFolioWebElement::OpenDialog(const TSharedPtr<IWebBrowserDialog>& InDialog)
{
	if (Dialog.IsValid())
	{
		Dialog->Continue(false);
	}
	CloseOverlay(/*bRefocus*/ false);
	Dialog = InDialog;

	FString Host = Browser.IsValid() ? Browser->GetUrl() : FString();
	{
		FString Scheme;
		if (Host.Split(TEXT("://"), &Scheme, &Host))
		{
			Host.Split(TEXT("/"), &Host, nullptr);
		}
	}

	const EWebBrowserDialogType Type = Dialog->GetType();
	const bool bUnload = Type == EWebBrowserDialogType::Unload;
	const FString Title = bUnload
		? (Dialog->IsReload() ? TEXT("Reload site?") : TEXT("Leave site?"))
		: (Host.IsEmpty() ? TEXT("This page says") : FString::Printf(TEXT("%s says"), *Host));
	const FString Body = bUnload ? TEXT("Changes you made may not be saved.") : Dialog->GetMessageText().ToString();
	const FString Confirm = bUnload ? (Dialog->IsReload() ? TEXT("Reload") : TEXT("Leave")) : TEXT("OK");

	Rml::String Inner = "<div class=\"modal modal-narrow web-dialog\"><div class=\"modal-title\">" + Escape(Title)
		+ "</div><div class=\"modal-body\"><p>" + Escape(Body) + "</p>";
	if (Type == EWebBrowserDialogType::Prompt)
	{
		Inner += "<input type=\"text\" class=\"web-prompt-input\" folio-label=\"" + Escape(Body) + "\" value=\""
			+ Escape(Dialog->GetDefaultPrompt().ToString()) + "\"/>";
	}
	Inner += "</div><div class=\"modal-actions\">";
	if (Type != EWebBrowserDialogType::Alert)
	{
		Inner += "<button class=\"btn focusable\" web-action=\"cancel\">Cancel</button>";
	}
	Inner += "<button class=\"btn btn-primary focusable\" web-action=\"ok\">" + Escape(Confirm) + "</button></div></div>";

	Overlay = AppendOverlay("modal-scrim web-scrim", Inner);
	if (!Overlay)
	{
		Dialog->Continue(false);
		Dialog.Reset();
		return;
	}

	bEngageAfterOverlay = bEngaged;
	SetEngaged(false);

	Rml::ElementList Inputs;
	Overlay->GetElementsByClassName(Inputs, "web-prompt-input");
	Rml::ElementList Buttons;
	Overlay->GetElementsByClassName(Buttons, "btn-primary");
	Rml::Element* First = !Inputs.empty() ? Inputs[0] : (!Buttons.empty() ? Buttons[0] : nullptr);
	if (First)
	{
		First->Focus(/*focus_visible*/ IsOnPad());
	}
	MarkHostDirty(TEXT("web dialog"));
}

void FFolioWebElement::CloseOverlay(const bool bRefocus)
{
	if (!Overlay)
	{
		return;
	}
	Rml::Element* Closing = Overlay;
	Overlay = nullptr;
	RemoveChild(Closing);

	if (bRefocus)
	{
		Focus(/*focus_visible*/ IsOnPad());
		if (bEngageAfterOverlay)
		{
			SetEngaged(true);
		}
	}
	bEngageAfterOverlay = false;
	PlaceCursor();
	MarkHostDirty(TEXT("web overlay closed"));
}

void FFolioWebElement::RunAction(const Rml::String& Action)
{
	if (Action == "close")
	{
		CloseOverlay(/*bRefocus*/ true);
		return;
	}

	if (Dialog.IsValid())
	{
		FText Response;
		Rml::ElementList Inputs;
		if (Overlay)
		{
			Overlay->GetElementsByClassName(Inputs, "web-prompt-input");
		}
		if (!Inputs.empty())
		{
			Response = FText::FromString(Folio::ToFString(Inputs[0]->GetAttribute<Rml::String>("value", "")));
		}
		const TSharedPtr<IWebBrowserDialog> Answered = Dialog;
		Dialog.Reset();
		CloseOverlay(/*bRefocus*/ true);
		Answered->Continue(Action == "ok", Response);
		return;
	}

	CloseOverlay(/*bRefocus*/ true);
	if (!Browser.IsValid())
	{
		return;
	}

	if (Action == "back") { Browser->GoBack(); }
	else if (Action == "forward") { Browser->GoForward(); }
	else if (Action == "reload") { Browser->Reload(); }
	else if (Action == "openlink") { Browser->LoadURL(MenuLink); }
	else if (Action == "openimage") { Browser->LoadURL(MenuImage); }
	else if (Action == "copylink") { FPlatformApplicationMisc::ClipboardCopy(*MenuLink); }
	else if (Action == "copyimage") { FPlatformApplicationMisc::ClipboardCopy(*MenuImage); }
	else if (Action == "cut") { SendShortcut(EKeys::X); }
	else if (Action == "copy") { SendShortcut(EKeys::C); }
	else if (Action == "paste") { SendShortcut(EKeys::V); }
	else if (Action == "selectall") { SendShortcut(EKeys::A); }
}

void FFolioWebElement::ProcessEvent(Rml::Event& Event)
{
	switch (Event.GetId())
	{
	case Rml::EventId::Click:
	{
		for (Rml::Element* At = Event.GetTargetElement(); At && At != this; At = At->GetParentNode())
		{
			const Rml::String Action = At->GetAttribute<Rml::String>("web-action", "");
			if (!Action.empty())
			{
				// Run on the next tick: acting now would remove the overlay while its own event is still being dispatched.
				Event.StopPropagation();
				PendingAction = Action;
				return;
			}
		}
		break;
	}
	case Rml::EventId::Keydown:
	{
		const int Key = Event.GetParameter<int>("key_identifier", Rml::Input::KI_UNKNOWN);
		if (Key == Rml::Input::KI_ESCAPE && Overlay)
		{
			Event.StopPropagation();
			PendingAction = Dialog.IsValid() ? "cancel" : "close";
		}
		break;
	}
	case Rml::EventId::Blur:
		if (Event.GetTargetElement() == this)
		{
			SetEngaged(false);
		}
		break;
	default:
		break;
	}
}

void UFolioWebBridge::ContextMenu(const FString& Link, const FString& Image, const FString& Selection, const bool bEditable)
{
	if (Owner)
	{
		Owner->ShowContextMenu(Link, Image, Selection, bEditable);
	}
}

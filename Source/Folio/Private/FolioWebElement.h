#pragma once

#include "FolioRawInput.h"

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/Texture.h>

class IWebBrowserDialog;
class IWebBrowserWindow;
class UFolioWebBridge;
class UTextureRenderTarget2D;
struct FGeometry;
struct FPointerEvent;

/**
 * `<web src="https://...">`: a live web page, drawn and used like any other element.
 *
 * Chromium renders the page off screen through the engine's WebBrowser module, and each frame it paints
 * is copied into a texture the element draws as a quad, so it works on screen and on world surfaces
 * alike. Input reaches it raw through Folio::FRawInputRouter.
 *
 * The pointer always reaches the page. The keyboard and gamepad reach it only while it is engaged:
 * a click engages it, as do Enter or the pad's confirm while it has focus. Escape the page does not use,
 * or the pad's back, hands control back to the document. While engaged on a pad, the left stick drives a
 * cursor, the right stick scrolls, confirm clicks, the left face button right-clicks, the shoulders go
 * back and forward, and the d-pad sends arrow keys.
 *
 * Attributes: `src`, `transparent` (no white page background, read when the page is created),
 * `zoom` (page scale on top of the monitor's), `fps` (Chromium's frame cap, default 60).
 *
 * Raises `webload` (url, ok), `weburl` (url) and `webtitle` (title).
 */
class FFolioWebElement : public Rml::Element, public Folio::IRawInputElement, public Rml::EventListener
{
public:
	explicit FFolioWebElement(const Rml::String& Tag);
	virtual ~FFolioWebElement() override;

	/** Advances every live element: creates pages, sizes them, copies frames, moves the pad cursor. */
	static void TickAll(float DeltaSeconds);

	/** Adds `<web>` and its tick. Call after Rml::Initialise. */
	static void Register();

	/** Closes every page and stops the tick. Called before RmlUi shuts down, while the browser singleton still exists. */
	static void CloseAll();

	/** Drops the instancer. RmlUi holds a raw pointer, so this must happen after shutdown. */
	static void ReleaseInstancer();

	/** From the page's script, after a right click the page itself did not handle. */
	void ShowContextMenu(const FString& Link, const FString& Image, const FString& Selection, bool bEditable);

	// Folio::IRawInputElement
	virtual void OnRawPointerMove(FVector2f Local, const FModifierKeysState& Modifiers) override;
	virtual void OnRawPointerButton(FVector2f Local, FKey Button, bool bDown, bool bDoubleClick,
		const FModifierKeysState& Modifiers) override;
	virtual void OnRawPointerWheel(FVector2f Local, float Delta, const FModifierKeysState& Modifiers) override;
	virtual void OnRawPointerLeave() override;
	virtual bool OnRawKey(const FKeyEvent& KeyEvent, bool bDown) override;
	virtual bool OnRawChar(const FCharacterEvent& CharacterEvent) override;
	virtual bool OnRawAnalog(FKey Key, float Value) override;
	virtual EMouseCursor::Type GetRawCursor() const override;

	// Rml::EventListener
	virtual void ProcessEvent(Rml::Event& Event) override;

protected:
	virtual void OnAttributeChange(const Rml::ElementAttributes& Changed) override;
	virtual void OnResize() override;
	virtual void OnRender() override;
	virtual void OnPropertyChange(const Rml::PropertyIdSet& Changed) override;

private:
	void Tick(float DeltaSeconds);
	bool EnsureBrowser();
	void BindBrowserEvents();
	void CloseBrowser();
	void UpdateViewport();
	void CopyFrames();
	void MarkHostDirty(const TCHAR* Reason);

	/** Pixels in the content box to the page's own coordinates, which Chromium wants. */
	FVector2f ToPage(FVector2f Local) const;
	FGeometry PageGeometry() const;
	FPointerEvent PagePointer(FVector2f Local, FKey Effecting, float WheelDelta, const FModifierKeysState& Modifiers) const;

	void SetEngaged(bool bInEngaged);
	void SendClick(FKey Button, bool bDown, bool bDoubleClick = false);
	void SendKey(FKey Key, const FModifierKeysState& Modifiers);
	void SendShortcut(FKey Key);
	void TickPadCursor(float DeltaSeconds);
	void PlaceCursor();
	bool IsOnPad() const;

	void InjectScript();
	void OpenDialog(const TSharedPtr<IWebBrowserDialog>& InDialog);
	void CloseOverlay(bool bRefocus);
	void RunAction(const Rml::String& Action);
	Rml::Element* AppendOverlay(const Rml::String& ClassNames, const Rml::String& InnerRml);

	int32 Id = 0;
	FName PageTextureName;
	FName PopupTextureName;

	TSharedPtr<IWebBrowserWindow> Browser;
	TStrongObjectPtr<UTextureRenderTarget2D> PageTarget;
	TStrongObjectPtr<UTextureRenderTarget2D> PopupTarget;
	TStrongObjectPtr<UFolioWebBridge> Bridge;

	Rml::Texture PageTexture;
	Rml::Texture PopupTexture;
	Rml::Geometry PageQuad;
	Rml::Geometry PopupQuad;
	bool bGeometryDirty = true;
	bool bPageTextureDirty = true;
	bool bPopupTextureDirty = true;

	/** The page's size in its own units, and the monitor scale Chromium renders it at. */
	FIntPoint PageSize = FIntPoint::ZeroValue;
	float DeviceScale = 1.0f;
	/** The content box in context pixels, as of the last layout. */
	FVector2f BoxSize = FVector2f::ZeroVector;

	FString PendingUrl;
	bool bNavigatePending = false;
	bool bFramePending = false;
	bool bReportedMissingModule = false;

	bool bPopupShown = false;
	FIntRect PopupRect;

	bool bEngaged = false;
	TSet<FKey> PressedButtons;
	FVector2f PointerLocal = FVector2f::ZeroVector;

	/** Pad cursor, in content box pixels, and the sticks driving it. */
	FVector2f PadCursor = FVector2f(-1.0f, -1.0f);
	FVector2f MoveStick = FVector2f::ZeroVector;
	FVector2f ScrollStick = FVector2f::ZeroVector;
	Rml::Element* Cursor = nullptr;

	/** The menu or dialog drawn over the page, if one is up. */
	Rml::Element* Overlay = nullptr;
	bool bEngageAfterOverlay = false;
	TSharedPtr<IWebBrowserDialog> Dialog;
	/** A menu or dialog choice, run on the next tick. */
	Rml::String PendingAction;
	FVector2f MenuAt = FVector2f::ZeroVector;
	FString MenuLink;
	FString MenuImage;
	FString MenuSelection;
};

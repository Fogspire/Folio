#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/ITextInputMethodSystem.h"

#include <RmlUi/Core/TextInputHandler.h>

namespace Rml
{
	class Context;
	class TextInputContext;
}

class FGenericWindow;

/**
 * Connects RmlUi's text fields to Unreal's input method system (IME), so Chinese, Japanese and Korean can be typed.
 *
 * Unreal keeps every window on a disabled IME until a focused text widget registers and activates an
 * ITextInputMethodContext, which is what Slate's own editable text does. RmlUi tells a context's TextInputHandler
 * when one of its text fields gains and loses focus; this handler answers by activating an Unreal context whose
 * calls are forwarded to the field's Rml::TextInputContext. Composition text is written into the field and marked
 * with a composition range, as Slate does it, and the IME's candidate window is placed against the field.
 *
 * One per document host, handed to Rml::CreateContext, and outliving the context: RmlUi calls OnDestroy as the
 * context's fields go away.
 */
class FFolioImeBridge final : public Rml::TextInputHandler
{
public:
	/** The field's box in context pixels, converted to screen (Slate absolute) space. False if it cannot be. */
	using FToScreen = TFunction<bool(const FVector2D& ContextTopLeft, const FVector2D& ContextSize, FVector2D& OutPosition, FVector2D& OutSize)>;
	using FGetWindow = TFunction<TSharedPtr<FGenericWindow>()>;
	using FGetContext = TFunction<Rml::Context*()>;

	FFolioImeBridge(FGetContext InGetContext, FGetWindow InGetWindow, FToScreen InToScreen);
	virtual ~FFolioImeBridge() override;

	//~ Begin Rml::TextInputHandler
	virtual void OnActivate(Rml::TextInputContext* InputContext) override;
	virtual void OnDeactivate(Rml::TextInputContext* InputContext) override;
	virtual void OnDestroy(Rml::TextInputContext* InputContext) override;
	//~ End Rml::TextInputHandler

	/**
	 * Reports edits the IME did not make (typing, deleting, moving the caret) so the IME's copy of the field stays
	 * current. Call once a frame; it costs a string compare while a field is active and nothing otherwise.
	 */
	void Sync();

	bool IsActive() const { return ActiveField != nullptr; }

	/** Unreal's view of the active field, for tests that play the IME's part. Null before the first activation. */
	TSharedPtr<ITextInputMethodContext> GetMethodContext() const;

private:
	class FContext;
	friend class FContext;

	void Deactivate();
	/** Records what the IME now knows, after an edit it made. */
	void Remember();

	FGetContext GetContext;
	FGetWindow GetWindow;
	FToScreen ToScreen;

	TSharedPtr<FContext> ImeContext;
	TSharedPtr<ITextInputMethodChangeNotifier> Notifier;
	Rml::TextInputContext* ActiveField = nullptr;

	/** What the IME last saw, to tell an edit it did not make from one it did. */
	FString SyncedText;
	int32 SyncedSelectionStart = 0;
	int32 SyncedSelectionEnd = 0;
};

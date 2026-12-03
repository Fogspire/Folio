#include "FolioImeBridge.h"

#include "FolioModule.h"
#include "FolioRmlUi.h"

#include "Containers/StringConv.h"
#include "Framework/Application/SlateApplication.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/TextInputContext.h>

namespace
{
	/**
	 * Unreal's input method interface counts UTF-16 code units; RmlUi's text input context counts characters (code
	 * points). The two agree except across a surrogate pair, which an emoji or a rare CJK character produces.
	 */
	int32 CharactersBefore(const FString& Text, int32 Utf16Index)
	{
		Utf16Index = FMath::Clamp(Utf16Index, 0, Text.Len());
		int32 Characters = 0;
		for (int32 Index = 0; Index < Utf16Index; ++Index)
		{
			if (StringConv::IsHighSurrogate(Text[Index]) && Index + 1 < Text.Len() && StringConv::IsLowSurrogate(Text[Index + 1]))
			{
				++Index;
			}
			++Characters;
		}
		return Characters;
	}

	int32 Utf16IndexOf(const FString& Text, int32 Characters)
	{
		int32 Index = 0;
		while (Characters > 0 && Index < Text.Len())
		{
			Index += StringConv::IsHighSurrogate(Text[Index]) && Index + 1 < Text.Len() && StringConv::IsLowSurrogate(Text[Index + 1]) ? 2 : 1;
			--Characters;
		}
		return Index;
	}
}

/** Unreal's view of the active field: every call is forwarded to the field's Rml::TextInputContext. */
class FFolioImeBridge::FContext final : public ITextInputMethodContext
{
public:
	explicit FContext(FFolioImeBridge& InOwner) : Owner(InOwner) {}

	/** The focused field: the element whose text the IME reads and edits. Null if nothing has focus. */
	Rml::Element* GetField() const
	{
		Rml::Context* Context = Owner.GetContext ? Owner.GetContext() : nullptr;
		return Owner.ActiveField && Context ? Context->GetFocusElement() : nullptr;
	}

	/** The field's text. Read from its value attribute, as RmlUi's own text input context does (no RTTI to cast). */
	FString GetText() const
	{
		const Rml::Element* Field = GetField();
		return Field ? Folio::ToFString(Field->GetAttribute<Rml::String>("value", "")) : FString();
	}

	void GetSelection(int32& OutStart, int32& OutEnd) const
	{
		int Start = 0;
		int End = 0;
		if (Owner.ActiveField)
		{
			Owner.ActiveField->GetSelectionRange(Start, End);
		}
		const FString Text = GetText();
		OutStart = Utf16IndexOf(Text, Start);
		OutEnd = Utf16IndexOf(Text, End);
	}

	//~ Begin ITextInputMethodContext
	virtual bool IsComposing() override { return bComposing; }

	virtual bool IsReadOnly() override
	{
		const Rml::Element* Field = GetField();
		return !Field || Field->HasAttribute("disabled") || Field->HasAttribute("readonly");
	}

	virtual uint32 GetTextLength() override { return static_cast<uint32>(GetText().Len()); }

	virtual void GetSelectionRange(uint32& OutBeginIndex, uint32& OutLength, ECaretPosition& OutCaretPosition) override
	{
		int32 Start = 0;
		int32 End = 0;
		GetSelection(Start, End);
		OutBeginIndex = static_cast<uint32>(Start);
		OutLength = static_cast<uint32>(FMath::Max(0, End - Start));
		OutCaretPosition = ECaretPosition::Ending;
	}

	virtual void SetSelectionRange(const uint32 InBeginIndex, const uint32 InLength, const ECaretPosition InCaretPosition) override
	{
		if (Owner.ActiveField)
		{
			const FString Text = GetText();
			Owner.ActiveField->SetSelectionRange(CharactersBefore(Text, InBeginIndex), CharactersBefore(Text, InBeginIndex + InLength));
			Owner.Remember();
		}
	}

	virtual void GetTextInRange(const uint32 InBeginIndex, const uint32 InLength, FString& OutString) override
	{
		OutString = GetText().Mid(InBeginIndex, InLength);
	}

	virtual void SetTextInRange(const uint32 InBeginIndex, const uint32 InLength, const FString& InString) override
	{
		if (Owner.ActiveField)
		{
			const FString Text = GetText();
			Owner.ActiveField->SetText(Folio::ToRmlString(InString), CharactersBefore(Text, InBeginIndex), CharactersBefore(Text, InBeginIndex + InLength));
			Owner.Remember();
		}
	}

	virtual int32 GetCharacterIndexFromPoint(const FVector2D& InPoint) override { return INDEX_NONE; }

	virtual bool GetTextBounds(const uint32 InBeginIndex, const uint32 InLength, FVector2D& OutPosition, FVector2D& OutSize) override
	{
		// The field's box rather than the characters': RmlUi does not expose glyph positions to a text input
		// context, and the field's box is enough to put the candidate window beside the text.
		GetScreenBounds(OutPosition, OutSize);
		return false;
	}

	virtual void GetScreenBounds(FVector2D& OutPosition, FVector2D& OutSize) override
	{
		OutPosition = FVector2D::ZeroVector;
		OutSize = FVector2D::ZeroVector;
		Rml::Rectanglef Box;
		if (Owner.ActiveField && Owner.ActiveField->GetBoundingBox(Box) && Owner.ToScreen)
		{
			Owner.ToScreen(FVector2D(Box.Left(), Box.Top()), FVector2D(Box.Width(), Box.Height()), OutPosition, OutSize);
		}
	}

	virtual TSharedPtr<FGenericWindow> GetWindow() override { return Owner.GetWindow ? Owner.GetWindow() : nullptr; }

	virtual void BeginComposition() override { bComposing = true; }

	virtual void UpdateCompositionRange(const int32 InBeginIndex, const uint32 InLength) override
	{
		if (Owner.ActiveField)
		{
			const FString Text = GetText();
			const int32 Begin = FMath::Max(0, InBeginIndex);
			Owner.ActiveField->SetCompositionRange(CharactersBefore(Text, Begin), CharactersBefore(Text, Begin + InLength));
		}
	}

	virtual void EndComposition() override
	{
		bComposing = false;
		if (Owner.ActiveField)
		{
			// The composed text is already in the field (SetTextInRange wrote it); only the marking goes.
			Owner.ActiveField->SetCompositionRange(0, 0);
		}
		Owner.Remember();
	}
	//~ End ITextInputMethodContext

private:
	FFolioImeBridge& Owner;
	bool bComposing = false;
};

FFolioImeBridge::FFolioImeBridge(FGetContext InGetContext, FGetWindow InGetWindow, FToScreen InToScreen)
	: GetContext(MoveTemp(InGetContext))
	, GetWindow(MoveTemp(InGetWindow))
	, ToScreen(MoveTemp(InToScreen))
{
}

FFolioImeBridge::~FFolioImeBridge()
{
	Deactivate();
	if (ImeContext.IsValid() && Notifier.IsValid() && FSlateApplication::IsInitialized())
	{
		if (ITextInputMethodSystem* System = FSlateApplication::Get().GetTextInputMethodSystem())
		{
			System->UnregisterContext(ImeContext.ToSharedRef());
		}
	}
}

TSharedPtr<ITextInputMethodContext> FFolioImeBridge::GetMethodContext() const
{
	return ImeContext;
}

void FFolioImeBridge::OnActivate(Rml::TextInputContext* InputContext)
{
	if (!InputContext)
	{
		return;
	}

	// The field is active whether or not the platform has an input method: a headless run, or a platform without
	// one, still has a focused field, and the context still answers for it.
	ActiveField = InputContext;
	if (!ImeContext.IsValid())
	{
		ImeContext = ::MakeShared<FContext>(*this);
	}

	if (ITextInputMethodSystem* System = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetTextInputMethodSystem() : nullptr)
	{
		if (!Notifier.IsValid())
		{
			Notifier = System->RegisterContext(ImeContext.ToSharedRef());
		}
		System->ActivateContext(ImeContext.ToSharedRef());
		if (Notifier.IsValid())
		{
			Notifier->NotifyLayoutChanged(ITextInputMethodChangeNotifier::ELayoutChangeType::Changed);
		}
	}
	Remember();
}

void FFolioImeBridge::OnDeactivate(Rml::TextInputContext* InputContext)
{
	if (InputContext == ActiveField)
	{
		Deactivate();
	}
}

void FFolioImeBridge::OnDestroy(Rml::TextInputContext* InputContext)
{
	if (InputContext == ActiveField)
	{
		Deactivate();
	}
}

void FFolioImeBridge::Deactivate()
{
	if (!ActiveField)
	{
		return;
	}
	if (Notifier.IsValid() && ImeContext.IsValid() && ImeContext->IsComposing())
	{
		Notifier->CancelComposition();
	}
	ActiveField = nullptr;
	if (ImeContext.IsValid() && Notifier.IsValid() && FSlateApplication::IsInitialized())
	{
		if (ITextInputMethodSystem* System = FSlateApplication::Get().GetTextInputMethodSystem())
		{
			System->DeactivateContext(ImeContext.ToSharedRef());
		}
	}
}

void FFolioImeBridge::Remember()
{
	if (ImeContext.IsValid())
	{
		SyncedText = ImeContext->GetText();
		ImeContext->GetSelection(SyncedSelectionStart, SyncedSelectionEnd);
	}
}

void FFolioImeBridge::Sync()
{
	// Mid-composition every change is the IME's own, so there is nothing to tell it.
	if (!ActiveField || !Notifier.IsValid() || ImeContext->IsComposing())
	{
		return;
	}

	const FString Text = ImeContext->GetText();
	if (!Text.Equals(SyncedText, ESearchCase::CaseSensitive))
	{
		Notifier->NotifyTextChanged(0, static_cast<uint32>(SyncedText.Len()), static_cast<uint32>(Text.Len()));
	}

	int32 Start = 0;
	int32 End = 0;
	ImeContext->GetSelection(Start, End);
	if (Start != SyncedSelectionStart || End != SyncedSelectionEnd || !Text.Equals(SyncedText, ESearchCase::CaseSensitive))
	{
		Notifier->NotifySelectionChanged();
	}

	SyncedText = Text;
	SyncedSelectionStart = Start;
	SyncedSelectionEnd = End;
}

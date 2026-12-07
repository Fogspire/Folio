#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioModule.h"
#include "SFolioCanvas.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

namespace
{
	/**
	 * A text field between two focusable rows, on disk under the content root, removed however the test leaves.
	 * The font matters: a text input with no font face formats no lines, and RmlUi's vertical cursor move then
	 * indexes lines[-1] (WidgetTextInput::GetRelativeCursorIndices).
	 */
	struct FScopedFieldDocument
	{
		FScopedFieldDocument()
			: Relative(TEXT("UI/folio_test_text_field_gamepad.rml"))
			, Absolute(FPaths::ProjectDir() / Relative)
		{
			FFileHelper::SaveStringToFile(
				TEXT("<rml>\n<head>\n<title>t</title>\n<style>\n")
				TEXT("body { display: block; width: 640px; height: 480px; nav: auto; font-family: Inter; font-size: 20px; }\n")
				TEXT("div, input { display: block; width: 200px; height: 40px; tab-index: auto; nav: vertical; }\n")
				TEXT("</style>\n</head>\n<body>\n")
				TEXT("<div id=\"before\"></div>\n<input type=\"text\" id=\"name\"/>\n<div id=\"after\"></div>\n")
				TEXT("</body>\n</rml>\n"),
				*Absolute);
		}

		~FScopedFieldDocument()
		{
			IFileManager::Get().Delete(*Absolute, false, true, true);
		}

		FString Relative;
		FString Absolute;
	};

	FKeyEvent MakeKey(const FKey& Key)
	{
		return FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0);
	}

	FString FocusId(const SFolioCanvas& Canvas)
	{
		const Rml::Element* Focus = Canvas.GetContext() ? Canvas.GetContext()->GetFocusElement() : nullptr;
		return Focus ? FString(UTF8_TO_TCHAR(Focus->GetId().c_str())) : FString();
	}
}

/**
 * A pad button is never a character, so a focused text field must not swallow the pad: the d-pad
 * navigates out of the field, and a press and its release get the same answer. A keyboard letter in
 * the field stays a letter and does not navigate.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioTextFieldGamepadTest, "Folio.Input.TextFieldGamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioTextFieldGamepadTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	const FScopedFieldDocument Doc;
	const TSharedRef<SFolioCanvas> Canvas = SNew(SFolioCanvas).DesiredSize(FVector2D(640.0, 480.0));
	Canvas->LoadDocument(Doc.Relative);

	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(640.0, 480.0), FSlateLayoutTransform());
	Canvas->Tick(Geometry, 0.0, 0.0f);

	Rml::ElementDocument* Document = Canvas->GetDocument();
	Rml::Element* Field = Document ? Document->GetElementById("name") : nullptr;
	if (!TestNotNull(TEXT("the text field exists"), Field))
	{
		return false;
	}

	Field->Focus(true);
	TestTrue(TEXT("a focused text field takes text"), Canvas->GetHost().IsTakingText());

	// A keyboard letter stays in the field, even though S also means down outside it.
	Canvas->OnKeyDown(Geometry, MakeKey(EKeys::S));
	Canvas->OnKeyUp(Geometry, MakeKey(EKeys::S));
	TestEqual(TEXT("a letter does not navigate out of the field"), FocusId(*Canvas), FString(TEXT("name")));

	// A pad button with no navigation meaning is not claimed on press or on release.
	TestFalse(TEXT("an unbound pad button is not handled on press"), Canvas->OnKeyDown(Geometry, MakeKey(EKeys::Gamepad_Special_Left)).IsEventHandled());
	TestFalse(TEXT("nor on release"), Canvas->OnKeyUp(Geometry, MakeKey(EKeys::Gamepad_Special_Left)).IsEventHandled());

	// The d-pad navigates out of the field, and its release is paired with the press.
	TestTrue(TEXT("d-pad down is handled in a text field"), Canvas->OnKeyDown(Geometry, MakeKey(EKeys::Gamepad_DPad_Down)).IsEventHandled());
	TestTrue(TEXT("and so is its release"), Canvas->OnKeyUp(Geometry, MakeKey(EKeys::Gamepad_DPad_Down)).IsEventHandled());
	TestEqual(TEXT("d-pad down moves focus out of the field"), FocusId(*Canvas), FString(TEXT("after")));

	return true;
}

#endif

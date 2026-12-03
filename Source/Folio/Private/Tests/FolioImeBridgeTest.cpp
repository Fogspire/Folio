#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioDocumentHost.h"
#include "FolioImeBridge.h"
#include "FolioModule.h"
#include "FolioRmlUi.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

namespace
{
	/**
	 * One text field, on disk under the content root, removed however the test leaves. It names a font: a text input
	 * with no font face formats no lines, and RmlUi's cursor code then indexes lines[-1].
	 */
	struct FScopedImeDocument
	{
		FScopedImeDocument()
			: Relative(TEXT("UI/folio_test_ime_bridge.rml"))
			, Absolute(FPaths::ProjectDir() / Relative)
		{
			FFileHelper::SaveStringToFile(
				TEXT("<rml>\n<head>\n<title>t</title>\n<style>\n")
				TEXT("body { display: block; width: 640px; height: 480px; font-family: Inter; font-size: 20px; }\n")
				TEXT("input { display: block; width: 300px; height: 40px; tab-index: auto; }\n")
				TEXT("</style>\n</head>\n<body>\n<input type=\"text\" id=\"name\"/>\n</body>\n</rml>\n"),
				*Absolute);
		}

		~FScopedImeDocument()
		{
			IFileManager::Get().Delete(*Absolute, false, true, true);
		}

		FString Relative;
		FString Absolute;
	};

	FString ValueOf(const Rml::Element& Field)
	{
		return Folio::ToFString(Field.GetAttribute<Rml::String>("value", ""));
	}
}

/**
 * Plays the IME's part against a real text field: focus activates the bridge, composition text is written into the
 * field and replaced by the converted text, selection round-trips, UTF-16 indices map to characters across a
 * surrogate pair, and blur deactivates the bridge.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioImeBridgeTest, "Folio.Input.ImeBridge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioImeBridgeTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	const FScopedImeDocument Doc;
	FFolioDocumentHost Host;
	FFolioImeBridge Bridge(
		[&Host] { return Host.GetContext(); },
		[]() -> TSharedPtr<FGenericWindow> { return nullptr; },
		[](const FVector2D&, const FVector2D&, FVector2D&, FVector2D&) { return false; });
	Host.SetTextInputHandler(&Bridge);

	if (!TestTrue(TEXT("the host is created"), Host.Create(TEXT("ime_test"), FIntPoint(640, 480))))
	{
		return false;
	}
	Host.LoadDocument(Doc.Relative);
	Host.Update(0.0f, 1.0f, 1.0f);

	Rml::ElementDocument* Document = Host.GetDocument();
	Rml::Element* Field = Document ? Document->GetElementById("name") : nullptr;
	if (!TestNotNull(TEXT("the text field exists"), Field))
	{
		Host.Destroy();
		return false;
	}

	// A headless run has no platform input method system, so this covers the bridge, not Windows switching the IME on.
	TestFalse(TEXT("nothing is active before focus"), Bridge.IsActive());
	TestTrue(TEXT("the field takes focus"), Field->Focus());
	TestTrue(TEXT("focusing the field activates the bridge"), Bridge.IsActive());

	const TSharedPtr<ITextInputMethodContext> Ime = Bridge.GetMethodContext();
	if (!TestTrue(TEXT("an input method context exists"), Ime.IsValid()))
	{
		Host.Destroy();
		return false;
	}

	// Japanese: kana while composing, then the converted kanji replaces it, then the composition ends.
	Ime->BeginComposition();
	Ime->SetTextInRange(0, 0, TEXT("にほん"));
	Ime->UpdateCompositionRange(0, 3);
	TestTrue(TEXT("composing"), Ime->IsComposing());
	TestEqual(TEXT("composition text is in the field"), ValueOf(*Field), FString(TEXT("にほん")));
	TestEqual(TEXT("the IME reads back the length"), Ime->GetTextLength(), 3u);

	Ime->SetTextInRange(0, 3, TEXT("日本"));
	Ime->UpdateCompositionRange(0, 2);
	Ime->EndComposition();
	TestFalse(TEXT("composition ended"), Ime->IsComposing());
	TestEqual(TEXT("the converted text replaced the kana"), ValueOf(*Field), FString(TEXT("日本")));

	FString Read;
	Ime->GetTextInRange(1, 1, Read);
	TestEqual(TEXT("the IME reads a range"), Read, FString(TEXT("本")));

	uint32 Begin = 0;
	uint32 Length = 0;
	ITextInputMethodContext::ECaretPosition Caret = ITextInputMethodContext::ECaretPosition::Beginning;
	Ime->SetSelectionRange(2, 0, ITextInputMethodContext::ECaretPosition::Ending);
	Ime->GetSelectionRange(Begin, Length, Caret);
	TestEqual(TEXT("selection round-trips (begin)"), Begin, 2u);
	TestEqual(TEXT("selection round-trips (length)"), Length, 0u);

	// A surrogate pair: two UTF-16 units, one character to RmlUi.
	Ime->SetTextInRange(0, 2, TEXT("\U0001F600a"));
	TestEqual(TEXT("an emoji and a letter are three UTF-16 units"), Ime->GetTextLength(), 3u);
	Ime->SetSelectionRange(2, 1, ITextInputMethodContext::ECaretPosition::Ending);
	Ime->GetSelectionRange(Begin, Length, Caret);
	TestEqual(TEXT("selection after a surrogate pair (begin)"), Begin, 2u);
	TestEqual(TEXT("selection after a surrogate pair (length)"), Length, 1u);

	Field->Blur();
	TestFalse(TEXT("blur deactivates the bridge"), Bridge.IsActive());

	Host.Destroy();
	return true;
}

#endif

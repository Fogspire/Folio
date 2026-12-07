#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioModule.h"
#include "FolioRmlUi.h"

#include "FolioCore/FolioFontEngine.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Input.h>

/**
 * Bidirectional text, hinting and shaping across the engine's own build: the bidi algorithm
 * (SheenBidi, linked here as a static library), RmlUi's line reordering and text input, and the
 * hinted path. The preview tool covers the same ground in tests/bidi.rml and bidi_input.rml; these
 * are the checks that say the engine's copy of every piece agrees.
 */
namespace
{
	Folio::FFolioFontEngine* GetBidiTestEngine(FAutomationTestBase& Test)
	{
		Folio::FFolioFontEngine* Engine = FFolioModule::IsAvailable() ? FFolioModule::Get().GetFontEngine() : nullptr;
		if (!Engine)
		{
			Test.AddError(TEXT("no font engine; RmlUi failed to start"));
		}
		return Engine;
	}

	/** Inter under a family of the tests' own, and Noto Hebrew and Arabic for it to fall back to. */
	bool RegisterBidiTestFaces(FAutomationTestBase& Test, Folio::FFolioFontEngine& Engine)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Folio"));
		if (!Plugin)
		{
			Test.AddError(TEXT("the Folio plugin is not registered"));
			return false;
		}

		const FString Root = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
		const FString TestFonts = Root / TEXT("Tools") / TEXT("uipreview") / TEXT("tests") / TEXT("fonts");

		return Test.TestTrue(TEXT("Inter registers"), Engine.RegisterVariableFace(
				Folio::ToRmlString(Root / TEXT("fonts") / TEXT("Inter-Variable.ttf")), "folio-bidi-test",
				Rml::Style::FontStyle::Normal, {}))
			&& Test.TestTrue(TEXT("Noto Sans Hebrew registers"), Engine.RegisterVariableFace(
				Folio::ToRmlString(TestFonts / TEXT("NotoSansHebrew-Regular.ttf")), "folio-bidi-hebrew",
				Rml::Style::FontStyle::Normal, {}))
			&& Test.TestTrue(TEXT("Noto Sans Arabic registers"), Engine.RegisterVariableFace(
				Folio::ToRmlString(TestFonts / TEXT("NotoSansArabic-Regular.ttf")), "folio-bidi-arabic",
				Rml::Style::FontStyle::Normal, {}));
	}

	FString BidiRuns(const Rml::BidiParagraph& Paragraph, int32 Begin, int32 End)
	{
		Rml::Vector<Rml::BidiRun> Out;
		Paragraph.GetVisualRuns(Begin, End, Out);

		FString Text;
		for (const Rml::BidiRun& Run : Out)
		{
			Text += FString::Printf(TEXT("[%d-%d:%d]"), Run.begin, Run.end, Run.level);
		}
		return Text;
	}

	struct FBidiTestDocument
	{
		FBidiTestDocument(const Rml::String& InName, const Rml::String& Markup)
			: Name(InName)
			, Context(Rml::CreateContext(InName, Rml::Vector2i(800, 400)))
		{
			if (Context)
			{
				Document = Context->LoadDocumentFromMemory(Markup);
				if (Document)
				{
					Document->Show();
					Context->Update();
				}
			}
		}

		~FBidiTestDocument()
		{
			if (Context)
			{
				Rml::RemoveContext(Name);
			}
		}

		void Press(const Rml::Input::KeyIdentifier Key)
		{
			Context->ProcessKeyDown(Key, 0);
			Context->ProcessKeyUp(Key, 0);
			Context->Update();
		}

		Rml::String Name;
		Rml::Context* Context = nullptr;
		Rml::ElementDocument* Document = nullptr;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioBidiParagraphTest, "Folio.Font.Bidi.Paragraph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioBidiParagraphTest::RunTest(const FString&)
{
	Folio::FFolioFontEngine* Engine = GetBidiTestEngine(*this);
	if (!Engine)
	{
		return false;
	}

	TestTrue(TEXT("left-to-right text needs no analysis"),
		Engine->AnalyseBidi("Plain English, 2024.", Rml::Style::Direction::Auto) == nullptr);

	// "abc " then Hebrew (2 bytes a letter) then " def": the Hebrew word sits at level 1 between two
	// level-0 runs, and keeps its place in the line.
	const Rml::String Mixed = "abc \xD7\x90\xD7\x91\xD7\x92 def";
	const Rml::UniquePtr<Rml::BidiParagraph> Ltr = Engine->AnalyseBidi(Mixed, Rml::Style::Direction::Ltr);
	if (TestNotNull(TEXT("Hebrew in English needs the algorithm"), Ltr.get()))
	{
		TestEqual(TEXT("left-to-right base"), Ltr->GetBaseLevel(), 0);
		TestEqual(TEXT("the Hebrew run is level 1 in place"), BidiRuns(*Ltr, 0, int32(Mixed.size())),
			TEXT("[0-4:0][4-10:1][10-14:0]"));
	}

	// "שלום 123" in a right-to-left paragraph: the number is level 2, and is drawn left of the word.
	const Rml::String Number = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D 123";
	const Rml::UniquePtr<Rml::BidiParagraph> Rtl = Engine->AnalyseBidi(Number, Rml::Style::Direction::Rtl);
	if (TestNotNull(TEXT("a right-to-left paragraph is analysed"), Rtl.get()))
	{
		TestEqual(TEXT("right-to-left base"), Rtl->GetBaseLevel(), 1);
		TestEqual(TEXT("the number is drawn first, left of the word"), BidiRuns(*Rtl, 0, int32(Number.size())),
			TEXT("[9-12:2][0-9:1]"));
	}

	// dir="auto": the first strong character decides, and an isolate is skipped while looking.
	const Rml::UniquePtr<Rml::BidiParagraph> Auto = Engine->AnalyseBidi(
		"\xE2\x81\xA6" "abc" "\xE2\x81\xA9" " \xD7\x90", Rml::Style::Direction::Auto);
	if (TestNotNull(TEXT("auto is analysed"), Auto.get()))
	{
		TestEqual(TEXT("auto skips an isolate and finds the Hebrew"), Auto->GetBaseLevel(), 1);
	}

	// Rule L1: trailing whitespace takes the paragraph level, so in a right-to-left paragraph a line
	// ending in English followed by spaces puts those spaces at the far left.
	const Rml::String Trailing = "\xD7\x90 abc  ";
	const Rml::UniquePtr<Rml::BidiParagraph> L1 = Engine->AnalyseBidi(Trailing, Rml::Style::Direction::Rtl);
	if (TestNotNull(TEXT("trailing whitespace is analysed"), L1.get()))
	{
		TestEqual(TEXT("trailing spaces reset to the paragraph level"), BidiRuns(*L1, 0, int32(Trailing.size())),
			TEXT("[6-8:1][3-6:2][0-3:1]"));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioBidiLayoutTest, "Folio.Font.Bidi.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioBidiLayoutTest::RunTest(const FString&)
{
	Folio::FFolioFontEngine* Engine = GetBidiTestEngine(*this);
	if (!Engine || !RegisterBidiTestFaces(*this, *Engine))
	{
		return false;
	}

	FBidiTestDocument Doc("folio-bidi-layout-test", R"(<rml><head><style>
		body { font-family: folio-bidi-test; font-size: 20px; width: 800px; }
		p { display: block; width: 400px; }
	</style></head><body>
		<p id="rtl" dir="rtl">&#x05E9;&#x05DC;&#x05D5;&#x05DD; 123</p>
		<p id="ltr">abc <b id="b">&#x05D0;&#x05D1;</b> &#x05D2;&#x05D3; def</p>
	</body></rml>)");

	if (!TestNotNull(TEXT("the document loads"), Doc.Document))
	{
		return false;
	}

	Rml::Element* Rtl = Doc.Document->GetElementById("rtl");
	Rml::ElementText* RtlText = Rtl ? rmlui_dynamic_cast<Rml::ElementText*>(Rtl->GetFirstChild()) : nullptr;
	if (!TestNotNull(TEXT("the right-to-left paragraph has text"), RtlText))
	{
		return false;
	}

	// Pieces come back in logical order, each with its own direction and position.
	const Rml::ElementText::LineList& Lines = RtlText->GetLines();
	if (TestEqual(TEXT("two pieces: the word and the number"), int32(Lines.size()), 2))
	{
		TestTrue(TEXT("the word is right to left"), Lines[0].direction == Rml::Style::Direction::Rtl);
		TestTrue(TEXT("the number is left to right"), Lines[1].direction == Rml::Style::Direction::Ltr);
		TestTrue(TEXT("the number is drawn left of the word"), Lines[1].position.x < Lines[0].position.x);

		// text-align: start in a right-to-left paragraph is the right edge, so the line sits in the
		// paragraph's right half. Widths are only known once the text has rendered.
		const float WordX = RtlText->GetAbsoluteOffset().x + Lines[0].position.x - Rtl->GetAbsoluteOffset().x;
		TestTrue(TEXT("start alignment is right alignment"), WordX > 300.0f);
	}

	// "abc <b>אב</b> גד def": the right-to-left run crosses the end of the bold element, so the bold
	// letters are drawn to the right of the plain ones that follow them in the text.
	Rml::Element* Bold = Doc.Document->GetElementById("b");
	Rml::Element* Ltr = Doc.Document->GetElementById("ltr");
	Rml::ElementText* BoldText = Bold ? rmlui_dynamic_cast<Rml::ElementText*>(Bold->GetFirstChild()) : nullptr;
	Rml::ElementText* After = Ltr && Ltr->GetNumChildren() >= 3 ? rmlui_dynamic_cast<Rml::ElementText*>(Ltr->GetChild(2)) : nullptr;
	if (TestNotNull(TEXT("the bold text exists"), BoldText) && TestNotNull(TEXT("the text after it exists"), After)
		&& TestTrue(TEXT("both laid out"), !BoldText->GetLines().empty() && !After->GetLines().empty()))
	{
		const float BoldX = BoldText->GetAbsoluteOffset().x + BoldText->GetLines()[0].position.x;
		float HebrewAfterX = -1.0f;
		for (const Rml::ElementText::Line& Line : After->GetLines())
		{
			if (Line.direction == Rml::Style::Direction::Rtl)
			{
				HebrewAfterX = After->GetAbsoluteOffset().x + Line.position.x;
			}
		}
		TestTrue(TEXT("the following Hebrew is drawn left of the bold Hebrew"), HebrewAfterX >= 0.0f && HebrewAfterX < BoldX);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioBidiInputTest, "Folio.Font.Bidi.Input",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioBidiInputTest::RunTest(const FString&)
{
	Folio::FFolioFontEngine* Engine = GetBidiTestEngine(*this);
	if (!Engine || !RegisterBidiTestFaces(*this, *Engine))
	{
		return false;
	}

	// "אב 12": two Hebrew letters, a space, a number, in a right-to-left field.
	FBidiTestDocument Doc("folio-bidi-input-test", R"(<rml><head><style>
		body { font-family: folio-bidi-test; font-size: 20px; width: 800px; }
		input { display: block; width: 300px; height: 30px; }
	</style></head><body>
		<input type="text" id="field" dir="rtl" value="&#x05D0;&#x05D1; 12"/>
	</body></rml>)");

	auto* Field = Doc.Document ? rmlui_dynamic_cast<Rml::ElementFormControlInput*>(Doc.Document->GetElementById("field")) : nullptr;
	if (!TestNotNull(TEXT("the field exists"), Field))
	{
		return false;
	}

	Field->Focus();
	Doc.Context->Update();

	const auto Caret = [Field]()
	{
		int32 Begin = 0, End = 0;
		Field->GetSelection(&Begin, &End, nullptr);
		return End;
	};

	Doc.Press(Rml::Input::KI_HOME);
	TestEqual(TEXT("home is the logical start"), Caret(), 0);

	// In a right-to-left field the left arrow moves forward through the text.
	Doc.Press(Rml::Input::KI_LEFT);
	TestEqual(TEXT("left moves forward"), Caret(), 1);
	Doc.Press(Rml::Input::KI_RIGHT);
	TestEqual(TEXT("right moves back"), Caret(), 0);

	// Backspace stays logical: it removes the character before the caret, whichever way it is drawn.
	Doc.Press(Rml::Input::KI_LEFT);
	Doc.Press(Rml::Input::KI_BACK);
	TestEqual(TEXT("backspace removed the first letter"),
		FString(UTF8_TO_TCHAR(Field->GetValue().c_str())), FString(UTF8_TO_TCHAR("\xD7\x91 12")));

	Doc.Press(Rml::Input::KI_END);
	TestEqual(TEXT("end is the logical end"), Caret(), 4);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioHintingTest, "Folio.Font.Hinting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioHintingTest::RunTest(const FString&)
{
	Folio::FFolioFontEngine* Engine = GetBidiTestEngine(*this);
	if (!Engine || !RegisterBidiTestFaces(*this, *Engine))
	{
		return false;
	}

	Rml::Context* Context = Rml::CreateContext("folio-hinting-test", Rml::Vector2i(400, 200));
	if (!TestNotNull(TEXT("a context"), Context))
	{
		return false;
	}

	const float SavedThreshold = Engine->GetHintingThreshold();
	Engine->SetHintingThreshold(18.0f);

	const Rml::String Language;
	const Rml::String Sample = "Minimum illumination";

	const auto Generate = [&](int32 Size, bool bPixelAligned, int32& OutWidth)
	{
		const Rml::FontFaceHandle Handle = Engine->GetFontFaceHandle("folio-bidi-test", Rml::Style::FontStyle::Normal,
			Rml::Style::FontWeight::Normal, Size);
		Rml::TextShapingContext Shaping{Language, Rml::Style::Direction::Ltr, Rml::Style::FontKerning::Auto, 0.0f};
		Shaping.pixel_aligned = bPixelAligned;

		Rml::TexturedMeshList Meshes;
		OutWidth = Engine->GenerateString(Context->GetRenderManager(), Handle, 0, Sample, Rml::Vector2f(10.0f, 40.0f),
			Rml::ColourbPremultiplied(255, 255, 255, 255), 1.0f, Shaping, Meshes);
		return Meshes;
	};

	int32 HintedWidth = 0, FieldWidth = 0, LargeWidth = 0;
	const Rml::TexturedMeshList Hinted = Generate(13, true, HintedWidth);
	const Rml::TexturedMeshList Field = Generate(13, false, FieldWidth);
	const Rml::TexturedMeshList Large = Generate(40, true, LargeWidth);

	if (TestTrue(TEXT("every pass produced geometry"), !Hinted.empty() && !Field.empty() && !Large.empty()))
	{
		TestFalse(TEXT("13px pixel-aligned text draws from a different page than fields"), Hinted[0].texture == Field[0].texture);
		TestTrue(TEXT("40px text stays on fields"), Large[0].texture == Field[0].texture);
	}

	// Both paths lay out with the same advances, so switching never moves a line break.
	TestEqual(TEXT("hinted and field text measure the same"), HintedWidth, FieldWidth);

	const FString Report(Engine->GetReport().c_str());
	TestTrue(TEXT("the report shows a coverage page"), Report.Contains(TEXT("coverage-pages=")) && !Report.Contains(TEXT("coverage-pages=0")));

	Engine->SetHintingThreshold(SavedThreshold);
	Rml::RemoveContext("folio-hinting-test");
	return true;
}

#endif

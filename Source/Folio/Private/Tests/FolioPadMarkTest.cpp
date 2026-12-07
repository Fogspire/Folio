#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioInputGlyphs.h"
#include "FolioModule.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

namespace
{
	/** The prompt markup input_prompts.md gives for a drawn glyph, with the glyph's shape written in. */
	Rml::String PromptMarkup(const FFolioGlyph& Glyph)
	{
		return Rml::String(R"(<rml><head><link type="text/template" href="/folio/lib/lib.rml"/></head><body>)")
			+ "<span id=\"pad\" class=\"pg pg-" + TCHAR_TO_UTF8(*Glyph.Shape) + "\">"
			+ "<span class=\"mark\"><u id=\"bar\"/><u/><u/></span></span></body></rml>";
	}
}

/**
 * Under the PlayStation scheme a face button resolves to a drawn mark rather than a letter, and the library draws it:
 * the mark's first stroke has a size and a colour of its own.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioPadMarkTest, "Folio.Prompts.PlayStationMarks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioPadMarkTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	const EFolioPadScheme Previous = Folio::GetPadScheme();

	Folio::SetPadScheme(EFolioPadScheme::Xbox);
	const FFolioGlyph Lettered = Folio::ResolveGlyph(EKeys::Gamepad_FaceButton_Bottom, nullptr);
	TestEqual(TEXT("a lettered pad's face is a plain face"), Lettered.Shape, FString(TEXT("face")));
	TestTrue(TEXT("with no mark"), Lettered.Mark.IsEmpty());
	TestEqual(TEXT("and its letter as the cap"), Lettered.Cap, FString(TEXT("A")));

	Folio::SetPadScheme(EFolioPadScheme::PlayStation);
	const TPair<FKey, const TCHAR*> Expected[] = {
		{ EKeys::Gamepad_FaceButton_Bottom, TEXT("cross") },
		{ EKeys::Gamepad_FaceButton_Right, TEXT("circle") },
		{ EKeys::Gamepad_FaceButton_Left, TEXT("square") },
		{ EKeys::Gamepad_FaceButton_Top, TEXT("triangle") },
	};

	const Rml::String Name = "folio-pad-mark-test";
	Rml::Context* Context = Rml::CreateContext(Name, Rml::Vector2i(200, 200));
	if (!TestNotNull(TEXT("context"), Context))
	{
		Folio::SetPadScheme(Previous);
		return false;
	}

	for (const TPair<FKey, const TCHAR*>& Face : Expected)
	{
		const FFolioGlyph Glyph = Folio::ResolveGlyph(Face.Key, nullptr);
		TestEqual(FString::Printf(TEXT("%s is marked"), Face.Value), Glyph.Mark, FString(Face.Value));
		TestEqual(FString::Printf(TEXT("%s's shape carries the mark's class"), Face.Value), Glyph.Shape,
			FString(TEXT("face pg-")) + Face.Value);

		Rml::ElementDocument* Document = Context->LoadDocumentFromMemory(PromptMarkup(Glyph));
		if (!TestNotNull(TEXT("the prompt loads"), Document))
		{
			continue;
		}
		Document->Show();
		Context->Update();

		Rml::Element* Bar = Document->GetElementById("bar");
		const Rml::Vector2f Size = Bar ? Bar->GetBox().GetSize(Rml::BoxArea::Border) : Rml::Vector2f(0.0f, 0.0f);
		TestTrue(FString::Printf(TEXT("%s's first stroke is drawn"), Face.Value), Size.x > 0.0f && Size.y > 0.0f);

		const Rml::Style::ComputedValues* Values = Bar ? &Bar->GetComputedValues() : nullptr;
		const bool bInked = Values && (Values->background_color().alpha > 0 || Values->border_top_color().alpha > 0);
		TestTrue(FString::Printf(TEXT("%s's stroke has a colour"), Face.Value), bInked);

		Document->Close();
		Context->Update();
	}

	Rml::RemoveContext(Name);
	Folio::SetPadScheme(Previous);
	return true;
}

#endif

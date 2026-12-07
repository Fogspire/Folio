#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioDocumentHost.h"
#include "FolioModule.h"
#include "FolioPresentation.h"

/**
 * A presentation setting set to the value it already has changes nothing: no open document is marked for a redraw
 * and the revision documents rescale against does not move. A settings screen applies every option whenever one
 * changes, so anything else redraws every screen per click.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioPresentationUnchangedTest, "Folio.Presentation.UnchangedIsNoChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioPresentationUnchangedTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	FFolioDocumentHost Host;
	if (!TestTrue(TEXT("the host is created"), Host.Create(TEXT("presentation-test"), FIntPoint(320, 240))))
	{
		return false;
	}

	int32 Redraws = 0;
	Host.OnDirty = [&Redraws] { ++Redraws; };

	const bool bHighContrast = Folio::Presentation::IsHighContrastOn();
	const bool bScreenEffects = Folio::Presentation::AreScreenEffectsOn();

	/** Runs a change, and reports how many redraws it asked for and whether the revision moved. */
	const auto Measure = [&Redraws](TFunctionRef<void()> Change, int32& OutRedraws, bool& bOutRevised)
	{
		Redraws = 0;
		const uint32 Before = Folio::Presentation::GetRevision();
		Change();
		OutRedraws = Redraws;
		bOutRevised = Folio::Presentation::GetRevision() != Before;
	};

	int32 Count = 0;
	bool bRevised = false;

	Measure([bHighContrast] { Folio::Presentation::SetHighContrast(bHighContrast); }, Count, bRevised);
	TestEqual(TEXT("high contrast set to what it is redraws nothing"), Count, 0);
	TestFalse(TEXT("and leaves the revision alone"), bRevised);

	Measure([bHighContrast] { Folio::Presentation::SetHighContrast(!bHighContrast); }, Count, bRevised);
	TestTrue(TEXT("changing it redraws"), Count > 0);
	TestTrue(TEXT("and moves the revision"), bRevised);
	Folio::Presentation::SetHighContrast(bHighContrast);

	Measure([bScreenEffects] { Folio::Presentation::SetScreenEffects(bScreenEffects); }, Count, bRevised);
	TestEqual(TEXT("screen effects set to what they are redraw nothing"), Count, 0);
	TestFalse(TEXT("and leave the revision alone"), bRevised);

	Measure([bScreenEffects] { Folio::Presentation::SetScreenEffects(!bScreenEffects); }, Count, bRevised);
	TestTrue(TEXT("changing them redraws"), Count > 0);
	TestTrue(TEXT("and moves the revision"), bRevised);
	Folio::Presentation::SetScreenEffects(bScreenEffects);

	const FName Theme(TEXT("folio-test-theme"));
	FFolioDocumentHost::SetTheme(Theme, true);
	Measure([Theme] { FFolioDocumentHost::SetTheme(Theme, true); }, Count, bRevised);
	TestEqual(TEXT("a game theme set again redraws nothing"), Count, 0);
	FFolioDocumentHost::SetTheme(Theme, false);
	Measure([Theme] { FFolioDocumentHost::SetTheme(Theme, false); }, Count, bRevised);
	TestEqual(TEXT("nor does clearing one that is clear"), Count, 0);

	Host.OnDirty = nullptr;
	Host.Destroy();
	return true;
}

#endif

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioDataModel.h"
#include "FolioModule.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

/**
 * A write from markup into mock data keeps the type the file gave it: a bool flips as a bool and a number adds as a
 * number, rather than either turning into text.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioMockWriteTest, "Folio.MockData.WriteKeepsType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioMockWriteTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised, so no data model can be created."));
		return false;
	}

	const FString JsonPath = FPaths::ProjectSavedDir() / TEXT("folio_test_mock_write.json");
	FFileHelper::SaveStringToFile(TEXT("{ \"bOn\": false, \"Count\": 1, \"Name\": \"Ripley\" }"), *JsonPath);
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*JsonPath, false, true, true); };

	const Rml::String ContextName = "FolioTest.MockWrite";
	Rml::Context* Context = Rml::CreateContext(ContextName, Rml::Vector2i(320, 240));
	if (!TestNotNull(TEXT("context"), Context))
	{
		return false;
	}
	ON_SCOPE_EXIT { Rml::RemoveContext(ContextName); };

	FFolioDataModel Model;
	if (!TestTrue(TEXT("mount"), Model.Mount(Context, TEXT("write"), JsonPath)))
	{
		return false;
	}

	Rml::ElementDocument* Document = Context->LoadDocumentFromMemory(
		"<rml><body data-model=\"write\">"
		"<p id=\"flip\" data-event-click=\"bOn = !bOn; Count = Count + 1; Name = Name + '!'\">x</p>"
		"<p id=\"out\">{{ bOn ? 'on' : 'off' }} {{ Count + 1 }} {{ Name }}</p>"
		"</body></rml>");
	if (!TestNotNull(TEXT("document"), Document))
	{
		return false;
	}

	const auto Shown = [Context, Document]()
	{
		Context->Update();
		return FString(UTF8_TO_TCHAR(Document->GetElementById("out")->GetInnerRML().c_str()));
	};

	TestEqual(TEXT("the mock as written"), Shown(), TEXT("off 2 Ripley"));

	Document->GetElementById("flip")->Click();
	TestEqual(TEXT("a bool flips, a number adds and a string appends"), Shown(), TEXT("on 3 Ripley!"));

	Document->GetElementById("flip")->Click();
	TestEqual(TEXT("and the bool flips back"), Shown(), TEXT("off 4 Ripley!!"));

	Document->Close();
	return true;
}

#endif

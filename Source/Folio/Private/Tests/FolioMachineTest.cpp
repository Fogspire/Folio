#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioDocumentHost.h"
#include "FolioModule.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <RmlUi/Core/ElementDocument.h>

namespace
{
	/** A file under the project, removed however the test leaves. */
	struct FScopedMachineFile
	{
		FScopedMachineFile(const FString& InRelative, const FString& Text)
			: Relative(InRelative)
			, Absolute(FPaths::ProjectDir() / Relative)
		{
			Write(Text);
		}

		~FScopedMachineFile()
		{
			IFileManager::Get().Delete(*Absolute, false, true, true);
		}

		void Write(const FString& Text) const
		{
			FFileHelper::SaveStringToFile(Text, *Absolute);
		}

		FString Relative;
		FString Absolute;
	};

	const TCHAR* const DoorMachine =
		TEXT("input open: trigger;\n")
		TEXT("input locked: bool false;\n")
		TEXT("state closed {\n")
		TEXT("\ton open -> opening if !locked;\n")
		TEXT("\twhen locked -> jammed;\n")
		TEXT("}\n")
		TEXT("state jammed { class: jammed; when !locked -> closed; }\n")
		TEXT("state opening { on end -> open; }\n")
		TEXT("state open { }\n");
}

/**
 * A machine attached from markup runs in the engine host, and the document API drives it: a trigger
 * fired from code, a bool set from code, the state read back, the state-changed callback, the
 * attribute and classes it puts on its element, and a reload of its file that keeps the state.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioMachineTest, "Folio.Document.StateMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioMachineTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	const FScopedMachineFile Machine(TEXT("UI/folio_test_door.fsm"), DoorMachine);
	const FScopedMachineFile Doc(TEXT("UI/folio_test_machine.rml"),
		TEXT("<rml>\n<head><title>t</title></head>\n<body>\n")
		TEXT("<div id=\"door\" folio-machine=\"folio_test_door.fsm\"></div>\n")
		TEXT("<div id=\"lamp\" folio-machine=\"\"><machine>state off { on toggle -> on; } state on { on toggle -> off; } input toggle: trigger;</machine></div>\n")
		TEXT("</body>\n</rml>\n"));

	FFolioDocumentHost Host;
	if (!TestTrue(TEXT("the host is created"), Host.Create(TEXT("test"), FIntPoint(640, 360))))
	{
		return false;
	}

	TArray<FString> Changes;
	Host.OnMachineStateChanged = [&Changes](const FString& Name, const FString& From, const FString& To)
	{
		Changes.Add(Name + TEXT(":") + From + TEXT(">") + To);
	};

	Host.LoadDocument(Doc.Relative);
	Host.Update(0.0f, 1.0f, 1.0f);

	TestEqual(TEXT("the door starts in its first state"), Host.GetMachineState(TEXT("door")), FString(TEXT("closed")));
	TestEqual(TEXT("the inline lamp starts off"), Host.GetMachineState(TEXT("lamp")), FString(TEXT("off")));
	TestTrue(TEXT("entering the first state is reported"), Changes.Contains(TEXT("door:>closed")));

	Rml::Element* Door = Host.GetDocument() ? Host.GetDocument()->GetElementById("door") : nullptr;
	if (!TestNotNull(TEXT("the door element exists"), Door))
	{
		Host.Destroy();
		return false;
	}
	TestEqual(TEXT("the element carries folio-state"), FString(UTF8_TO_TCHAR(Door->GetAttribute<Rml::String>("folio-state", "").c_str())), FString(TEXT("closed")));

	TestTrue(TEXT("a trigger is accepted"), Host.FireMachineTrigger(TEXT("door"), TEXT("open")));
	Host.Update(0.0f, 1.0f, 1.0f);
	// With nothing animating, on end is due at once and taken on the next step.
	Host.Update(0.0f, 1.0f, 1.0f);
	TestEqual(TEXT("the trigger opens the door, through opening"), Host.GetMachineState(TEXT("door")), FString(TEXT("open")));
	TestTrue(TEXT("the change is reported with both states"), Changes.Contains(TEXT("door:opening>open")));

	Machine.Write(FString(DoorMachine).Replace(TEXT("state open { }"), TEXT("state open { class: wide-open; }")));
	Host.ReloadMachines();
	Host.Update(0.0f, 1.0f, 1.0f);
	TestEqual(TEXT("a reloaded machine keeps its state"), Host.GetMachineState(TEXT("door")), FString(TEXT("open")));
	TestTrue(TEXT("and applies what the file now says"), Door->IsClassSet("wide-open"));

	Machine.Write(DoorMachine);
	Host.ReloadMachines();
	Host.Update(0.0f, 1.0f, 1.0f);

	TestFalse(TEXT("an unknown input is refused"), Host.SetMachineInput(TEXT("door"), TEXT("missing"), TEXT("true")));
	TestFalse(TEXT("an unknown machine is refused"), Host.FireMachineTrigger(TEXT("nothing"), TEXT("open")));

	TestTrue(TEXT("lamp toggles from code"), Host.FireMachineTrigger(TEXT("lamp"), TEXT("toggle")));
	Host.Update(0.0f, 1.0f, 1.0f);
	TestEqual(TEXT("the lamp is on"), Host.GetMachineState(TEXT("lamp")), FString(TEXT("on")));

	Host.Destroy();

	// A bool from code, and a `when` transition taking it.
	FFolioDocumentHost Locked;
	if (TestTrue(TEXT("the second host is created"), Locked.Create(TEXT("test-locked"), FIntPoint(640, 360))))
	{
		Locked.LoadDocument(Doc.Relative);
		Locked.Update(0.0f, 1.0f, 1.0f);
		TestTrue(TEXT("a bool is accepted"), Locked.SetMachineInput(TEXT("door"), TEXT("locked"), TEXT("true")));
		Locked.Update(0.0f, 1.0f, 1.0f);
		TestEqual(TEXT("locking jams the door"), Locked.GetMachineState(TEXT("door")), FString(TEXT("jammed")));
		Rml::Element* Jammed = Locked.GetDocument() ? Locked.GetDocument()->GetElementById("door") : nullptr;
		TestTrue(TEXT("and puts its class on"), Jammed && Jammed->IsClassSet("jammed"));
		Locked.SetMachineInput(TEXT("door"), TEXT("locked"), TEXT("false"));
		Locked.Update(0.0f, 1.0f, 1.0f);
		TestEqual(TEXT("unlocking closes it again"), Locked.GetMachineState(TEXT("door")), FString(TEXT("closed")));
		TestFalse(TEXT("and takes the class off"), Jammed && Jammed->IsClassSet("jammed"));
		Locked.Destroy();
	}

	return true;
}

#endif

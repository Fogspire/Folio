#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioModule.h"
#include "FolioNavigation.h"
#include "SFolioCanvas.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/EventListener.h>

namespace
{
	/** Two buttons in a column, written under the content root and removed however the test leaves. */
	struct FScopedHoldDocument
	{
		FScopedHoldDocument()
			: Relative(TEXT("UI/folio_test_confirm_hold.rml"))
			, Absolute(FPaths::ProjectDir() / Relative)
		{
			FFileHelper::SaveStringToFile(
				TEXT("<rml>\n<head>\n<title>t</title>\n<style>\n")
				TEXT("body { display: block; width: 400px; height: 300px; }\n")
				TEXT("button { display: block; width: 200px; height: 40px; tab-index: auto; nav: vertical; }\n")
				TEXT("</style>\n</head>\n<body><button id=\"craft\"/><button id=\"other\"/></body>\n</rml>\n"),
				*Absolute);
		}

		~FScopedHoldDocument()
		{
			IFileManager::Get().Delete(*Absolute, false, true, true);
		}

		FString Relative;
		FString Absolute;
	};

	/** Writes down every press, release and click that reaches the element it listens to. */
	struct FPressRecorder final : public Rml::EventListener
	{
		void ProcessEvent(Rml::Event& Event) override
		{
			Events.Add(UTF8_TO_TCHAR(Event.GetType().c_str()));
		}

		void Listen(Rml::Element& Element)
		{
			for (const char* Type : { "mousedown", "mouseup", "click" })
			{
				Element.AddEventListener(Type, this);
			}
		}

		void Stop(Rml::Element& Element)
		{
			for (const char* Type : { "mousedown", "mouseup", "click" })
			{
				Element.RemoveEventListener(Type, this);
			}
		}

		/** What arrived since the last call, joined with spaces. */
		FString Take()
		{
			const FString Joined = FString::Join(Events, TEXT(" "));
			Events.Reset();
			return Joined;
		}

		TArray<FString> Events;
	};

	FKeyEvent MakeKey(const FKey& Key, const bool bRepeat = false)
	{
		return FKeyEvent(Key, FModifierKeysState(), 0, bRepeat, 0, 0);
	}
}

/**
 * Confirm is held for as long as its button is: a pad's face button and Enter both press the focused element on the way
 * down and click it on the way up, in the order a mouse button gives, so a hold works without a mouse.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioConfirmHoldTest, "Folio.Navigation.ConfirmHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioConfirmHoldTest::RunTest(const FString&)
{
	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	TestTrue(TEXT("confirm is the held navigation key"), Folio::IsHeldNavigationKey(Rml::Input::KI_RETURN));
	TestFalse(TEXT("a direction is not held"), Folio::IsHeldNavigationKey(Rml::Input::KI_DOWN));

	const FScopedHoldDocument Doc;
	FPressRecorder Recorder;

	const TSharedRef<SFolioCanvas> Canvas = SNew(SFolioCanvas).DesiredSize(FVector2D(400.0, 300.0));
	Canvas->LoadDocument(Doc.Relative);
	Canvas->Tick(FGeometry::MakeRoot(FVector2D(400.0, 300.0), FSlateLayoutTransform()), 0.0, 0.0f);

	Rml::ElementDocument* Document = Canvas->GetDocument();
	if (!TestNotNull(TEXT("the document loads"), Document))
	{
		return false;
	}

	Rml::Element* Craft = Document->GetElementById("craft");
	Rml::Element* Other = Document->GetElementById("other");
	if (!TestNotNull(TEXT("the buttons exist"), Craft) || !TestNotNull(TEXT("both of them"), Other))
	{
		return false;
	}
	Recorder.Listen(*Craft);

	// Whichever face button confirms, so a swapped layout runs the same checks.
	const FKey Confirm = Folio::ConfirmButton() == Folio::EConfirmButton::East
		? EKeys::Gamepad_FaceButton_Right : EKeys::Gamepad_FaceButton_Bottom;

	Craft->Focus(true);
	Canvas->OnKeyDown(FGeometry(), MakeKey(Confirm));
	TestEqual(TEXT("the pad's confirm presses on the way down"), Recorder.Take(), FString(TEXT("mousedown")));
	TestTrue(TEXT("and the button looks pressed while held"), Craft->IsPseudoClassSet("active"));

	Canvas->OnKeyDown(FGeometry(), MakeKey(Confirm, /*bRepeat*/ true));
	TestEqual(TEXT("a held button's repeat is not a second press"), Recorder.Take(), FString());

	Canvas->OnKeyUp(FGeometry(), MakeKey(Confirm));
	TestEqual(TEXT("and releases then clicks on the way up"), Recorder.Take(), FString(TEXT("mouseup click")));
	TestFalse(TEXT("the pressed look goes with the release"), Craft->IsPseudoClassSet("active"));

	Canvas->OnKeyDown(FGeometry(), MakeKey(EKeys::Enter));
	TestEqual(TEXT("Enter presses on the way down"), Recorder.Take(), FString(TEXT("mousedown")));
	Canvas->OnKeyUp(FGeometry(), MakeKey(EKeys::Enter));
	TestEqual(TEXT("and clicks on the way up"), Recorder.Take(), FString(TEXT("mouseup click")));

	// Moving off a held button cancels its click, as dragging the pointer off one does, but the release still arrives.
	Canvas->OnKeyDown(FGeometry(), MakeKey(Confirm));
	Canvas->OnKeyDown(FGeometry(), MakeKey(EKeys::Gamepad_DPad_Down));
	TestEqual(TEXT("a direction still moves focus while confirm is held"), Document->GetContext()->GetFocusElement(), Other);
	Canvas->OnKeyUp(FGeometry(), MakeKey(EKeys::Gamepad_DPad_Down));
	Canvas->OnKeyUp(FGeometry(), MakeKey(Confirm));
	TestEqual(TEXT("moving away cancels the click and keeps the release"), Recorder.Take(), FString(TEXT("mousedown mouseup")));

	Recorder.Stop(*Craft);
	return true;
}

#endif

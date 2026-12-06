#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioModule.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

namespace
{
	/** A row above a scrolling list of five, a row below it, and a list showing two and a half rows. */
	const Rml::String ScrollMarkup = R"(<rml>
<head><style>
	body { display: block; width: 400px; height: 400px; nav: auto; }
	div { display: block; }
	.item { width: 200px; height: 40px; tab-index: auto; nav: vertical; }
	.list { width: 220px; height: 100px; overflow-y: auto; }
	scrollbarvertical { width: 8px; }
</style></head>
<body>
	<div class="item" id="head"/>
	<div class="list" id="list">
		<div class="item" id="one"/><div class="item" id="two"/><div class="item" id="three"/>
		<div class="item" id="four"/><div class="item" id="five"/>
	</div>
	<div class="item" id="foot"/>
</body>
</rml>)";

	FString FocusId(Rml::Context& Context)
	{
		const Rml::Element* Focus = Context.GetFocusElement();
		return Focus ? FString(UTF8_TO_TCHAR(Focus->GetId().c_str())) : FString();
	}

	void Press(Rml::Context& Context, const Rml::Input::KeyIdentifier Key)
	{
		Context.ProcessKeyDown(Key, 0);
		Context.ProcessKeyUp(Key, 0);
		Context.Update();
	}
}

/** A direction press from outside a scroll container enters it on its nearest visible item and scrolls that into view. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioNavigationScrollTest, "Folio.Navigation.ScrollContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioNavigationScrollTest::RunTest(const FString&)
{
	using namespace Rml::Input;

	if (!FFolioModule::IsAvailable() || !FFolioModule::Get().IsRmlInitialised())
	{
		AddError(TEXT("RmlUi is not initialised"));
		return false;
	}

	const Rml::String Name = "folio-nav-scroll-test";
	Rml::Context* Context = Rml::CreateContext(Name, Rml::Vector2i(400, 400));
	if (!TestNotNull(TEXT("context"), Context))
	{
		return false;
	}

	Rml::ElementDocument* Document = Context->LoadDocumentFromMemory(ScrollMarkup);
	if (!TestNotNull(TEXT("document loads"), Document))
	{
		Rml::RemoveContext(Name);
		return false;
	}
	Document->Show();
	Context->Update();

	Rml::Element* List = Document->GetElementById("list");

	Document->GetElementById("head")->Focus(true);
	Press(*Context, KI_DOWN);
	TestEqual(TEXT("down from above enters the list on its first item"), FocusId(*Context), FString(TEXT("one")));
	Press(*Context, KI_DOWN);
	TestEqual(TEXT("and moves within it after"), FocusId(*Context), FString(TEXT("two")));

	List->SetScrollTop(0.0f);
	Document->GetElementById("foot")->Focus(true);
	Context->Update();
	Press(*Context, KI_UP);
	TestEqual(TEXT("up from below enters on the nearest visible item, not one scrolled out of view"), FocusId(*Context),
		FString(TEXT("three")));
	TestTrue(TEXT("and scrolls the part of it that was cut off into view"), List->GetScrollTop() > 0.0f);

	Document->Close();
	Rml::RemoveContext(Name);
	return true;
}

#endif

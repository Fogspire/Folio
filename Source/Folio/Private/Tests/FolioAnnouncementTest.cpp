#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FolioAccessibility.h"
#include "FolioAnnouncements.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioAnnouncementQueueTest, "Folio.Accessibility.Announcements.Queue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioAnnouncementQueueTest::RunTest(const FString& Parameters)
{
	using Folio::ESpeechPriority;

	Folio::FAnnouncementQueue Queue;
	FString Line;

	// Two lines in the same instant both arrive, the second once the first should have been read.
	Queue.Add(TEXT("Saved"), ESpeechPriority::Polite, NAME_None, 0.0);
	Queue.Add(TEXT("Round two"), ESpeechPriority::Polite, NAME_None, 0.0);
	TestTrue(TEXT("the first goes at once"), Queue.PopDue(0.0, Line) && Line == TEXT("Saved"));
	TestFalse(TEXT("the second waits"), Queue.PopDue(0.1, Line));

	const double Gap = Queue.EstimateSeconds(TEXT("Saved"));
	TestTrue(TEXT("the gap is at least the minimum"), Gap >= Queue.MinimumGap);
	TestTrue(TEXT("the second follows"), Queue.PopDue(Gap, Line) && Line == TEXT("Round two"));
	TestEqual(TEXT("nothing left"), Queue.Num(), 0);

	// A longer line holds the next one back for longer.
	TestTrue(TEXT("longer lines wait longer"),
		Queue.EstimateSeconds(FString::ChrN(120, TEXT('a'))) > Queue.EstimateSeconds(TEXT("Saved")));

	// A value that keeps changing leaves one line waiting, saying the latest.
	Queue.Reset();
	Queue.Add(TEXT("Busy"), ESpeechPriority::Polite, NAME_None, 0.0);
	Queue.Add(TEXT("Volume 10"), ESpeechPriority::Polite, TEXT("volume"), 0.0);
	Queue.Add(TEXT("Volume 20"), ESpeechPriority::Polite, TEXT("volume"), 0.1);
	TestEqual(TEXT("one line per channel"), Queue.Num(), 2);
	Queue.PopDue(0.2, Line);
	TestTrue(TEXT("the channel reads its latest"), Queue.PopDue(2.0, Line) && Line == TEXT("Volume 20"));

	// Assertive cuts in: the queue goes and the line is sent at once, even mid-gap.
	Queue.Reset();
	Queue.Add(TEXT("One"), ESpeechPriority::Polite, NAME_None, 0.0);
	Queue.Add(TEXT("Two"), ESpeechPriority::Polite, NAME_None, 0.0);
	Queue.PopDue(0.0, Line);
	Queue.Add(TEXT("Low health"), ESpeechPriority::Assertive, NAME_None, 0.1);
	TestTrue(TEXT("assertive is not held back"), Queue.PopDue(0.1, Line) && Line == TEXT("Low health"));
	TestEqual(TEXT("assertive drops what waited"), Queue.Num(), 0);

	// A polite line that waited too long is dropped; a sequence line is not.
	Queue.Reset();
	Queue.Add(TEXT("Long first line that takes a while to read out loud"), ESpeechPriority::Sequence, NAME_None, 0.0);
	Queue.PopDue(0.0, Line);
	Queue.Add(TEXT("Stale"), ESpeechPriority::Polite, NAME_None, 0.0);
	Queue.Add(TEXT("Kept"), ESpeechPriority::Sequence, NAME_None, 0.0);
	TestTrue(TEXT("a sequence line survives a long wait"),
		Queue.PopDue(Queue.StaleAfter + 1.0, Line) && Line == TEXT("Kept"));
	TestEqual(TEXT("the stale polite line is gone"), Queue.Num(), 0);

	// A bug announcing every frame cannot grow the queue without bound.
	Queue.Reset();
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Queue.Add(FString::Printf(TEXT("Line %d"), Index), ESpeechPriority::Sequence, NAME_None, 0.0);
	}
	TestEqual(TEXT("capped"), Queue.Num(), Folio::FAnnouncementQueue::MaxPending);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFolioPlatformAnnouncementTest, "Folio.Accessibility.Announcements.Platform",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFolioPlatformAnnouncementTest::RunTest(const FString& Parameters)
{
	TArray<FString> Sent;
	FFolioAccessibilityTree::SetPlatformAnnouncementSink([&Sent](const FString& Text) { Sent.Add(Text); });

	// What game code calling Announce twice in one frame used to do: the second stomped the first.
	FFolioAccessibilityTree::Announce(TEXT("Checkpoint reached"));
	FFolioAccessibilityTree::Announce(TEXT("Objective updated"));

	TestEqual(TEXT("the first is sent at once"), Sent.Num(), 1);
	TestEqual(TEXT("the second waits"), FFolioAccessibilityTree::NumPendingPlatformAnnouncements(), 1);

	FFolioAccessibilityTree::PumpPlatformAnnouncements(FPlatformTime::Seconds() + 3.0);
	TestEqual(TEXT("both arrive"), Sent.Num(), 2);
	if (Sent.Num() == 2)
	{
		TestEqual(TEXT("in order"), Sent[1], FString(TEXT("Objective updated")));
	}

	FFolioAccessibilityTree::SetPlatformAnnouncementSink(nullptr);
	TestEqual(TEXT("removing the sink clears the queue"), FFolioAccessibilityTree::NumPendingPlatformAnnouncements(), 0);
	return true;
}

#endif

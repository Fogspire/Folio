#include "FolioAnnouncements.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

void Folio::FAnnouncementQueue::Add(const FString& Text, const ESpeechPriority Priority, const FName Channel,
	const double Now)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AnnouncementQueue::Add);

	if (Text.IsEmpty())
	{
		return;
	}

	FLine Line;
	Line.Text = Text;
	Line.Channel = Channel;
	Line.At = Now;
	Line.bPerishable = Priority == ESpeechPriority::Polite;

	if (Priority == ESpeechPriority::Assertive)
	{
		// The reader is cut off anyway, so it goes now and nothing older is worth saying after it.
		Pending.Reset();
		Pending.Add(MoveTemp(Line));
		NextAt = Now;
		return;
	}

	if (!Channel.IsNone())
	{
		if (FLine* Existing = Pending.FindByPredicate([Channel](const FLine& Queued) { return Queued.Channel == Channel; }))
		{
			// In place, so a value that keeps changing is read where it was going to be, saying the latest.
			*Existing = MoveTemp(Line);
			return;
		}
	}

	Pending.Add(MoveTemp(Line));

	while (Pending.Num() > MaxPending)
	{
		Pending.RemoveAt(0, EAllowShrinking::No);
	}
}

bool Folio::FAnnouncementQueue::PopDue(const double Now, FString& OutText)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AnnouncementQueue::PopDue);

	if (StaleAfter > 0.0f)
	{
		const double Limit = double(StaleAfter);
		Pending.RemoveAll([Now, Limit](const FLine& Line) { return Line.bPerishable && Now - Line.At > Limit; });
	}

	if (Pending.IsEmpty() || Now < NextAt)
	{
		return false;
	}

	OutText = MoveTemp(Pending[0].Text);
	Pending.RemoveAt(0, EAllowShrinking::No);
	NextAt = Now + EstimateSeconds(OutText);
	return true;
}

void Folio::FAnnouncementQueue::Reset()
{
	Pending.Reset();
	NextAt = 0.0;
}

double Folio::FAnnouncementQueue::EstimateSeconds(const FString& Text) const
{
	const double Reading = double(Text.Len()) / double(FMath::Max(CharactersPerSecond, 1.0f));
	return FMath::Max(double(MinimumGap), Reading);
}

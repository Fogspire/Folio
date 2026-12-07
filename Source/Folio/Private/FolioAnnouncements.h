#pragma once

#include "CoreMinimal.h"
#include "FolioSpeech.h"

namespace Folio
{
	/**
	 * Paces announcements to a platform screen reader so two close together both arrive.
	 *
	 * Unreal's MakeAccessibleAnnouncement hands each line straight to NVDA, Narrator or VoiceOver, and
	 * a new one cuts off whatever they are saying. This holds lines back until the previous one has had
	 * time to be read, estimated from its length, since a platform reader never says when it finished.
	 *
	 * Priorities match FSpeech: a polite line waits and is dropped once stale, a sequence line waits as
	 * long as it takes, and an assertive one drops the queue and goes out at once. A later line on the
	 * same channel replaces an earlier one still waiting.
	 */
	class FAnnouncementQueue
	{
	public:
		void Add(const FString& Text, ESpeechPriority Priority, FName Channel, double Now);

		/** The next line due at Now, or false when nothing is due yet. */
		bool PopDue(double Now, FString& OutText);

		int32 Num() const { return Pending.Num(); }
		void Reset();

		/** How long a line takes a reader to say, which is how long the next one waits. */
		double EstimateSeconds(const FString& Text) const;

		/** Reading speed the estimate assumes. About 180 words a minute, a reader's default. */
		float CharactersPerSecond = 15.0f;

		/** The least time between two lines, however short the first. */
		float MinimumGap = 0.6f;

		/** How long a polite line may wait before it is dropped unsaid. Zero never drops. */
		float StaleAfter = 6.0f;

		/** How many lines may wait at once, so an announcement every frame cannot grow without bound. */
		static constexpr int32 MaxPending = 24;

	private:
		struct FLine
		{
			FString Text;
			FName Channel;
			double At = 0.0;
			bool bPerishable = true;
		};

		TArray<FLine> Pending;

		/** When the line being read is estimated to finish. */
		double NextAt = 0.0;
	};
}

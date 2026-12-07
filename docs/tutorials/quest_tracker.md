# A quest tracker

Tracked quests down the right of the screen, as in an MMO or action RPG. Each objective has a box and a count such as 3/8. The count pops when it goes up, and a finished objective ticks its box and flashes gold. A new objective slides in with a glow. A finished quest turns green, slides out, and the quests below it move up.

![Three tracked quests: one with a count of 3/8 and a ticked objective, one with a finished count and a new objective, and a finished quest in green](images/quest_tracker.png)

The markup is the `quest_tracker.rml` recipe, with a mock in `UI/mock/quest_tracker.json`. Open it in Studio from **Library > Recipes**. Your game supplies the quests and their progress.

---

## 1. Put it in your HUD

Copy `rcss/recipes/quest_tracker.rml` into your `UI/hud/`. It is a full-screen layer that takes no input.

`Quests` is a fixed pool of slots. Each one:

| Name | Type | |
|---|---|---|
| `bUsed` | bool | The slot holds a quest. False removes it |
| `Title` | string | |
| `Top` | float | Where the quest sits, in rem from the top of the tracker |
| `bComplete` | bool | All objectives are done: the title turns green |
| `bLeaving` | bool | The quest slides out |
| `Objectives` | array | Only ever added to while the quest is up |

Each objective:

| Name | Type | |
|---|---|---|
| `Text` | string | |
| `Count` | string | `3/8`, or empty for an objective with no count |
| `bDone` | bool | Ticked |
| `Pulse` | int | 0 at first, then 1 and 2 in turn each time it moves |

Rows have a fixed height in rem: 1.5rem for a title, 1.3rem per objective and 0.9rem between quests. That lets the game work out each quest's `Top`, and since it is in rem it follows the player's text scale.

## 2. The view model

```cpp
// QuestTracker.h
#pragma once

#include "QuestTracker.generated.h"

USTRUCT(BlueprintType)
struct FTrackedObjective
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Text;
	UPROPERTY(BlueprintReadOnly) FString Count;
	UPROPERTY(BlueprintReadOnly) bool bDone = false;
	UPROPERTY(BlueprintReadOnly) int32 Pulse = 0;

	// Rules only: without BlueprintReadOnly the document never sees them.
	UPROPERTY() int32 Have = 0;
	UPROPERTY() int32 Needed = 1;
};

USTRUCT(BlueprintType)
struct FTrackedQuest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) bool bUsed = false;
	UPROPERTY(BlueprintReadOnly) FString Title;
	UPROPERTY(BlueprintReadOnly) float Top = 0.f;
	UPROPERTY(BlueprintReadOnly) bool bComplete = false;
	UPROPERTY(BlueprintReadOnly) bool bLeaving = false;
	UPROPERTY(BlueprintReadOnly) TArray<FTrackedObjective> Objectives;

	UPROPERTY() int32 Order = 0;
	UPROPERTY() float DoneTime = 0.f;
};

UCLASS()
class UQuestTrackerViewModel : public UObject
{
	GENERATED_BODY()

public:
	UQuestTrackerViewModel() { Quests.SetNum(5); }

	UPROPERTY(BlueprintReadOnly) TArray<FTrackedQuest> Quests;

	/** Starts tracking a quest. Returns its slot, or INDEX_NONE when the pool is full. */
	int32 Track(const FString& Title);

	/** Adds an objective. A Needed of 1 has no count. */
	int32 AddObjective(int32 Quest, const FString& Text, int32 Needed = 1);

	void SetProgress(int32 Quest, int32 Objective, int32 Have);

	/** Moves the quests and runs the finish. Call every frame. */
	void Tick(float DeltaTime);

private:
	float TargetTop(int32 Quest) const;

	int32 NextOrder = 0;
};
```

Host it like any HUD: bind `TEXT("quest_tracker")` to the view model with `BindViewModel` before the document loads, and set `bInteractive` to false. The [damage numbers](damage_numbers.md#3-host-the-document) tutorial shows the whole subsystem.

## 3. Track quests and move objectives

```cpp
// QuestTracker.cpp
#include "QuestTracker.h"

#include "FolioAccessibilityLibrary.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

int32 UQuestTrackerViewModel::Track(const FString& Title)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QuestTrackerViewModel::Track);

	const int32 Index = Quests.IndexOfByPredicate([](const FTrackedQuest& Quest) { return !Quest.bUsed; });
	if (Index == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	FTrackedQuest& Quest = Quests[Index];
	Quest = FTrackedQuest();
	Quest.bUsed = true;
	Quest.Title = Title;
	Quest.Order = NextOrder++;
	Quest.Top = TargetTop(Index);
	return Index;
}

int32 UQuestTrackerViewModel::AddObjective(int32 Quest, const FString& Text, int32 Needed)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QuestTrackerViewModel::AddObjective);

	FTrackedObjective& Objective = Quests[Quest].Objectives.AddDefaulted_GetRef();
	Objective.Text = Text;
	Objective.Needed = Needed;
	Objective.Count = Needed > 1 ? FString::Printf(TEXT("0/%d"), Needed) : FString();
	return Quests[Quest].Objectives.Num() - 1;
}

void UQuestTrackerViewModel::SetProgress(int32 Quest, int32 Objective, int32 Have)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QuestTrackerViewModel::SetProgress);

	FTrackedQuest& Tracked = Quests[Quest];
	FTrackedObjective& Row = Tracked.Objectives[Objective];
	if (Row.bDone || Have == Row.Have)
	{
		return;
	}

	Row.Have = FMath::Min(Have, Row.Needed);
	Row.bDone = Row.Have >= Row.Needed;
	Row.Count = Row.Needed > 1 ? FString::Printf(TEXT("%d/%d"), Row.Have, Row.Needed) : FString();
	Row.Pulse = Row.Pulse == 1 ? 2 : 1;

	Tracked.bComplete = !Tracked.Objectives.ContainsByPredicate([](const FTrackedObjective& Each) { return !Each.bDone; });
}
```

`Pulse` changes on each step, which pops the count. On the step that finishes the objective, the same change ticks the box.

## 4. Move the quests each frame

A finished quest stays green for a moment, slides out, then frees its slot. The quests below it move up because their `Top` eases towards where they now belong.

```cpp
float UQuestTrackerViewModel::TargetTop(int32 Quest) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QuestTrackerViewModel::TargetTop);

	float Top = 0.f;
	for (const FTrackedQuest& Other : Quests)
	{
		if (Other.bUsed && Other.Order < Quests[Quest].Order)
		{
			Top += 1.5f + 1.3f * Other.Objectives.Num() + 0.9f;
		}
	}
	return Top;
}

void UQuestTrackerViewModel::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QuestTrackerViewModel::Tick);

	const bool bSnap = UFolioAccessibilityLibrary::IsReducedMotionOn();
	for (int32 Index = 0; Index < Quests.Num(); ++Index)
	{
		FTrackedQuest& Quest = Quests[Index];
		if (!Quest.bUsed)
		{
			continue;
		}

		if (Quest.bComplete)
		{
			Quest.DoneTime += DeltaTime;
			Quest.bLeaving = Quest.DoneTime > 1.5f;
			// The slide out is 0.4 s in the recipe.
			if (Quest.DoneTime > 1.95f)
			{
				Quest.bUsed = false;
				Quest.Objectives.Reset();
				continue;
			}
		}

		const float Target = TargetTop(Index);
		Quest.Top = bSnap ? Target : FMath::FInterpTo(Quest.Top, Target, DeltaTime, 10.f);
	}
}
```

Call it from the HUD's tick. The model is polled once a frame, so the new `Top` values reach the document on their own.

## When it goes wrong

- **A quest below the finished one jumps instead of sliding:** `Top` is set straight to the target. Ease it in `Tick`, as above.
- **Quests overlap, or leave a gap:** a row wrapped onto a second line or has a different height from the rule. The recipe stops wrapping with an ellipsis. If you change a height in the recipe, change the same number in `TargetTop`.
- **A count pops when the tracker opens:** `Pulse` started at 1 or 2. Start it at 0.
- **A count goes up but nothing pops:** `Pulse` was set to the value it already had. Alternate 1 and 2.
- **Objectives of a new quest play the tick of the quest before:** the slot was reused without clearing it. `Track` resets the slot, and `Tick` empties a freed slot's objectives.
- **Nothing slides under reduced motion:** the recipe answers the setting. Quests fade out, and `Tick` snaps the rest into place.

## Tune it

- **How long a finished quest stays:** the `1.5f` in `Tick`. The slide out is `qt-quest-out` in the recipe, and the `1.95f` follows it.
- **How fast the others move up:** the `10.f` in `FInterpTo`.
- **Row heights:** `height` and `line-height` on `.quest-tracker-title` and `.quest-tracker-objective`, together with the numbers in `TargetTop`.
- **Colours:** the title's `#ffd27a`, the finished green `#8be08a`, and the gold in `.quest-tracker-glow`.
- **Width:** `width` on `.quest-tracker`, in rem so it grows with the text.
- **How many quests:** the 5 in the constructor.

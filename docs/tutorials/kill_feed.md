# A kill feed

Eliminations stack in the top-right corner with the newest on top. Each line shows the killer, the weapon, a headshot mark and the victim. A line slides in, moves down as newer ones arrive, and slides out when its time is up. Lines the local player is in are outlined.

![Five lines in the corner: a fall with no killer, two outlined lines with the player in them, and two headshots marked with a crosshair](images/kill_feed.png)

The markup is the `kill_feed.rml` recipe, with a mock in `UI/mock/kill_feed.json`. Open it in Studio from **Library > Recipes**. Your game reports each elimination and keeps each line's clock.

---

## 1. Put the feed in your HUD

Copy `rcss/recipes/kill_feed.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `.kill-feed` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `Entries` | array | A fixed pool of slots, reused oldest first |

Each row of `Entries`:

| Name | Type | |
|---|---|---|
| `Killer` | string | Empty for a death with no killer, such as a fall. Only the victim shows |
| `Victim` | string | |
| `KillerTeam` | int | 0 is the player's team and 1 the enemy. Sets the name's colour |
| `VictimTeam` | int | |
| `Weapon` | string | SVG path data in a 48 x 24 box, drawn filled |
| `WeaponName` | string | Read aloud in place of the icon |
| `bHeadshot` | bool | Shows the crosshair mark after the weapon |
| `bMine` | bool | The local player killed or died. Outlines the line |
| `Row` | int | 0 is the top line, -1 hides the slot. Row 5 is only for a line on its way out |
| `bLeaving` | bool | Slides the line out |
| `bFlip` | bool | Toggled each time the slot is reused, which restarts the slide in |

The pool never changes length, and `Row` decides where each slot is drawn. A row of a `data-for` is bound to its index. If you removed the oldest line from the front of the array, each younger line's element would pass to the line after it, halfway through its animation.

## 2. The view model and the subsystem

A tickable world subsystem owns the document, the pool and each line's clock.

```cpp
// KillFeed.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "KillFeed.generated.h"

class UFolioWidget;

USTRUCT(BlueprintType)
struct FKillFeedEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Killer;
	UPROPERTY(BlueprintReadOnly) FString Victim;
	UPROPERTY(BlueprintReadOnly) int32 KillerTeam = 0;
	UPROPERTY(BlueprintReadOnly) int32 VictimTeam = 0;
	UPROPERTY(BlueprintReadOnly) FString Weapon;
	UPROPERTY(BlueprintReadOnly) FString WeaponName;
	UPROPERTY(BlueprintReadOnly) bool bHeadshot = false;
	UPROPERTY(BlueprintReadOnly) bool bMine = false;
	UPROPERTY(BlueprintReadOnly) int32 Row = -1;
	UPROPERTY(BlueprintReadOnly) bool bLeaving = false;
	UPROPERTY(BlueprintReadOnly) bool bFlip = false;
};

UCLASS()
class UKillFeedViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FKillFeedEntry> Entries;
};

UCLASS()
class UKillFeedSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Puts a line at the top of the feed. Fill everything but Row, bLeaving and bFlip. */
	void Add(const FKillFeedEntry& Entry);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UKillFeedSubsystem, STATGROUP_Tickables); }

private:
	void Leave(int32 Index);

	static constexpr int32 MaxRows = 5;

	/** Room for a full feed plus lines still sliding out. */
	static constexpr int32 PoolSize = MaxRows + 3;

	static constexpr float Lifetime = 6.f;

	/** Longer than the recipe's 0.24 s slide out. */
	static constexpr float LeaveTime = 0.3f;

	UPROPERTY() TObjectPtr<UKillFeedViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	TArray<float> Age;
};
```

## 3. Host the document

```cpp
// KillFeed.cpp
#include "KillFeed.h"

#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool UKillFeedSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && !IsRunningDedicatedServer();
}

void UKillFeedSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KillFeedSubsystem::OnWorldBeginPlay);

	Super::OnWorldBeginPlay(InWorld);

	Model = NewObject<UKillFeedViewModel>(this);
	Model->Entries.SetNum(PoolSize);
	Age.SetNumZeroed(PoolSize);

	Document = NewObject<UFolioWidget>(this);
	Document->BindViewModel(TEXT("kill_feed"), Model);
	Document->LoadDocument(TEXT("UI/hud/kill_feed.rml"));

	SlateWidget = Document->TakeWidget();
	InWorld.GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 5);
}

void UKillFeedSubsystem::Deinitialize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KillFeedSubsystem::Deinitialize);

	if (SlateWidget && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::Deinitialize();
}
```

The recipe's `<meta name="folio-interactive" content="false"/>` keeps the layer from ever taking focus. See [a HUD is not a screen](../hosting.md#a-hud-is-not-a-screen).

## 4. Add a line

A new line takes row 0 and every line on screen moves down one. A line pushed past the last row starts to leave. The slot comes from the free ones, or from the line lowest on screen when a burst has used them all.

```cpp
void UKillFeedSubsystem::Add(const FKillFeedEntry& Entry)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KillFeedSubsystem::Add);

	if (!Model)
	{
		return;
	}

	int32 Slot = INDEX_NONE;
	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		FKillFeedEntry& Line = Model->Entries[Index];
		if (Line.Row < 0)
		{
			Slot = Slot == INDEX_NONE ? Index : Slot;
			continue;
		}
		++Line.Row;
		if (Line.Row >= MaxRows && !Line.bLeaving)
		{
			Leave(Index);
		}
	}
	if (Slot == INDEX_NONE)
	{
		Slot = 0;
		for (int32 Index = 1; Index < PoolSize; ++Index)
		{
			Slot = Model->Entries[Index].Row > Model->Entries[Slot].Row ? Index : Slot;
		}
	}

	FKillFeedEntry& Line = Model->Entries[Slot];
	const bool bFlip = !Line.bFlip;
	Line = Entry;
	Line.Row = 0;
	Line.bLeaving = false;
	Line.bFlip = bFlip;
	Age[Slot] = 0.f;
}

void UKillFeedSubsystem::Leave(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KillFeedSubsystem::Leave);

	Model->Entries[Index].bLeaving = true;
	Age[Index] = 0.f;
}
```

Call it wherever the game announces an elimination, usually a multicast on the game state:

```cpp
FKillFeedEntry Entry;
Entry.Killer = Killer ? Killer->GetPlayerName() : FString();
Entry.Victim = Victim->GetPlayerName();
Entry.KillerTeam = Killer && !IsOnMyTeam(Killer) ? 1 : 0;
Entry.VictimTeam = IsOnMyTeam(Victim) ? 0 : 1;
Entry.Weapon = WeaponData->FeedIcon;
Entry.WeaponName = WeaponData->DisplayName.ToString();
Entry.bHeadshot = bHeadshot;
Entry.bMine = Killer == LocalPlayerState || Victim == LocalPlayerState;
GetWorld()->GetSubsystem<UKillFeedSubsystem>()->Add(Entry);
```

`IsOnMyTeam`, `FeedIcon` and `DisplayName` stand for your game's own team check and weapon data.

## 5. Keep each line's clock

```cpp
void UKillFeedSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KillFeedSubsystem::Tick);

	if (!Model)
	{
		return;
	}

	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		FKillFeedEntry& Line = Model->Entries[Index];
		if (Line.Row < 0)
		{
			continue;
		}
		Age[Index] += DeltaTime;
		if (!Line.bLeaving && Age[Index] > Lifetime)
		{
			Leave(Index);
		}
		else if (Line.bLeaving && Age[Index] > LeaveTime)
		{
			Line.Row = -1;
		}
	}
}
```

A line that has finished sliding out gets row -1, which hides its slot until `Add` reuses it.

## When it goes wrong

- **Lines swap places or restart their slide when an old one goes:** something removed a row from `Entries`. Keep the array at `PoolSize` and free a slot with `Row = -1`.
- **A reused slot appears with no slide in:** `bFlip` was not toggled. The slide restarts only when that class changes.
- **New lines appear at the top but the others jump down instead of moving:** that is the reduced-motion setting, which the recipe answers by dropping the movement. Otherwise check that the rows change by class (`kill-feed-r0` to `kill-feed-r5`). A transition only runs when a class changes, so a position written with `data-style-transform` would jump.
- **A line vanishes partway through sliding out:** `LeaveTime` is shorter than the recipe's `feed-out` animation, and the slot was hidden before the slide finished.
- **The feed overlaps the edge of a TV picture:** `.kill-feed`'s `right: 96dp; top: 54dp` is the 5% safe area at 1080p. Keep it inside the safe area on other sizes too.

## Tune it

- **How long a line stays:** `Lifetime`.
- **How many lines show:** `MaxRows`, with a `.kill-feed-r` rule per row and a `data-class-kill-feed-r` line for each in the markup, and `.kill-feed`'s height.
- **Team colours:** `.kill-feed-name` and `.kill-feed-name.kill-feed-enemy`. Position tells killer from victim, and the colour only adds the team.
- **The player's own lines:** `.kill-feed-entry.kill-feed-mine`.
- **Slide timing:** `feed-in` and `feed-out`. A changed `feed-in` duration also goes on `.kill-feed-entry.kill-feed-flip`, a millisecond longer. Keep `LeaveTime` longer than `feed-out`.
- **Icons from your own art:** replace the `.kill-feed-weapon` path with `<img data-attr-sprite="e.Weapon"/>` and put sprite names in `Weapon`. See [images](../images.md).
- **More markers:** copy the `.kill-feed-headshot` path with its own `data-if` for each, such as a kill through a wall.

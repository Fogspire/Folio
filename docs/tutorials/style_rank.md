# A style rank meter

A letter grade from D to SSS that climbs while the player varies their attacks and falls when they repeat themselves or get hit, as in character action games. A bar under the letter fills toward the next rank and drains between hits. A new rank slams in over a burst of the old one, and a lost rank knocks the old letter off and shakes the new one.

![The seven ranks side by side: D grey, C blue, B green, A yellow, then S, SS and SSS glowing orange, red and pink, each with its meter partly full](images/style_rank.png)

The markup is the `style_rank.rml` recipe, with a mock in `UI/mock/style_rank.json`. Open it in Studio from **Library > Recipes**. Your game supplies the scoring.

---

## 1. Put the meter in your HUD

Copy `rcss/recipes/style_rank.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `.style-rank` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `Rank` | int | 0 to 7: none, D, C, B, A, S, SS, SSS. 0 hides the meter |
| `Letter` | string | The current rank's letter |
| `PrevLetter` | string | The rank it left, which bursts or falls away |
| `Meter` | float | 0 to 1, how far toward the next rank |
| `Change` | string | `up` or `down`, which picks the animation |
| `bFlip` | bool | Toggled on every rank change, which restarts the animation |

Each rank's colour, size and glow are classes `.style-rank-r1` to `.style-rank-r7` in the recipe. Your code only says which rank it is.

## 2. The scoring rules

Style is one number of points. Each rank needs a number of points to fill, and the rank is wherever the total lands. Three rules move it:

- **Variety:** a hit scores its full points the first time. Each use of the same move among the last eight halves it, and a move used three times already costs points instead.
- **Decay:** after a second without landing a hit, points drain, faster at higher ranks.
- **Hit penalty:** taking damage drops two ranks and leaves the meter half full.

A tickable world subsystem holds the rules and the document, so an attack reports a hit with one call.

```cpp
// StyleRank.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "StyleRank.generated.h"

class UFolioWidget;

UCLASS()
class UStyleRankViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) int32 Rank = 0;
	UPROPERTY(BlueprintReadOnly) FString Letter;
	UPROPERTY(BlueprintReadOnly) FString PrevLetter;
	UPROPERTY(BlueprintReadOnly) float Meter = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Change;
	UPROPERTY(BlueprintReadOnly) bool bFlip = false;
};

UCLASS()
class UStyleRankSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** A landed attack. Move names the attack, so repeats of it score less. */
	void AddHit(FName Move, float Points);

	/** The player took damage: two ranks down. */
	void TakeHit();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UStyleRankSubsystem, STATGROUP_Tickables); }

private:
	void SetStyle(float NewStyle);

	static constexpr int32 HistorySize = 8;

	UPROPERTY() TObjectPtr<UStyleRankViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	TArray<FName> History;
	int32 HistoryNext = 0;
	float Style = 0.f;
	float SinceHit = 100.f;
};
```

```cpp
// StyleRank.cpp
#include "StyleRank.h"

#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace StyleRank
{
	constexpr int32 NumRanks = 7;
	const TCHAR* Letters[NumRanks + 1] = { TEXT(""), TEXT("D"), TEXT("C"), TEXT("B"), TEXT("A"), TEXT("S"), TEXT("SS"), TEXT("SSS") };

	/** Points to fill each rank, D first. */
	constexpr float Size[NumRanks] = { 100.f, 150.f, 200.f, 250.f, 300.f, 350.f, 400.f };

	/** Points drained per second at each rank, once the grace period is over. */
	constexpr float Drain[NumRanks] = { 15.f, 25.f, 35.f, 50.f, 70.f, 90.f, 120.f };

	constexpr float Grace = 1.f;

	/** Points at which a rank (1 to 7) starts. */
	float Start(int32 Rank)
	{
		float Points = 0.f;
		for (int32 Index = 1; Index < Rank; ++Index)
		{
			Points += Size[Index - 1];
		}
		return Points;
	}

	int32 RankOf(float Points)
	{
		if (Points <= 0.f)
		{
			return 0;
		}
		int32 Rank = 1;
		while (Rank < NumRanks && Points >= Start(Rank + 1))
		{
			++Rank;
		}
		return Rank;
	}
}

bool UStyleRankSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && !IsRunningDedicatedServer();
}

void UStyleRankSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::OnWorldBeginPlay);

	Super::OnWorldBeginPlay(InWorld);

	Model = NewObject<UStyleRankViewModel>(this);
	History.Init(NAME_None, HistorySize);

	Document = NewObject<UFolioWidget>(this);
	Document->DocumentPath = FString(TEXT("UI/hud/style_rank.rml"));
	Document->bInteractive = false;
	Document->BindViewModel(TEXT("style_rank"), Model);

	SlateWidget = Document->TakeWidget();
	InWorld.GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 5);
}

void UStyleRankSubsystem::Deinitialize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::Deinitialize);

	if (SlateWidget && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::Deinitialize();
}

void UStyleRankSubsystem::AddHit(FName Move, float Points)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::AddHit);

	int32 Repeats = 0;
	for (const FName& Recent : History)
	{
		Repeats += Recent == Move ? 1 : 0;
	}
	History[HistoryNext] = Move;
	HistoryNext = (HistoryNext + 1) % HistorySize;
	SinceHit = 0.f;

	const float Earned = Repeats < 3 ? Points * FMath::Pow(0.5f, Repeats) : -Points * 0.5f;
	SetStyle(Style + Earned);
}

void UStyleRankSubsystem::TakeHit()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::TakeHit);

	const int32 Target = StyleRank::RankOf(Style) - 2;
	SetStyle(Target <= 0 ? 0.f : StyleRank::Start(Target) + StyleRank::Size[Target - 1] * 0.5f);
}

void UStyleRankSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::Tick);

	SinceHit += DeltaTime;
	if (Style > 0.f && SinceHit > StyleRank::Grace)
	{
		SetStyle(Style - StyleRank::Drain[StyleRank::RankOf(Style) - 1] * DeltaTime);
	}
}

void UStyleRankSubsystem::SetStyle(float NewStyle)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StyleRankSubsystem::SetStyle);

	using namespace StyleRank;

	Style = FMath::Clamp(NewStyle, 0.f, Start(NumRanks) + Size[NumRanks - 1]);
	const int32 Rank = RankOf(Style);
	if (Rank != Model->Rank)
	{
		Model->Change = Rank > Model->Rank ? TEXT("up") : TEXT("down");
		Model->PrevLetter = Model->Letter;
		Model->Letter = Letters[Rank];
		Model->Rank = Rank;
		Model->bFlip = !Model->bFlip;
	}
	Model->Meter = Rank == 0 ? 0.f : (Style - Start(Rank)) / Size[Rank - 1];
}
```

`BlueprintReadOnly` is what makes a property visible to the markup. With `bInteractive = false` the layer never takes focus. See [a HUD is not a screen](../hosting.md#a-hud-is-not-a-screen).

## 3. Report hits

Call it where an attack connects and where the player takes damage:

```cpp
if (UStyleRankSubsystem* StyleRank = GetWorld()->GetSubsystem<UStyleRankSubsystem>())
{
	StyleRank->AddHit(Attack->MoveName, Attack->StylePoints);
}
```

Give each move its own name. A light combo's three swings can share one, so mashing the same string counts as a repeat.

## When it goes wrong

- **The letter changes but nothing animates:** `bFlip` was not toggled. The animation restarts only when that class changes.
- **The ghost letter is blank on a rank change:** `PrevLetter` was set after `Letter`. Copy the old letter first.
- **The rank never drops:** the drain runs only after `Grace` seconds without a hit, so a stream of weak repeated hits holds it up. Repeats of three or more already cost points; lower that threshold if it is still too easy.
- **Nothing moves under reduced motion:** that is the recipe answering the setting. The letter swaps in place.

## Tune it

- **How fast ranks fill:** `Size` in the `.cpp`. Larger top ranks make SSS rarer.
- **How fast it drains:** `Drain` and `Grace`.
- **How harsh repeats are:** the `0.5f` halving, the `3` threshold and `HistorySize`.
- **The hit penalty:** `- 2` in `TakeHit`, and the `0.5f` it leaves in the meter.
- **Each rank's look:** `.style-rank-r1` to `.style-rank-r7` in the recipe set colour, size and `font-effect`. Change the letters themselves in `Letters`.
- **Where it sits:** `right` and `top` on `.style-rank`.
- **The rank-up slam and the shake:** `rank-slam` and `rank-shake`. A changed duration goes on the `.style-rank-flip` rule as well, a millisecond longer.

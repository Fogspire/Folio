# A results screen

An end-of-level results screen. The stats slide in one at a time, then up to three stars stamp down, then a "New best" badge pops beside the score. Continue is focused from the start. A pad player presses confirm once to skip the reveal and again to continue.

![A results card titled Stage Clear with five stats, a new-best badge on the score, two gold stars and one empty, and Retry and Continue buttons](images/results_screen.png)

The markup is the `results_screen.rml` recipe, with a mock in `UI/mock/results.json`. Open it in Studio from **Library > Recipes**. Your game supplies the stats and paces the reveal.

---

## 1. Start from the recipe

Copy `rcss/recipes/results_screen.rml` into your `UI/screens/`.

The model it binds:

| Name | Type | |
|---|---|---|
| `Title` | string | The level's name |
| `Stats` | array | One row per stat, in reveal order |
| `Stars` | int | 0 to 3 earned |
| `bNewBest` | bool | The score beat the saved best |
| `Step` | int | Beats revealed so far: one per stat, then one per star, then the badge |
| `bDone` | bool | The reveal is over. The buttons show and the skip prompt goes |
| `bSkipped` | bool | The player skipped. Everything lands at once |

Each row of `Stats`:

| Name | Type | |
|---|---|---|
| `Label` | string | `Time`, `Enemies`, `Score` |
| `Value` | string | As drawn: `04:12.33`, `48 / 52`, `128,400` |
| `bTotal` | bool | The headline row, drawn larger, with the badge beside its value |

The commands are `Continue()` and `Retry()`.

## 2. The view model

The game counts `Step` up on a timer and can play a sound on each beat. The timer is an `FTSTicker`, which keeps running while the game is paused.

```cpp
// ResultsViewModel.h
#pragma once

#include "Containers/Ticker.h"
#include "ResultsViewModel.generated.h"

USTRUCT(BlueprintType)
struct FResultStat
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Label;
	UPROPERTY(BlueprintReadOnly) FString Value;
	UPROPERTY(BlueprintReadOnly) bool bTotal = false;
};

UCLASS()
class UResultsViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) FString Title;
	UPROPERTY(BlueprintReadOnly) TArray<FResultStat> Stats;
	UPROPERTY(BlueprintReadOnly) int32 Stars = 0;
	UPROPERTY(BlueprintReadOnly) bool bNewBest = false;
	UPROPERTY(BlueprintReadOnly) int32 Step = 0;
	UPROPERTY(BlueprintReadOnly) bool bDone = false;
	UPROPERTY(BlueprintReadOnly) bool bSkipped = false;

	/** While the reveal runs, both skip it instead. */
	UFUNCTION(BlueprintCallable) void Continue();
	UFUNCTION(BlueprintCallable) void Retry();

	void StartReveal();
	virtual void BeginDestroy() override;

	FSimpleDelegate OnContinue;
	FSimpleDelegate OnRetry;

	/** Called on each beat, for a sound. Step says which. */
	FSimpleDelegate OnBeat;

private:
	bool TickReveal(float DeltaTime);
	void Skip();
	int32 Beats() const { return Stats.Num() + 3 + (bNewBest ? 1 : 0); }

	static constexpr float BeatTime = 0.35f;
	static constexpr float FirstBeat = 0.4f;

	FTSTicker::FDelegateHandle Ticker;
	float Clock = 0.f;
};
```

```cpp
// ResultsViewModel.cpp
#include "ResultsViewModel.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

void UResultsViewModel::StartReveal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResultsViewModel::StartReveal);

	Step = 0;
	bDone = false;
	bSkipped = false;
	Clock = BeatTime - FirstBeat;
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UResultsViewModel::TickReveal));
}

bool UResultsViewModel::TickReveal(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResultsViewModel::TickReveal);

	Clock += DeltaTime;
	while (Clock >= BeatTime && Step < Beats())
	{
		Clock -= BeatTime;
		++Step;
		OnBeat.ExecuteIfBound();
	}

	bDone = Step >= Beats();
	if (bDone)
	{
		Ticker.Reset();
	}
	return !bDone;
}

void UResultsViewModel::Skip()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResultsViewModel::Skip);

	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Ticker.Reset();
	Step = Beats();
	bSkipped = true;
	bDone = true;
}

void UResultsViewModel::Continue()
{
	if (!bDone)
	{
		Skip();
		return;
	}
	OnContinue.ExecuteIfBound();
}

void UResultsViewModel::Retry()
{
	if (!bDone)
	{
		Skip();
		return;
	}
	OnRetry.ExecuteIfBound();
}

void UResultsViewModel::BeginDestroy()
{
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Super::BeginDestroy();
}
```

The badge beat is counted only when there is a badge, so a screen without one does not pause before the buttons.

## 3. Show it

Fill the model, bind it, then load the document and give it focus. Format each `Value` with `FText` first, which groups digits for the player's language.

```cpp
Results = NewObject<UResultsViewModel>(this);
Results->Title = LevelName.ToString();
auto AddStat = [&](const FText& Label, const FText& Value, bool bTotal)
{
	FResultStat& Stat = Results->Stats.AddDefaulted_GetRef();
	Stat.Label = Label.ToString();
	Stat.Value = Value.ToString();
	Stat.bTotal = bTotal;
};
AddStat(NSLOCTEXT("Results", "Time", "Time"), FText::AsTimespan(FTimespan::FromSeconds(Run.Time)), false);
AddStat(NSLOCTEXT("Results", "Enemies", "Enemies"), FText::Format(NSLOCTEXT("Results", "OfTotal", "{0} / {1}"), Run.Kills, Run.Enemies), false);
AddStat(NSLOCTEXT("Results", "Score", "Score"), FText::AsNumber(Run.Score), true);
Results->Stars = Run.Stars;
Results->bNewBest = Run.Score > SavedBest;
Results->OnContinue.BindUObject(this, &AMyGameMode::LoadNextLevel);
Results->OnRetry.BindUObject(this, &AMyGameMode::RestartLevel);

Document->BindViewModel(TEXT("results"), Results);
Document->LoadDocument(TEXT("UI/screens/results_screen.rml"));
Document->TakeFocus();
Results->StartReveal();
```

`Document` is a `UFolioWidget` in your results widget. `Run` stands for your level's own record of the run.

## When it goes wrong

- **Confirm does nothing on a pad but works on the keyboard:** something else took focus. With CommonUI, return the document from `GetDesiredFocusTarget()`. See [focus](../hosting.md#focus).
- **Everything appears at once without animating:** `bSkipped` is still true from the last level. `StartReveal` clears it.
- **Rows never appear:** `Step` is not counting. Check that `StartReveal` ran and the ticker was added.
- **The first press continues instead of skipping:** `bDone` was set before the reveal finished. Only `TickReveal` and `Skip` set it.

## Tune it

- **Pace:** `BeatTime` and `FirstBeat`.
- **Stars instead of a grade:** the three `<path class="results-screen-star">` elements. To show a letter grade, swap them for one large `<span>` with the same `results-screen-in` class and `star-stamp` animation.
- **The stamp:** `star-stamp` and `badge-pop` in the recipe.
- **A value that counts up as it arrives:** count `Value` toward its final number in `TickReveal` for the row at `Step - 1`, as the [score counter](score_combo.md) does.
- **The skip prompt:** the `.results-screen-skip` block shows a drawn A or ENTER. Swap it for your game's glyphs; see [input prompts](../input_prompts.md).
- **The tilt:** `rotateY(-6deg)` on `.results-screen`.

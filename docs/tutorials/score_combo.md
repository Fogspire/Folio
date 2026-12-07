# An arcade score and combo counter

A score that counts up to its new value instead of jumping, with each hit's points popping beside it. The combo count under it punches on each hit and the multiplier punches when it climbs. A bar empties as the combo runs out of time and blinks red near the end. When the combo breaks, the count greys out and drops while "Break" stamps over it.

![A score of 1,284,350 with +12,400 beside it, and a combo of 47 at a x4 multiplier with its timer bar half empty](images/score_combo.png)

The markup is the `score_combo.rml` recipe, with a mock in `UI/mock/score_combo.json`. Open it in Studio from **Library > Recipes**. Your game supplies the points.

---

## 1. Put it in your HUD

Copy `rcss/recipes/score_combo.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `.score-combo` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `ScoreText` | string | The score as drawn this frame, counting toward the real one |
| `GainText` | string | The last hit's points, `+12,400` |
| `bGainFlip` | bool | Toggled on each hit, which pops `GainText` again |
| `Combo` | int | Hits in the current combo |
| `Multiplier` | int | The score multiplier, 1 and up |
| `bMultFlip` | bool | Toggled when the multiplier climbs, which punches it |
| `bHitFlip` | bool | Toggled on each hit, which punches the count |
| `Decay` | float | 1 to 0, the time left before the combo breaks. Under 0.3 the bar turns red |
| `State` | string | `idle`, `live` or `broken` |

The punches and the break are keyframes in the recipe. Your code flips the booleans and sets `State`.

## 2. The rules

A hit adds one to the combo and restarts a 2.5 s window. The multiplier goes up by one for each 10 hits, to a maximum of 8, and a hit scores its points times the multiplier. When the window runs out, or the player takes damage, the combo breaks and the multiplier goes back to 1. The break plays for a second, then the counter hides.

```cpp
// ScoreCombo.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "ScoreCombo.generated.h"

class UFolioWidget;

UCLASS()
class UScoreComboViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) FString ScoreText = TEXT("0");
	UPROPERTY(BlueprintReadOnly) FString GainText;
	UPROPERTY(BlueprintReadOnly) bool bGainFlip = false;
	UPROPERTY(BlueprintReadOnly) int32 Combo = 0;
	UPROPERTY(BlueprintReadOnly) int32 Multiplier = 1;
	UPROPERTY(BlueprintReadOnly) bool bMultFlip = false;
	UPROPERTY(BlueprintReadOnly) bool bHitFlip = false;
	UPROPERTY(BlueprintReadOnly) float Decay = 0.f;
	UPROPERTY(BlueprintReadOnly) FString State = TEXT("idle");
};

UCLASS()
class UScoreComboSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void AddHit(int32 Points);

	/** Ends the combo now, as taking damage does. */
	void Break();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UScoreComboSubsystem, STATGROUP_Tickables); }

private:
	static constexpr float Window = 2.5f;
	static constexpr int32 HitsPerStep = 10;
	static constexpr int32 MaxMultiplier = 8;

	/** Longer than the recipe's break animation, 1 s. */
	static constexpr float BreakTime = 1.f;

	UPROPERTY() TObjectPtr<UScoreComboViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	int64 Score = 0;
	double Shown = 0.0;
	int32 Combo = 0;
	float Left = 0.f;
	float BreakAge = 0.f;
};
```

Host the document in `OnWorldBeginPlay` and remove it in `Deinitialize` as the [damage numbers](damage_numbers.md#3-host-the-document) do, with the path `UI/hud/score_combo.rml` and the model name `score_combo`.

## 3. Count the hits

```cpp
void UScoreComboSubsystem::AddHit(int32 Points)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ScoreComboSubsystem::AddHit);

	++Combo;
	Left = Window;

	const int32 Multiplier = FMath::Min(1 + Combo / HitsPerStep, MaxMultiplier);
	if (Multiplier != Model->Multiplier)
	{
		Model->Multiplier = Multiplier;
		Model->bMultFlip = !Model->bMultFlip;
	}

	const int64 Gain = int64(Points) * Multiplier;
	Score += Gain;

	Model->GainText = TEXT("+") + FText::AsNumber(Gain).ToString();
	Model->bGainFlip = !Model->bGainFlip;
	Model->Combo = Combo;
	Model->bHitFlip = !Model->bHitFlip;
	Model->Decay = 1.f;
	Model->State = TEXT("live");
}

void UScoreComboSubsystem::Break()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ScoreComboSubsystem::Break);

	if (Combo == 0)
	{
		return;
	}

	// Model->Combo keeps the old count, so the break animates the number the player lost.
	Combo = 0;
	BreakAge = 0.f;
	Model->Decay = 0.f;
	Model->State = TEXT("broken");
}
```

## 4. Count the score up and run the clock

```cpp
void UScoreComboSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ScoreComboSubsystem::Tick);

	if (!Model)
	{
		return;
	}

	// Closes an eighth of the gap each 1/60 s, so a big gain rolls quickly and a small one ticks.
	if (Shown < Score)
	{
		Shown = FMath::Min<double>(Score, Shown + FMath::Max((Score - Shown) * 8.0 * DeltaTime, 60.0 * DeltaTime));
		Model->ScoreText = FText::AsNumber(int64(Shown)).ToString();
	}

	if (Combo > 0)
	{
		Left -= DeltaTime;
		Model->Decay = FMath::Max(Left / Window, 0.f);
		if (Left <= 0.f)
		{
			Break();
		}
	}
	else if (Model->State == TEXT("broken"))
	{
		BreakAge += DeltaTime;
		if (BreakAge > BreakTime)
		{
			Model->State = TEXT("idle");
			Model->Multiplier = 1;
		}
	}
}
```

Call it where damage is dealt and taken:

```cpp
UScoreComboSubsystem* Combo = GetWorld()->GetSubsystem<UScoreComboSubsystem>();
Combo->AddHit(Enemy->ScoreValue);   // on a hit
Combo->Break();                     // when the player is hurt
```

## When it goes wrong

- **The count changes but does not punch:** `bHitFlip` was not toggled. The animation restarts only when that class changes.
- **The whole score jitters sideways while counting:** it is not right-aligned. With the right edge fixed, only the left edge moves as digits change width.
- **The break shows 0 instead of the lost combo:** `Model->Combo` was reset in `Break`. Keep it until the next hit.
- **The counter never hides after a break:** `State` never returns to `idle`. Check `BreakTime` runs in `Tick`.
- **Nothing punches under reduced motion:** that is the recipe answering the setting. The values still change.

## Tune it

- **Combo window:** `Window`. Shrink it as the multiplier climbs for a harder game.
- **Multiplier steps:** `HitsPerStep` and `MaxMultiplier`.
- **Count-up speed:** the `8.0` and `60.0` in `Tick`. Set `Shown = Score` to jump instead.
- **When the bar warns:** `Decay &lt; 0.3` on `.score-combo-counter` in the recipe, and the red in `.score-combo-low .score-combo-decay-fill`.
- **Punch strength:** the first keyframe of `count-punch` and `mult-punch`. A changed duration goes on the `.score-combo-hit` or `.score-combo-mult-up` rule too, a millisecond longer.
- **The break word:** `combo_break` in the recipe, and `break-stamp` for its timing.

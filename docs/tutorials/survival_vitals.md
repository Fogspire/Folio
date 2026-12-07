# Survival vitals

Small ring meters for a survival game's vitals. A meter appears when its value changes or runs low, and fades out once it has been steady for a few seconds. A low meter turns red and pulses, and temperature turns blue when cold and orange when hot.

![Hunger in white, thirst low in red with a halo, and temperature cold in blue. Rest is steady and hidden](images/survival_vitals.png)

The markup is the `survival_vitals.rml` recipe, with a mock in `UI/mock/survival_vitals.json`. Open it in Studio from **Library > Recipes**. Your game supplies the values and decides when each meter shows.

---

## 1. Put the meters in your HUD

Copy `rcss/recipes/survival_vitals.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, with the meters in the bottom-left corner inside the safe area. A hidden meter leaves a gap, so a vital never moves to another spot.

The model it binds:

| Name | Type | |
|---|---|---|
| `Vitals` | array | One row per meter, always the same length and order |

Each row of `Vitals`:

| Name | Type | |
|---|---|---|
| `Name` | string | Read aloud: `Hunger` |
| `Kind` | string | The icon: `hunger`, `thirst`, `temperature` or `rest` |
| `Value` | float | 0 to 1, how full the ring is |
| `Tone` | string | `ok`, `low`, `cold` or `hot` |
| `bShown` | bool | On screen |

The fading, the pop and the pulse are in the recipe. Your code decides `Tone` and `bShown`.

## 2. The view model

```cpp
// SurvivalVitals.h
#pragma once

#include "UObject/Object.h"
#include "SurvivalVitals.generated.h"

USTRUCT(BlueprintType)
struct FVitalMeter
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vitals") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Vitals") FString Kind;
	UPROPERTY(BlueprintReadOnly, Category = "Vitals") float Value = 1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Vitals") FString Tone = TEXT("ok");
	UPROPERTY(BlueprintReadOnly, Category = "Vitals") bool bShown = false;

	float Previous = 1.f;
	float ShownFor = 0.f;
};

UCLASS()
class USurvivalVitals : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Vitals") TArray<FVitalMeter> Vitals;

	/** Writes one meter's value and tone. Call it every frame or whenever the value moves. */
	void Set(int32 Index, float Value, const TCHAR* Tone);

	/** Shows meters that changed or are not "ok", and hides the rest once they have been steady for HoldTime. */
	void Tick(float DeltaTime);

	/** Seconds a meter stays up after its last change. */
	float HoldTime = 3.f;
};
```

```cpp
void USurvivalVitals::Set(int32 Index, float Value, const TCHAR* Tone)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SurvivalVitals::Set);

	FVitalMeter& Meter = Vitals[Index];
	Meter.Value = FMath::Clamp(Value, 0.f, 1.f);
	Meter.Tone = Tone;
}

void USurvivalVitals::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SurvivalVitals::Tick);

	for (FVitalMeter& Meter : Vitals)
	{
		// A slow drain moves a little every frame, so only a step of 1% counts as a change.
		if (FMath::Abs(Meter.Value - Meter.Previous) >= 0.01f)
		{
			Meter.Previous = Meter.Value;
			Meter.ShownFor = 0.f;
		}
		Meter.ShownFor += DeltaTime;
		Meter.bShown = Meter.ShownFor < HoldTime || Meter.Tone != TEXT("ok");
	}
}
```

## 3. Host the document and feed it

Create the widget as in [floating damage numbers](damage_numbers.md#3-host-the-document). Bind the model with the four rows in place, then load the document. The recipe's head declares `folio-interactive` false, so the layer never takes focus:

```cpp
Vitals = NewObject<USurvivalVitals>(this);
Vitals->Vitals.SetNum(4);
Vitals->Vitals[0].Name = TEXT("Hunger");      Vitals->Vitals[0].Kind = TEXT("hunger");
Vitals->Vitals[1].Name = TEXT("Thirst");      Vitals->Vitals[1].Kind = TEXT("thirst");
Vitals->Vitals[2].Name = TEXT("Temperature"); Vitals->Vitals[2].Kind = TEXT("temperature");
Vitals->Vitals[3].Name = TEXT("Rest");        Vitals->Vitals[3].Kind = TEXT("rest");

Document->BindViewModel(TEXT("survival_vitals"), Vitals);
Document->LoadDocument(TEXT("UI/hud/survival_vitals.rml"));
```

Each frame, from wherever your survival stats live:

```cpp
void USurvivalComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SurvivalComponent::TickComponent);

	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	auto LowOrOk = [](float Value) { return Value < 0.25f ? TEXT("low") : TEXT("ok"); };
	const float Warmth = BodyHeat / MaxBodyHeat;

	Vitals->Set(0, Food / MaxFood, LowOrOk(Food / MaxFood));
	Vitals->Set(1, Water / MaxWater, LowOrOk(Water / MaxWater));
	Vitals->Set(2, Warmth, Warmth < 0.35f ? TEXT("cold") : Warmth > 0.65f ? TEXT("hot") : TEXT("ok"));
	Vitals->Set(3, Rest / MaxRest, LowOrOk(Rest / MaxRest));
	Vitals->Tick(DeltaTime);
}
```

`Food`, `Water`, `BodyHeat` and `Rest` stand in for your own stats.

## When it goes wrong

- **A meter never hides:** its `Tone` is not `ok`, or its value moves by 1% or more within `HoldTime`. Raise the threshold in `Tick`, or compare against a value rounded to the ring's resolution.
- **A meter flickers on and off:** it is crossing a tone boundary back and forth. Give each boundary a little hysteresis, such as low below 0.25 and ok again above 0.3.
- **Meters swap places:** the array changed order. Keep `Vitals` the same length and order, and hide a meter with `bShown`.
- **A meter is missing in Studio after editing the mock:** its row has `bShown` false, and a hidden meter draws nothing.
- **The pulse is still under reduced motion:** that is the recipe answering the setting. Under it a low meter is red with a halo, but it does not pulse or pop.

## Tune it

- **How long a meter stays up:** `HoldTime`.
- **Colours:** the `.survival-vitals-shown.survival-vitals-low` rule and its neighbours. Each tone colours the fill and the icon together.
- **The pulse:** `vital-throb` on `.survival-vitals-halo`. It runs under twice a second, well inside the flashing limit.
- **Position:** `left` and `bottom` on `.survival-vitals`. At 5% or more the meters are inside the safe area.
- **Size:** the meter's parts are sized to each other. Change `.survival-vitals-meter` and the parts inside it together, and the `28, 28, 25` centre and radius in both `arc` expressions.
- **More vitals:** add a row and a `<path class="survival-vitals-icon">` with its own `data-if="v.Kind == '...'"`. The icons are lines drawn in a 24 by 24 view box.
- **Always on:** set `bShown` true for any meter a player has pinned in your HUD options.

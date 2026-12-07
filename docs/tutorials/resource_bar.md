# A strategy resource bar

A bar along the top of a strategy HUD with each resource's icon, amount and income per minute. A change floats its delta off the amount, and a resource the player is short of turns red and pulses.

![Gold, wood, stone, food and supply, with a +50 drifting off the gold, wood short and pulsing red with a warning triangle, food on negative upkeep and supply at 38 of 40](images/resource_bar.png)

The markup is the `resource_bar.rml` recipe, with a mock in `UI/mock/resources.json`. Open it in Studio from **Library > Recipes**. Your game supplies the numbers.

---

## 1. Put the bar in your HUD

Copy `rcss/recipes/resource_bar.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, with the bar in the top-left corner.

The model it binds:

| Name | Type | |
|---|---|---|
| `Resources` | array | One row per resource, in the order shown. Its length never changes |

Each row of `Resources`:

| Name | Type | |
|---|---|---|
| `Name` | text | Read aloud: `Gold` |
| `Icon` | string | `gold`, `wood`, `stone`, `food` or `supply` |
| `Amount` | int | |
| `Cap` | int | 0 for none. Above 0 shows `Amount / Cap` instead of an income |
| `Income` | int | Per minute. Negative is upkeep, drawn red |
| `Delta` | string | The last change, signed: `+50`, `-150` |
| `bGain` | bool | The delta is a gain: green. Otherwise red |
| `bFlip` | bool | Toggled on each change, which restarts the delta's animation |
| `bShort` | bool | Not enough for what the player wants, or at the cap |

Each resource has one delta, so a new change replaces the one still floating.

## 2. The view model

```cpp
USTRUCT(BlueprintType)
struct FResourceRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) int32 Amount = 0;
	UPROPERTY(BlueprintReadOnly) int32 Cap = 0;
	UPROPERTY(BlueprintReadOnly) int32 Income = 0;
	UPROPERTY(BlueprintReadOnly) FString Delta;
	UPROPERTY(BlueprintReadOnly) bool bGain = true;
	UPROPERTY(BlueprintReadOnly) bool bFlip = false;
	UPROPERTY(BlueprintReadOnly) bool bShort = false;
};

UCLASS()
class UResourceBarViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FResourceRow> Resources;

	/** Writes a new amount, and floats the difference if there is one. */
	void SetAmount(int32 Index, int32 Amount);

	/** Turns the resource red for a few seconds, when the player tried to spend more than they have. */
	void WarnShort(int32 Index, float Seconds = 3.f);

	void Tick(float DeltaTime);

private:
	TArray<float> ShortTime;
};
```

Fill `Resources` before binding, one row per resource, and host the document the way [floating damage numbers](damage_numbers.md#3-host-the-document) does, binding this model as `resources`.

## 3. Feed it

```cpp
void UResourceBarViewModel::SetAmount(int32 Index, int32 Amount)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResourceBarViewModel::SetAmount);

	FResourceRow& Row = Resources[Index];
	const int32 Change = Amount - Row.Amount;
	Row.Amount = Amount;
	if (Change == 0)
	{
		return;
	}

	Row.Delta = FString::Printf(TEXT("%+d"), Change);
	Row.bGain = Change > 0;
	Row.bFlip = !Row.bFlip;
}

void UResourceBarViewModel::WarnShort(int32 Index, float Seconds)
{
	ShortTime.SetNumZeroed(Resources.Num());
	ShortTime[Index] = Seconds;
}

void UResourceBarViewModel::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResourceBarViewModel::Tick);

	ShortTime.SetNumZeroed(Resources.Num());
	for (int32 Index = 0; Index < Resources.Num(); ++Index)
	{
		FResourceRow& Row = Resources[Index];
		ShortTime[Index] = FMath::Max(0.f, ShortTime[Index] - DeltaTime);
		Row.bShort = ShortTime[Index] > 0.f || (Row.Cap > 0 && Row.Amount >= Row.Cap);
	}
}
```

Call `SetAmount` whenever the economy changes a stockpile, `WarnShort` when a build or a purchase is refused for that resource, and `Tick` from whatever owns the model. Set `Income` from your economy's rate per second, times 60.

## When it goes wrong

- **A delta shows once and never again:** `bFlip` was not toggled. The animation restarts only when that class changes.
- **The deltas never stop:** income arrives in small ticks and each one floats. Float only spending and lumps, and add the trickle to `Income` instead.
- **A resource stays red:** `bShort` is still set. A refused purchase should warn for a few seconds, then clear.
- **Deltas jump to another resource:** the array changed length or order. Keep one row per resource, always in the same place.
- **Supply never shows red at the cap:** `Cap` is 0 on that row, so the bar treats it as an ordinary resource.

## Tune it

- **Which resources:** rows in `Resources`. A new icon is a `<path>` with `data-if="r.Icon == 'name'"` in the `.resource-bar-icon`. Its `viewbox` is 24 units across.
- **Delta speed and distance:** `res-delta`. A changed duration goes on `.resource-bar-delta.resource-bar-flip` too, a millisecond longer, and on the reduced-motion rules.
- **The warning:** `res-short` pulses a red plate behind the resource. Under reduced motion the plate is tinted without the pulse.
- **Colours:** `.resource-bar-gold` to `.resource-bar-supply` for the icons, `.resource-bar-income.resource-bar-upkeep` for negative income, `.resource-bar-delta` and `.resource-bar-delta.resource-bar-spend` for the deltas, and their brighter values in the `high-contrast` block.
- **Width:** `min-width` on `.resource-bar-item`. It stops the bar shifting as amounts change.

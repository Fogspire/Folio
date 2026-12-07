# A race HUD

Position, lap counter, lap time and best lap for a racing game. At each split the delta against the best lap flashes, green with a minus when ahead and red with a plus when behind. Driving against the course raises a wrong-way warning.

![Third of eight top-left, final lap 3 of 3 with the lap time and best lap top-right, a green -0.412 split under them, and a red WRONG WAY banner with a U-turn arrow](images/race_hud.png)

The markup is the `race_hud.rml` recipe, with a mock in `UI/mock/race.json`. Open it in Studio from **Library > Recipes**. Your game supplies the race state and the formatted times.

---

## 1. Put it in your HUD

Copy `rcss/recipes/race_hud.rml` into your `UI/hud/`. It is a full-screen layer that takes no input.

The model it binds:

| Name | Type | |
|---|---|---|
| `Position`, `Racers` | int | Place in the race, 1 leading, out of how many |
| `Lap`, `Laps` | int | The lap being driven, out of how many. The last lap shows **FINAL LAP** |
| `LapTime` | string | This lap so far: `1:02.481` |
| `BestLap` | string | Empty hides the row, until a lap is finished |
| `Delta` | string | The last split against the best lap, signed: `-0.412` |
| `bAhead` | bool | The split is faster than the best: green. Otherwise red |
| `bDeltaShown` | bool | A split is up |
| `bDeltaFlip` | bool | Toggled at each split, which replays the flash |
| `bWrongWay` | bool | Driving against the course |

The split has a sign as well as a colour, so it reads without colour.

## 2. The view model

```cpp
UCLASS()
class URaceHudViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) int32 Position = 1;
	UPROPERTY(BlueprintReadOnly) int32 Racers = 1;
	UPROPERTY(BlueprintReadOnly) int32 Lap = 1;
	UPROPERTY(BlueprintReadOnly) int32 Laps = 3;
	UPROPERTY(BlueprintReadOnly) FString LapTime;
	UPROPERTY(BlueprintReadOnly) FString BestLap;
	UPROPERTY(BlueprintReadOnly) FString Delta;
	UPROPERTY(BlueprintReadOnly) bool bAhead = false;
	UPROPERTY(BlueprintReadOnly) bool bDeltaShown = false;
	UPROPERTY(BlueprintReadOnly) bool bDeltaFlip = false;
	UPROPERTY(BlueprintReadOnly) bool bWrongWay = false;
};
```

Host the document the way [floating damage numbers](damage_numbers.md#3-host-the-document) does, binding this model as `race`.

## 3. Feed it

Times are written as minutes, seconds and milliseconds:

```cpp
static FString FormatLapTime(float Seconds)
{
	const int32 Ms = FMath::RoundToInt(Seconds * 1000.f);
	return FString::Printf(TEXT("%d:%02d.%03d"), Ms / 60000, (Ms / 1000) % 60, Ms % 1000);
}
```

Each frame, update the lap clock, hide an old split and check the direction of travel. `Track` is the course's spline:

```cpp
void UMyHud::UpdateRace(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::UpdateRace);

	LapSeconds += DeltaTime;
	Race->LapTime = FormatLapTime(LapSeconds);

	SplitSeconds += DeltaTime;
	Race->bDeltaShown = SplitSeconds < 4.f;

	// Against the course for a whole second, so a spin or a reversal out of a wall does not trigger it.
	const FVector Ahead = Track->FindDirectionClosestToWorldLocation(Car->GetActorLocation(), ESplineCoordinateSpace::World);
	const bool bBackwards = FVector::DotProduct(Car->GetActorForwardVector(), Ahead) < -0.5f && Car->GetVelocity().Size() > 300.f;
	WrongWaySeconds = bBackwards ? WrongWaySeconds + DeltaTime : 0.f;
	Race->bWrongWay = WrongWaySeconds > 1.f;
}
```

At each checkpoint, compare with the same checkpoint on the best lap:

```cpp
void UMyHud::OnSplit(int32 Checkpoint)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::OnSplit);

	Splits.SetNum(FMath::Max(Splits.Num(), Checkpoint + 1));
	Splits[Checkpoint] = LapSeconds;
	if (!BestSplits.IsValidIndex(Checkpoint))
	{
		return;
	}

	const float Difference = LapSeconds - BestSplits[Checkpoint];
	Race->Delta = FString::Printf(TEXT("%+.3f"), Difference);
	Race->bAhead = Difference < 0.f;
	Race->bDeltaFlip = !Race->bDeltaFlip;
	SplitSeconds = 0.f;
}

void UMyHud::OnLapFinished()
{
	if (BestSplits.IsEmpty() || LapSeconds < BestSeconds)
	{
		BestSeconds = LapSeconds;
		BestSplits = Splits;
		Race->BestLap = FormatLapTime(BestSeconds);
	}
	Splits.Reset();
	LapSeconds = 0.f;
	Race->Lap = FMath::Min(Race->Lap + 1, Race->Laps);
}
```

Write `Position` from your race order whenever it changes. Call `OnLapFinished` at the line, and count the line itself as the last split so a lap ends with a delta. Start `SplitSeconds` high, so no split shows before the first one.

## When it goes wrong

- **The split shows once and never flashes again:** `bDeltaFlip` was not toggled. The flash restarts only when that class changes.
- **The split never appears on the first lap:** expected. There is no best lap to compare with until one is finished.
- **Wrong way flickers on corners:** the car's forward vector briefly points away from the spline. Raise the 1 second, or test the velocity's direction instead of the car's.
- **Wrong way never shows:** the spline runs the other way round the course. Flip the sign of `Ahead`.
- **Times jitter in width:** the font is not monospaced. The recipe sets Roboto Mono on `.race-hud-time` and `.race-hud-delta`.

## Tune it

- **How long a split stays:** the 4 seconds on `bDeltaShown`.
- **The flash:** `delta-ahead` and `delta-behind`. A changed duration goes on the `.race-hud-flip` rules too, a millisecond longer. The flash keeps the fill dark enough for white text.
- **The wrong-way pulse:** `wrong-way`, one cycle a second. `wrong-way-hc` is the darker pulse under high contrast. Under reduced motion the banner is a steady red.
- **Position:** add an ordinal suffix in the game if your language wants one, and write it into a string field instead of `Position`.
- **Layout:** `.race-hud-place` and `.race-hud-laps` are 5% from the edges, inside the safe area. The banner is at 22% from the top, clear of the car.

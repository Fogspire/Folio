# A racing speedometer and tachometer

A two-dial cluster for a racing game: a speedometer with the speed in figures at its centre, and a tachometer with a redline band, an arc that fills with the revs, and the gear in the middle. The gear flashes when it is time to shift up.

![A speedometer reading 187 km/h beside a tachometer at 7,900 r/min, its revs arc red past the redline band and the gear 4 boxed in red](images/speedometer.png)

The markup is the `speedometer.rml` recipe, with a mock in `UI/mock/speedometer.json`. Open it in Studio from **Library > Recipes**. Ticks and numbers are a [`<scale>`](../scale.md), and the needles, the band and the arcs are [`<path>`](../path.md) elements.

---

## 1. Put the cluster in your HUD

Copy `rcss/recipes/speedometer.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, with the cluster in the bottom-right corner.

The model it binds:

| Name | Type | |
|---|---|---|
| `Speed` | float | In the unit the dial shows, km/h here: 0 to 300 |
| `Rpm` | float | Engine speed in thousands: 0 to 9 |
| `Redline` | float | Where the red band starts, in thousands |
| `Gear` | string | `R`, `N`, `1`, `2` ... |
| `bShift` | bool | Time to shift up. The gear flashes |

The dial ranges are written in the markup. The speedometer reads 0 to 300 in its `<scale>` and its needle. The tachometer reads 0 to 9 in its `<scale>`, its needle, its revs arc and its band.

## 2. The view model

```cpp
UCLASS()
class USpeedometerViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) float Speed = 0.f;
	UPROPERTY(BlueprintReadOnly) float Rpm = 0.f;
	UPROPERTY(BlueprintReadOnly) float Redline = 7.5f;
	UPROPERTY(BlueprintReadOnly) FString Gear = TEXT("N");
	UPROPERTY(BlueprintReadOnly) bool bShift = false;
};
```

Host the document the way [floating damage numbers](damage_numbers.md#3-host-the-document) does, binding this model as `speedometer`. The `arc` and `wedge` transforms the dials use come with every model Folio creates.

## 3. Feed it from the vehicle

With Chaos Vehicles, each frame:

```cpp
void UMyHud::UpdateSpeedometer(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::UpdateSpeedometer);

	const UChaosWheeledVehicleMovementComponent* Movement = Vehicle ? Cast<UChaosWheeledVehicleMovementComponent>(Vehicle->GetVehicleMovementComponent()) : nullptr;
	if (!Movement || !Speedometer)
	{
		return;
	}

	// Forward speed is in cm/s. 0.036 turns it into km/h; 0.02237 would be mph.
	const float Kmh = FMath::Abs(Movement->GetForwardSpeed()) * 0.036f;
	const float Rpm = Movement->GetEngineRotationSpeed() / 1000.f;

	// A little smoothing, so the needles do not shake with the physics.
	Speedometer->Speed = FMath::FInterpTo(Speedometer->Speed, FMath::Clamp(Kmh, 0.f, 300.f), DeltaTime, 12.f);
	Speedometer->Rpm = FMath::FInterpTo(Speedometer->Rpm, FMath::Clamp(Rpm, 0.f, 9.f), DeltaTime, 12.f);
	Speedometer->Redline = Movement->GetEngineMaxRotationSpeed() / 1000.f * 0.85f;

	const int32 Gear = Movement->GetCurrentGear();
	Speedometer->Gear = Gear < 0 ? TEXT("R") : Gear == 0 ? TEXT("N") : FString::FromInt(Gear);
	Speedometer->bShift = Gear > 0 && Gear < TopGear && Speedometer->Rpm >= Speedometer->Redline;
}
```

`Vehicle` is the possessed `AWheeledVehiclePawn`, and `TopGear` is the number of forward gears.

## When it goes wrong

- **The needle and the revs arc disagree:** one of them still uses the old range. The tachometer's 9 is in the needle's `rotate`, the arc's `Rpm / 9`, the band's `Redline / 9` and the scale's `to`.
- **The needle swings past the last number:** the value is over the range. Clamp it before writing it.
- **The gear flashes in top gear:** `bShift` ignores the gear. There is nothing to shift into, so leave it off in top gear.
- **No revs arc and a warning naming `arc`:** the model was not created by `BindViewModel`. Call `Folio::RegisterPathTransforms` on a model you construct yourself.
- **The needles sit in a corner of the cluster:** a rule for `.speedometer path` overrides the needle's position. The recipe positions needles with `.speedometer .speedometer-speed-needle` and `.speedometer .speedometer-tach-needle` for that reason.

## Tune it

- **Ranges:** the `<scale>` attributes (`from`, `to`, `step`, `major`) and the matching numbers in the needle, arc and band expressions. Angles run clockwise from straight up, -135 to 135.
- **mph:** use 0.02237 as the conversion and change the `speedometer_kmh` text to mph. If the top speed changes, change the speedometer's `to`, its needle's 300 and the clamp with it.
- **Redline:** `Redline`, from the engine or a fixed fraction of its maximum.
- **Colours:** `.speedometer-revs` and `.speedometer-revs.speedometer-over` colour the revs arc and `.speedometer-band` the redline. The ticks and numbers are the scale's `.minor`, `.major` and `.label`.
- **The shift flash:** `gear-shift`, two flashes a second. Under reduced motion the gear box stays red without flashing.
- **Needle length:** the `d` on each needle. The needles start away from the centre so they never cross the readouts.

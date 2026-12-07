# A weapon wheel

Hold a button and a ring of weapons opens around the middle of the screen. Push the stick or move the mouse toward one to pick it, and let go to equip it. The hub names the picked weapon and its ammo.

![Eight weapons on a ring, the assault rifle picked and pushed outward, an empty submachine gun struck through, and the hub reading Assault Rifle 24 / 120](images/weapon_wheel.png)

The markup is the `weapon_wheel.rml` recipe, with a mock in `UI/mock/weapon_wheel.json`. Open it in Studio from **Library > Recipes**. Your game reads the input, works out the segment and fills the model.

---

## 1. Put the wheel in your HUD

Copy `rcss/recipes/weapon_wheel.rml` into your `UI/hud/`. It is a full-screen layer that takes no input of its own, because the game reads the stick and the mouse.

The model it binds:

| Name | Type | |
|---|---|---|
| `bOpen` | bool | The button is held. The wheel pops open each time this turns on |
| `Selected` | int | The picked segment, -1 for none. Segment 0 is at twelve, then clockwise |
| `Equipped` | int | The segment in hand now, marked under its icon |
| `SelectedName` | string | The hub's name line |
| `SelectedAmmo` | string | The hub's ammo line, such as `24 / 120`. Empty hides it |
| `Items` | array | One row per segment, 2 or more |

Each row of `Items`:

| Name | Type | |
|---|---|---|
| `Name` | string | Read aloud, and shown in the hub when picked |
| `Icon` | string | SVG path data in a 48 x 24 box, drawn filled |
| `Rounds` | string | The small count under the icon, or empty |
| `bEmpty` | bool | No ammo: drawn dim and struck through |

The segments divide the circle by the length of `Items`, so six weapons make six segments with no change to the markup. Each one is a ring segment from the [path](../path.md) `wedge` transform.

## 2. The view model and the component

A component on the player controller owns the document and turns input into a segment.

```cpp
// WeaponWheel.h
#pragma once

#include "Components/ActorComponent.h"
#include "WeaponWheel.generated.h"

class UFolioWidget;

USTRUCT(BlueprintType)
struct FWheelItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) FString Rounds;
	UPROPERTY(BlueprintReadOnly) bool bEmpty = false;

	// For the hub only. Without BlueprintReadOnly the document never sees it.
	UPROPERTY() FString AmmoLine;
};

UCLASS()
class UWeaponWheelViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) bool bOpen = false;
	UPROPERTY(BlueprintReadOnly) int32 Selected = -1;
	UPROPERTY(BlueprintReadOnly) int32 Equipped = 0;
	UPROPERTY(BlueprintReadOnly) FString SelectedName;
	UPROPERTY(BlueprintReadOnly) FString SelectedAmmo;
	UPROPERTY(BlueprintReadOnly) TArray<FWheelItem> Items;
};

UCLASS(meta = (BlueprintSpawnableComponent))
class UWeaponWheelComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** The wheel button went down. Starts on the weapon in hand, so a tap changes nothing. */
	void Open();

	/** A stick direction, Y up. */
	void Steer(const FVector2D& Stick);

	/** A mouse movement, Y up. */
	void SteerMouse(const FVector2D& Delta);

	/** The wheel button came up. Returns the segment to equip, or INDEX_NONE. */
	int32 Close();

	UWeaponWheelViewModel* GetModel() const { return Model; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void Pick(int32 Index);
	static int32 SegmentAt(const FVector2D& Direction, int32 Count);

	/** How far the stick must lean before it picks. */
	static constexpr float DeadZone = 0.5f;

	/** Mouse counts to a full lean of the virtual stick. */
	static constexpr float MouseScale = 1.f / 40.f;

	UPROPERTY() TObjectPtr<UWeaponWheelViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	FVector2D MouseStick = FVector2D::ZeroVector;
};
```

## 3. Host the document

```cpp
// WeaponWheel.cpp
#include "WeaponWheel.h"

#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UWeaponWheelComponent::BeginPlay()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::BeginPlay);

	Super::BeginPlay();

	Model = NewObject<UWeaponWheelViewModel>(this);
	Document = NewObject<UFolioWidget>(this);
	Document->BindViewModel(TEXT("weapon_wheel"), Model);
	Document->LoadDocument(TEXT("UI/hud/weapon_wheel.rml"));

	SlateWidget = Document->TakeWidget();
	GetWorld()->GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 10);
}

void UWeaponWheelComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::EndPlay);

	if (SlateWidget && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::EndPlay(Reason);
}
```

The recipe's `<meta name="folio-interactive" content="false"/>` keeps the layer from ever taking focus. See [a HUD is not a screen](../hosting.md#a-hud-is-not-a-screen).

Fill `Model->Items` from the inventory whenever it changes, and set `Model->Equipped` when a weapon is drawn.

## 4. Turn a direction into a segment

The recipe puts segment 0 at twelve and goes clockwise, and `Atan2(X, Y)` measures the angle the same way: degrees clockwise from straight up. Half a segment is added first so that each segment owns the angles either side of its middle.

```cpp
int32 UWeaponWheelComponent::SegmentAt(const FVector2D& Direction, int32 Count)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::SegmentAt);

	const float Step = 360.f / Count;
	const float Angle = FMath::RadiansToDegrees(FMath::Atan2(Direction.X, Direction.Y));
	return FMath::FloorToInt(FMath::Fmod(Angle + Step * 0.5f + 360.f, 360.f) / Step) % Count;
}

void UWeaponWheelComponent::Steer(const FVector2D& Stick)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::Steer);

	// Inside the dead zone the last pick stands, so the stick springing back as the button is let go does not undo it.
	if (Model->bOpen && Model->Items.Num() > 0 && Stick.SizeSquared() > DeadZone * DeadZone)
	{
		Pick(SegmentAt(Stick, Model->Items.Num()));
	}
}

void UWeaponWheelComponent::SteerMouse(const FVector2D& Delta)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::SteerMouse);

	// The mouse leans a virtual stick that cannot go past full, so a flick toward a segment picks it however far the mouse travelled.
	MouseStick = (MouseStick + Delta * MouseScale).GetClampedToMaxSize(1.f);
	Steer(MouseStick);
}

void UWeaponWheelComponent::Pick(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::Pick);

	if (!Model->Items.IsValidIndex(Index))
	{
		return;
	}
	Model->Selected = Index;
	Model->SelectedName = Model->Items[Index].Name;
	Model->SelectedAmmo = Model->Items[Index].AmmoLine;
}
```

## 5. Open it and close it

```cpp
void UWeaponWheelComponent::Open()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::Open);

	MouseStick = FVector2D::ZeroVector;
	Pick(Model->Equipped);
	Model->bOpen = true;
}

int32 UWeaponWheelComponent::Close()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WeaponWheelComponent::Close);

	Model->bOpen = false;
	return Model->Selected;
}
```

While the wheel is open the look stick and the mouse must steer it, not the camera. Put the wheel's actions in their own Input Mapping Context and add it above the gameplay context while the button is held. An Input Action consumes its keys by default, and the gameplay context underneath stops seeing them.

```cpp
void AMyPlayerController::SetupInputComponent()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyPlayerController::SetupInputComponent);

	Super::SetupInputComponent();

	UEnhancedInputComponent* Input = CastChecked<UEnhancedInputComponent>(InputComponent);
	Input->BindAction(WheelAction, ETriggerEvent::Started, this, &AMyPlayerController::WheelPressed);
	Input->BindAction(WheelAction, ETriggerEvent::Completed, this, &AMyPlayerController::WheelReleased);
	Input->BindAction(WheelStickAction, ETriggerEvent::Triggered, this, &AMyPlayerController::WheelStick);
	Input->BindAction(WheelMouseAction, ETriggerEvent::Triggered, this, &AMyPlayerController::WheelMouse);
}

void AMyPlayerController::WheelStick(const FInputActionValue& Value)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyPlayerController::WheelStick);

	Wheel->Steer(Value.Get<FVector2D>());
}

void AMyPlayerController::WheelMouse(const FInputActionValue& Value)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyPlayerController::WheelMouse);

	Wheel->SteerMouse(Value.Get<FVector2D>());
}

void AMyPlayerController::WheelPressed()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyPlayerController::WheelPressed);

	GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>()->AddMappingContext(WheelContext, 10);
	Wheel->Open();
}

void AMyPlayerController::WheelReleased()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyPlayerController::WheelReleased);

	GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>()->RemoveMappingContext(WheelContext);
	const int32 Index = Wheel->Close();
	if (Index != INDEX_NONE && Index != Wheel->GetModel()->Equipped)
	{
		EquipSlot(Index);
	}
}
```

`WheelStickAction` and `WheelMouseAction` are Axis2D actions. Map the right stick to the first and Mouse XY 2D-Axis to the second, both in `WheelContext`.

## When it goes wrong

- **The camera turns while the wheel is open:** `WheelContext` is added at a priority below the gameplay context, or the wheel actions have **Consume Input** off.
- **Pushing toward a segment picks the one beside it:** the angle is not measured from straight up, or the stick's Y is inverted. With Y up, pushing straight up must give 0.
- **The pick jumps to segment 0 as the button is let go:** the stick drifted back through the centre and a tiny direction picked a segment. Keep the dead zone check in `Steer`.
- **The mouse picks the wrong segment after a long sweep:** the virtual stick is not clamped and has run far past the edge. Clamp it to length 1.
- **A segment is highlighted on a wheel nobody opened:** `Selected` was left from the last open. `Open` resets it to the weapon in hand.
- **The wheel shows no pop when it opens:** that is the recipe answering reduced motion. Otherwise check that `bOpen` turns off between opens. The pop plays when the class is added, not while it stays on.

## Tune it

- **Colours:** `.weapon-wheel-segment` for the segments, `.weapon-wheel-segment.weapon-wheel-selected` and the `.weapon-wheel-spoke.weapon-wheel-selected` rules for the picked one, `.weapon-wheel-hub` for the centre.
- **Size:** the wedge's radii in the markup (206 outside, 96 inside, in a 440 box), the spoke offsets (-151 and -160) and `.weapon-wheel-hub`'s 176dp.
- **Gap between segments:** the `+ 1` and `- 1` degrees in the wedge expression.
- **How far the pick pushes out:** `scale(1.05)` on `.weapon-wheel-segment.weapon-wheel-selected`.
- **How hard the mouse steers:** `MouseScale`. A smaller value needs a longer movement.
- **Dead zone:** `DeadZone`, as a fraction of a full lean.
- **Slow time while it is open:** call `UGameplayStatics::SetGlobalTimeDilation` in `WheelPressed` and set it back in `WheelReleased`.
- **Icons from your own art:** replace the `.weapon-wheel-icon` path with `<img data-attr-sprite="w.Icon"/>` and put sprite names in `Icon`. See [images](../images.md).

# Floating damage numbers

Numbers pop out of whatever was hit, rise and fade, in the MMO style. Crits pop larger and last longer. Heals are green with a plus, damage taken is red, and a miss is a smaller word.

![Damage, a crit, a spell hit, a heal, damage taken and a dodge, rising over the scene](images/damage_numbers.png)

The markup is the `damage_numbers.rml` recipe, with a mock in `UI/mock/damage_numbers.json`. Open it in Studio from **Library > Recipes**. Your game supplies the numbers and where in the world each one was hit.

---

## 1. Put the numbers in your HUD

Copy `rcss/recipes/damage_numbers.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `<div folio-hidden>` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `Numbers` | array | A fixed pool of slots, reused oldest first |

Each row of `Numbers`:

| Name | Type | |
|---|---|---|
| `Text` | string | What is drawn: `1,204`, `+380`, `Dodge` |
| `Kind` | string | `physical`, `spell`, `heal`, `taken` or `miss` |
| `bCrit` | bool | Larger, with a harder pop and a longer hold |
| `bFlip` | bool | Toggled each time the slot is reused, which restarts its animation |
| `Position` | string | `translate(Xdp, Ydp)`, the hit on screen |

The animation is keyframes in the recipe. Your code writes a slot and moves it with the camera.

## 2. The view model and the subsystem

A tickable world subsystem owns the document, the pool and the projection, so any actor can show a number with one call.

```cpp
// DamageNumbers.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "DamageNumbers.generated.h"

class UFolioWidget;

UENUM()
enum class EDamageNumberKind : uint8 { Physical, Spell, Heal, Taken, Miss };

USTRUCT(BlueprintType)
struct FDamageNumber
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Text;
	UPROPERTY(BlueprintReadOnly) FString Kind = TEXT("physical");
	UPROPERTY(BlueprintReadOnly) bool bCrit = false;
	UPROPERTY(BlueprintReadOnly) bool bFlip = false;
	UPROPERTY(BlueprintReadOnly) FString Position;
};

UCLASS()
class UDamageNumbersViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FDamageNumber> Numbers;
};

UCLASS()
class UDamageNumbersSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Shows Amount at a world location: grouped digits, a plus on heals and a minus on damage taken. */
	void Add(const FVector& Where, int32 Amount, EDamageNumberKind Kind, bool bCrit = false);

	/** Shows a word such as "Miss", "Dodge" or "Immune". */
	void AddWord(const FVector& Where, const FText& Word);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UDamageNumbersSubsystem, STATGROUP_Tickables); }

private:
	void Spawn(const FVector& Where, const FString& Text, const TCHAR* Kind, bool bCrit);

	struct FLiveNumber
	{
		FVector Where = FVector::ZeroVector;
		FVector2D Jitter = FVector2D::ZeroVector;
		float Age = 100.f;
	};

	static constexpr int32 PoolSize = 32;

	/** Longer than the longest animation in the recipe, the crit's 1.5 s. */
	static constexpr float Lifetime = 1.6f;

	UPROPERTY() TObjectPtr<UDamageNumbersViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	TArray<FLiveNumber> Live;
	int32 Next = 0;
};
```

`BlueprintReadOnly` is what makes a property visible to the markup.

## 3. Host the document

```cpp
// DamageNumbers.cpp
#include "DamageNumbers.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "Kismet/GameplayStatics.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool UDamageNumbersSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && !IsRunningDedicatedServer();
}

void UDamageNumbersSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::OnWorldBeginPlay);

	Super::OnWorldBeginPlay(InWorld);

	Model = NewObject<UDamageNumbersViewModel>(this);
	Model->Numbers.SetNum(PoolSize);
	Live.SetNum(PoolSize);

	Document = NewObject<UFolioWidget>(this);
	Document->DocumentPath = FString(TEXT("UI/hud/damage_numbers.rml"));
	Document->bInteractive = false;
	Document->BindViewModel(TEXT("damage_numbers"), Model);

	SlateWidget = Document->TakeWidget();
	InWorld.GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 5);
}

void UDamageNumbersSubsystem::Deinitialize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::Deinitialize);

	if (SlateWidget && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::Deinitialize();
}
```

With `bInteractive = false` the layer never takes focus. See [a HUD is not a screen](../hosting.md#a-hud-is-not-a-screen).

## 4. Show a number

```cpp
void UDamageNumbersSubsystem::Add(const FVector& Where, int32 Amount, EDamageNumberKind Kind, bool bCrit)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::Add);

	static const TCHAR* Kinds[] = { TEXT("physical"), TEXT("spell"), TEXT("heal"), TEXT("taken"), TEXT("miss") };

	FString Text = FText::AsNumber(Amount).ToString();
	if (Kind == EDamageNumberKind::Heal)
	{
		Text = TEXT("+") + Text;
	}
	else if (Kind == EDamageNumberKind::Taken)
	{
		Text = TEXT("-") + Text;
	}
	Spawn(Where, Text, Kinds[static_cast<int32>(Kind)], bCrit);
}

void UDamageNumbersSubsystem::AddWord(const FVector& Where, const FText& Word)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::AddWord);

	Spawn(Where, Word.ToString(), TEXT("miss"), false);
}

void UDamageNumbersSubsystem::Spawn(const FVector& Where, const FString& Text, const TCHAR* Kind, bool bCrit)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::Spawn);

	if (!Model)
	{
		return;
	}

	FDamageNumber& Slot = Model->Numbers[Next];
	Slot.Text = Text;
	Slot.Kind = Kind;
	Slot.bCrit = bCrit;
	Slot.bFlip = !Slot.bFlip;

	// A little scatter, so a burst of hits on one target does not print over itself.
	Live[Next] = { Where, FVector2D(FMath::FRandRange(-28.f, 28.f), FMath::FRandRange(-10.f, 10.f)), 0.f };
	Next = (Next + 1) % PoolSize;
}
```

Call it from wherever damage is applied:

```cpp
if (UDamageNumbersSubsystem* Numbers = GetWorld()->GetSubsystem<UDamageNumbersSubsystem>())
{
	Numbers->Add(Hit.ImpactPoint, FMath::RoundToInt(Damage), EDamageNumberKind::Physical, bCritical);
}
```

## 5. Follow the camera

Each frame, project the numbers still running to the screen. The rise is in the recipe, and the position is where the hit was.

```cpp
void UDamageNumbersSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DamageNumbersSubsystem::Tick);

	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	if (!PC || !Model || Scale <= 0.f)
	{
		return;
	}

	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		FLiveNumber& Number = Live[Index];
		if (Number.Age > Lifetime)
		{
			continue;
		}
		Number.Age += DeltaTime;

		FVector2D Pixel;
		FString& Position = Model->Numbers[Index].Position;
		if (PC->ProjectWorldLocationToScreen(Number.Where, Pixel, true))
		{
			const FVector2D At = Pixel / Scale + Number.Jitter;
			Position = FString::Printf(TEXT("translate(%.0fdp, %.0fdp)"), At.X, At.Y);
		}
		else
		{
			Position = TEXT("translate(-1000dp, -1000dp)");
		}
	}
}
```

A finished number fades out by itself and stays invisible until its slot is reused. You never need to clear a slot.

## When it goes wrong

- **A number shows once and its slot never shows again:** `bFlip` was not toggled. The animation restarts only when that class changes, so writing new `Text` into a slot that has finished leaves it invisible.
- **Numbers jump to another hit halfway through, or vanish early:** the array changed length. A row of a data-for is bound to its index. Removing the oldest number gives each younger number's element to the number after it. Keep `Numbers` at `PoolSize` and reuse slots.
- **Numbers sit in the wrong place:** `Position` is in dp. Divide the projected pixels by the viewport scale first.
- **Numbers drift away from a moving target:** `Where` is the point that was hit, not the actor. To follow the actor, store it and project its location plus an offset instead.
- **Big hits disappear early in a fight:** the pool is too small for the hit rate. A slot is reused after `PoolSize` newer numbers, whether or not it has finished.
- **The numbers never rise under reduced motion:** that is the recipe answering the setting. Under it, numbers only fade.

## Tune it

- **Colours:** `.damage-numbers-spell`, `.damage-numbers-heal`, `.damage-numbers-taken` and `.damage-numbers-miss` in the recipe. Add a class per damage school (`.damage-numbers-fire`, `.damage-numbers-frost`) and a `data-class-*` line on the `.damage-numbers-number` span for each.
- **How far and how fast they rise:** the `translateY` values and the duration in `dmg-rise` and `dmg-crit`. A changed duration goes on the `.damage-numbers-flip` rule as well, a millisecond longer, and on the matching rule in the reduced-motion block.
- **How hard a crit pops:** the `scale(1.5)` at 8% of `dmg-crit`.
- **Size:** `font-size` on `.damage-numbers-number`, `.damage-numbers-number.damage-numbers-crit` and `.damage-numbers-number.damage-numbers-miss`. It is in `rem` and follows the player's text scale.
- **Scatter:** the `Jitter` ranges in `Spawn`.
- **Size with distance:** append `scale(S)` to `Position`, with `S` from the distance to the camera.
- **How many at once:** `PoolSize`.

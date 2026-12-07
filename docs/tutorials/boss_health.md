# A boss health bar

A long bar across the foot of the screen with the boss's name and notches where its phases change. A pale chunk shows the damage from the latest hits. It waits a moment, then drains down to the fill. When the fill crosses a notch, the bar flashes, a light runs along it, and the new phase's line appears beside the name.

![The bar half full, a pale chunk of recent damage after the red fill, one notch passed and dimmed, and the line Second form beside the name](images/boss_health.png)

The markup is the `boss_health.rml` recipe, with a mock in `UI/mock/boss_health.json`. Open it in Studio from **Library > Recipes**. Your game supplies the health and decides how the chunk drains.

---

## 1. Put the bar in your HUD

Copy `rcss/recipes/boss_health.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `.boss-health` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `bShown` | bool | The fight is on. The bar rises into place each time this turns on |
| `Name` | string | The boss's name |
| `PhaseText` | string | The line beside the name for the current phase, or empty. Read aloud when it changes |
| `Health` | float | 0 to 1, the fill |
| `Chunk` | float | `Health` to 1, where the damage chunk ends |
| `bFlip` | bool | Toggled on each phase change, which replays the flourish |
| `Phases` | array | One row per notch |

Each row of `Phases`:

| Name | Type | |
|---|---|---|
| `At` | float | 0 to 1, where along the bar the phase changes |
| `bPassed` | bool | The fill is below it. Drawn dim |

The fill and the chunk are `scaleX` transforms on fixed boxes, and a hit changes no layout.

## 2. The view model and the subsystem

A tickable world subsystem owns the document and drains the chunk. A boss only reports its health.

```cpp
// BossBar.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "BossBar.generated.h"

class UFolioWidget;

USTRUCT(BlueprintType)
struct FBossPhase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) float At = 0.f;
	UPROPERTY(BlueprintReadOnly) bool bPassed = false;

	// The line for the phase below this notch. Without BlueprintReadOnly the document never sees it.
	UPROPERTY() FString Text;
};

UCLASS()
class UBossBarViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) bool bShown = false;
	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString PhaseText;
	UPROPERTY(BlueprintReadOnly) float Health = 1.f;
	UPROPERTY(BlueprintReadOnly) float Chunk = 1.f;
	UPROPERTY(BlueprintReadOnly) bool bFlip = false;
	UPROPERTY(BlueprintReadOnly) TArray<FBossPhase> Phases;
};

UCLASS()
class UBossBarSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Shows the bar, full. Phases are the notches, highest first. */
	void Engage(const FText& Name, const TArray<FBossPhase>& Phases);

	/** Health as a fraction of the maximum. Call it on every change. */
	void SetHealth(float Fraction);

	void Disengage();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UBossBarSubsystem, STATGROUP_Tickables); }

private:
	/** How long the chunk waits after the last hit before it drains. */
	static constexpr float ChunkHold = 0.6f;

	/** How fast it drains, in bar lengths a second. */
	static constexpr float ChunkDrain = 0.5f;

	UPROPERTY() TObjectPtr<UBossBarViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	float Hold = 0.f;
	int32 Phase = 0;
};
```

## 3. Host the document

```cpp
// BossBar.cpp
#include "BossBar.h"

#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool UBossBarSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && !IsRunningDedicatedServer();
}

void UBossBarSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::OnWorldBeginPlay);

	Super::OnWorldBeginPlay(InWorld);

	Model = NewObject<UBossBarViewModel>(this);
	Document = NewObject<UFolioWidget>(this);
	Document->BindViewModel(TEXT("boss_health"), Model);
	Document->LoadDocument(TEXT("UI/hud/boss_health.rml"));

	SlateWidget = Document->TakeWidget();
	InWorld.GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 5);
}

void UBossBarSubsystem::Deinitialize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::Deinitialize);

	if (SlateWidget && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::Deinitialize();
}
```

The recipe's `<meta name="folio-interactive" content="false"/>` keeps the layer from ever taking focus. See [a HUD is not a screen](../hosting.md#a-hud-is-not-a-screen).

## 4. Start and end the fight

```cpp
void UBossBarSubsystem::Engage(const FText& Name, const TArray<FBossPhase>& Phases)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::Engage);

	Model->Name = Name.ToString();
	Model->Phases = Phases;
	Model->PhaseText.Reset();
	Model->Health = 1.f;
	Model->Chunk = 1.f;
	Model->bShown = true;
	Phase = 0;
	Hold = 0.f;
}

void UBossBarSubsystem::Disengage()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::Disengage);

	Model->bShown = false;
}
```

Call `Engage` when the boss's fight starts, with its notches:

```cpp
TArray<FBossPhase> Phases;
Phases.Add({ 0.66f, false, TEXT("Second form") });
Phases.Add({ 0.33f, false, TEXT("Enraged") });
GetWorld()->GetSubsystem<UBossBarSubsystem>()->Engage(BossName, Phases);
```

## 5. Take damage, drain the chunk, change phase

A hit lowers the fill at once and leaves the chunk where it was. Each new hit restarts the wait, and a combo builds one long chunk that drains when the combo ends. The phase is the number of notches above the fill. When that number changes, `bFlip` replays the flourish.

```cpp
void UBossBarSubsystem::SetHealth(float Fraction)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::SetHealth);

	const float Previous = Model->Health;
	Model->Health = FMath::Clamp(Fraction, 0.f, 1.f);
	if (Model->Health < Previous)
	{
		Hold = ChunkHold;
	}
	Model->Chunk = FMath::Max(Model->Chunk, Model->Health);

	int32 Passed = 0;
	for (FBossPhase& Notch : Model->Phases)
	{
		Notch.bPassed = Model->Health < Notch.At;
		Passed += Notch.bPassed ? 1 : 0;
	}
	if (Passed != Phase)
	{
		Phase = Passed;
		Model->PhaseText = Phase > 0 ? Model->Phases[Phase - 1].Text : FString();
		Model->bFlip = !Model->bFlip;
	}
}

void UBossBarSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BossBarSubsystem::Tick);

	if (!Model || !Model->bShown || Model->Chunk <= Model->Health)
	{
		return;
	}
	Hold -= DeltaTime;
	if (Hold <= 0.f)
	{
		Model->Chunk = FMath::FInterpConstantTo(Model->Chunk, Model->Health, DeltaTime, ChunkDrain);
	}
}
```

Feed it from the boss's health changes:

```cpp
GetWorld()->GetSubsystem<UBossBarSubsystem>()->SetHealth(Health / MaxHealth);
```

## When it goes wrong

- **The chunk never drains:** `Tick` is returning early. Check `bShown`, and that `Hold` counts down between hits.
- **The chunk drains during a combo:** the hits are further apart than `ChunkHold`. Raise it.
- **The flourish plays when the fight starts:** `SetHealth` ran before `Engage` reset `Phase`, or the boss starts below a notch. Call `Engage` first.
- **The flourish plays once and never again:** `bFlip` was set instead of toggled. The flourish restarts only when that class changes.
- **A notch sits at the wrong end:** `At` is measured from the left, where the fill starts. A notch at two thirds of the boss's health is `At = 0.66`.
- **The bar does not rise or flash under reduced motion:** that is the recipe answering the setting. The chunk still drains.

## Tune it

- **Top of the screen:** change `.boss-health`'s `bottom: 72dp` to `top: 72dp`, and flip `boss-rise` to start at `translateY(-24dp)`.
- **Width and thickness:** `.boss-health`'s width and margin, and `.boss-health-bar`'s height. The sweep's end, `translateX(640dp)`, is the bar's width less the sweep's 120dp.
- **Colours:** `.boss-health-fill`'s gradient, `.boss-health-chunk`, and `.boss-health-notch`. A boss with an armour bar can stack a second `.boss-health-bar` with its own fill.
- **How long the chunk waits and how fast it drains:** `ChunkHold` and `ChunkDrain`.
- **The flourish:** `boss-flash` for the flash and `boss-sweep` for the light. A changed duration also goes on the `.boss-health-flip` rule beside it, a millisecond longer.
- **A number:** add `<span>{{ HealthText }}</span>` to `.boss-health-head` and fill `HealthText` from `SetHealth`.

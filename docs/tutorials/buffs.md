# Buffs and debuffs

The effects on the player, top right of the screen, as in an MMO. Buffs are round, on the top row. Debuffs are square with a heavy red frame, on the row below, so they differ by shape and place as well as colour. Each shows its time left as a dark sweep and as text, and its stack count. One about to run out pulses, and its time turns amber.

![Four round buffs above four square debuffs, each with its time underneath, two with stack counts, and one of each about to expire with amber time](images/buffs.png)

The markup is the `buffs.rml` recipe, with a mock in `UI/mock/buffs.json`. Open it in Studio from **Library > Recipes**. Your game supplies the effects.

---

## 1. Put it in your HUD

Copy `rcss/recipes/buffs.rml` into your `UI/hud/`. It is a full-screen layer that takes no input. The icons are white sprites from `rcss/recipes/art/buffs.rcss`. Link your own spritesheet in its place when you have icons.

The model has two arrays, `Buffs` and `Debuffs`, with the same fields. Each row:

| Name | Type | |
|---|---|---|
| `Name` | string | Read aloud |
| `Icon` | string | A sprite name |
| `Stacks` | int | Above 1 shows the count |
| `bTimed` | bool | Has a duration. False hides the sweep and the time |
| `Left` | float | The share of the duration left, 1 to 0 |
| `Remaining` | string | The time left as the player reads it: `12s`, `3m` |
| `bExpiring` | bool | About to run out: the icon pulses |

## 2. The view model

```cpp
// Buffs.h
#pragma once

#include "Buffs.generated.h"

USTRUCT(BlueprintType)
struct FBuffIcon
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) int32 Stacks = 1;
	UPROPERTY(BlueprintReadOnly) bool bTimed = false;
	UPROPERTY(BlueprintReadOnly) float Left = 1.f;
	UPROPERTY(BlueprintReadOnly) FString Remaining;
	UPROPERTY(BlueprintReadOnly) bool bExpiring = false;
};

/** One effect on the player, however your game keeps them. */
struct FActiveEffect
{
	FString Name;
	FString Icon;
	bool bHarmful = false;
	int32 Stacks = 1;
	float Duration = 0.f;   // 0 for an effect that lasts until removed
	float EndTime = 0.f;
};

UCLASS()
class UBuffsViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FBuffIcon> Buffs;
	UPROPERTY(BlueprintReadOnly) TArray<FBuffIcon> Debuffs;

	/** Rebuilds both rows from the effects on the player. Call every frame. */
	void Update(const TArray<FActiveEffect>& Effects, float Now);
};
```

Host it like any HUD: bind `TEXT("buffs")` to the view model with `BindViewModel` before the document loads, and set `bInteractive` to false. The [damage numbers](damage_numbers.md#3-host-the-document) tutorial shows the whole subsystem.

## 3. Fill it every frame

```cpp
// Buffs.cpp
#include "Buffs.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

void UBuffsViewModel::Update(const TArray<FActiveEffect>& Effects, float Now)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuffsViewModel::Update);

	int32 BuffCount = 0;
	int32 DebuffCount = 0;
	for (const FActiveEffect& Effect : Effects)
	{
		TArray<FBuffIcon>& Row = Effect.bHarmful ? Debuffs : Buffs;
		int32& Count = Effect.bHarmful ? DebuffCount : BuffCount;
		if (Row.Num() <= Count)
		{
			Row.AddDefaulted();
		}

		FBuffIcon& Icon = Row[Count++];
		Icon.Name = Effect.Name;
		Icon.Icon = Effect.Icon;
		Icon.Stacks = Effect.Stacks;
		Icon.bTimed = Effect.Duration > 0.f;

		const float Seconds = FMath::Max(0.f, Effect.EndTime - Now);
		Icon.Left = Icon.bTimed ? Seconds / Effect.Duration : 1.f;
		Icon.Remaining = Seconds >= 60.f
			? FString::Printf(TEXT("%dm"), FMath::CeilToInt(Seconds / 60.f))
			: FString::Printf(TEXT("%ds"), FMath::CeilToInt(Seconds));
		Icon.bExpiring = Icon.bTimed && Seconds < 3.f;
	}

	Buffs.SetNum(BuffCount);
	Debuffs.SetNum(DebuffCount);
}
```

The first row in each array is drawn on the right. Sort `Effects` before the call to change the order, for example longest first.

## When it goes wrong

- **The sweep is full on an effect with no duration:** `bTimed` is true with a `Duration` of 0. An effect that lasts until removed has `bTimed` false.
- **Nothing pulses under reduced motion:** that is the recipe answering the setting. The frame turns amber instead.
- **The icons are grey squares:** the sprite names in `Icon` aren't in a linked spritesheet.

## Tune it

- **When an effect counts as expiring:** the `3.f` in `Update`. A share of the duration works too: `Icon.Left < 0.2f`.
- **The pulse:** `bf-pulse` and the `0.5s` on `.buffs-cell.buffs-expiring .buffs-icon`.
- **Shapes and frames:** `.buffs-buff` and `.buffs-debuff`. Keep them different in shape, not only in colour.
- **Sweep darkness:** the `#00000090` stops in each `data-style-decorator`.
- **Size:** 44dp on `.buffs-cell` and `.buffs-frame`, with the icon at 26dp.
- **Where it sits:** `top` and `right` on `.buffs`. The rows wrap when they run past its `width`.

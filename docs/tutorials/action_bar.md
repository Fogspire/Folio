# An action bar

A row of ability slots for an MMO or action RPG. Each slot has its icon and the key bound to it, a cooldown that sweeps clockwise with the seconds left, and charges. An ability you can't afford goes dark blue, and one out of range turns red with a dashed outline. When a cooldown ends, the slot flashes.

![Eight ability slots: one pressed, two cooling down with their seconds, one recharging a charge, one dark for no resource, one red and dashed for out of range, one flashing ready, and a potion bound to a mouse button](images/action_bar.png)

The markup is the `action_bar.rml` recipe, with a mock in `UI/mock/action_bar.json`. Open it in Studio from **Library > Recipes**. Your game supplies the abilities and their timers.

---

## 1. Put the bar in your HUD

Copy `rcss/recipes/action_bar.rml` into your `UI/hud/`. It is a full-screen layer that takes no input. The icons are white sprites in `rcss/recipes/art/action_bar.rcss`, linked through `/folio/`, so they still load from a copy. Swap the link for your own spritesheet when you have icons.

Each row of `Slots`:

| Name | Type | |
|---|---|---|
| `Name` | string | The ability, read aloud |
| `Icon` | string | A sprite name |
| `School` | string | `physical`, `fire`, `frost`, `holy` or `nature`: the slot's colour |
| `Key` | `FFolioGlyph` | The bound key, from the input prompts |
| `bBound` | bool | False hides the keycap |
| `bCooling` | bool | The cooldown is running |
| `Progress` | float | How much of the cooldown has passed, 0 to 1 |
| `Remaining` | string | The seconds the sweep shows: `12`, `1.4`. Empty shows none |
| `Charges` | int | Uses ready now |
| `MaxCharges` | int | Above 1 shows the count. With charges left, the sweep is faint |
| `bNoResource` | bool | Not enough mana, rage or energy |
| `bOutOfRange` | bool | The target is too far |
| `bPressed` | bool | The key is held, so the slot presses in |
| `Ready` | int | 0 at first, then 1 and 2 in turn each time a cooldown ends |

## 2. The view model

```cpp
// ActionBar.h
#pragma once

#include "FolioInputGlyphs.h"
#include "ActionBar.generated.h"

class UFolioPromptSet;

USTRUCT(BlueprintType)
struct FActionSlot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) FString School = TEXT("physical");
	UPROPERTY(BlueprintReadOnly) FFolioGlyph Key;
	UPROPERTY(BlueprintReadOnly) bool bBound = false;
	UPROPERTY(BlueprintReadOnly) bool bCooling = false;
	UPROPERTY(BlueprintReadOnly) float Progress = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Remaining;
	UPROPERTY(BlueprintReadOnly) int32 Charges = 1;
	UPROPERTY(BlueprintReadOnly) int32 MaxCharges = 1;
	UPROPERTY(BlueprintReadOnly) bool bNoResource = false;
	UPROPERTY(BlueprintReadOnly) bool bOutOfRange = false;
	UPROPERTY(BlueprintReadOnly) bool bPressed = false;
	UPROPERTY(BlueprintReadOnly) int32 Ready = 0;
};

UCLASS()
class UActionBarViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FActionSlot> Slots;

	/** Names each slot's input action, then resolves the keys. Call once the slots are filled. */
	void BindKeys(ULocalPlayer* Player, const TArray<FName>& Actions);

	/** Re-reads the keys. Call after a rebind and when the player switches device. */
	void RefreshKeys(ULocalPlayer* Player);

	/** Writes one slot's cooldown. Seconds left and the cooldown's full length. */
	void SetCooldown(int32 Index, float Left, float Duration, int32 Charges, int32 MaxCharges);

private:
	UPROPERTY() TObjectPtr<UFolioPromptSet> Prompts;
};
```

Host it like any HUD: bind `TEXT("action_bar")` to the view model with `BindViewModel` before the document loads, and set `bInteractive` to false. The [damage numbers](damage_numbers.md#3-host-the-document) tutorial shows the whole subsystem.

## 3. Show the bound keys

A `UFolioPromptSet` resolves each input action to the key the player bound, for the device in their hands. Copy its glyphs into the slots.

```cpp
// ActionBar.cpp
#include "ActionBar.h"

#include "FolioInputPrompts.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UActionBarViewModel::BindKeys(ULocalPlayer* Player, const TArray<FName>& Actions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ActionBarViewModel::BindKeys);

	Prompts = NewObject<UFolioPromptSet>(this);
	for (const FName Action : Actions)
	{
		Prompts->Add(Action, FString());
	}
	RefreshKeys(Player);
}

void UActionBarViewModel::RefreshKeys(ULocalPlayer* Player)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ActionBarViewModel::RefreshKeys);

	Prompts->Refresh(Player);
	for (int32 Index = 0; Index < Slots.Num() && Index < Prompts->Prompts.Num(); ++Index)
	{
		Slots[Index].Key = Prompts->Prompts[Index].Glyph;
		Slots[Index].bBound = Prompts->Prompts[Index].bBound;
	}
}
```

The action names are the Enhanced Input mapping names a rebind uses. Refresh when the device changes, from whatever owns the bar:

```cpp
// Where the HUD starts. OnDeviceChanged(Folio::EInputDevice) calls Bar->RefreshKeys(GetOwningLocalPlayer()).
FFolioModule::Get().OnInputDeviceChanged().AddUObject(this, &UMyHud::OnDeviceChanged);
```

The recipe draws keycaps, face buttons, bumpers, triggers and mouse buttons, and also the `sprite` and `image` sources. See [input prompts](../input_prompts.md) for where the picture comes from.

## 4. Feed the cooldowns

Call this every frame for each slot, from wherever your abilities keep their timers:

```cpp
void UActionBarViewModel::SetCooldown(int32 Index, float Left, float Duration, int32 Charges, int32 MaxCharges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ActionBarViewModel::SetCooldown);

	FActionSlot& Slot = Slots[Index];
	const bool bWasCooling = Slot.bCooling;

	Slot.Charges = Charges;
	Slot.MaxCharges = MaxCharges;
	Slot.bCooling = Left > 0.f && Duration > 0.f;
	Slot.Progress = Slot.bCooling ? 1.f - Left / Duration : 1.f;

	// Seconds only while the slot can't be used; a recharging charge is shown by the faint sweep alone.
	Slot.Remaining.Reset();
	if (Slot.bCooling && Charges == 0)
	{
		Slot.Remaining = Left >= 3.f ? FString::FromInt(FMath::CeilToInt(Left)) : FString::Printf(TEXT("%.1f"), Left);
	}

	if (bWasCooling && !Slot.bCooling)
	{
		Slot.Ready = Slot.Ready == 1 ? 2 : 1;
	}
}
```

Set `bNoResource`, `bOutOfRange` and `bPressed` from the same place. A data model is polled once a frame, so writing the fields is enough.

## When it goes wrong

- **No flash when a cooldown ends:** `Ready` was set to the value it already had. The flash replays only when `Ready` changes, so alternate 1 and 2.
- **Every slot flashes when the HUD opens:** `Ready` starts at 1 or 2. Start it at 0.
- **The sweep goes the wrong way:** `Progress` is the time passed, not the time left. 0 is all dark and 1 is clear.
- **No keycaps:** `bBound` is false. The action name passed to `BindKeys` is not a mapping in the player's Enhanced Input context, or `RefreshKeys` ran before the context was added.
- **The keycaps still show the keyboard after picking up a pad:** `RefreshKeys` isn't called on device change.
- **A PlayStation face button shows a word such as `SQUARE`:** the drawn face button prints the label. Point the gamepad at `Image` art with `Folio::SetGlyphSources`, or name the buttons in a glyph table.
- **The icons are grey squares:** the sprite names in `Icon` aren't in a linked spritesheet.

## Tune it

- **School colours:** the `.action-bar-slot.action-bar-fire` to `.action-bar-slot.action-bar-nature` gradients. Add a school with a rule and a `data-class-*` line on `.action-bar-slot`.
- **Sweep darkness:** the `#000000c0` (no charges) and `#00000060` (charges left) stops in the sweep's `data-style-decorator`.
- **When the seconds show tenths:** the `3.f` in `SetCooldown`.
- **Out of resource and out of range:** `.action-bar-slot.action-bar-starved` and `.action-bar-range`.
- **The flash:** `slot-flash` and `slot-burst`. A changed duration goes on the `.action-bar-ready-b` rule too, a millisecond longer.
- **Slot size:** 60dp on `.action-bar-cell` and `.action-bar-slot`, with the icon at 40dp and the keycap's `top`.
- **Where the bar sits:** `bottom` on `.action-bar`.

# An item card

An inventory grid where the focused slot opens a card comparing the item with the one equipped, as in an action RPG. The name is in its rarity's colour and the rarity is spelled out. Each stat that is better shows a green up arrow and a plus, and each that is worse a red down arrow and a minus. The card opens beside the slot, on the side where it fits on screen.

![An inventory grid with an epic greatsword focused and its card opened to the left, listing damage and strength up, stamina down, attack speed equal and a new critical strike stat](images/item_tooltip.png)

The markup is the `item_tooltip.rml` recipe, with a mock in `UI/mock/item_tooltip.json`. Open it in Studio from **Library > Recipes**. It works with a pad, the keyboard and the mouse: the arrows and the stick move between slots, and hovering a slot opens its card.

---

## 1. The model

| Name | Type | |
|---|---|---|
| `Items` | array | One row per slot |
| `Focused` | int | The slot the card belongs to |
| `bCardLeft` | bool | The card opens to the left of the slot |
| `bCardUp` | bool | The card's bottom lines up with the slot's and it grows upwards |
| `CardName` | string | |
| `CardRarity` | string | `common`, `uncommon`, `rare`, `epic` or `legendary`, for the colour |
| `CardRarityName` | string | The rarity as the player reads it: `Epic` |
| `CardKind` | string | `two-handed sword` |
| `CardLevel` | string | `Item level 42` |
| `CardStats` | array | One row per stat |
| `CardCompare` | string | `Compared with Rusted Broadsword`, or empty |
| `bCardEquipped` | bool | The focused item is the equipped one: a tag instead of deltas |
| `FocusSlot(i)` | command | A slot was focused or hovered |
| `UseSlot(i)` | command | A slot was clicked or confirmed |

Each row of `Items` has `Name`, `Icon` (a sprite name), `Rarity`, `Tier` (0 to 4, the number of pips, so rarity reads without colour), `Count` and `bEmpty`. Each row of `CardStats` has `Name`, `Value`, `Delta` (`+6`, `-4`) and `Dir`: 1 better, -1 worse, 0 equal.

```cpp
// InventoryCard.h
#pragma once

#include "InventoryCard.generated.h"

class UFolioWidget;

USTRUCT(BlueprintType)
struct FBagSlot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) FString Rarity = TEXT("common");
	UPROPERTY(BlueprintReadOnly) int32 Tier = 0;
	UPROPERTY(BlueprintReadOnly) int32 Count = 1;
	UPROPERTY(BlueprintReadOnly) bool bEmpty = true;
};

USTRUCT(BlueprintType)
struct FCardStat
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) FString Value;
	UPROPERTY(BlueprintReadOnly) FString Delta;
	UPROPERTY(BlueprintReadOnly) int32 Dir = 0;
};

/** An item as your game keeps it. */
struct FItemInfo
{
	FString Name;
	FString Kind;
	int32 Level = 1;
	int32 Tier = 0;
	TMap<FString, float> Stats;
};

UCLASS()
class UInventoryCardViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FBagSlot> Items;
	UPROPERTY(BlueprintReadOnly) int32 Focused = 0;
	UPROPERTY(BlueprintReadOnly) bool bCardLeft = false;
	UPROPERTY(BlueprintReadOnly) bool bCardUp = false;
	UPROPERTY(BlueprintReadOnly) FString CardName;
	UPROPERTY(BlueprintReadOnly) FString CardRarity;
	UPROPERTY(BlueprintReadOnly) FString CardRarityName;
	UPROPERTY(BlueprintReadOnly) FString CardKind;
	UPROPERTY(BlueprintReadOnly) FString CardLevel;
	UPROPERTY(BlueprintReadOnly) TArray<FCardStat> CardStats;
	UPROPERTY(BlueprintReadOnly) FString CardCompare;
	UPROPERTY(BlueprintReadOnly) bool bCardEquipped = false;

	UFUNCTION(BlueprintCallable) void FocusSlot(int32 Index);
	UFUNCTION(BlueprintCallable) void UseSlot(int32 Index);

	/** Picks the card's side from where the slot and the card are on screen. Call every frame while open. */
	void PlaceCard(const UFolioWidget* Document);

	/** The game's own items behind Items, and what is equipped for each. */
	TArray<FItemInfo> Bag;
	TFunction<const FItemInfo*(const FItemInfo&)> FindEquipped;
};
```

Folio binds only `BlueprintReadOnly` properties and `BlueprintCallable` commands. Fill `Items` and `Bag` together, then bind and load:

```cpp
Card = NewObject<UInventoryCardViewModel>(this);
// ...fill Card->Items, Card->Bag and Card->FindEquipped...
Card->FocusSlot(0);

Document->BindViewModel(TEXT("item_tooltip"), Card);
Document->LoadDocument(TEXT("UI/screens/item_tooltip.rml"));
```

The icons are white sprites from `rcss/recipes/art/item_tooltip.rcss`. Link your own spritesheet in its place when you have icons.

## 2. Fill the card

```cpp
// InventoryCard.cpp
#include "InventoryCard.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UInventoryCardViewModel::FocusSlot(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InventoryCardViewModel::FocusSlot);

	if (!Bag.IsValidIndex(Index) || Items[Index].bEmpty)
	{
		Focused = Index;
		return;
	}

	static const TCHAR* Rarities[] = { TEXT("common"), TEXT("uncommon"), TEXT("rare"), TEXT("epic"), TEXT("legendary") };
	static const TCHAR* RarityNames[] = { TEXT("Common"), TEXT("Uncommon"), TEXT("Rare"), TEXT("Epic"), TEXT("Legendary") };

	const FItemInfo& Item = Bag[Index];
	const FItemInfo* Equipped = FindEquipped ? FindEquipped(Item) : nullptr;

	Focused = Index;
	CardName = Item.Name;
	CardRarity = Rarities[Item.Tier];
	CardRarityName = RarityNames[Item.Tier];
	CardKind = Item.Kind;
	CardLevel = FString::Printf(TEXT("Item level %d"), Item.Level);
	bCardEquipped = Equipped == &Item;
	CardCompare = Equipped && !bCardEquipped ? TEXT("Compared with ") + Equipped->Name : FString();

	CardStats.Reset();
	for (const TPair<FString, float>& Stat : Item.Stats)
	{
		const float Theirs = Equipped ? Equipped->Stats.FindRef(Stat.Key) : 0.f;
		const float Change = Stat.Value - Theirs;

		FCardStat& Row = CardStats.AddDefaulted_GetRef();
		Row.Name = Stat.Key;
		Row.Value = FString::SanitizeFloat(Stat.Value, 0);
		Row.Dir = FMath::IsNearlyZero(Change) ? 0 : (Change > 0.f ? 1 : -1);
		Row.Delta = (Change > 0.f ? TEXT("+") : TEXT("")) + FString::SanitizeFloat(Change, 0);
	}
}

void UInventoryCardViewModel::UseSlot(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InventoryCardViewModel::UseSlot);

	FocusSlot(Index);
	// Equip, drink or open a context menu here.
}
```

`Dir` says better or worse, and the sign of `Delta` says up or down. For a stat where less is better, such as weight, flip `Dir` and leave the sign as it is.

## 3. Keep the card on screen

Each slot has the id `it-slot-<index>` and the card is `it-card`, so `GetElementRect` can measure both. Open the card to the left when it would cross the right edge, and upwards when it would cross the bottom.

```cpp
void UInventoryCardViewModel::PlaceCard(const UFolioWidget* Document)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InventoryCardViewModel::PlaceCard);

	FVector2D SlotAt, SlotSize, CardAt, CardSize, Viewport;
	if (!Document || !GEngine || !GEngine->GameViewport
		|| !Document->GetElementRect(FString::Printf(TEXT("it-slot-%d"), Focused), SlotAt, SlotSize)
		|| !Document->GetElementRect(TEXT("it-card"), CardAt, CardSize))
	{
		return;
	}
	GEngine->GameViewport->GetViewportSize(Viewport);

	// The card sits a slot's width beyond the slot's edge.
	bCardLeft = SlotAt.X + SlotSize.X * 1.2f + CardSize.X > Viewport.X;
	bCardUp = SlotAt.Y + CardSize.Y > Viewport.Y;
}
```

Call `PlaceCard` from the screen's tick. A rectangle is last frame's layout. A new card's size is known only once it has been drawn, and the card can open on the right for one frame before it moves.

## When it goes wrong

- **The card stays on the first slot:** `FocusSlot` doesn't change `Focused`, or it isn't a `BlueprintCallable` on the bound object.
- **The card crosses the screen edge:** `PlaceCard` isn't called, or it returns early because a rectangle is missing. The card only exists while its slot is focused and not empty.
- **Hovering a slot under the card doesn't open it:** the card needs `pointer-events: none`, which the recipe sets. Keep it if you restyle the card.
- **A worse stat shows a green arrow:** the stat is one where less is better. Flip `Dir` for it.
- **Every slot is a grey square:** the sprite names in `Icon` aren't in a linked spritesheet.

## Tune it

- **Rarity colours:** the `.item-tooltip-uncommon` to `.item-tooltip-legendary` rules on `.item-tooltip-slot`, `.item-tooltip-card` and `.item-tooltip-name`. The pips show rarity without colour. Keep `Tier` in step with `Rarity`.
- **Better and worse:** `.item-tooltip-better` and `.item-tooltip-worse`, and the `path-fill` on their arrows.
- **Card width:** `width` on `.item-tooltip-card`, in rem so it grows with the text.
- **Grid size:** `width` on `.item-tooltip-grid`, which is six slots of 64dp and their gaps.
- **Focus:** `.item-tooltip-slot:hover, .item-tooltip-slot:focus-visible`. It is a white frame and a step forward, which differs from a rarity frame in more than colour.

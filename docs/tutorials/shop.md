# A shop

A vendor's stock and the player's own items on Buy and Sell tabs, with the player's coin at the top and the focused item in a pane beside the list. Left and right change the quantity, confirm asks before the trade, and an item the player cannot afford shows its price in red and says how much is missing.

![The Buy tab with five items and their prices, the last one in red, and a pane saying the master lockpicks cost 1,800 and the player needs 560 more coin](images/shop.png)

The markup is the `shop.rml` recipe, with a mock in `UI/mock/shop.json`. Open it in Studio from **Library > Recipes**. Your game supplies the stock, the player's items and coin, and does the trade.

---

## 1. The model

Copy `rcss/recipes/shop.rml` into your `UI/screens/`. Every number arrives formatted, so a price reads `1,800` in English and the right way in other languages.

| Name | Type | |
|---|---|---|
| `Vendor` | string | Whose shop it is |
| `Coins` | string | The player's coin |
| `BuyItems`, `SellItems` | array | The rows on each tab |
| `Mode` | string | `buy` or `sell`, following the tab |
| `bHasItem` | bool | Something is focused. The pane is empty without it |
| `ItemName`, `ItemText`, `ItemIcon` | string | The focused item |
| `Owned` | int | How many the player has |
| `Quantity` | int | How many to trade |
| `Total` | string | `Quantity` times the price |
| `bCanTrade` | bool | Affordable when buying, owned when selling |
| `Shortfall` | string | What is missing, as a sentence, or empty |
| `bConfirm` | bool | The question is up |
| `ConfirmText` | string | `Buy 3 Healing draught for 135?` |

Each row of `BuyItems` and `SellItems` has `Name`, `Icon` (an image source), `Price` (for one) and `bAfford`.

The commands are `Select(index)`, `Choose(index)`, `Step(delta)`, `Trade`, `ConfirmYes`, `ConfirmNo`, `Back` and `TabChanged(index)`. A row calls `Select` when it takes focus or the mouse moves over it. Left and right on a row call `Step`, and confirm or a click calls `Choose`.

## 2. The view model

Here the player's items and coin are in a `UMyInventory`, and `FindItem(Item)` returns your item data as an `FMyItem`. Both are stand-ins for your own types.

```cpp
// ShopViewModel.h
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ShopViewModel.generated.h"

class UMyInventory;

USTRUCT(BlueprintType)
struct FShopRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Icon;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Price;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") bool bAfford = true;

	UPROPERTY() FName Item;
	UPROPERTY() int32 Cost = 0;
};

UCLASS()
class UShopViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Vendor;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Coins;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") TArray<FShopRow> BuyItems;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") TArray<FShopRow> SellItems;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Mode = TEXT("buy");
	UPROPERTY(BlueprintReadOnly, Category = "Shop") bool bHasItem = false;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString ItemName;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString ItemText;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString ItemIcon;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") int32 Owned = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") int32 Quantity = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Total;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") bool bCanTrade = false;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString Shortfall;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") bool bConfirm = false;
	UPROPERTY(BlueprintReadOnly, Category = "Shop") FString ConfirmText;

	UFUNCTION(BlueprintCallable, Category = "Shop") void Select(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Shop") void Choose(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Shop") void Step(int32 Delta);
	UFUNCTION(BlueprintCallable, Category = "Shop") void Trade();
	UFUNCTION(BlueprintCallable, Category = "Shop") void ConfirmYes();
	UFUNCTION(BlueprintCallable, Category = "Shop") void ConfirmNo();
	UFUNCTION(BlueprintCallable, Category = "Shop") void Back();
	UFUNCTION(BlueprintCallable, Category = "Shop") void TabChanged(int32 Index);

	/** Fills the screen. Call before the document loads. */
	void Open(const FText& InVendor, UMyInventory* InInventory, const TArray<FName>& InStock);

	FSimpleDelegate OnClose;

	/** An element the screen should focus as soon as it exists. */
	FString PendingFocus;

private:
	void Rebuild();
	void RefreshPane();
	const TArray<FShopRow>& Rows() const { return Mode == TEXT("buy") ? BuyItems : SellItems; }
	FString RowId() const { return FString::Printf(TEXT("%s-%d"), *Mode, Selected); }

	UPROPERTY() TObjectPtr<UMyInventory> Inventory;
	TArray<FName> Stock;
	int32 Selected = 0;
};
```

## 3. Rows, prices and the pane

```cpp
// ShopViewModel.cpp
#include "ShopViewModel.h"

#include "MyInventory.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UShopViewModel::Open(const FText& InVendor, UMyInventory* InInventory, const TArray<FName>& InStock)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ShopViewModel::Open);

	Vendor = InVendor.ToString();
	Inventory = InInventory;
	Stock = InStock;
	Rebuild();
}

void UShopViewModel::Rebuild()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ShopViewModel::Rebuild);

	auto MakeRow = [Purse = Inventory->Coins](FName Item, int32 Cost)
	{
		const FMyItem* Data = FindItem(Item);
		FShopRow Row;
		Row.Item = Item;
		Row.Cost = Cost;
		Row.Name = Data->Name.ToString();
		Row.Icon = Data->Icon;
		Row.Price = FText::AsNumber(Cost).ToString();
		Row.bAfford = Cost <= Purse;
		return Row;
	};

	Coins = FText::AsNumber(Inventory->Coins).ToString();

	BuyItems.Reset();
	for (const FName Item : Stock)
	{
		BuyItems.Add(MakeRow(Item, FindItem(Item)->Price));
	}

	// The vendor pays half. Selling never needs coin, so every sell row is affordable.
	SellItems.Reset();
	for (const TPair<FName, int32>& Held : Inventory->Items)
	{
		if (Held.Value > 0 && FindItem(Held.Key))
		{
			FShopRow Row = MakeRow(Held.Key, FindItem(Held.Key)->Price / 2);
			Row.bAfford = true;
			SellItems.Add(Row);
		}
	}

	Selected = FMath::Clamp(Selected, 0, FMath::Max(0, Rows().Num() - 1));
	RefreshPane();
}

void UShopViewModel::RefreshPane()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ShopViewModel::RefreshPane);

	const bool bBuying = Mode == TEXT("buy");
	bHasItem = Rows().IsValidIndex(Selected);
	if (!bHasItem)
	{
		bCanTrade = false;
		Shortfall.Reset();
		return;
	}

	const FShopRow& Row = Rows()[Selected];
	const FMyItem* Data = FindItem(Row.Item);
	ItemName = Row.Name;
	ItemText = Data->Description.ToString();
	ItemIcon = Row.Icon;
	Owned = Inventory->Count(Row.Item);

	Quantity = FMath::Clamp(Quantity, 1, bBuying ? 99 : FMath::Max(1, Owned));
	const int32 Cost = Row.Cost * Quantity;
	const int32 Missing = bBuying ? Cost - Inventory->Coins : 0;
	Total = FText::AsNumber(Cost).ToString();
	bCanTrade = Missing <= 0 && (bBuying || Owned > 0);
	Shortfall = Missing > 0 ? FText::Format(NSLOCTEXT("Shop", "Short", "Need {0} more coin."), Missing).ToString() : FString();
}
```

## 4. The commands

```cpp
void UShopViewModel::Select(int32 Index)
{
	if (Index != Selected)
	{
		Selected = Index;
		Quantity = 1;
	}
	RefreshPane();
}

void UShopViewModel::Step(int32 Delta)
{
	if (Delta != 0)
	{
		Quantity += Delta;
		RefreshPane();
	}
}

void UShopViewModel::Choose(int32 Index)
{
	Select(Index);
	Trade();
}

void UShopViewModel::Trade()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ShopViewModel::Trade);

	if (!bCanTrade || bConfirm)
	{
		return;
	}

	const bool bBuying = Mode == TEXT("buy");
	const FText Question = bBuying
		? NSLOCTEXT("Shop", "ConfirmBuy", "Buy {0} {1} for {2}?")
		: NSLOCTEXT("Shop", "ConfirmSell", "Sell {0} {1} for {2}?");
	ConfirmText = FText::Format(Question, Quantity, FText::FromString(ItemName), FText::FromString(Total)).ToString();
	bConfirm = true;

	// Buying starts on Buy, since the player has just chosen to. Selling starts on Cancel, since a
	// sold item may be one they cannot get back.
	PendingFocus = bBuying ? TEXT("confirm-yes") : TEXT("confirm-no");
}

void UShopViewModel::ConfirmYes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ShopViewModel::ConfirmYes);

	const FShopRow Row = Rows()[Selected];
	const int32 Cost = Row.Cost * Quantity;
	if (Mode == TEXT("buy"))
	{
		Inventory->Coins -= Cost;
		Inventory->Add(Row.Item, Quantity);
	}
	else
	{
		Inventory->Coins += Cost;
		Inventory->Add(Row.Item, -Quantity);
	}

	Quantity = 1;
	Rebuild();
	ConfirmNo();
}

void UShopViewModel::ConfirmNo()
{
	bConfirm = false;
	PendingFocus = Rows().IsValidIndex(Selected) ? RowId() : FString::Printf(TEXT("tab-%s"), *Mode);
}

void UShopViewModel::Back()
{
	if (bConfirm)
	{
		ConfirmNo();
	}
	else
	{
		OnClose.ExecuteIfBound();
	}
}

void UShopViewModel::TabChanged(int32 Index)
{
	Mode = Index == 0 ? TEXT("buy") : TEXT("sell");
	Selected = 0;
	Quantity = 1;
	RefreshPane();
}
```

## 5. Host it

Host it in a `UUserWidget` with a `UFolioWidget` named `Document`, like the [settings screen](settings.md#4-host-it). The differences are names:

- Bind the model as `shop`, and route `OnBack` to `Back`.
- The shoulder buttons switch the `shop-tabs` tabset.
- `NativeTick` calls `FocusElement` with `PendingFocus` until it returns true.

## When it goes wrong

- **Left and right move focus out of the list:** the row lost the library's `list-row` class, which sets `nav: vertical`.
- **Down from a tab does nothing:** the list is a scroll container, and the spatial search from outside does not look inside one. The recipe names the first row with `nav-down`. Keep the `buy-0` and `sell-0` ids.
- **The quantity changes on the wrong item:** `Select` is not being called on focus. The row's `data-event-focus` and `data-event-mouseover` call it, and `Step` acts on the selected row.
- **A purchase goes through with too little coin:** `Trade` and `ConfirmYes` trust `bCanTrade`. Recompute it in `RefreshPane` after anything changes the player's coin.
- **Focus stays behind the question:** `PendingFocus` is not being consumed. The dialog only exists from the next frame.

## Tune it

- **The sell price:** the `/ 2` in `Rebuild`.
- **The most that can be bought at once:** the `99` in `RefreshPane`.
- **Which button the question starts on:** `PendingFocus` in `Trade`.
- **What cannot be afforded looks like:** `.shop-short` rows and the `c-danger` price cell. Keep a cue that is not colour, such as the dimmed name and the `Shortfall` line.
- **List height:** `.shop .list`, 330 dp, six rows. Longer stock scrolls.
- **The coin:** `.shop-coin`. Replace it with your currency's icon as an `<img>`.

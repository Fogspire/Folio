# A crafting screen

A recipe list, the ingredients for the chosen recipe with what you have against what it takes, a quantity, and a craft button. Holding the button with the mouse fills a ring, and the items are made when it closes. A pad or a keyboard press starts the same ring, and Back cancels it.

![Left, crafting two campfire kits with the ring two thirds full. Right, a stone axe with two ingredients short and the button disabled](images/crafting.png)

The markup is the `crafting.rml` recipe, with a mock in `UI/mock/crafting.json`. Open it in Studio from **Library > Recipes**. Your game owns the recipes, the inventory and how long a craft takes.

---

## 1. The model

Copy `rcss/recipes/crafting.rml` into your `UI/screens/`. It binds:

| Name | Type | |
|---|---|---|
| `Recipes` | array | `Name`, and `Count`: how many the player can make now. 0 dims the row |
| `Selected` | int | The recipe on the right |
| `SelectedName`, `SelectedText` | string | Its name and description |
| `Ingredients` | array | `Name`, `Have`, `Need` (already times the quantity) and `bEnough` |
| `Quantity`, `MaxQuantity` | int | The slider, 1 to `MaxQuantity` |
| `bCanCraft` | bool | Every ingredient is enough. False disables the button and says why |
| `bCrafting` | bool | The ring is running |
| `CraftProgress` | float | 0 to 1 |

And these commands:

| Command | Raised by |
|---|---|
| `SelectRecipe(i)` | Focusing or clicking a recipe |
| `SetQuantity(n)` | The quantity slider |
| `CraftPress` | Mouse down on the craft button |
| `CraftRelease` | Mouse up on it |
| `CraftLeave` | The mouse leaving it |
| `CraftClick` | A click, or confirm on a keyboard or pad |

The ingredients show a tick or a cross as well as a colour, so a missing one reads without colour vision.

## 2. The view model

```cpp
// CraftingScreen.h
#pragma once

#include "Containers/Ticker.h"
#include "UObject/Object.h"
#include "CraftingScreen.generated.h"

USTRUCT(BlueprintType)
struct FCraftRecipeRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Crafting") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 Count = 0;
};

USTRUCT(BlueprintType)
struct FCraftIngredientRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Crafting") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 Have = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 Need = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") bool bEnough = false;
};

UCLASS()
class UCraftingScreen : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") TArray<FCraftRecipeRow> Recipes;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 Selected = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") FString SelectedName;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") FString SelectedText;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") TArray<FCraftIngredientRow> Ingredients;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 Quantity = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") int32 MaxQuantity = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") bool bCanCraft = false;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") bool bCrafting = false;
	UPROPERTY(BlueprintReadOnly, Category = "Crafting") float CraftProgress = 0.f;

	UFUNCTION(BlueprintCallable, Category = "Crafting") void SelectRecipe(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Crafting") void SetQuantity(float Value);
	UFUNCTION(BlueprintCallable, Category = "Crafting") void CraftPress();
	UFUNCTION(BlueprintCallable, Category = "Crafting") void CraftRelease();
	UFUNCTION(BlueprintCallable, Category = "Crafting") void CraftLeave();
	UFUNCTION(BlueprintCallable, Category = "Crafting") void CraftClick();

	/** Back on the screen: cancels a craft in progress. False when there was none, so the screen can close. */
	bool Cancel();

	void Open();
	void Close();

private:
	bool Tick(float DeltaTime);
	void Start();
	void Refresh();

	FTSTicker::FDelegateHandle TickHandle;
	bool bHolding = false;
	bool bSwallowClick = false;
};
```

`Refresh` is yours: it fills `Recipes`, `Ingredients`, `MaxQuantity` and `bCanCraft` from your recipe data and the player's inventory, multiplying each ingredient's `Need` by `Quantity`.

## 3. The hold and the press

A mouse press raises `mousedown`, then `mouseup`, then `click`. A pad or a keyboard raises only `click`, once per press. So the mouse holds and the rest press:

```cpp
void UCraftingScreen::CraftPress()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::CraftPress);

	bHolding = true;
	Start();
}

void UCraftingScreen::CraftRelease()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::CraftRelease);

	// The click that follows this mouse up belongs to the hold.
	bSwallowClick = bHolding;
	CraftLeave();
}

void UCraftingScreen::CraftLeave()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::CraftLeave);

	if (bHolding)
	{
		bHolding = false;
		Cancel();
	}
}

void UCraftingScreen::CraftClick()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::CraftClick);

	if (bSwallowClick)
	{
		bSwallowClick = false;
		return;
	}
	Start();
}

void UCraftingScreen::Start()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::Start);

	// A held Enter repeats its click, so a second start while running is ignored rather than cancelling.
	if (bCanCraft && !bCrafting)
	{
		bCrafting = true;
		CraftProgress = 0.f;
	}
}

bool UCraftingScreen::Cancel()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::Cancel);

	const bool bWasCrafting = bCrafting;
	bCrafting = false;
	CraftProgress = 0.f;
	return bWasCrafting;
}
```

## 4. Run the ring

Tick on `FTSTicker`, so the ring runs over a paused game:

```cpp
void UCraftingScreen::Open()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::Open);

	Refresh();
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UCraftingScreen::Tick));
}

void UCraftingScreen::Close()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::Close);

	Cancel();
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
}

bool UCraftingScreen::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CraftingScreen::Tick);

	if (bCrafting)
	{
		CraftProgress = FMath::Min(1.f, CraftProgress + DeltaTime / SecondsPerCraft);
		if (CraftProgress >= 1.f)
		{
			MakeItems(Selected, Quantity);   // your inventory code
			bCrafting = false;
			CraftProgress = 0.f;
			Refresh();
		}
	}
	return true;
}
```

## 5. Bind it

```cpp
Screen = NewObject<UCraftingScreen>(this);
Screen->Open();

Document->BindViewModel(TEXT("crafting"), Screen);
Document->LoadDocument(TEXT("UI/screens/crafting.rml"));
Document->OnBack.AddDynamic(this, &UMyCraftingWidget::HandleBack);
```

`HandleBack` is a `UFUNCTION` that calls `Screen->Cancel()` and closes the screen only when it returns false. After `SelectRecipe` and `SetQuantity`, call `Refresh`. To come back to the recipe the player left on, call `Document->FocusElement(TEXT("recipe-current"))`.

## When it goes wrong

- **Every mouse press starts the craft again as soon as it is cancelled:** the click after `mouseup` was not swallowed. Set `bSwallowClick` in `CraftRelease`.
- **A pad press is ignored after the mouse was dragged off the button:** `CraftLeave` set the swallow flag. Only `CraftRelease` sets it, because a release off the button raises no click.
- **Holding Enter cancels and restarts the craft:** a held key repeats its click. `Start` ignores a start while one is running.
- **The ring stops while the game is paused:** it ticks on a world timer. Use `FTSTicker`.
- **The slider does nothing:** `SetQuantity` did not call `Refresh`, so `Ingredients` still shows one craft's worth.
- **Left from the craft button lands on the wrong recipe:** the selected row lost its id. `recipe-current` is set from `Selected`, so keep `Selected` current in `SelectRecipe`.

## Tune it

- **Craft time:** `SecondsPerCraft`. Multiply by `Quantity` for one long craft, or make one item per ring and restart it.
- **The labels:** with a mouse the button reads **Hold to craft**, and with a keyboard or pad it reads **Craft**. The `folio-device-mouse` body class picks one. See [telling a document what the player is holding](../input_and_navigation.md#telling-a-document-what-the-player-is-holding).
- **Ring size:** `.crafting-ring-box` and `.crafting-ring`, and the `16, 16, 13` centre and radius in both `arc` expressions.
- **A hold on the pad too:** bind your own craft action outside Folio and drive `bCrafting` from its start and end. Keep the press for players who cannot hold.

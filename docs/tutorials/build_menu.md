# A build menu

A build and production menu for a strategy game, with categories along the top, a grid of what can be built with its cost and hotkey, and the production queue underneath. An item the player cannot build is greyed out with a lock, and the pane beside the grid says why.

![The Military category with Standard Bearer focused, its wood cost in red, a lock on it and the pane reading Needs 15 more wood, and a Swordsman 62% through production at the front of the queue](images/build_menu.png)

The markup is the `build_menu.rml` recipe, with a mock in `UI/mock/build_menu.json`. Open it in Studio from **Library > Recipes**. This page writes the game side: the model, the rules for what can be built, and the hotkeys.

---

## 1. Start from the recipe

Copy `rcss/recipes/build_menu.rml` into your `UI/screens/`. The panel sits bottom-right, and only the panel takes the mouse.

The model it binds:

| Name | Type | |
|---|---|---|
| `Categories` | array | One row per category tab, each with a `Name` |
| `Category` | int | The open category |
| `Items` | array | What the open category can build |
| `SelectedName`, `SelectedText` | text | The pane, for whichever item `SelectItem` last named |
| `SelectedGold`, `SelectedWood` | int | Its cost |
| `SelectedTime` | string | `25 s` |
| `SelectedReason` | text | Why it cannot be built. Empty hides the line |
| `Queue` | array | In production. The first row is being built |
| `QueueMax` | int | Slots in the queue |
| `SetCategory(i)` | command | A category was clicked or confirmed |
| `SelectItem(i)` | command | An item was focused or hovered |
| `Build(i)` | command | An item was clicked or confirmed |
| `Cancel(i)` | command | A queued item was clicked or confirmed |

Each row of `Items` has `Name`, `Icon` (`spear`, `bow`, `sword`, `shield`, `banner`, `tower` or `cross`), `Hotkey`, `Gold`, `Wood`, `bGoldShort`, `bWoodShort`, `bAvailable` and `Reason`. Each row of `Queue` has `Name`, `Icon`, `Progress` (0 to 1) and `Remaining`.

An item that cannot be built is still focusable. A player on a pad can reach it and read why, and `Build` refuses it.

## 2. The model

```cpp
USTRUCT(BlueprintType)
struct FBuildCategory
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
};

USTRUCT(BlueprintType)
struct FBuildItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) FString Hotkey;
	UPROPERTY(BlueprintReadOnly) int32 Gold = 0;
	UPROPERTY(BlueprintReadOnly) int32 Wood = 0;
	UPROPERTY(BlueprintReadOnly) bool bGoldShort = false;
	UPROPERTY(BlueprintReadOnly) bool bWoodShort = false;
	UPROPERTY(BlueprintReadOnly) bool bAvailable = true;
	UPROPERTY(BlueprintReadOnly) FText Reason;
};

USTRUCT(BlueprintType)
struct FQueuedItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) float Progress = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Remaining;
};

/** What the game knows about one thing it can build. Not bound: the document never reads it. */
struct FBuildable
{
	FText Name;
	FText Text;
	FString Icon;
	FKey Hotkey;
	int32 Gold = 0;
	int32 Wood = 0;
	float Seconds = 20.f;
	FText Requires;
	bool bRequirementMet = true;
};

UCLASS()
class UBuildMenu : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FBuildCategory> Categories;
	UPROPERTY(BlueprintReadOnly) int32 Category = 0;
	UPROPERTY(BlueprintReadOnly) TArray<FBuildItem> Items;
	UPROPERTY(BlueprintReadOnly) FText SelectedName;
	UPROPERTY(BlueprintReadOnly) FText SelectedText;
	UPROPERTY(BlueprintReadOnly) int32 SelectedGold = 0;
	UPROPERTY(BlueprintReadOnly) int32 SelectedWood = 0;
	UPROPERTY(BlueprintReadOnly) FString SelectedTime;
	UPROPERTY(BlueprintReadOnly) FText SelectedReason;
	UPROPERTY(BlueprintReadOnly) TArray<FQueuedItem> Queue;
	UPROPERTY(BlueprintReadOnly) int32 QueueMax = 5;

	UFUNCTION(BlueprintCallable) void SetCategory(int32 Index);
	UFUNCTION(BlueprintCallable) void SelectItem(int32 Index);
	UFUNCTION(BlueprintCallable) void Build(int32 Index);
	UFUNCTION(BlueprintCallable) void Cancel(int32 Index);

	/** Hotkeys and the shoulder buttons, claimed from the document. */
	UFUNCTION() void HandleKey(FKey Key);

	/** Rebuilds the grid and the pane. Call it when the stockpile or the queue changes. */
	void Refresh();

	/** One page of buildables per category, filled by the game. */
	TArray<TArray<FBuildable>> Catalogue;
	int32 Gold = 0;
	int32 Wood = 0;

private:
	FText WhyNot(const FBuildable& Item) const;

	int32 Selected = 0;
};
```

Folio binds only `BlueprintReadOnly` properties and `BlueprintCallable` commands. See [data binding](../data_binding.md).

## 3. The rules

```cpp
FText UBuildMenu::WhyNot(const FBuildable& Item) const
{
	if (!Item.bRequirementMet)
	{
		return FText::Format(NSLOCTEXT("Build", "Requires", "Requires a {0}"), Item.Requires);
	}
	if (Wood < Item.Wood)
	{
		return FText::Format(NSLOCTEXT("Build", "NeedsWood", "Needs {0} more wood"), Item.Wood - Wood);
	}
	if (Gold < Item.Gold)
	{
		return FText::Format(NSLOCTEXT("Build", "NeedsGold", "Needs {0} more gold"), Item.Gold - Gold);
	}
	if (Queue.Num() >= QueueMax)
	{
		return NSLOCTEXT("Build", "QueueFull", "The queue is full");
	}
	return FText::GetEmpty();
}

void UBuildMenu::Refresh()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildMenu::Refresh);

	const TArray<FBuildable>& Page = Catalogue[Category];
	Items.SetNum(Page.Num());
	for (int32 Index = 0; Index < Page.Num(); ++Index)
	{
		const FBuildable& From = Page[Index];
		FBuildItem& Item = Items[Index];
		Item.Name = From.Name;
		Item.Icon = From.Icon;
		Item.Hotkey = From.Hotkey.GetDisplayName().ToString();
		Item.Gold = From.Gold;
		Item.Wood = From.Wood;
		Item.bGoldShort = Gold < From.Gold;
		Item.bWoodShort = Wood < From.Wood;
		Item.Reason = WhyNot(From);
		Item.bAvailable = Item.Reason.IsEmpty();
	}

	if (Page.IsValidIndex(Selected))
	{
		const FBuildable& From = Page[Selected];
		SelectedName = From.Name;
		SelectedText = From.Text;
		SelectedGold = From.Gold;
		SelectedWood = From.Wood;
		SelectedTime = FString::Printf(TEXT("%.0f s"), From.Seconds);
		SelectedReason = Items[Selected].Reason;
	}
}

void UBuildMenu::SetCategory(int32 Index)
{
	Category = FMath::Clamp(Index, 0, Catalogue.Num() - 1);
	Selected = 0;
	Refresh();
}

void UBuildMenu::SelectItem(int32 Index)
{
	Selected = Index;
	Refresh();
}

void UBuildMenu::Build(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildMenu::Build);

	SelectItem(Index);
	if (!Items.IsValidIndex(Index) || !Items[Index].bAvailable)
	{
		// Refused. Play the game's error sound here; the pane already says why.
		return;
	}

	const FBuildable& From = Catalogue[Category][Index];
	Gold -= From.Gold;
	Wood -= From.Wood;
	FQueuedItem& Queued = Queue.AddDefaulted_GetRef();
	Queued.Name = From.Name;
	Queued.Icon = From.Icon;
	Refresh();
}

void UBuildMenu::Cancel(int32 Index)
{
	if (Queue.IsValidIndex(Index))
	{
		// Refund here, from whatever the queued item cost.
		Queue.RemoveAt(Index);
		Refresh();
	}
}
```

The production building ticks the front of the queue. Write its `Progress` and `Remaining` each frame, and remove it when it finishes. The bar is a `scaleX` on a fixed box and costs no layout.

## 4. Open it, with hotkeys

The game claims each hotkey and the shoulder buttons, and they reach `HandleKey` instead of the document. A claimed key arrives before navigation: `W` builds rather than moving focus up.

```cpp
Menu = NewObject<UBuildMenu>(this);
// Fill Categories and Catalogue here, then:
Menu->Refresh();

Document->BindViewModel(TEXT("build_menu"), Menu);
Document->LoadDocument(TEXT("UI/screens/build_menu.rml"));
Document->SetPassThroughEmptySpace(true);

for (const TArray<FBuildable>& Page : Menu->Catalogue)
{
	for (const FBuildable& Item : Page)
	{
		Document->ClaimKey(Item.Hotkey);
	}
}
Document->ClaimKey(EKeys::Gamepad_LeftShoulder);
Document->ClaimKey(EKeys::Gamepad_RightShoulder);
Document->OnUnclaimedKey.AddDynamic(Menu, &UBuildMenu::HandleKey);
```

```cpp
void UBuildMenu::HandleKey(FKey Key)
{
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		const int32 Step = Key == EKeys::Gamepad_RightShoulder ? 1 : Catalogue.Num() - 1;
		SetCategory((Category + Step) % Catalogue.Num());
		return;
	}

	const int32 Index = Catalogue[Category].IndexOfByPredicate([&Key](const FBuildable& Item) { return Item.Hotkey == Key; });
	if (Index != INDEX_NONE)
	{
		Build(Index);
	}
}
```

Bind `OnBack` to close the menu, since Escape and the pad's back button arrive there. With `bPassThroughEmptySpace`, a click outside the panel reaches the game.

## When it goes wrong

- **A hotkey moves focus instead of building:** the key was not claimed. `W`, `A`, `S` and `D` navigate unless the document claims them.
- **The shoulder buttons move focus instead of switching category:** they were not claimed. Unclaimed, they move through the tab order.
- **Clicks on the world do nothing while the menu is open:** `bPassThroughEmptySpace` is off, and the full-screen document takes the clicks.
- **A locked item cannot be focused:** it was given the `disabled` attribute or `.is-disabled`, which takes it out of navigation. The recipe uses `.build-menu-short` for the look and leaves it focusable.
- **The pane shows the wrong item after switching category:** `Selected` is an index into the old page. Reset it in `SetCategory`.
- **Confirm does nothing in Studio:** expected. The commands only run once the game binds the model.

## Tune it

- **Columns:** `.build-menu-grid` is 360dp wide for four 84dp tiles with 8dp between. Add 92dp per column.
- **Icons:** each is a `<path>` in a 24-unit box under `.build-menu-art`, picked by `data-if` on `Icon`. The queue repeats them under `.build-menu-queue-art`.
- **Costs:** a third resource is another `.build-menu-cost` span with its own icon, and another `bShort` field. The `build-menu-short-cost` red is the recipe's own, brighter than the theme's danger red, because the theme's is too dark on a raised tile.
- **Hotkey badges:** `.build-menu-key`. They hide while a pad is in use, from the `folio-input-gamepad` body class.
- **Queue length:** `QueueMax`.

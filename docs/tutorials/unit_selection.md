# A unit selection panel

The panel at the bottom of a strategy HUD that shows what is selected. One unit shows its portrait, health, current order and stats. Several show a portrait each with a health bar, grouped by type, with the active group lit.

![Twelve units in three groups with the spearmen active, and below it the same panel with one spearman selected showing health 212 of 320 and its stats](images/unit_selection.png)

The markup is the `unit_selection.rml` recipe, with a mock in `UI/mock/selection.json`. Set `bSingle` to `true` in the mock to see the single-unit view. Open it in Studio from **Library > Recipes**.

---

## 1. Put the panel in your HUD

Copy `rcss/recipes/unit_selection.rml` into your `UI/hud/`. The panel sits bottom-centre, and only the panel takes the mouse.

The model it binds:

| Name | Type | |
|---|---|---|
| `bSingle` | bool | One unit is selected. Shows its details instead of the portraits |
| `Count` | int | Units selected |
| `Name`, `Order` | text | The single unit, and what it is doing |
| `Kind` | string | Its icon: `spear`, `bow`, `sword`, `shield` or `cross` |
| `Health`, `MaxHealth` | int | |
| `Attack`, `Armour` | int | |
| `Range`, `Speed` | float | |
| `Groups` | array | One row per unit type: `Name`, `Count`, `bActive` |
| `Units` | array | One row per unit, grouped by type in the same order as `Groups` |
| `SelectUnit(id)` | command | A portrait was clicked or confirmed |
| `CentreCamera` | command | The single unit's portrait was clicked or confirmed |

Each row of `Units`:

| Name | Type | |
|---|---|---|
| `Id` | int | Your handle for the unit, passed back to `SelectUnit` |
| `Name` | text | Read aloud |
| `Kind` | string | Icon, as above |
| `Health` | float | 0 to 1 |
| `bActive` | bool | In the active group |
| `bGroupStart` | bool | First of its type. Leaves a gap before it |

`Units` is one flat array rather than an array inside each group. A view model binds arrays at its top level only. An array inside an array row is not bound.

## 2. The model

```cpp
USTRUCT(BlueprintType)
struct FSelectionGroup
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) int32 Count = 0;
	UPROPERTY(BlueprintReadOnly) bool bActive = false;
};

USTRUCT(BlueprintType)
struct FSelectedUnit
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) int32 Id = 0;
	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FString Kind;
	UPROPERTY(BlueprintReadOnly) float Health = 1.f;
	UPROPERTY(BlueprintReadOnly) bool bActive = false;
	UPROPERTY(BlueprintReadOnly) bool bGroupStart = false;
};

UCLASS()
class USelectionPanel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) bool bSingle = false;
	UPROPERTY(BlueprintReadOnly) int32 Count = 0;
	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) FString Kind;
	UPROPERTY(BlueprintReadOnly) FText Order;
	UPROPERTY(BlueprintReadOnly) int32 Health = 0;
	UPROPERTY(BlueprintReadOnly) int32 MaxHealth = 1;
	UPROPERTY(BlueprintReadOnly) int32 Attack = 0;
	UPROPERTY(BlueprintReadOnly) int32 Armour = 0;
	UPROPERTY(BlueprintReadOnly) float Range = 0.f;
	UPROPERTY(BlueprintReadOnly) float Speed = 0.f;
	UPROPERTY(BlueprintReadOnly) TArray<FSelectionGroup> Groups;
	UPROPERTY(BlueprintReadOnly) TArray<FSelectedUnit> Units;

	UFUNCTION(BlueprintCallable) void SelectUnit(int32 Id);
	UFUNCTION(BlueprintCallable) void CentreCamera();

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSelectOnly, AMyUnit*);
	FOnSelectOnly OnSelectOnly;

	/** Call when the selection changes, and each frame while it is up so health follows. */
	void Refresh(const TArray<AMyUnit*>& Selection, int32 ActiveType);

private:
	TArray<TWeakObjectPtr<AMyUnit>> Selected;
};
```

`AMyUnit` stands for your unit class. The code below reads its `TypeIndex`, `TypeName`, `Icon`, health and stats.

## 3. Fill it from the selection

Sort by type so each type's units are together, then write one row per unit and one row per type:

```cpp
void USelectionPanel::Refresh(const TArray<AMyUnit*>& Selection, int32 ActiveType)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SelectionPanel::Refresh);

	TArray<AMyUnit*> Sorted = Selection;
	Sorted.StableSort([](const AMyUnit& A, const AMyUnit& B) { return A.TypeIndex < B.TypeIndex; });

	Selected.Reset();
	Units.SetNum(Sorted.Num());
	Groups.Reset();
	for (int32 Index = 0; Index < Sorted.Num(); ++Index)
	{
		const AMyUnit* Unit = Sorted[Index];
		const bool bStart = Index == 0 || Sorted[Index - 1]->TypeIndex != Unit->TypeIndex;
		if (bStart)
		{
			FSelectionGroup& Group = Groups.AddDefaulted_GetRef();
			Group.Name = Unit->TypeName;
			Group.bActive = Unit->TypeIndex == ActiveType;
		}
		++Groups.Last().Count;

		FSelectedUnit& Row = Units[Index];
		Row.Id = Index;
		Row.Name = Unit->TypeName;
		Row.Kind = Unit->Icon;
		Row.Health = Unit->Health / FMath::Max(1.f, Unit->MaxHealth);
		Row.bActive = Unit->TypeIndex == ActiveType;
		Row.bGroupStart = bStart;
		Selected.Add(Sorted[Index]);
	}

	Count = Sorted.Num();
	bSingle = Count == 1;
	if (bSingle)
	{
		const AMyUnit* Unit = Sorted[0];
		Name = Unit->TypeName;
		Kind = Unit->Icon;
		Order = Unit->GetOrderText();
		Health = FMath::RoundToInt(Unit->Health);
		MaxHealth = FMath::RoundToInt(Unit->MaxHealth);
		Attack = Unit->Attack;
		Armour = Unit->Armour;
		Range = Unit->Range;
		Speed = Unit->Speed;
	}
}

void USelectionPanel::SelectUnit(int32 Id)
{
	if (Selected.IsValidIndex(Id) && Selected[Id].IsValid())
	{
		// Hand the unit to your selection system. It calls Refresh with the new selection.
		OnSelectOnly.Broadcast(Selected[Id].Get());
	}
}
```

Your selection system listens to `OnSelectOnly` and replaces the selection with that unit. `CentreCamera` moves the camera to the single unit.

Bind the panel as `selection` and host it like any HUD document, with `SetPassThroughEmptySpace(true)` so clicks outside the panel reach the world.

## When it goes wrong

- **The portraits are empty in the game but fine in Studio:** the units were put in an array inside each group. Studio's mock is JSON and nests freely; a view model binds top-level arrays only. Keep `Units` flat.
- **A type's units are split across the panel:** `Units` is not sorted by type. `bGroupStart` and the group rows assume each type is together.
- **Clicking a portrait selects the wrong unit:** `Id` is an index into `Selected`, and the two were filled from different orders. Fill both in the same loop.
- **Health bars freeze:** `Refresh` only runs when the selection changes. Call it each frame while the panel is up.
- **The focus ring and the active group look alike:** the active group is a lighter tile and a gold name, the focused tile has the ring. Keep them different if you restyle either.

## Tune it

- **Health colours:** `.unit-selection-health-fill`, `.unit-selection-health-fill.unit-selection-hurt` below 60% and `.unit-selection-health-fill.unit-selection-low` below 30%. The bar's length shows the health, so the colour is a second cue.
- **Portraits:** a `<path>` per kind in a 24-unit box under `.unit-selection-art`. Replace them with sprites from your atlas: `<img data-attr-sprite="u.Kind"/>`.
- **How many per row:** the panel is 760dp wide and a portrait 52dp with its margin. Change `.unit-selection`'s `width` and its `margin-left` together.
- **Stats:** each is a `.unit-selection-stat` with a caption and a value. Add or remove them in the single-unit block.
- **Gap between types:** `margin-left` on `.unit-selection-unit.unit-selection-group-start`.

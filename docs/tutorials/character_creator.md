# A character creator

The character stands on the left. On the right are the options for one category at a time, as sliders and colour swatches or as presets to start from. Dragging the character turns it, and the shoulder buttons change category on a pad.

![A placeholder figure beside the Face category: five sliders, eye colour swatches with Hazel picked, and Randomise and Done](images/character_creator.png)

The markup is the `character_creator.rml` recipe, with a mock in `UI/mock/character_creator.json`. Open it in Studio from **Library > Recipes**. The figure in the recipe is a placeholder picture. Your game draws the real character with a scene capture, the same way as **[a paper doll](paper_doll.md)**.

---

## 1. Swap the placeholder for the capture

Copy `rcss/recipes/character_creator.rml` into your `UI/screens/` and change the preview's source to a texture name:

```html
<img class="character-creator-preview" src="folio://creator/preview" folio-label="Character preview"
	data-event-drag="Turn(ev.mouse_delta_x)"/>
```

The preview's height is set and its width comes from the texture, so make the render target 2:3 (512 by 768). For Studio, save a screenshot of the real character at that size as `UI/art/preview/creator/preview.png`.

## 2. The model

| Name | Type | |
|---|---|---|
| `Categories` | array | The tabs: `Name` |
| `Category` | int | The tab showing |
| `Presets` | array | `Name`, `bPicked`. Empty hides the presets |
| `Sliders` | array | `Name`, `Value` (0 to 100). Empty hides the sliders |
| `SwatchTitle` | string | What the swatches colour: `Eyes`, `Skin` |
| `Swatches` | array | `Name`, `Colour` (`#c48a3a`), `bPicked`. Empty hides the swatches |

The commands are `SelectCategory(i)`, `PickPreset(i)`, `SetSlider(i, v)`, `PickSwatch(i)`, `Turn(dx)`, `Randomise` and `Done`.

The game fills the three option arrays for the category that is showing. The tabs have the ids `creator-tab-0`, `creator-tab-1` and so on.

## 3. The view model

```cpp
// CharacterCreator.h
#pragma once

#include "UObject/Object.h"
#include "CharacterCreator.generated.h"

USTRUCT(BlueprintType)
struct FCreatorChoice
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Creator") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") bool bPicked = false;
};

USTRUCT(BlueprintType)
struct FCreatorSlider
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Creator") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") int32 Value = 50;

	/** The morph target this slider drives. */
	FName Morph;
};

USTRUCT(BlueprintType)
struct FCreatorSwatch
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Creator") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") FString Colour;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") bool bPicked = false;

	FLinearColor Linear;
};

UCLASS()
class UCharacterCreator : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Creator") TArray<FCreatorChoice> Categories;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") int32 Category = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") TArray<FCreatorChoice> Presets;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") TArray<FCreatorSlider> Sliders;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") FString SwatchTitle;
	UPROPERTY(BlueprintReadOnly, Category = "Creator") TArray<FCreatorSwatch> Swatches;

	UFUNCTION(BlueprintCallable, Category = "Creator") void SelectCategory(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Creator") void PickPreset(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Creator") void SetSlider(int32 Index, float Value);
	UFUNCTION(BlueprintCallable, Category = "Creator") void PickSwatch(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Creator") void Turn(float DeltaX);
	UFUNCTION(BlueprintCallable, Category = "Creator") void Randomise();
	UFUNCTION(BlueprintCallable, Category = "Creator") void Done();

	/** The staged character the capture sees. */
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> Mesh;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> Material;
	FName SwatchParameter;
	float Yaw = 0.f;

private:
	/** Fills Presets, Sliders and Swatches for Category from your character data. */
	void FillCategory();
};
```

Folio binds only `BlueprintReadOnly` properties and `BlueprintCallable` commands. See **[data binding](../data_binding.md)**.

## 4. Apply each change to the character

```cpp
void UCharacterCreator::SelectCategory(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CharacterCreator::SelectCategory);

	if (Categories.IsValidIndex(Index))
	{
		Category = Index;
		FillCategory();
	}
}

void UCharacterCreator::SetSlider(int32 Index, float Value)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CharacterCreator::SetSlider);

	if (Sliders.IsValidIndex(Index))
	{
		Sliders[Index].Value = FMath::RoundToInt(Value);
		Mesh->SetMorphTarget(Sliders[Index].Morph, Value / 100.f);
	}
}

void UCharacterCreator::PickSwatch(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CharacterCreator::PickSwatch);

	for (int32 Each = 0; Each < Swatches.Num(); ++Each)
	{
		Swatches[Each].bPicked = Each == Index;
	}
	if (Swatches.IsValidIndex(Index))
	{
		Material->SetVectorParameterValue(SwatchParameter, Swatches[Index].Linear);
	}
}

void UCharacterCreator::Turn(float DeltaX)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CharacterCreator::Turn);

	Yaw -= DeltaX * 0.5f;
	Mesh->SetRelativeRotation(FRotator(0.f, Yaw, 0.f));
}
```

A slider in a `data-for` list cannot write its value back through `data-value`, so each one raises `SetSlider` with its row. `PickPreset` and `Randomise` set every morph and colour, then call `FillCategory` so the sliders show the new values.

## 5. Bind it, with the shoulder buttons

The shoulders move focus through the tab order by default. Claim them to switch category instead, and claim the triggers to turn the character on a pad:

```cpp
Creator = NewObject<UCharacterCreator>(this);
// ... fill Categories, then Creator->SelectCategory(0)

Document->RegisterTexture(TEXT("creator/preview"), CaptureTarget);
Document->BindViewModel(TEXT("character_creator"), Creator);
Document->LoadDocument(TEXT("UI/screens/character_creator.rml"));

Document->ClaimKey(EKeys::Gamepad_LeftShoulder);
Document->ClaimKey(EKeys::Gamepad_RightShoulder);
Document->ClaimKey(EKeys::Gamepad_LeftTrigger);
Document->ClaimKey(EKeys::Gamepad_RightTrigger);
Document->OnUnclaimedKey.AddDynamic(this, &UMyCreatorWidget::HandleKey);
```

```cpp
void UMyCreatorWidget::HandleKey(FKey Key)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyCreatorWidget::HandleKey);

	const int32 Count = Creator->Categories.Num();
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		const int32 Step = Key == EKeys::Gamepad_RightShoulder ? 1 : Count - 1;
		Creator->SelectCategory((Creator->Category + Step) % Count);

		// The control that had focus may be gone with the old category.
		Document->FocusElement(FString::Printf(TEXT("creator-tab-%d"), Creator->Category));
	}
	else if (Key == EKeys::Gamepad_LeftTrigger || Key == EKeys::Gamepad_RightTrigger)
	{
		Creator->Turn(Key == EKeys::Gamepad_RightTrigger ? -90.f : 90.f);
	}
}
```

The **LB** and **RB** glyphs beside the tabs show only while a pad is in use.

## When it goes wrong

- **The preview is a grey box or a named placeholder:** the texture is not registered under the name in `src`, or `RegisterTexture` ran on a different widget. Names are global, so prefix them by screen.
- **The character looks squashed:** the render target is not 2:3. The preview takes its width from the texture.
- **A slider moves but the value beside it does not:** `SetSlider` did not write `Value` back to the row.
- **Moving a slider changes the wrong morph:** `Sliders` was rebuilt in a different order from the morphs. Keep each row's `Morph` with it.
- **LB and RB move focus instead of switching category:** the keys are not claimed. Call `ClaimKey` after the document is up.
- **Focus disappears after switching category:** the focused control belonged to the old category. Focus the new tab with `FocusElement`, as above.
- **Up from a swatch jumps to the tabs:** a swatch sits outside the slider column. The swatches start at the same left edge as the sliders, so keep `.setting-label` the same width on both rows.

## Tune it

- **Categories:** `Categories` in the model. A category can show any of the three kinds of option.
- **Preview size:** `height` on `.character-creator-preview`.
- **Turn speed:** the `0.5f` in `Turn`, and the trigger step.
- **Swatch size:** `.character-creator-swatch`, and `.character-creator-picked-mark`'s `left` and `top`, which centre the picked mark.
- **Lighting and background:** the capture rig, covered in [a paper doll](paper_doll.md).

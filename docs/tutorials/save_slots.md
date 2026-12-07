# Save and load slots

Save slots that show where and when each save was made, with a picture of the place. Saving over a slot and deleting one both ask first, with **Keep** focused, and a player mashing confirm keeps their save.

![Three saves with thumbnails, place names, dates and play times, an empty slot below, and Save, Delete and Back prompts](images/save_slots.png)

The markup is the `save_slots.rml` recipe, with a mock in `UI/mock/save_slots.json`. Open it in Studio from **Library > Recipes**. Your game supplies the saves and a picture for each.

---

## 1. The model

Copy `rcss/recipes/save_slots.rml` into your `UI/screens/`. The same document saves and loads; `Mode` decides which.

| Name | Type | |
|---|---|---|
| `Mode` | string | `save` or `load`. Loading skips empty slots |
| `Slots` | array | Newest first. The first row takes focus, and it is the likeliest choice |
| `bCanDelete` | bool | The focused slot holds a save. Shows the Delete prompt |
| `Confirm` | string | Empty, `overwrite` or `delete`: which question is up |
| `ConfirmName` | string | Which save the question is about |

Each row of `Slots`:

| Name | Type | |
|---|---|---|
| `bEmpty` | bool | Nothing saved here |
| `Thumbnail` | string | An image source, `folio://save_2` for a texture you registered |
| `Location` | string | Where it was saved |
| `PlayTime` | string | `12h 40m` |
| `Timestamp` | string | When it was saved |

The commands are `Choose(index)`, `Select(index)`, `Delete`, `ConfirmYes`, `ConfirmNo` and `Back`. A row calls `Select` when it takes focus or the mouse moves over it, so `Delete` and the prompts act on that row. The confirm prompt calls `Choose(-1)`, which means the selected row.

## 2. The view model

```cpp
// SaveSlotsViewModel.h
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "SaveSlotsViewModel.generated.h"

class UFolioWidget;

USTRUCT(BlueprintType)
struct FSaveSlotRow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Saves") bool bEmpty = true;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString Thumbnail;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString Location;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString PlayTime;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString Timestamp;

	UPROPERTY() FString SlotName;
};

UCLASS()
class USaveSlotsViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString Mode = TEXT("load");
	UPROPERTY(BlueprintReadOnly, Category = "Saves") TArray<FSaveSlotRow> Slots;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") bool bCanDelete = false;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString Confirm;
	UPROPERTY(BlueprintReadOnly, Category = "Saves") FString ConfirmName;

	UFUNCTION(BlueprintCallable, Category = "Saves") void Choose(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Saves") void Select(int32 Index);
	UFUNCTION(BlueprintCallable, Category = "Saves") void Delete();
	UFUNCTION(BlueprintCallable, Category = "Saves") void ConfirmYes();
	UFUNCTION(BlueprintCallable, Category = "Saves") void ConfirmNo();
	UFUNCTION(BlueprintCallable, Category = "Saves") void Back();

	/** Reads every slot and registers its picture with the document. */
	void Fill(UFolioWidget* Document, const TArray<FString>& SlotNames);

	DECLARE_DELEGATE_OneParam(FSlotAction, const FString& /*SlotName*/);
	FSlotAction OnSave;
	FSlotAction OnLoad;
	FSimpleDelegate OnClose;

	/** An element the screen should focus as soon as it exists. */
	FString PendingFocus;

private:
	void Ask(const TCHAR* Question);

	int32 Selected = 0;
	int32 Pending = INDEX_NONE;
};
```

## 3. Fill the slots

Here a save is a `UMySaveGame` with `Location`, `PlaySeconds` and `SavedAt`, and its picture is a PNG written beside it when it was saved, for example with `FScreenshotRequest::RequestScreenshot`.

```cpp
// SaveSlotsViewModel.cpp
#include "SaveSlotsViewModel.h"

#include "FolioWidget.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "MySaveGame.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void USaveSlotsViewModel::Fill(UFolioWidget* Document, const TArray<FString>& SlotNames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveSlotsViewModel::Fill);

	TArray<TPair<FDateTime, FSaveSlotRow>> Saved;
	TArray<FSaveSlotRow> Empty;
	for (const FString& SlotName : SlotNames)
	{
		FSaveSlotRow Row;
		Row.SlotName = SlotName;
		const UMySaveGame* Save = Cast<UMySaveGame>(UGameplayStatics::LoadGameFromSlot(SlotName, 0));
		if (!Save)
		{
			Empty.Add(Row);
			continue;
		}

		Row.bEmpty = false;
		Row.Location = Save->Location.ToString();
		Row.PlayTime = FString::Printf(TEXT("%dh %02dm"), Save->PlaySeconds / 3600, Save->PlaySeconds / 60 % 60);
		Row.Timestamp = FText::AsDateTime(Save->SavedAt, EDateTimeStyle::Medium, EDateTimeStyle::Short).ToString();

		const FString Picture = FPaths::ProjectSavedDir() / TEXT("SaveGames") / SlotName + TEXT(".png");
		if (UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(Picture))
		{
			const FName Name(TEXT("save_") + SlotName);
			Document->RegisterTexture(Name, Texture);
			Row.Thumbnail = TEXT("folio://") + Name.ToString();
		}
		Saved.Emplace(Save->SavedAt, Row);
	}

	Saved.Sort([](const auto& A, const auto& B) { return A.Key > B.Key; });
	Slots.Reset();
	for (const auto& Entry : Saved)
	{
		Slots.Add(Entry.Value);
	}
	Slots.Append(Empty);
	Select(FMath::Min(Selected, Slots.Num() - 1));
}
```

Fill it before the document loads. The first row has to exist when `autofocus` runs.

## 4. Choose, overwrite and delete

```cpp
void USaveSlotsViewModel::Select(int32 Index)
{
	if (Slots.IsValidIndex(Index))
	{
		Selected = Index;
		bCanDelete = !Slots[Index].bEmpty;
	}
}

void USaveSlotsViewModel::Choose(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveSlotsViewModel::Choose);

	Select(Index < 0 ? Selected : Index);
	const FSaveSlotRow& Row = Slots[Selected];
	if (Mode == TEXT("load"))
	{
		if (!Row.bEmpty)
		{
			OnLoad.ExecuteIfBound(Row.SlotName);
		}
	}
	else if (Row.bEmpty)
	{
		OnSave.ExecuteIfBound(Row.SlotName);
	}
	else
	{
		Ask(TEXT("overwrite"));
	}
}

void USaveSlotsViewModel::Delete()
{
	if (bCanDelete && Confirm.IsEmpty())
	{
		Ask(TEXT("delete"));
	}
}

void USaveSlotsViewModel::Ask(const TCHAR* Question)
{
	Pending = Selected;
	Confirm = Question;
	ConfirmName = Slots[Pending].Location + TEXT("  ·  ") + Slots[Pending].PlayTime;
	PendingFocus = TEXT("confirm-keep");
}

void USaveSlotsViewModel::ConfirmYes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveSlotsViewModel::ConfirmYes);

	const FString SlotName = Slots[Pending].SlotName;
	if (Confirm == TEXT("overwrite"))
	{
		OnSave.ExecuteIfBound(SlotName);
	}
	else
	{
		UGameplayStatics::DeleteGameInSlot(SlotName, 0);
		Slots[Pending] = FSaveSlotRow{};
		Slots[Pending].SlotName = SlotName;
		bCanDelete = false;
	}
	ConfirmNo();
}

void USaveSlotsViewModel::ConfirmNo()
{
	Confirm.Reset();
	PendingFocus = FString::Printf(TEXT("slot-%d"), Pending);
}

void USaveSlotsViewModel::Back()
{
	if (!Confirm.IsEmpty())
	{
		ConfirmNo();
	}
	else
	{
		OnClose.ExecuteIfBound();
	}
}
```

## 5. Host it

A `UUserWidget` with a `UFolioWidget` named `Document`, like the [settings screen](settings.md#4-host-it). The parts that differ:

```cpp
void USaveSlotsScreen::Open(bool bSaving)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveSlotsScreen::Open);

	Model = NewObject<USaveSlotsViewModel>(this);
	Model->Mode = bSaving ? TEXT("save") : TEXT("load");
	Model->Fill(Document, MySlotNames);
	Model->OnClose.BindUObject(this, &UUserWidget::RemoveFromParent);
	Document->BindViewModel(TEXT("save_slots"), Model);

	Document->OnBack.AddDynamic(this, &USaveSlotsScreen::HandleBack);
	Document->ClaimKey(EKeys::Delete);
	Document->ClaimKey(EKeys::Gamepad_FaceButton_Left);
	Document->OnUnclaimedKey.AddDynamic(this, &USaveSlotsScreen::HandleKey);
}

void USaveSlotsScreen::HandleKey(FKey Key)
{
	Model->Delete();
}

void USaveSlotsScreen::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SaveSlotsScreen::NativeTick);

	Super::NativeTick(MyGeometry, InDeltaTime);

	// The dialog is built on the frame after Confirm changes, and focusing it fails until then.
	if (!Model->PendingFocus.IsEmpty() && Document->FocusElement(Model->PendingFocus))
	{
		Model->PendingFocus.Reset();
	}
}
```

`HandleBack` calls `Model->Back()`. Bind `OnSave` and `OnLoad` to your own save and load, and call `Fill` again after a save so the slot shows its new picture.

## When it goes wrong

- **The first press of confirm saves over a slot without asking:** the slot's `bEmpty` is true. `Fill` marks a slot empty when `LoadGameFromSlot` returns nothing, which includes a save of another class.
- **A thumbnail is a magenta placeholder in the preview:** the preview cannot reach a `folio://` texture. The mock points at PNGs instead, and `UI/art/preview/<name>.png` stands in for a registered name.
- **A thumbnail is blank in the game:** `RegisterTexture` was not called for that name, or the PNG failed to import. `ImportFileAsTexture2D` returns null for a missing file.
- **Delete does nothing on a keyboard:** `Delete` was not claimed. A key RmlUi has a meaning for never reaches `OnUnclaimedKey` unless the screen claims it.
- **Focus stays behind the dialog:** `PendingFocus` is not being consumed. Keep calling `FocusElement` until it returns true.

## Tune it

- **Thumbnail size:** `.save-slots-thumb` and `.save-slots-thumb img`, 144 by 81 dp. Keep 16:9, the shape of the screen the picture was taken from.
- **What a row shows:** the `.save-slots-where` and `.save-slots-when` lines. Add a chapter or a character level as another field.
- **The question's wording:** the `modal-title` and `modal-body` strings, one per `Confirm` value.
- **Which button the dialog starts on:** `PendingFocus` in `Ask`. Keep it on **Keep**.
- **The date format:** the styles passed to `FText::AsDateTime`.

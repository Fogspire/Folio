# Notification toasts

Achievements, pickups and messages slide into the top right, stay for their own time and slide out. The newest goes on top and pushes the rest down. A pickup of something already showing counts up instead of adding a card, and past four cards the oldest leaves early.

![An achievement card with a trophy, an iron ore pickup counted up to three, and a checkpoint message, stacked in the top right](images/toasts.png)

The markup is the `toasts.rml` recipe, with a mock in `UI/mock/toasts.json`. Open it in Studio from **Library > Recipes**. Your game calls one function to show a toast.

---

## 1. Put the toasts in your HUD

Copy `rcss/recipes/toasts.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, so host it on its own or paste its `<style>` and `.toasts` block into an existing HUD document.

The model it binds:

| Name | Type | |
|---|---|---|
| `Toasts` | array | A fixed pool of slots, reused oldest first |

Each row of `Toasts`:

| Name | Type | |
|---|---|---|
| `Kind` | string | `achievement`, `pickup` or `message` |
| `Title` | string | The achievement's name, the item or the message |
| `Count` | string | `×3` on a pickup that has stacked, else empty |
| `Icon` | string | An image source, empty for none |
| `State` | string | `in` while up, `out` while leaving, empty while unused |
| `Row` | int | Place in the stack, 0 at the top |

The slides are keyframes in the recipe. Your code decides what shows, for how long, and in which row.

## 2. The view model and the subsystem

```cpp
// Toasts.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Toasts.generated.h"

class UFolioWidget;

UENUM()
enum class EToastKind : uint8 { Achievement, Pickup, Message };

USTRUCT(BlueprintType)
struct FToast
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Kind;
	UPROPERTY(BlueprintReadOnly) FString Title;
	UPROPERTY(BlueprintReadOnly) FString Count;
	UPROPERTY(BlueprintReadOnly) FString Icon;
	UPROPERTY(BlueprintReadOnly) FString State;
	UPROPERTY(BlueprintReadOnly) int32 Row = 0;
};

UCLASS()
class UToastsViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) TArray<FToast> Toasts;
};

UCLASS()
class UToastsSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Shows a toast. Icon is an image source, such as /UI/art/ore.png or folio:// for a registered texture. */
	void Show(EToastKind Kind, const FText& Title, const FString& Icon = FString());

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UToastsSubsystem, STATGROUP_Tickables); }

private:
	void Leave(int32 Index);
	void Restack();

	struct FLiveToast
	{
		float Age = 0.f;
		float Lifetime = 0.f;
		int32 Order = 0;
		int32 Stack = 1;
	};

	static constexpr int32 MaxShown = 4;

	/** Room for MaxShown cards and two still sliding out. */
	static constexpr int32 PoolSize = MaxShown + 2;

	/** Longer than the recipe's 0.22 s slide out. */
	static constexpr float LeaveTime = 0.25f;

	UPROPERTY() TObjectPtr<UToastsViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;
	TArray<FLiveToast> Live;
	int32 Counter = 0;
};
```

Host the document exactly as [the damage numbers](damage_numbers.md#3-host-the-document) do, with `UToastsViewModel`, `toasts` as the model name, `UI/hud/toasts.rml`, and `Model->Toasts.SetNum(PoolSize)` and `Live.SetNum(PoolSize)` in place of their pool.

## 3. Show a toast

```cpp
void UToastsSubsystem::Show(EToastKind Kind, const FText& Title, const FString& Icon)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ToastsSubsystem::Show);

	static const TCHAR* Kinds[] = { TEXT("achievement"), TEXT("pickup"), TEXT("message") };
	static const float Lifetimes[] = { 5.f, 2.5f, 4.f };
	if (!Model)
	{
		return;
	}

	const FString Text = Title.ToString();
	if (Kind == EToastKind::Pickup)
	{
		for (int32 Index = 0; Index < PoolSize; ++Index)
		{
			FToast& Toast = Model->Toasts[Index];
			if (Toast.State == TEXT("in") && Toast.Kind == Kinds[1] && Toast.Title == Text)
			{
				Toast.Count = FString::Printf(TEXT("×%d"), ++Live[Index].Stack);
				Live[Index].Age = 0.f;
				return;
			}
		}
	}

	int32 Shown = 0;
	int32 Oldest = INDEX_NONE;
	int32 Free = INDEX_NONE;
	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		if (Model->Toasts[Index].State == TEXT("in"))
		{
			++Shown;
			Oldest = Oldest == INDEX_NONE || Live[Index].Order < Live[Oldest].Order ? Index : Oldest;
		}
		else if (Free == INDEX_NONE || Live[Index].Order < Live[Free].Order)
		{
			Free = Index;
		}
	}

	if (Shown >= MaxShown)
	{
		Leave(Oldest);
	}

	FToast& Toast = Model->Toasts[Free];
	Toast.Kind = Kinds[static_cast<int32>(Kind)];
	Toast.Title = Text;
	Toast.Count.Reset();
	Toast.Icon = Icon;
	Toast.State = TEXT("in");
	Live[Free] = { 0.f, Lifetimes[static_cast<int32>(Kind)], ++Counter, 1 };
	Restack();
}
```

Call it from anywhere:

```cpp
if (UToastsSubsystem* Toasts = GetWorld()->GetSubsystem<UToastsSubsystem>())
{
	Toasts->Show(EToastKind::Pickup, Item->DisplayName, TEXT("/UI/art/ore.png"));
}
```

## 4. Lifetimes and the stack

Each frame, age the cards. A card past its lifetime slides out, and once it has gone its slot is free and the cards below it move up.

```cpp
void UToastsSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ToastsSubsystem::Tick);

	if (!Model)
	{
		return;
	}

	bool bFinished = false;
	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		FToast& Toast = Model->Toasts[Index];
		if (Toast.State.IsEmpty())
		{
			continue;
		}

		Live[Index].Age += DeltaTime;
		if (Toast.State == TEXT("in") && Live[Index].Age > Live[Index].Lifetime)
		{
			Leave(Index);
		}
		else if (Toast.State == TEXT("out") && Live[Index].Age > LeaveTime)
		{
			Toast.State.Reset();
			bFinished = true;
		}
	}

	if (bFinished)
	{
		Restack();
	}
}

void UToastsSubsystem::Leave(int32 Index)
{
	Model->Toasts[Index].State = TEXT("out");
	Live[Index].Age = 0.f;
}

void UToastsSubsystem::Restack()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ToastsSubsystem::Restack);

	TArray<int32> Up;
	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		if (!Model->Toasts[Index].State.IsEmpty())
		{
			Up.Add(Index);
		}
	}

	const TArray<FLiveToast>& Ages = Live;
	Up.Sort([&Ages](int32 A, int32 B) { return Ages[A].Order > Ages[B].Order; });
	for (int32 Row = 0; Row < Up.Num(); ++Row)
	{
		Model->Toasts[Up[Row]].Row = Row;
	}
}
```

A card sliding out keeps its row until it has gone, so the card below does not move into it halfway through.

## When it goes wrong

- **A card never slides in:** its slot was reused while it was still `in`. The entry restarts only when the `toasts-in` class arrives, so `Show` takes a slot that is not showing.
- **Cards swap places or vanish halfway through sliding:** the array changed length. A row of a data-for is bound to its index, and removing a card hands each younger card's element to the one after it. Keep `Toasts` at `PoolSize` and reuse slots.
- **A new card slides in diagonally from another row:** its row changed by more than the entry's 0.2 s hold covers. Keep the hold at least as long as the `.toasts-slot` transition.
- **Cards jump to their new row instead of sliding:** the row was set as an inline style. Only a class change transitions, which is why each row is a class.
- **Nothing slides under reduced motion:** that is the recipe answering the setting. Cards appear and disappear in place.

## Tune it

- **How long each kind stays:** `Lifetimes` in `Show`, in seconds.
- **How many show at once:** `MaxShown`. `PoolSize` follows it.
- **Which corner:** `top` and `right` on `.toasts`. For a bottom corner, set `bottom` instead and make the row classes `translateY` negative.
- **Spacing:** the `4.1rem` steps in the row classes, against the card's `3.6rem` height.
- **The slide:** `toast-in` and `toast-out`, and their durations on `.toasts-card.toasts-in` and `.toasts-card.toasts-out`. A longer slide out needs a longer `LeaveTime`.
- **Screen readers:** the title has `folio-announce`, so each new toast is read out. A stacked pickup changes only its count and is not read again.

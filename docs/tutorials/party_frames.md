# Party and raid frames

A grid of member frames, as in an MMO or a co-op RPG. Each frame has a health bar and a resource bar. Heals on their way show as a paler stretch after the health, and an icon gives the member's role. Dead, offline and out-of-range members look different from the rest. A click on a frame targets that member, and so does moving to it with the pad or the arrow keys.

![Ten frames in two rows: a focused tank with an incoming heal, a targeted damage dealer, a dead and an offline member, and dimmed out-of-range members](images/party_frames.png)

The markup is the `party_frames.rml` recipe, with a mock in `UI/mock/party_frames.json`. Open it in Studio from **Library > Recipes**. Your game supplies the members and decides what targeting means.

---

## 1. Put the frames in your HUD

Copy `rcss/recipes/party_frames.rml` into your `UI/hud/`. Frames sit five to a row, so a party of five is one row and a raid of twenty is four.

The model it binds:

| Name | Type | |
|---|---|---|
| `Members` | array | One row per member, in frame order |
| `Target(i)` | command | A frame was clicked or focused |

Each row of `Members`:

| Name | Type | |
|---|---|---|
| `Name` | string | Shown, and read aloud |
| `Role` | string | `tank`, `healer` or `damage` |
| `Health` | float | 0 to 1 |
| `Incoming` | float | 0 to 1, the heals on their way, drawn after the health |
| `Resource` | float | 0 to 1 |
| `ResourceKind` | string | `mana`, `energy` or `rage` |
| `State` | string | `alive`, `dead` or `offline` |
| `bInRange` | bool | Out of range dims the frame |
| `bTarget` | bool | The player's current target. Its frame gets a white border |
| `HealthText` | string | The text on the right: `84%`, `-3.2k` |

Each frame's id is `party-<index>`, so `party-0` is the first.

## 2. The view model

```cpp
// PartyFrames.h
#pragma once

#include "UObject/Object.h"
#include "PartyFrames.generated.h"

USTRUCT(BlueprintType)
struct FPartyFrame
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Party") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Party") FString Role = TEXT("damage");
	UPROPERTY(BlueprintReadOnly, Category = "Party") float Health = 1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Party") float Incoming = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Party") float Resource = 1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Party") FString ResourceKind = TEXT("mana");
	UPROPERTY(BlueprintReadOnly, Category = "Party") FString State = TEXT("alive");
	UPROPERTY(BlueprintReadOnly, Category = "Party") bool bInRange = true;
	UPROPERTY(BlueprintReadOnly, Category = "Party") bool bTarget = false;
	UPROPERTY(BlueprintReadOnly, Category = "Party") FString HealthText;
};

DECLARE_DELEGATE_OneParam(FOnPartyTarget, int32);

UCLASS()
class UPartyFramesViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Party") TArray<FPartyFrame> Members;

	UFUNCTION(BlueprintCallable, Category = "Party") void Target(int32 Index);

	/** Bound by whatever owns targeting. */
	FOnPartyTarget OnTarget;
};
```

```cpp
void UPartyFramesViewModel::Target(int32 Index)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PartyFramesViewModel::Target);

	if (Members.IsValidIndex(Index))
	{
		OnTarget.ExecuteIfBound(Index);
	}
}
```

Folio binds only `BlueprintReadOnly` properties and `BlueprintCallable` commands. See **[data binding](../data_binding.md)**.

## 3. Host the document

The frames take clicks while the rest of the screen belongs to the game, so the document stays interactive and passes empty space through:

```cpp
Model = NewObject<UPartyFramesViewModel>(this);
Model->Members.SetNum(PartySize);   // filled before the document loads
Model->OnTarget.BindUObject(this, &AMyHud::TargetMember);

Document = NewObject<UFolioWidget>(this);
Document->bPassThroughEmptySpace = true;
Document->BindViewModel(TEXT("party_frames"), Model);
Document->LoadDocument(TEXT("UI/hud/party_frames.rml"));
```

The recipe already gives `body` `pointer-events: none` and the grid `pointer-events: auto`. Use `FInputModeGameAndUI` with the cursor shown. See [panels over a world the player still clicks](../hosting.md#panels-over-a-world-the-player-still-clicks).

## 4. Feed it

Write each member's state once a frame from wherever your party lives:

```cpp
void AMyHud::UpdatePartyFrames()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::UpdatePartyFrames);

	for (int32 Index = 0; Index < Party.Num(); ++Index)
	{
		const FPartyMember& Member = *Party[Index];
		FPartyFrame& Frame = Model->Members[Index];

		Frame.Name = Member.DisplayName;
		Frame.Role = Member.RoleName();
		Frame.Health = Member.Health / Member.MaxHealth;
		Frame.Incoming = Member.IncomingHealing / Member.MaxHealth;
		Frame.Resource = Member.Resource / Member.MaxResource;
		Frame.ResourceKind = Member.ResourceName();
		Frame.State = !Member.bConnected ? TEXT("offline") : Member.Health <= 0.f ? TEXT("dead") : TEXT("alive");
		Frame.bInRange = FVector::Dist(Member.Location, PlayerLocation) <= HealRange;
		Frame.bTarget = Member.Id == TargetId;
		Frame.HealthText = FText::AsPercent(Frame.Health).ToString();
	}
}
```

`FPartyMember` stands in for your own party data.

## 5. Target with a pad

A pad reaches the frames only while the document has focus. Give a button to targeting mode, put focus on a frame, and hand focus back on Back:

```cpp
void AMyHud::EnterPartyTargeting()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::EnterPartyTargeting);

	Document->TakeFocus();
	Document->FocusElement(TEXT("party-0"));
}

void AMyHud::LeavePartyTargeting()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MyHud::LeavePartyTargeting);

	FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
```

Bind `LeavePartyTargeting` to the widget's `OnBack`, which needs it to be a `UFUNCTION`. While the document has focus, moving to a frame raises `Target` with its index.

## When it goes wrong

- **Clicks on the world stop working:** the click landed on the document. Leave `pointer-events: none` on `body`, and check that **Pass Through Empty Space** is on.
- **The pad does nothing:** the document does not have focus. Call `TakeFocus` and `FocusElement` when the player enters targeting mode.
- **A frame shows the wrong member after someone leaves:** the array changed order under a focused frame. Rebuild `Members` in party order and move focus to the target's new index.
- **The incoming heal starts at the left edge:** `Health` is a percentage. Both bars take 0 to 1.
- **A long name is cut off:** names end in an ellipsis past the frame's width. Widen `.party-frames-member` in `rem`, and the grid with it.
- **Up, down or sideways stops at the edge:** that is on purpose. The `nth-child` rules stop focus at the grid's edges instead of wrapping.

## Tune it

- **Frames per row:** the `5n` and `-n+5` selectors and the `44rem` (five frames of `8.8rem`) on `.party-frames`.
- **Bar colours:** `.party-frames-fill`, `.party-frames-incoming` and the `.party-frames-energy` and `.party-frames-rage` rules. Add a `data-class-*` and a rule per resource your game has.
- **Out of range:** the `.party-frames-far` rules. They dim colours instead of using `opacity`, which would draw each bar through the one under it.
- **Health text:** `HealthText` is any string, so show a deficit such as `-3.2k` if your healers prefer it.
- **Low health:** add `data-class-party-frames-low="m.Health &lt; 0.3"` to the frame and a `.party-frames-low .party-frames-health .party-frames-fill` colour.

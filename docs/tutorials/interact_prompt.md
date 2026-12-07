# An interaction prompt

The key the player has bound, beside what pressing it does, pinned to a point in the world. A hold interaction rings the key, and the ring fills while the player holds it. A tap interaction shows the key alone. The key follows rebinding and changes to a pad button when the player picks one up.

![A hold prompt: the E key inside a ring two fifths full, labelled Supply crate, Open. Below it a tap prompt: the A button, labelled Healing draught, Pick up](images/interact_prompt.png)

The markup is the `interact_prompt.rml` recipe, with a mock in `UI/mock/interact_prompt.json`. Open it in Studio from **Library > Recipes**. Your game says what the player is looking at and whether the interact action is down.

---

## 1. The model

Copy `rcss/recipes/interact_prompt.rml` into your `UI/hud/`. It is a [marker document](../markers.md): laid out at 320 by 96 dp and placed at a world point.

| Name | Type | |
|---|---|---|
| `bShown` | bool | In range and facing it. The prompt pops in |
| `bHold` | bool | The action is held rather than tapped. The ring shows |
| `Progress` | float | 0 to 1, how far through the hold |
| `Verb` | string | What pressing does: `Open`, `Pick up` |
| `Target` | string | What it is done to, or empty |
| `bBound` | bool | Something is bound to the action. When false, the key is an empty cap |
| `Glyph` | struct | The `FFolioGlyph` that `UFolioPromptSet` resolved: `Kind`, `Cap`, `Shape`, `Sprite`, `Image` |

## 2. The view model and the component

This component puts one prompt on the player and moves it to whatever they are looking at, which costs one document. A marker on each interactable costs one document per interactable. See [what it costs](../markers.md#what-it-costs).

```cpp
// InteractPrompt.h
#pragma once

#include "Components/ActorComponent.h"
#include "FolioInputGlyphs.h"
#include "InteractPrompt.generated.h"

class UFolioMarkerDocument;
class UFolioPromptSet;

UCLASS()
class UInteractPromptViewModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) bool bShown = false;
	UPROPERTY(BlueprintReadOnly) bool bHold = false;
	UPROPERTY(BlueprintReadOnly) float Progress = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Verb;
	UPROPERTY(BlueprintReadOnly) FString Target;
	UPROPERTY(BlueprintReadOnly) bool bBound = false;
	UPROPERTY(BlueprintReadOnly) FFolioGlyph Glyph;
};

UCLASS(meta = (BlueprintSpawnableComponent))
class UInteractPromptComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UInteractPromptComponent();

	/** Pins the prompt to Where. A HoldTime of 0 is a tap. */
	void Show(USceneComponent* Where, const FText& Verb, const FText& Target, float HoldTime);
	void Hide();

	/** The interact action went down or came up. */
	void SetHeld(bool bInHeld);

	/** Reads the bound key again. Call after a rebind. */
	void RefreshKey();

	/** A tap was pressed or a hold completed. */
	FSimpleMulticastDelegate OnInteract;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UPROPERTY() TObjectPtr<UFolioMarkerDocument> Marker;
	UPROPERTY() TObjectPtr<UInteractPromptViewModel> Model;
	UPROPERTY() TObjectPtr<UFolioPromptSet> Keys;
	FDelegateHandle DeviceHandle;
	float HoldTime = 0.f;
	bool bHeld = false;
};
```

## 3. Create the marker and resolve the key

`UFolioPromptSet` finds the key bound to an Enhanced Input mapping, for the device the player is holding. Here the mapping is named `Interact`.

```cpp
// InteractPrompt.cpp
#include "InteractPrompt.h"

#include "FolioInputPrompts.h"
#include "FolioMarkerDocument.h"
#include "FolioModule.h"
#include "GameFramework/PlayerController.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

UInteractPromptComponent::UInteractPromptComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UInteractPromptComponent::BeginPlay()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InteractPromptComponent::BeginPlay);

	Super::BeginPlay();

	Model = NewObject<UInteractPromptViewModel>(this);
	Keys = NewObject<UFolioPromptSet>(this);
	Keys->Add(TEXT("Interact"), FString());
	RefreshKey();
	DeviceHandle = FFolioModule::Get().OnInputDeviceChanged().AddWeakLambda(this, [Self = this](Folio::EInputDevice) { Self->RefreshKey(); });

	Marker = NewObject<UFolioMarkerDocument>(GetOwner());
	Marker->Size = FVector2D(320.0, 96.0);
	Marker->Anchor = FVector2D(0.13, 0.5);
	Marker->ScreenOffset = FVector2D::ZeroVector;
	Marker->SetupAttachment(GetOwner()->GetRootComponent());
	Marker->RegisterComponent();
	Marker->BindViewModel(TEXT("interact_prompt"), Model);
	Marker->LoadDocument(TEXT("UI/hud/interact_prompt.rml"));
}

void UInteractPromptComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InteractPromptComponent::EndPlay);

	if (FFolioModule::IsAvailable())
	{
		FFolioModule::Get().OnInputDeviceChanged().Remove(DeviceHandle);
	}
	Super::EndPlay(Reason);
}

void UInteractPromptComponent::RefreshKey()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InteractPromptComponent::RefreshKey);

	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	Keys->Refresh(Controller ? Controller->GetLocalPlayer() : nullptr);
	Model->bBound = Keys->Prompts[0].bBound;
	Model->Glyph = Keys->Prompts[0].Glyph;
}
```

The anchor is the middle of the key, 42 dp into a 320 dp document. That puts the key on the point.

## 4. Show it and fill the ring

Your interaction trace calls `Show` with the thing in front of the player and `Hide` when there is nothing. Your input binding calls `SetHeld` on press and release.

```cpp
void UInteractPromptComponent::Show(USceneComponent* Where, const FText& Verb, const FText& Target, float InHoldTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InteractPromptComponent::Show);

	Marker->AttachToComponent(Where, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
	Model->Verb = Verb.ToString();
	Model->Target = Target.ToString();
	HoldTime = InHoldTime;
	Model->bHold = HoldTime > 0.f;
	Model->Progress = 0.f;
	Model->bShown = true;
	bHeld = false;
}

void UInteractPromptComponent::Hide()
{
	Model->bShown = false;
	bHeld = false;
}

void UInteractPromptComponent::SetHeld(bool bInHeld)
{
	bHeld = bInHeld && Model->bShown;
	if (bHeld && !Model->bHold)
	{
		OnInteract.Broadcast();
	}
}

void UInteractPromptComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InteractPromptComponent::TickComponent);

	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Model->bHold || (!bHeld && Model->Progress <= 0.f))
	{
		return;
	}

	// Let go early, the ring drains four times as fast as it filled.
	const float Rate = (bHeld ? 1.f : -4.f) / HoldTime;
	Model->Progress = FMath::Clamp(Model->Progress + Rate * DeltaTime, 0.f, 1.f);
	if (Model->Progress >= 1.f)
	{
		Model->Progress = 0.f;
		bHeld = false;
		OnInteract.Broadcast();
	}
}
```

Put the component on the player's pawn, and use a scene component on each interactable, such as a handle or a lid, as the point to pin to.

## When it goes wrong

- **The prompt never appears:** the model was bound after the document loaded. `BindViewModel` comes before `LoadDocument`.
- **The key is an empty cap:** `bBound` is false. Nothing is bound to the `Interact` mapping, or it is not marked player mappable. See [input prompts](../input_prompts.md).
- **The key shows a keyboard key while the player holds a pad:** `RefreshKey` is not running on device change. It is the `OnInputDeviceChanged` subscription in `BeginPlay`.
- **The key still shows the old binding after a rebind:** call `RefreshKey` when the controls screen closes.
- **The prompt sits beside the point instead of on it:** `Anchor` does not match the recipe. The key's centre is 0.13 of the width; change both together.
- **The ring is a solid disc:** the mask is not being applied. It masks decorators and not `background-color`. A ring restyled with a plain background shows solid.
- **The prompt stays up behind a wall:** markers do not occlude. Your trace decides what the player is looking at, and `Hide` takes it away.

## Tune it

- **Ring thickness:** the first two stops of the `.interact-prompt-ring` mask, `84%` and `87%`. Lower is thicker.
- **Ring colours:** the fill `#f0c674` and the track `#ffffff40` in the ring's `data-style-decorator`.
- **Size:** `.interact-prompt-badge`, `.interact-prompt-ring` and `.interact-prompt-disc`, then `Size` and `Anchor` on the marker to match.
- **How fast a released hold drains:** the `-4.f` in `TickComponent`.
- **The pop-in:** the `transition` on `.interact-prompt`. Reduced motion turns it off.
- **Distance fade:** **Fade Start Distance** and **Fade End Distance** on the marker. See [distance](../markers.md#distance).
- **Screen readers:** the verb has `folio-announce`. A player using one hears each new prompt.

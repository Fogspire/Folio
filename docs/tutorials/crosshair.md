# A shooter crosshair

This is a crosshair the player can customise, as in a tactical shooter. Its lines open with movement and firing error, and it has a centre dot and an outline. Each weapon can add its own reticle, as in a class-based arena shooter. The crosshair greys out when you can't fire and fills a ring of ticks while you reload. It changes over enemies and teammates, and hits, headshots and kills each get their own marker.

![The crosshair at hip fire and aimed, the shotgun's brackets, the launcher's ring, the railgun's hairs, red over an enemy, bars over a teammate, reload ticks, a headshot ring and a kill marker](images/crosshair.png)

The markup is the `crosshair.rml` recipe, with a mock in `UI/mock/crosshair.json`. Open it in Studio from **Library > Recipes**. Your game supplies the weapon's spread each frame and calls in hits. The settings screen, share codes and saving are in [crosshair settings](crosshair_settings.md).

---

## 1. Put the crosshair in your HUD

Copy `rcss/recipes/crosshair.rml` into your `UI/hud/`. It is a full-screen layer that takes no input, with the reticle at the centre of the screen.

The first group of fields is the player's profile, which only changes when they change a setting:

| Name | Type | |
|---|---|---|
| `Color` | string | `#rrggbb`. The weapon reticle uses it too |
| `bEnemyColor`, `EnemyColor` | bool, string | Turn `EnemyColor` over an enemy |
| `bOutline`, `OutlineOpacity`, `OutlineThickness` | bool, float, float | Opacity 0 to 1, thickness in dp |
| `bDot`, `DotOpacity`, `DotSize` | bool, float, float | The centre dot |
| `bInner`, `InnerOpacity`, `InnerLength`, `InnerThickness` | bool, float, float, float | The inner tier of four lines |
| `InnerOffset` | float | dp from the centre with no error |
| `InnerMoveMult`, `InnerFireMult` | float | How far movement and firing error open the tier, 0 for not at all |
| `bOuter` and `Outer...` | | The same seven for the outer tier |
| `Scale` | float | The whole reticle |

The second group is what play changes:

| Name | Type | |
|---|---|---|
| `bShown` | bool | A weapon is out |
| `Move`, `Fire` | float | Movement and firing error, dp from the screen centre to the edge of the cone |
| `Motif` | string | The weapon's reticle: `none`, `brackets`, `ring` or `precision` |
| `bLines` | bool | Draw the player's lines and dot with the weapon's reticle |
| `Target` | string | Under the crosshair: `none`, `enemy` or `friend` |
| `bCantFire` | bool | Greys the reticle, for an empty magazine or a sprint |
| `bReloading`, `Reload` | bool, float | Twenty ticks fill as `Reload` goes from 0 to 1 |
| `Hit` | string | The last marker: `hit`, `head` or `kill` |
| `bHitFlip` | bool | Toggled with each hit, which restarts the marker |

Over an enemy the lines close in and take `EnemyColor`. Over a teammate two amber bars appear beside the reticle. Neither cue depends on colour alone.

## 2. The types

`FCrosshairProfile` is one look. Its field names match the document's, and the view model copies them across by name.

```cpp
// CrosshairTypes.h
#pragma once

#include "CoreMinimal.h"
#include "CrosshairTypes.generated.h"

USTRUCT(BlueprintType)
struct FCrosshairProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Color = TEXT("#ffffff");
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float Scale = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bOutline = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OutlineOpacity = 0.8f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OutlineThickness = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bDot = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float DotOpacity = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float DotSize = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bInner = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerOpacity = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerLength = 6.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerThickness = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerOffset = 3.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerMoveMult = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float InnerFireMult = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bOuter = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterOpacity = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterLength = 4.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterThickness = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterOffset = 10.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterMoveMult = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float OuterFireMult = 1.f;
};

UENUM() enum class ECrosshairMotif : uint8 { None, Brackets, Ring, Precision };
UENUM() enum class ECrosshairChoice : uint8 { Weapon, Mine, Both };
UENUM() enum class ECrosshairHit : uint8 { None, Hit, Head, Kill };

/** A weapon's own reticle. Put one on each weapon's data. */
USTRUCT(BlueprintType)
struct FCrosshairWeapon
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) FName Id;
	UPROPERTY(EditAnywhere) FText Name;
	UPROPERTY(EditAnywhere) ECrosshairMotif Motif = ECrosshairMotif::None;

	/** The player's lines and dot are part of this weapon's own reticle. */
	UPROPERTY(EditAnywhere) bool bLines = true;
};

/** Everything the player sets: what is saved and what a share code carries. */
USTRUCT(BlueprintType)
struct FCrosshairSettings
{
	GENERATED_BODY()

	UPROPERTY() FCrosshairProfile Hip;
	UPROPERTY() FCrosshairProfile Aim = MakeAim();
	UPROPERTY() bool bEnemyColor = true;
	UPROPERTY() FString EnemyColor = TEXT("#ff3b3b");

	/** Weapons the player changed. One missing here draws its own reticle. */
	UPROPERTY() TMap<FName, ECrosshairChoice> Weapons;

	static FCrosshairProfile MakeAim()
	{
		FCrosshairProfile Profile;
		Profile.bDot = true;
		Profile.DotSize = 3.f;
		Profile.bOuter = false;
		return Profile;
	}
};

namespace Crosshair
{
	inline const TCHAR* ToToken(ECrosshairMotif Motif)
	{
		static const TCHAR* Tokens[] = { TEXT("none"), TEXT("brackets"), TEXT("ring"), TEXT("precision") };
		return Tokens[static_cast<int32>(Motif)];
	}

	/** What the HUD draws for a weapon once the player's choice is applied. */
	inline void Resolve(const FCrosshairWeapon& Weapon, ECrosshairChoice Choice, ECrosshairMotif& OutMotif, bool& bOutLines)
	{
		OutMotif = Choice == ECrosshairChoice::Mine ? ECrosshairMotif::None : Weapon.Motif;
		bOutLines = Choice != ECrosshairChoice::Weapon || Weapon.bLines;
	}
}
```

A new player sees the defaults. The inner lines stay still as a reference and the outer lines report the cone. Aiming shows a dot and no outer lines.

## 3. The view model

`UCrosshairLook` holds the profile fields as the document names them. The settings screen's sliders write these fields, which needs `BlueprintReadWrite`. They are flat because Folio binds a struct's members read-only.

```cpp
// CrosshairModel.h
#pragma once

#include "CrosshairTypes.h"
#include "CrosshairModel.generated.h"

UCLASS()
class UCrosshairLook : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite) FString Color;
	UPROPERTY(BlueprintReadWrite) float Scale;
	UPROPERTY(BlueprintReadWrite) bool bOutline;
	UPROPERTY(BlueprintReadWrite) float OutlineOpacity;
	UPROPERTY(BlueprintReadWrite) float OutlineThickness;
	UPROPERTY(BlueprintReadWrite) bool bDot;
	UPROPERTY(BlueprintReadWrite) float DotOpacity;
	UPROPERTY(BlueprintReadWrite) float DotSize;
	UPROPERTY(BlueprintReadWrite) bool bInner;
	UPROPERTY(BlueprintReadWrite) float InnerOpacity;
	UPROPERTY(BlueprintReadWrite) float InnerLength;
	UPROPERTY(BlueprintReadWrite) float InnerThickness;
	UPROPERTY(BlueprintReadWrite) float InnerOffset;
	UPROPERTY(BlueprintReadWrite) float InnerMoveMult;
	UPROPERTY(BlueprintReadWrite) float InnerFireMult;
	UPROPERTY(BlueprintReadWrite) bool bOuter;
	UPROPERTY(BlueprintReadWrite) float OuterOpacity;
	UPROPERTY(BlueprintReadWrite) float OuterLength;
	UPROPERTY(BlueprintReadWrite) float OuterThickness;
	UPROPERTY(BlueprintReadWrite) float OuterOffset;
	UPROPERTY(BlueprintReadWrite) float OuterMoveMult;
	UPROPERTY(BlueprintReadWrite) float OuterFireMult;
	UPROPERTY(BlueprintReadWrite) bool bEnemyColor;
	UPROPERTY(BlueprintReadWrite) FString EnemyColor;

	void SetLook(const FCrosshairProfile& Profile, const FCrosshairSettings& Settings);
	FCrosshairProfile GetLook() const;
};

UCLASS()
class UCrosshairModel : public UCrosshairLook
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly) bool bShown = false;
	UPROPERTY(BlueprintReadOnly) float Move = 0.f;
	UPROPERTY(BlueprintReadOnly) float Fire = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Motif = TEXT("none");
	UPROPERTY(BlueprintReadOnly) bool bLines = true;
	UPROPERTY(BlueprintReadOnly) FString Target = TEXT("none");
	UPROPERTY(BlueprintReadOnly) bool bCantFire = false;
	UPROPERTY(BlueprintReadOnly) bool bReloading = false;
	UPROPERTY(BlueprintReadOnly) float Reload = 0.f;
	UPROPERTY(BlueprintReadOnly) FString Hit;
	UPROPERTY(BlueprintReadOnly) bool bHitFlip = false;
};
```

```cpp
// CrosshairModel.cpp
#include "CrosshairModel.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	/** Copies each property two types share by name and type. A field added to both needs no code here. */
	void CopyMatching(const UStruct* FromType, const void* From, const UStruct* ToType, void* To)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Crosshair::CopyMatching);

		for (TFieldIterator<FProperty> It(FromType); It; ++It)
		{
			const FProperty* Target = ToType->FindPropertyByName(It->GetFName());
			if (Target && Target->SameType(*It))
			{
				It->CopyCompleteValue(Target->ContainerPtrToValuePtr<void>(To), It->ContainerPtrToValuePtr<void>(From));
			}
		}
	}
}

void UCrosshairLook::SetLook(const FCrosshairProfile& Profile, const FCrosshairSettings& Settings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairLook::SetLook);

	CopyMatching(FCrosshairProfile::StaticStruct(), &Profile, GetClass(), this);
	bEnemyColor = Settings.bEnemyColor;
	EnemyColor = Settings.EnemyColor;
}

FCrosshairProfile UCrosshairLook::GetLook() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairLook::GetLook);

	FCrosshairProfile Profile;
	CopyMatching(GetClass(), this, FCrosshairProfile::StaticStruct(), &Profile);
	return Profile;
}
```

## 4. The component

An actor component on the player controller hosts the document and owns the model. Your weapon code calls it. Your module's `Build.cs` needs these:

```csharp
PublicDependencyModuleNames.AddRange(new[] { "Folio", "UMG", "Slate", "SlateCore", "AIModule" });
```

```cpp
// CrosshairComponent.h
#pragma once

#include "Components/ActorComponent.h"
#include "CrosshairTypes.h"
#include "CrosshairComponent.generated.h"

class UCrosshairModel;
class UFolioWidget;

UCLASS(meta = (BlueprintSpawnableComponent))
class UCrosshairComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCrosshairComponent();

	void ApplySettings(const FCrosshairSettings& InSettings);
	const FCrosshairSettings& GetSettings() const { return Settings; }

	/** The held weapon, or null to hide the crosshair. */
	void SetWeapon(const FCrosshairWeapon* InWeapon);
	void SetAiming(bool bInAiming);

	/** The weapon's cone as half-angles in degrees: from moving, and from recent shots. Call it every frame. */
	void SetError(float InMoveDegrees, float InFireDegrees) { MoveDegrees = InMoveDegrees; FireDegrees = InFireDegrees; }

	void SetCanFire(bool bCanFire);
	void SetReload(bool bReloading, float Progress);
	void NotifyHit(ECrosshairHit Kind);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void Refresh();
	FString TraceTarget() const;

	UPROPERTY() TObjectPtr<UCrosshairModel> Model;
	UPROPERTY() TObjectPtr<UFolioWidget> Document;
	TSharedPtr<SWidget> SlateWidget;

	FCrosshairSettings Settings;
	FCrosshairWeapon Weapon;
	bool bHasWeapon = false;
	bool bAiming = false;
	float MoveDegrees = 0.f;
	float FireDegrees = 0.f;
	float EasedMove = 0.f;
	float HitLeft = 0.f;
	ECrosshairHit LastHit = ECrosshairHit::None;
};
```

```cpp
// CrosshairComponent.cpp
#include "CrosshairComponent.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Camera/PlayerCameraManager.h"
#include "CrosshairModel.h"
#include "CrosshairSave.h"
#include "Engine/GameViewportClient.h"
#include "FolioWidget.h"
#include "GameFramework/PlayerController.h"
#include "GenericTeamAgentInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace CrosshairTuning
{
	/** How fast movement error eases to a new cone, so a change of stance is not a jump. */
	constexpr float MoveEase = 14.f;

	/** The longest marker in the recipe, the kill's 0.45 s. */
	constexpr float HitSeconds = 0.45f;

	constexpr float TraceRange = 10000.f;
}

UCrosshairComponent::UCrosshairComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UCrosshairComponent::BeginPlay()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::BeginPlay);

	Super::BeginPlay();

	const APlayerController* PC = Cast<APlayerController>(GetOwner());
	if (!PC || !PC->IsLocalController())
	{
		SetComponentTickEnabled(false);
		return;
	}

	Settings = UCrosshairSave::LoadSettings();
	Model = NewObject<UCrosshairModel>(this);
	Refresh();

	Document = NewObject<UFolioWidget>(this);
	Document->DocumentPath = TEXT("UI/hud/crosshair.rml");
	Document->bInteractive = false;
	Document->BindViewModel(TEXT("crosshair"), Model);

	SlateWidget = Document->TakeWidget();
	GetWorld()->GetGameViewport()->AddViewportWidgetContent(SlateWidget.ToSharedRef(), 10);
}

void UCrosshairComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::EndPlay);

	if (SlateWidget && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(SlateWidget.ToSharedRef());
	}
	SlateWidget.Reset();
	Super::EndPlay(EndPlayReason);
}
```

`UCrosshairSave` is on the [settings page](crosshair_settings.md#5-save-it). Until you have it, leave `Settings` at its defaults.

## 5. The weapon, the profile and the states

`Refresh` writes what changes on an event. That is the profile for hip fire or aiming, and the held weapon's reticle after the player's choice for it.

```cpp
void UCrosshairComponent::ApplySettings(const FCrosshairSettings& InSettings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::ApplySettings);

	Settings = InSettings;
	Refresh();
}

void UCrosshairComponent::SetWeapon(const FCrosshairWeapon* InWeapon)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::SetWeapon);

	bHasWeapon = InWeapon != nullptr;
	if (InWeapon)
	{
		Weapon = *InWeapon;
	}
	Refresh();
}

void UCrosshairComponent::SetAiming(bool bInAiming)
{
	if (bAiming != bInAiming)
	{
		bAiming = bInAiming;
		Refresh();
	}
}

void UCrosshairComponent::Refresh()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::Refresh);

	if (!Model)
	{
		return;
	}

	Model->SetLook(bAiming ? Settings.Aim : Settings.Hip, Settings);

	const ECrosshairChoice* Choice = Settings.Weapons.Find(Weapon.Id);
	ECrosshairMotif Motif = ECrosshairMotif::None;
	Crosshair::Resolve(Weapon, Choice ? *Choice : ECrosshairChoice::Weapon, Motif, Model->bLines);
	Model->Motif = Crosshair::ToToken(Motif);
	Model->bShown = bHasWeapon;
}

void UCrosshairComponent::SetCanFire(bool bCanFire)
{
	if (Model)
	{
		Model->bCantFire = !bCanFire;
	}
}

void UCrosshairComponent::SetReload(bool bReloading, float Progress)
{
	if (Model)
	{
		Model->bReloading = bReloading;
		// Whole ticks only, so the model changes twenty times a reload rather than every frame.
		Model->Reload = FMath::FloorToFloat(FMath::Clamp(Progress, 0.f, 1.f) * 20.f) / 20.f;
	}
}

void UCrosshairComponent::NotifyHit(ECrosshairHit Kind)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::NotifyHit);

	// A kill still showing is not knocked down by the hit that follows it.
	if (!Model || Kind == ECrosshairHit::None || (HitLeft > 0.f && Kind < LastHit))
	{
		return;
	}

	static const TCHAR* Tokens[] = { TEXT(""), TEXT("hit"), TEXT("head"), TEXT("kill") };
	LastHit = Kind;
	HitLeft = CrosshairTuning::HitSeconds;
	Model->Hit = Tokens[static_cast<int32>(Kind)];
	Model->bHitFlip = !Model->bHitFlip;
}
```

A finished marker fades out on its own, so `Hit` is never cleared. Call these from your weapon:

```cpp
UCrosshairComponent* Crosshair = PC->FindComponentByClass<UCrosshairComponent>();

// On equip and on aim.
Crosshair->SetWeapon(&WeaponData->Crosshair);
Crosshair->SetAiming(bAiming);

// Every frame the weapon is held.
Crosshair->SetError(MovementSpreadDegrees, FiringSpreadDegrees);
Crosshair->SetCanFire(Ammo > 0 && !bReloading && !bSprinting);
Crosshair->SetReload(bReloading, ReloadElapsed / ReloadTime);

// From your damage code, when this player's shot lands.
Crosshair->NotifyHit(bKilled ? ECrosshairHit::Kill : bHeadshot ? ECrosshairHit::Head : ECrosshairHit::Hit);
```

## 6. Spread and bloom every frame

The tick converts the weapon's cone from degrees into dp through the camera's field of view. The lines then sit where the rounds can land, at any zoom.

```cpp
void UCrosshairComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::TickComponent);

	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const APlayerController* PC = Cast<APlayerController>(GetOwner());
	const float ViewportScale = UWidgetLayoutLibrary::GetViewportScale(this);
	if (!Model || !PC || !PC->PlayerCameraManager || ViewportScale <= 0.f)
	{
		return;
	}

	// dp from the centre of the screen to its side, over the tangent of half the horizontal field of view.
	const float HalfWidth = UWidgetLayoutLibrary::GetViewportSize(this).X / ViewportScale * 0.5f;
	const float HalfFov = FMath::DegreesToRadians(PC->PlayerCameraManager->GetFOVAngle() * 0.5f);
	const float DpPerTangent = HalfWidth / FMath::Tan(HalfFov);

	const float MoveTan = FMath::Tan(FMath::DegreesToRadians(MoveDegrees));
	const float FireTan = FMath::Tan(FMath::DegreesToRadians(MoveDegrees + FireDegrees)) - MoveTan;

	// Eased here because a value written through a binding never runs a transition. Rounded to half a dp so
	// a settled cone stops changing the model and the document goes idle.
	EasedMove = FMath::FInterpTo(EasedMove, DpPerTangent * MoveTan, DeltaTime, CrosshairTuning::MoveEase);
	Model->Move = FMath::RoundToFloat(EasedMove * 2.f) * 0.5f;
	Model->Fire = FMath::RoundToFloat(DpPerTangent * FireTan * 2.f) * 0.5f;

	Model->Target = TraceTarget();
	HitLeft = FMath::Max(0.f, HitLeft - DeltaTime);
}

FString UCrosshairComponent::TraceTarget() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CrosshairComponent::TraceTarget);

	const APlayerController* PC = Cast<APlayerController>(GetOwner());
	FVector Eye;
	FRotator Aim;
	PC->GetPlayerViewPoint(Eye, Aim);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(CrosshairTarget), false, PC->GetPawn());
	FHitResult Hit;
	if (!GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Aim.Vector() * CrosshairTuning::TraceRange, ECC_Visibility, Params))
	{
		return TEXT("none");
	}

	switch (FGenericTeamId::GetAttitude(PC->GetPawn(), Hit.GetActor()))
	{
	case ETeamAttitude::Hostile:  return TEXT("enemy");
	case ETeamAttitude::Friendly: return TEXT("friend");
	default:                      return TEXT("none");
	}
}
```

`GetAttitude` asks the pawn, through `IGenericTeamAgentInterface`, how it regards what was hit. If your pawns don't implement it, put your own team check in `TraceTarget`.

## What it costs

- **Each frame:** `Move` and `Fire` change while the cone does. The bars move by `transform`, which needs no layout. The outline is a border, not a render layer. A settled cone writes the same rounded value, the model reports no change, and the document is idle.
- **On a setting:** the profile reaches the bars as custom properties on `.crosshair`, so changing one lays out a few small boxes once.
- **On a hit:** a keyframe animation on up to seven small elements, for at most 0.45 s.
- **During a reload:** twenty class changes, one per tick.
- **The trace:** one line trace per frame, for the target colour. Drop it if your game has no teams.

## When it goes wrong

- **No crosshair at all:** `bShown` is false until `SetWeapon` is given a weapon. Check also that the component is on a local player controller.
- **The lines don't open when moving or firing:** the profile's `InnerMoveMult` and `OuterMoveMult` (or the fire pair) are 0, which turns that error off. If they aren't, `SetError` is not being called every frame.
- **The lines open too far, or not far enough:** `SetError` takes half-angles in degrees. A full cone angle draws twice as wide.
- **A marker shows once and never again:** `bHitFlip` was not toggled. The animation restarts only when that class changes.
- **A kill marker turns into a hit marker:** the hit that killed was reported after the kill. `NotifyHit` keeps the higher kind for 0.45 s, so report hits as they land and the kill when the target dies.
- **The crosshair never turns red over enemies:** `bEnemyColor` is off in the profile, or `TraceTarget` returns `none` because the pawns don't implement `IGenericTeamAgentInterface`. The lines still close in when `Target` is `enemy`.
- **A group fade does nothing:** a child that sets its own `opacity` ignores its parent's, and the tiers and the dot set theirs from the profile. Grey the reticle through `--line`, as `.crosshair-cant-fire` does, or hide it with `visibility`.

## Tune it

- **Weapon reticles:** each one is a `<div class="crosshair-point ...">` in the recipe with its own rules. To add one, give it `data-if="Motif == '...'"` and add a value to `ECrosshairMotif`. Use `.crosshair-mark-ink` with `.crosshair-mark-lit` inside it for a border-drawn mark with an outline.
- **How far brackets sit:** the `translateY(20dp)` in each bracket's transform.
- **How fast the lines follow movement:** `MoveEase`. Firing error is not eased. The lines open on the shot and close as the weapon's own bloom recovers.
- **Hit markers:** the `xh-*` keyframes, and the colours in the `.crosshair-marker` rules. A changed duration goes on the `.crosshair-flip` rule as well, a millisecond longer, and on `HitSeconds`.
- **Can't fire:** the `--line` colour on `.crosshair.crosshair-cant-fire .crosshair-aim`.
- **Teammate bars:** `.crosshair .crosshair-hold`. Their amber is fixed on purpose, so no setting can make the warning disappear.
- **Reload ticks:** the count and radius in the `.crosshair-reload u` rules. Change the step in `SetReload` to match.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "FolioUpdateThread.h"

#include "BenchScreens.generated.h"

class UBenchPartyModel;
class UBorder;
class UFolioWidget;
class UImage;
class UTextBlock;
class UTexture2D;

/** A full-screen UFolioWidget, which is how a game puts a Folio document in its UMG viewport. */
UCLASS()
class UBenchFolioScreen : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Binds the model (if any) before the document loads, as a game would. */
	void Setup(const FString& DocumentPath, const FString& ModelName, UObject* Model, bool bInteractive,
		EFolioUpdateThread UpdateThread);

	UFolioWidget* GetDocument() const { return Document; }

protected:
	virtual void NativeOnInitialized() override;

	UPROPERTY() TObjectPtr<UFolioWidget> Document;
};

/**
 * The pause recipe rebuilt in UMG from C++: the scrim, the panel, title and rule, four menu items with
 * the first focused, and the footer's two key prompts. No perspective tilt and no drop shadow, which
 * UMG has no widget for, and Roboto where the recipe draws Inter.
 */
UCLASS()
class UBenchUmgPause : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeOnInitialized() override;

	/** Textures the gradients are drawn from. Held so they are not collected while drawn. */
	UPROPERTY() TArray<TObjectPtr<UTexture2D>> Gradients;
};

/** A bar easing to its target: where it started, where it is going, and how far through it is. */
struct FBenchUmgTween
{
	float From = 0.0f;
	float To = 0.0f;
	float Shown = 0.0f;
	float Elapsed = 0.0f;
};

/** One party frame's widgets that change while it is up. */
USTRUCT()
struct FBenchUmgMember
{
	GENERATED_BODY()

	UPROPERTY() TObjectPtr<UImage> HealthFill;
	UPROPERTY() TObjectPtr<UImage> Incoming;
	UPROPERTY() TObjectPtr<UImage> ResourceFill;
	UPROPERTY() TObjectPtr<UTextBlock> Value;
	FString ShownText;

	FBenchUmgTween Health;
	FBenchUmgTween Resource;
};

/**
 * The party_frames recipe rebuilt in UMG from C++: per member a rounded plate, a role mark, name and
 * value text, a health bar with the incoming heal after it, and a resource bar. Bars are scaled with a
 * render transform, as the recipe scales them with `transform`, so a change moves no layout. Role marks
 * are flat squares rather than the recipe's vector shapes.
 */
UCLASS()
class UBenchUmgParty : public UUserWidget
{
	GENERATED_BODY()

public:
	/** bTween: the health and resource bars ease to each new value over 0.15 s, as the recipe's transition does. */
	void Setup(UBenchPartyModel* InModel, bool bInTween = false);

	/** Writes the model's current values into the widgets. Called once a frame. */
	void Apply(float DeltaSeconds = 0.0f);

protected:
	virtual void NativeOnInitialized() override;

private:
	void Build();

	UPROPERTY() TObjectPtr<UBenchPartyModel> Model;
	UPROPERTY() TArray<FBenchUmgMember> Members;
	bool bBuilt = false;
	bool bTween = false;
};

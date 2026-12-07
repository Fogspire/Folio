#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "BenchModels.generated.h"

/** One row of the party_frames recipe's model. Field names are the ones the markup reads. */
USTRUCT(BlueprintType)
struct FBenchPartyMember
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString Role;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") float Health = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") float Incoming = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") float Resource = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString ResourceKind;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString State;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") bool bInRange = true;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") bool bTarget = false;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString HealthText;
};

/** The "party_frames" model. Polled by Folio once a frame; read by the UMG twin directly. */
UCLASS()
class UBenchPartyModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Bench") TArray<FBenchPartyMember> Members;

	/** Fills Count members with fixed names, roles and states. */
	void Populate(int32 Count);

	/** Moves every live member's health, heal and resource. The same values feed both twins. */
	void Advance(double Seconds);

	/** The recipe's focus and click event. The bench has no target to change. */
	UFUNCTION(BlueprintCallable, Category = "Bench")
	void Target(int32 Index) {}
};

/** The "nameplate" model. */
UCLASS()
class UBenchNameplateModel : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Bench") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Bench") float Health = 62.0f;
};

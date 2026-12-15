// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Claims/OCFMultiMemberCameraClaim.h"
#include "Core/OCFBlendTypes.h"
#include "Templates/SubclassOf.h"
#include "OCFVehicleClaim.generated.h"

class UOCFVehicleChaseShot;
class UOCFVehicleFreeLookShot;

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: a vehicle camera that orchestrates TWO expressions — a speed-driven chase and a
// player free-look orbit — and smoothly transitions between them (declared Continuous via the Claim-local
// transition, no special-case "local blend" flag). Gameplay flips bFreeLookActive; chase<->free-look is the
// smoothed member pair. The Director response lives on the Claim.
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Vehicle Claim")
class OCFRUNTIME_API UOCFVehicleClaim : public UOCFMultiMemberCameraClaim
{
	GENERATED_BODY()

public:
	UOCFVehicleClaim();

	// Possession response (default on for Pawn Claims). The Claim is engaged only while a LOCAL PlayerController
	// possesses the owning pawn and stands down otherwise (applied at BeginPlay and on every controller change).
	// Registration and the authored Priority are never touched. It is the Claim's OWN stand-down response,
	// stored apart from gameplay's reasons: gameplay can add reasons on top (StandDown) but cannot engage a
	// camera whose pawn is not locally possessed. A released pawn's camera still has its data, so it keeps
	// feeding the handover blend (or stays warm, per StandbyMode) instead of freezing.
	// Uncheck when hosting this Claim on a non-Pawn Actor or a camera shared independent of local possession.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	bool bStandDownUnlessLocallyPossessed = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Vehicle")
	TObjectPtr<AActor> Vehicle = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Vehicle")
	TSubclassOf<UOCFVehicleChaseShot> ChaseShotClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Vehicle")
	TSubclassOf<UOCFVehicleFreeLookShot> FreeLookShotClass;

	// Gameplay flips this to switch expression; the chase <-> free-look pair is smoothed by ChaseFreeLookBlend.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Vehicle")
	bool bFreeLookActive = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Vehicle")
	FOCFBlendPolicy ChaseFreeLookBlend;

protected:
	virtual void BeginPlay() override;
	virtual void OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController) override;
	virtual UOCFShot* SelectActiveShot() override;
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	virtual FOCFBlendPolicy GetIntraTransitionPolicy(const UOCFShot* From, const UOCFShot* To) const override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	// Stable per-expression instances (preserved across selection changes for state continuity).
	UPROPERTY(Transient)
	TObjectPtr<UOCFShot> ChaseInstance = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UOCFShot> FreeLookInstance = nullptr;

	AActor* GetEffectiveVehicle() const;
	UOCFShot* EnsureChase();
	UOCFShot* EnsureFreeLook();
};

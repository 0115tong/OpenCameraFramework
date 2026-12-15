// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFCameraClaim.h"
#include "OCFCockpitClaim.generated.h"

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: a socket-mounted first-person / cockpit camera with player head-turn. Single-member
// (drives one UOCFCockpitShot). Ingests the mount host + mount socket + per-frame look delta and PUSHes them
// into the member; the Director response lives on the Claim.
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Cockpit Claim")
class OCFRUNTIME_API UOCFCockpitClaim : public UOCFCameraClaim
{
	GENERATED_BODY()

public:
	UOCFCockpitClaim();

	// Possession response (default on for Pawn Claims). The Claim is engaged only while a LOCAL PlayerController
	// possesses the owning pawn and stands down otherwise (applied at BeginPlay and on every controller change).
	// Registration and the authored Priority are never touched. It is the Claim's OWN stand-down response,
	// stored apart from gameplay's reasons: gameplay can add reasons on top (StandDown) but cannot engage a
	// camera whose pawn is not locally possessed. A released pawn's camera still has its data, so it keeps
	// feeding the handover blend (or stays warm, per StandbyMode) instead of freezing.
	// Uncheck when hosting this Claim on a non-Pawn Actor or a camera shared independent of local possession.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	bool bStandDownUnlessLocallyPossessed = true;

	// The actor the camera is mounted on. Defaults to the owning actor when unset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Cockpit")
	TObjectPtr<AActor> MountHost = nullptr;

	// Mount socket on the host's skeletal mesh. None -> actor-transform fallback.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Cockpit")
	FName CameraSocketName = NAME_None;

protected:
	virtual void BeginPlay() override;
	virtual void OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController) override;
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	AActor* GetEffectiveHost() const;
};

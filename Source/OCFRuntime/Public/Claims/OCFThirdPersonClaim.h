// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFCameraClaim.h"
#include "OCFThirdPersonClaim.generated.h"

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: a player third-person orbit camera. Single-member (drives one UOCFThirdPersonShot,
// authored as MemberShotClass). Demonstrates the gameplay seam: the Claim ingests gameplay data (the
// FollowTarget) and PUSHes it into the member each frame; the Director response lives on the Claim.
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Third Person Claim")
class OCFRUNTIME_API UOCFThirdPersonClaim : public UOCFCameraClaim
{
	GENERATED_BODY()

public:
	UOCFThirdPersonClaim();

	// Possession response (default on for Pawn Claims). The Claim is engaged only while a LOCAL PlayerController
	// possesses the owning pawn and stands down otherwise (applied at BeginPlay and on every controller change).
	// Registration and the authored Priority are never touched. It is the Claim's OWN stand-down response,
	// stored apart from gameplay's reasons: gameplay can add reasons on top (StandDown) but cannot engage a
	// camera whose pawn is not locally possessed. A released pawn's camera still has its data, so it keeps
	// feeding the handover blend (or stays warm, per StandbyMode) instead of freezing.
	// Uncheck when hosting this Claim on a non-Pawn Actor or a camera shared independent of local possession.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	bool bStandDownUnlessLocallyPossessed = true;

	// The actor to orbit. Defaults to the owning actor when unset (drop the component on the pawn).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|ThirdPerson")
	TObjectPtr<AActor> FollowTarget = nullptr;

protected:
	virtual void BeginPlay() override;
	virtual void OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController) override;
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	AActor* GetEffectiveFollowTarget() const;
};

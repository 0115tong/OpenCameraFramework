// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFCameraClaim.h"
#include "OCFMultiTargetClaim.generated.h"

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: a group-framing camera (boss arenas, multiplayer event cameras). Single-member
// (drives one UOCFMultiTargetShot). Ingests the follow anchor + weighted target group and PUSHes them into
// the member; the Director response lives on the Claim.
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Multi-Target Claim")
class OCFRUNTIME_API UOCFMultiTargetClaim : public UOCFCameraClaim
{
	GENERATED_BODY()

public:
	UOCFMultiTargetClaim();

	// Position source for the framing camera. Defaults to the owning actor when unset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|MultiTarget")
	TObjectPtr<AActor> FollowAnchor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|MultiTarget")
	TArray<TObjectPtr<AActor>> Targets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|MultiTarget")
	TArray<float> Weights;

protected:
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	AActor* GetEffectiveAnchor() const;
};

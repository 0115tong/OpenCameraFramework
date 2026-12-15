// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFVehicleChaseShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Vehicle chase baseline camera — follows the vehicle's direction of travel.
//
// Intended default assembly (in the BP asset, via the L1 picker — C++ Shot stays a
// field + Trait carrier and never assembles solvers in its constructor):
//   Pose = Vehicle Chase  (velocity heading + chassis banking; looks along the rig — no free look)
//
// Data trait: only IOCFFollowTargetTrait (the vehicle actor). Vehicle Chase reads
// velocity / forward / up from the target actor itself — no extra Trait needed.
// For free look on a vehicle, use UOCFVehicleFreeLookShot instead.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Vehicle Chase Shot")
class OCFRUNTIME_API UOCFVehicleChaseShot : public UOCFShot,
	public IOCFFollowTargetTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> FollowTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector FollowOffset = FVector(0, 0, 120);

	// ── IOCFFollowTargetTrait ──

	virtual AActor* GetFollowTarget_Implementation() const override { return FollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return FollowOffset; }

};

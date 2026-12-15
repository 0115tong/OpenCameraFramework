// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFVehicleFreeLookShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Vehicle free-look camera — chase rig + player-driven look offset that orbits the
// camera AROUND the vehicle (the offset rotates the arm: position + orientation).
//
// Intended default assembly (in the BP asset, via the L1 picker):
//   Pose = Vehicle Orbit  (velocity heading + chassis banking; pan/tilt offset on the arm,
//                          integrate / clamp / recenter inside the solver)
//
// Data traits: IOCFFollowTargetTrait (the vehicle) + IOCFAimInputTrait. The two inputs
// are semantically separate (see IOCFAimInputTrait): the rig consumes the vehicle's travel heading, the
// look offset consumes the player's look delta — never wire one source into both.
//
// AimInput: the shared per-frame pending sample facility (FOCFPendingAimSample) — push
// accumulates same-frame / overwrites cross-frame, consume-once, active = "a push happened",
// 1-frame freshness. Input routing is the gameplay holder's responsibility: push only to the Shot
// instance the current gameplay mode selected (winner callbacks are not a routing signal).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Vehicle Free Look Shot")
class OCFRUNTIME_API UOCFVehicleFreeLookShot : public UOCFShot,
	public IOCFFollowTargetTrait,
	public IOCFAimInputTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> FollowTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector FollowOffset = FVector(0, 0, 120);

	// Push this frame's pan(X) / tilt(Y) look delta, in degrees. Call from the gameplay
	// input holder of the active look mode only.
	UFUNCTION(BlueprintCallable, Category = "AimInput")
	void AddAimInput(FVector2D Delta) { PendingAim.Push(Delta); }

	// ── IOCFFollowTargetTrait ──

	virtual AActor* GetFollowTarget_Implementation() const override { return FollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return FollowOffset; }

	// ── IOCFAimInputTrait ──

	virtual FOCFAimInputSample ConsumeAimInput_Implementation() override { return PendingAim.ConsumeOnce(); }

private:
	FOCFPendingAimSample PendingAim;
};

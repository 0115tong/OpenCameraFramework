// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFCockpitShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Cockpit / first-person / turret camera — socket-mounted with a player-driven
// head-turn on top of the socket's own attitude.
//
// Intended default assembly (in the BP asset, via the L1 picker):
//   Pose = Cockpit  (socket position + attitude anchor; pan/tilt head-turn,
//                    integrate / clamp / recenter inside the solver)
//
// Data traits: IOCFFollowTargetTrait (the host actor) + IOCFSocketNameTrait
// (mount socket; None → actor-transform fallback) + IOCFAimInputTrait. The
// rig anchor comes from the host's attitude; the look offset comes from the
// player's look delta — semantically separate inputs (see IOCFAimInputTrait).
//
// AimInput: the shared per-frame pending sample facility (FOCFPendingAimSample) — push
// accumulates same-frame / overwrites cross-frame, consume-once, active = "a push happened",
// 1-frame freshness. Input routing is the gameplay holder's responsibility: push only to the Shot
// instance the current gameplay mode selected (winner callbacks are not a routing signal).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Cockpit Shot")
class OCFRUNTIME_API UOCFCockpitShot : public UOCFShot,
	public IOCFFollowTargetTrait,
	public IOCFSocketNameTrait,
	public IOCFAimInputTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> FollowTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector FollowOffset = FVector::ZeroVector;

	/** Mount socket on the host's skeletal mesh. None → actor-transform fallback. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FName CameraSocketName = NAME_None;

	// Push this frame's pan(X) / tilt(Y) look delta, in degrees. Call from the gameplay
	// input holder of the active look mode only.
	UFUNCTION(BlueprintCallable, Category = "AimInput")
	void AddAimInput(FVector2D Delta) { PendingAim.Push(Delta); }

	// ── IOCFFollowTargetTrait ──

	virtual AActor* GetFollowTarget_Implementation() const override { return FollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return FollowOffset; }

	// ── IOCFSocketNameTrait ──

	virtual FName GetSocketName_Implementation() const override { return CameraSocketName; }

	// ── IOCFAimInputTrait ──

	virtual FOCFAimInputSample ConsumeAimInput_Implementation() override { return PendingAim.ConsumeOnce(); }

private:
	FOCFPendingAimSample PendingAim;
};

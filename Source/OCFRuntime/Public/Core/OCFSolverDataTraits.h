// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "OCFSolverDataTraits.generated.h"

class USplineComponent;

// ─────────────────────────────────────────────────────────────
// Solver Data Traits
//
// Shot implements, Solver/Extension consumes.
// Callers MUST use static dispatch: IOCFXxxTrait::Execute_GetXxx(Shot)
// Never call virtual functions directly (bypasses BP overrides).
// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFSolverDataTrait : public UInterface { GENERATED_BODY() };
class OCFRUNTIME_API IOCFSolverDataTrait { GENERATED_BODY() };

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFFollowTargetTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFFollowTargetTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|FollowTargetTrait", BlueprintNativeEvent, BlueprintCallable)
	AActor* GetFollowTarget() const;

	UFUNCTION(Category = "OCF|FollowTargetTrait", BlueprintNativeEvent, BlueprintCallable)
	FVector GetFollowOffset() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFLookAtTargetTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFLookAtTargetTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|LookAtTargetTrait", BlueprintNativeEvent, BlueprintCallable)
	AActor* GetLookAtTarget() const;

	UFUNCTION(Category = "OCF|LookAtTargetTrait", BlueprintNativeEvent, BlueprintCallable)
	FVector GetLookAtOffset() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFSplineSourceTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFSplineSourceTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|SplineSourceTrait", BlueprintNativeEvent, BlueprintCallable)
	USplineComponent* GetSplineSource() const;

	UFUNCTION(Category = "OCF|SplineSourceTrait", BlueprintNativeEvent, BlueprintCallable)
	float GetSplinePosition() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFTargetGroupTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFTargetGroupTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|TargetGroupTrait", BlueprintNativeEvent, BlueprintCallable)
	TArray<AActor*> GetTargetGroup() const;

	UFUNCTION(Category = "OCF|TargetGroupTrait", BlueprintNativeEvent, BlueprintCallable)
	TArray<float> GetTargetWeights() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFControlRotationSourceTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFControlRotationSourceTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|ControlRotationSourceTrait", BlueprintNativeEvent, BlueprintCallable)
	FRotator GetControlRotation() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFFixedTransformTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFFixedTransformTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|FixedTransformTrait", BlueprintNativeEvent, BlueprintCallable)
	FTransform GetFixedTransform() const;
};

// ─────────────────────────────────────────────────────────────

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFSocketNameTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFSocketNameTrait
{
	GENERATED_BODY()
public:
	UFUNCTION(Category = "OCF|SocketNameTrait", BlueprintNativeEvent, BlueprintCallable)
	FName GetSocketName() const;
};

// ─────────────────────────────────────────────────────────────
// AimInput — a LOCAL pan/tilt look OFFSET relative to the consuming Pose solver's rig
// anchor (vehicle heading, socket orientation, …). Consumed by rig-anchored Pose solvers
// (VehicleOrbitPose / CockpitPose) that integrate, clamp and recenter the offset internally.
//
// SEMANTIC CONTRACT (input separation, not a naming convention):
//   • This is an OFFSET applied ON TOP of the rig anchor. It is NOT the camera's final
//     orientation, and it is NOT a rig-positioning input.
//   • `ControlRotationSourceTrait` is a rig POSITIONING source. `AimInputTrait` is a
//     rig-anchored LOOK OFFSET. They are SEMANTICALLY SEPARATE inputs — a Shot must never
//     provide the same physical input as both meanings (it would be double-counted: once by
//     the pose solve, once by the look offset).
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFAimInputSample
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|AimInputSample", BlueprintReadOnly)
	FVector2D Delta = FVector2D::ZeroVector;

	UPROPERTY(Category = "OCF|AimInputSample", BlueprintReadOnly)
	bool bActive = false;
};

UINTERFACE(BlueprintType, MinimalAPI)
class UOCFAimInputTrait : public UOCFSolverDataTrait { GENERATED_BODY() };

class OCFRUNTIME_API IOCFAimInputTrait
{
	GENERATED_BODY()
public:
	// Takes this frame's pan/tilt input sample. Implementations that cache a pending sample
	// clear it as part of this call, so consumption stays inside the Shot-to-Solver data contract.
	UFUNCTION(Category = "OCF|AimInputTrait", BlueprintNativeEvent, BlueprintCallable)
	FOCFAimInputSample ConsumeAimInput();
};

// ─────────────────────────────────────────────────────────────
// Pending aim-sample facility: the per-frame one-shot input slot shared by the aim-consuming Shots
// (VehicleFreeLookShot / CockpitShot), so the 1-frame tolerance exists in ONE place. (Shot-level
// machinery may be shared; only Solvers follow the "standalone, not built for reuse" rule.)
// Contract:
//   • Push accumulates within one frame; a NEW frame's first push OVERWRITES — deltas never
//     accumulate across frames, so input pushed while the Shot is not evaluating (Suspended /
//     unregistered) is capped at one frame's worth: no burst on resume.
//   • Consume-once: taking the sample clears it.
//   • Active = "a push happened", never inferred from a non-zero delta (a zero-delta push still
//     gates recentering).
//   • Fresh = pushed this frame or the previous one — the 1-frame tolerance keeps input pushed
//     AFTER this frame's camera update (late-tick holders) from being silently dropped; anything
//     older is a stale pending sample from a non-evaluating gap: discarded, never burst-applied.
// Shot-LOCAL transient by design: NOT part of the solver snapshot (see the speculative-evaluation
// contract in OCFCameraClaim.h) — a Claim that probes aim-consuming members owns the input residue itself.
// ─────────────────────────────────────────────────────────────
struct FOCFPendingAimSample
{
	void Push(FVector2D Delta)
	{
		const uint64 Now = GFrameCounter;
		PendingDelta = (bHasPendingPush && LastPushFrame == Now) ? PendingDelta + Delta : Delta;
		LastPushFrame = Now;
		bHasPendingPush = true;
	}

	FOCFAimInputSample ConsumeOnce()
	{
		FOCFAimInputSample Sample;
		if (IsFresh())
		{
			Sample.Delta = PendingDelta;
			Sample.bActive = true;
		}
		PendingDelta = FVector2D::ZeroVector;
		bHasPendingPush = false;
		return Sample;
	}

	bool IsFresh() const
	{
		return bHasPendingPush && GFrameCounter >= LastPushFrame && (GFrameCounter - LastPushFrame) <= 1;
	}

private:
	FVector2D PendingDelta = FVector2D::ZeroVector;
	uint64 LastPushFrame = 0;
	bool bHasPendingPush = false;
};

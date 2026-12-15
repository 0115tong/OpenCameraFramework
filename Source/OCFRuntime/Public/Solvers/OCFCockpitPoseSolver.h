// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFCockpitPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for CockpitShot — first-person / cockpit / turret camera:
// the camera sits ON a skeletal-mesh socket (head, cockpit mount) and the
// player's pan/tilt look offset rotates ON TOP of the socket's own attitude.
//
//   AnchorRot = socket rotation (fallback: actor rotation), optionally damped
//   position  = socket location (+ world trait offset, + anchor-space LocalOffset)
//   orientation = AnchorRot × PanTiltOffset
//
// The look offset is orientation-only BY CHOICE (a head turns, it does not
// orbit the cockpit) — position and orientation still come from the same
// anchor in one coupled solve. The anchor's attitude (vehicle banking, head
// animation) rides into both the orientation and the published up.
//
// Defaults are RIGID (no damping): a cockpit camera is hard-mounted; any
// head-bob should come from the socket's animation, not from camera lag.
//
// AimInput is read SOFT (optional trait): with no input source this is a
// fixed socket-mounted camera looking along the socket.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Cockpit (Pose)")
class OCFRUNTIME_API UOCFCockpitPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Camera offset in ANCHOR space (rotates with the socket / vehicle attitude).
	 *  The FollowTarget trait offset stays world-space, consistent with every other solver. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit")
	FVector LocalOffset = FVector::ZeroVector;

	// ── Damping (defaults rigid — hard-mounted camera) ──

	/** Position smoothing timescale (s). 0 = rigid mount. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Damping")
	float PositionSmoothingTime = 0.f;

	/** Anchor-rotation smoothing timescale (s). 0 = rigid. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Damping")
	float RotationSmoothingTime = 0.f;

	// ── Look offset (tilt limits; pan free) ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Look")
	float MinPitch = -70.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Look")
	float MaxPitch = 70.f;

	// ── Recenter (eases the look back along the socket after input goes idle) ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Recenter")
	bool bEnableRecentering = true;

	/** Seconds of input inactivity before the offset starts easing back to the anchor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Recenter")
	float RecenterWaitTime = 1.5f;

	/** Recenter smoothing timescale (s) once the wait elapses. 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cockpit|Recenter")
	float RecenterSmoothingTime = 0.18f;

	// ── Internal cross-frame state (lives in solver, isolated from Pipeline State) ──

	UPROPERTY()
	FVector DampedPosition = FVector::ZeroVector;

	/** Accumulated, clamped pan(X) / tilt(Y) look offset in degrees — owned by the solver. */
	UPROPERTY()
	FVector2D PanTilt = FVector2D::ZeroVector;

	FQuat DampedAnchor = FQuat::Identity;
	float IdleTime = 0.f;
	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFollowTargetTrait::StaticClass(), UOCFSocketNameTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Target = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);

		// Consume-once behavior: once this solver is invoked, take + clear the look
		// input BEFORE the target/solve guards. A frame that then fails (invalid target) forfeits
		// its input rather than letting it replay on the next valid frame (1-frame sample freshness).
		FOCFAimInputSample AimInput;
		if (Shot && Shot->Implements<UOCFAimInputTrait>())
		{
			AimInput = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
		}

		if (!IsValid(Target)) return false;

		// ── Anchor: socket transform when a skeletal mesh + socket exist, else the actor ──
		const FName Socket = IOCFSocketNameTrait::Execute_GetSocketName(Shot);
		USkeletalMeshComponent* Mesh = Target->FindComponentByClass<USkeletalMeshComponent>();
		const bool bSocket = Mesh && !Socket.IsNone() && Mesh->DoesSocketExist(Socket);

		const FVector AnchorLoc = bSocket ? Mesh->GetSocketLocation(Socket) : Target->GetActorLocation();
		const FQuat   AnchorRot = bSocket ? Mesh->GetSocketQuaternion(Socket) : Target->GetActorQuat();

		// ── Damp the anchor (defaults snap — rigid mount) ──
		if (!bHasInitialised)
		{
			DampedAnchor = AnchorRot;
			bHasInitialised = true;
		}
		else
		{
			DampedAnchor = UOCFSolverMath::ExpSlerp(DampedAnchor, AnchorRot, DT, RotationSmoothingTime);
		}

		const FVector IdealPos = AnchorLoc
			+ IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot)   // world-space trait offset
			+ DampedAnchor.RotateVector(LocalOffset);                // anchor-space solver offset
		if (PositionSmoothingTime <= 0.f) { DampedPosition = IdealPos; }
		else { FMath::ExponentialSmoothingApprox(DampedPosition, IdealPos, DT, PositionSmoothingTime); }

		// ── Look offset: integrate / clamp / recenter the input consumed above ──
		UOCFSolverMath::IntegratePanTilt(PanTilt, IdleTime, AimInput.Delta, AimInput.bActive, DT,
			bEnableRecentering, RecenterWaitTime, RecenterSmoothingTime, MinPitch, MaxPitch);

		// ── One coupled solve from the same anchor: position on the socket, head-turn on top ──
		S.RawPosition = DampedPosition;
		S.RawOrientation = (DampedAnchor * FRotator(PanTilt.Y, PanTilt.X, 0.f).Quaternion()).Rotator();
		S.ReferenceUp = DampedAnchor.GetUpVector();   // socket/vehicle attitude; post-Pose SafeUp clamp
		return true;
	}

	virtual void ResetState_Implementation() override
	{
		DampedPosition = FVector::ZeroVector;
		DampedAnchor = FQuat::Identity;
		PanTilt = FVector2D::ZeroVector;
		IdleTime = 0.f;
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPosition;
		Ar << DampedAnchor;
		Ar << PanTilt;
		Ar << IdleTime;
		OCFState::Ser(Ar, bHasInitialised);
	}
};

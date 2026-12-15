// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "OCFPitchLimitFinalizeSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Finalize solver — world-pitch limiter (a built-in Finalize-stage solver).
// Clamps the COMPOSED final pitch (Raw ∘ Correction, the exact composition ComputeFinal performs)
// into [MinPitch, MaxPitch] by rewriting OrientationCorrection so the composite lands precisely on
// the clamp; yaw and roll pass through, and an in-range frame is a bit-exact identity. Stateless —
// no cross-frame fields, declared by the explicit empty SerializeState (the base-class convention
// for stateless natives).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Pitch Limit (Finalize)")
class OCFRUNTIME_API UOCFPitchLimitFinalizeSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PitchLimit", Meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float MinPitch = -75.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PitchLimit", Meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float MaxPitch = 75.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Finalize; }

	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		const FQuat RawQ = S.RawOrientation.Quaternion();
		FRotator Composed = FRotator(RawQ * S.OrientationCorrection.Quaternion());
		// Full double precision: truncating the composed pitch through a float would fail the
		// in-range exact-equality below and needlessly rewrite the correction every frame.
		const double ClampedPitch = FMath::Clamp(Composed.Pitch, (double)MinPitch, (double)MaxPitch);
		if (ClampedPitch == Composed.Pitch)
		{
			return true;   // in range: bit-exact identity, no correction rewrite
		}

		Composed.Pitch = ClampedPitch;
		// Rewrite the correction so ComputeFinal's Raw ∘ Correction lands exactly on the clamp.
		S.OrientationCorrection = FRotator(RawQ.Inverse() * Composed.Quaternion());
		return true;
	}

	virtual void ResetState_Implementation() override {}

	// Stateless opt-out (explicit per the base contract): config-only, nothing to snapshot/restore.
	virtual void SerializeState(FArchive& /*Ar*/) override {}
};

// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "OCFHandheldNoiseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Noise solver — deterministic handheld sway (a built-in Noise-stage solver).
// Perlin-driven orientation (and optional position) correction with a dt-accumulated phase: no wall
// clock, no RNG — identical dt sequences replay identically (the same determinism rule as the
// Manager's registration-order election tie-break), and the phase is the solver's ONLY cross-frame
// state (covered by the snapshot determinism test).
// Corrections COMPOSE onto whatever the state already carries (quaternion / additive), mirroring
// ComputeFinal's own composition semantics.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Handheld Sway (Noise)")
class OCFRUNTIME_API UOCFHandheldNoiseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Peak orientation sway, degrees per axis (pitch / yaw / roll). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handheld")
	FRotator RotationAmplitude = FRotator(0.6f, 0.6f, 0.4f);

	/** Peak position sway, cm per axis. Zero = orientation-only sway. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handheld")
	FVector PositionAmplitude = FVector::ZeroVector;

	/** Sway frequency (Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handheld")
	float Frequency = 0.7f;

	/** Deterministic phase offset — give two instances different offsets to de-correlate them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handheld")
	float PhaseOffset = 0.f;

	UPROPERTY()
	float NoiseTime = 0.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Noise; }

	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float DT) override
	{
		NoiseTime += DT;
		const float T = (NoiseTime + PhaseOffset) * Frequency;

		// Large fixed per-channel offsets de-correlate the six Perlin tracks.
		const FRotator Sway(
			RotationAmplitude.Pitch * FMath::PerlinNoise1D(T + 13.7f),
			RotationAmplitude.Yaw   * FMath::PerlinNoise1D(T + 71.3f),
			RotationAmplitude.Roll  * FMath::PerlinNoise1D(T + 137.9f));
		S.OrientationCorrection = FRotator(S.OrientationCorrection.Quaternion() * Sway.Quaternion());

		S.PositionCorrection += FVector(
			PositionAmplitude.X * FMath::PerlinNoise1D(T + 29.1f),
			PositionAmplitude.Y * FMath::PerlinNoise1D(T + 57.5f),
			PositionAmplitude.Z * FMath::PerlinNoise1D(T + 93.2f));
		return true;
	}

	virtual void ResetState_Implementation() override { NoiseTime = 0.f; }

	virtual void SerializeState(FArchive& Ar) override { Ar << NoiseTime; }
};

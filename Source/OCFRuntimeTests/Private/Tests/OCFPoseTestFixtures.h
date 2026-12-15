// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraModifier.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolver.h"
#include "Core/OCFPipelineState.h"
#include "Core/OCFTypes.h"
#include "Core/OCFSolverDataTraits.h"
#include "Solvers/OCFSolverMath.h"
#include "Shots/OCFCockpitShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "OCFPoseTestFixtures.generated.h"

// ─────────────────────────────────────────────────────────────
// Test-only access to the fixed Shot pipeline. Runtime gameplay has no public driver: the
// protected UOCFShot::Evaluate is promoted to public ONLY on these test-derived subclasses, so
// the access lives entirely in OCFTests and the Runtime header keeps no friend / test hook.
// ─────────────────────────────────────────────────────────────

// Test-only deterministic Pose solvers (no Solver Data Trait requirement — read own config),
// plus concrete Shot fixtures used by vehicle / cockpit / arbitration tests.

UCLASS()
class UOCFTestCockpitShot : public UOCFCockpitShot
{
	GENERATED_BODY()
public:
	using UOCFShot::Evaluate;
};

UCLASS()
class UOCFTestVehicleFreeLookShot : public UOCFVehicleFreeLookShot
{
	GENERATED_BODY()
public:
	using UOCFShot::Evaluate;
};

// Pose solver writing a fixed pose. bSelfEvict makes the owning Shot produce nothing.
UCLASS()
class UOCFTestPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	FVector FixedPosition = FVector::ZeroVector;
	FRotator FixedOrientation = FRotator::ZeroRotator;
	bool bSelfEvict = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		if (bSelfEvict) return false;
		S.RawPosition = FixedPosition;
		S.RawOrientation = FixedOrientation;
		return true;
	}
	virtual void ResetState_Implementation() override {}
};

// Pose solver with a fixed position and an optional AimInput pan/tilt look (world-anchored:
// orientation yaw/pitch read the accumulated offset directly). Deterministic carrier for the
// AimInput sample / recenter-gating tests — no heading machinery in the way.
UCLASS()
class UOCFTestPanLookPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	FVector FixedPosition = FVector::ZeroVector;
	bool bSelfEvict = false;

	bool bEnableRecentering = false;
	float RecenterWaitTime = 0.f;
	float RecenterSmoothingTime = 0.f;   // snap, so a single idle frame fully recenters
	float MinPitch = -70.f;
	float MaxPitch = 70.f;

	FVector2D PanTilt = FVector2D::ZeroVector;
	float IdleTime = 0.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		// Once invoked, take + clear the input BEFORE the self-evict guard, mirroring
		// the real Pose solvers — a failed frame forfeits its input, never replays next frame.
		FOCFAimInputSample AimInput;
		if (Shot && Shot->Implements<UOCFAimInputTrait>())
		{
			AimInput = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
		}
		if (bSelfEvict) return false;

		UOCFSolverMath::IntegratePanTilt(PanTilt, IdleTime, AimInput.Delta, AimInput.bActive, DT,
			bEnableRecentering, RecenterWaitTime, RecenterSmoothingTime, MinPitch, MaxPitch);

		S.RawPosition = FixedPosition;
		S.RawOrientation = FRotator(PanTilt.Y, PanTilt.X, 0.f);
		return true;
	}
	virtual void ResetState_Implementation() override
	{
		PanTilt = FVector2D::ZeroVector;
		IdleTime = 0.f;
	}
};

// Simulates a BLUEPRINT-authored solver for the BP-solver snapshot contract tests: cross-frame state lives in
// REFLECTED properties (exactly what BP variables are) and SerializeState is deliberately NOT
// overridden — the base default's reflected round-trip must carry it.
UCLASS()
class UOCFTestReflectedStateSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 EvalCount = 0;

	UPROPERTY()
	FVector Accumulated = FVector::ZeroVector;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		++EvalCount;
		Accumulated += FVector(10, 0, 0);
		S.RawPosition = Accumulated;
		return true;
	}
	virtual void ResetState_Implementation() override
	{
		EvalCount = 0;
		Accumulated = FVector::ZeroVector;
	}
	// deliberately NO SerializeState override (the reflected default is the BP-solver path)
};

// The extension analog: reflected cross-frame state, no SerializeState override.
UCLASS()
class UOCFTestReflectedStateExtension : public UOCFExtension
{
	GENERATED_BODY()
public:
	UPROPERTY()
	float DecayingOffset = 0.f;

	UOCFTestReflectedStateExtension()
	{
		DeclaredStageInterests = OCFStageMask::FromStage(EOCFStage::Finalize);
	}

	virtual void OnPostStage_Implementation(UOCFShot* /*Shot*/, EOCFStage /*Stage*/,
		FOCFPipelineState& S, float /*DT*/) override
	{
		DecayingOffset = DecayingOffset * 0.5f + 4.f;   // converging cross-frame state
		S.PositionCorrection.Z += DecayingOffset;
	}
	virtual void ResetState_Implementation() override { DecayingOffset = 0.f; }
	// deliberately NO SerializeState override
};

// Deliberately ill-behaved Noise solver for the channel-enforcement tests: writes its legal
// Correction, then commits configurable illegal writes (Raw / PostProcess add / in-place PostProcess
// mutation attempt / lens). Also records how many PP entries it could SEE — the mask-external
// visibility probe (the enforcement snapshot moves the PP payload out for the call).
UCLASS()
class UOCFTestRogueNoiseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	FVector LegalCorrection = FVector(0, 0, 5);
	bool bWriteIllegalRaw = false;
	bool bAddIllegalPostProcess = false;
	bool bMutatePostProcessInPlace = false;
	bool bWriteIllegalLens = false;
	int32 ObservedPPCountDuringEval = -1;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Noise; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		ObservedPPCountDuringEval = S.PostProcessBlends.Num();              // visibility probe
		S.PositionCorrection += LegalCorrection;                            // legal in Noise
		if (bWriteIllegalRaw)
		{
			S.RawPosition += FVector(100000, 0, 0);                         // illegal: Raw is Pose-only
		}
		if (bAddIllegalPostProcess)
		{
			FOCFWeightedPostProcess PP;
			PP.Weight = 1.f;
			S.PostProcessBlends.Add(MoveTemp(PP));                          // illegal: PP is Pose/Finalize
		}
		if (bMutatePostProcessInPlace && S.PostProcessBlends.Num() > 0)
		{
			S.PostProcessBlends[0].Settings.VignetteIntensity = 99.f;       // unreachable: PP is moved out
		}
		if (bWriteIllegalLens)
		{
			S.AspectRatio = 4.f;                                            // illegal: Lens is Pose/Finalize
			S.bConstrainAspectRatio = true;
			S.ProjectionMode = ECameraProjectionMode::Orthographic;
			S.OrthoWidth = 9999.f;
		}
		return true;
	}
	virtual void ResetState_Implementation() override {}
};

// Deliberately ill-behaved Extension (Correction-only contract): writes RawOrientation post-Noise.
UCLASS()
class UOCFTestRogueExtension : public UOCFExtension
{
	GENERATED_BODY()
public:
	UOCFTestRogueExtension()
	{
		DeclaredStageInterests = OCFStageMask::FromStage(EOCFStage::Noise);
	}

	virtual void OnPostStage_Implementation(UOCFShot* /*Shot*/, EOCFStage /*Stage*/,
		FOCFPipelineState& S, float /*DT*/) override
	{
		S.RawOrientation += FRotator(0, 90, 0);                             // illegal: extensions are Correction-only
	}
};

// Pose solver publishing a fixed pose plus one weighted PostProcess entry (PostProcess channel tests).
UCLASS()
class UOCFTestPostProcessPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	FVector FixedPosition = FVector::ZeroVector;
	float VignetteIntensity = 0.8f;
	float PPWeight = 1.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		S.RawPosition = FixedPosition;
		FOCFWeightedPostProcess PP;
		PP.Settings.bOverride_VignetteIntensity = true;
		PP.Settings.VignetteIntensity = VignetteIntensity;
		PP.Weight = PPWeight;
		S.PostProcessBlends.Add(MoveTemp(PP));
		return true;
	}
	virtual void ResetState_Implementation() override {}
};

// Pose solver appending a test-composed PostProcess entry stack verbatim (PP contract tests:
// handoff clamp shapes, array-order application, sanitizer inputs incl. disallowed overrides and
// blendables — the test builds the entries, this fixture only ships them).
UCLASS()
class UOCFTestPPStackPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	FVector FixedPosition = FVector::ZeroVector;

	UPROPERTY()
	TArray<FOCFWeightedPostProcess> Entries;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		S.RawPosition = FixedPosition;
		S.PostProcessBlends.Append(Entries);
		return true;
	}
	virtual void ResetState_Implementation() override {}
};

// Camera modifier publishing one PP entry through the ENGINE's own path (UCameraModifier::ModifyCamera
// → AddCachedPPBlend, VTBlendOrder_Base) — the coexistence fixture: gameplay screen FX via modifiers
// must survive next to OCF's cached extras.
UCLASS()
class UOCFTestPPCameraModifier : public UCameraModifier
{
	GENERATED_BODY()
public:
	float TestBlendWeight = 1.f;
	float TestVignette = 0.33f;

	virtual void ModifyPostProcess(float /*DeltaTime*/, float& PostProcessBlendWeight,
		FPostProcessSettings& PostProcessSettings) override
	{
		PostProcessBlendWeight = TestBlendWeight;
		PostProcessSettings.bOverride_VignetteIntensity = true;
		PostProcessSettings.VignetteIntensity = TestVignette;
	}
};

// Stateful drift fixture: output X = 100 * frames-evaluated-since-reset. One assert distinguishes a
// pre-reset from a post-reset solve (the same-frame reset-and-re-evaluate tests), and the counter
// round-trips through SerializeState so the fixture also hosts capture/restore checks.
//
// Failure shaping for the failure-path tests: FailOnEvaluationIndex fails exactly the Nth Evaluate call
// (counting every call — collect, re-eval, probes, retries), and bAdvanceBeforeFailure turns a failure
// into a genuinely POLLUTING one (state advances, then the eval fails — the failed-member dirty/reset scenario).
UCLASS()
class UOCFTestDriftPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	int32 FramesSinceReset = 0;
	bool bSelfEvict = false;
	bool bAdvanceBeforeFailure = false;
	int32 FailOnEvaluationIndex = -1;
	int32 EvaluationCount = 0;   // call bookkeeping — deliberately NOT solver state, NOT serialized/reset

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		++EvaluationCount;
		const bool bFailThisCall = bSelfEvict
			|| (FailOnEvaluationIndex > 0 && EvaluationCount == FailOnEvaluationIndex);
		if (bFailThisCall)
		{
			if (bAdvanceBeforeFailure) { ++FramesSinceReset; }
			return false;
		}
		++FramesSinceReset;
		S.RawPosition = FVector(100.0 * FramesSinceReset, 0.0, 0.0);
		return true;
	}
	virtual void ResetState_Implementation() override { FramesSinceReset = 0; }
	virtual void SerializeState(FArchive& Ar) override { Ar << FramesSinceReset; }
};

// Optional staged-state fixture: proves the CommitState hook still supports a pure stage/commit solver.
// This is NOT the path the built-in solvers take; they are eager and rely on
// UOCFShot capture/restore for speculative rollback.
UCLASS()
class UOCFTestCommitPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	float Accum = 0.f;          // persistent state
	float StagedAccum = 0.f;    // staged by Evaluate, applied by CommitState
	float Step = 10.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		StagedAccum = Accum + Step;             // stage next; do NOT advance persistent Accum
		S.RawPosition = FVector(StagedAccum, 0.f, 0.f);
		return true;
	}
	virtual void CommitState_Implementation() override { Accum = StagedAccum; }   // staged fixture write-back
	virtual void ResetState_Implementation() override { Accum = 0.f; StagedAccum = 0.f; }
};

// Promotes the protected Evaluate + Commit so a test can drive the optional staged-state hook directly.
UCLASS()
class UOCFTestCommitShot : public UOCFShot
{
	GENERATED_BODY()
public:
	using UOCFShot::Evaluate;
	using UOCFShot::Commit;
};

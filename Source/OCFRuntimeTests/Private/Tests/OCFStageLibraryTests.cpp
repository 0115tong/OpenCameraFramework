// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Core/OCFPipelineState.h"
#include "Solvers/OCFHandheldNoiseSolver.h"
#include "Solvers/OCFPitchLimitFinalizeSolver.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Built-in Noise / Finalize solvers (the framework's non-Pose solvers). Handheld sway must be
// dt-deterministic (no wall clock, no RNG) and amplitude-
// bounded; the pitch limiter must land exactly on the clamp and be a bit-exact identity in range.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.01f;
}

// ── ① Handheld sway: identical configs replay identically over the same dt sequence, a reset
//       restarts the identical trajectory, and the sway never exceeds its amplitudes ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFStageLibHandheldDeterminismTest,
	"OCF.Runtime.StageLibrary.HandheldSwayDeterministicAndBounded",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFStageLibHandheldDeterminismTest::RunTest(const FString& /*Parameters*/)
{
	auto MakeRig = [](UOCFTestShot*& OutShot, UOCFHandheldNoiseSolver*& OutNoise)
	{
		OutShot = NewObject<UOCFTestShot>();
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(OutShot);
		Pose->FixedPosition = FVector(100, 0, 0);
		Pose->FixedOrientation = FRotator(0, 45, 0);
		OutShot->PoseSolver = Pose;
		OutNoise = NewObject<UOCFHandheldNoiseSolver>(OutShot);
		OutNoise->RotationAmplitude = FRotator(2.f, 2.f, 1.f);
		OutNoise->PositionAmplitude = FVector(3.f, 3.f, 3.f);
		OutNoise->Frequency = 1.3f;
		OutShot->NoiseSolver = OutNoise;
	};

	UOCFTestShot* ShotA; UOCFHandheldNoiseSolver* NoiseA;
	UOCFTestShot* ShotB; UOCFHandheldNoiseSolver* NoiseB;
	MakeRig(ShotA, NoiseA);
	MakeRig(ShotB, NoiseB);

	const float Dts[] = { 1.f / 60.f, 1.f / 30.f, 1.f / 120.f, 0.1f, 1.f / 60.f };
	FOCFPipelineState OutA, OutB;
	for (const float Dt : Dts)
	{
		OutA = FOCFPipelineState(); OutB = FOCFPipelineState();
		ShotA->Evaluate(Dt, OutA);
		ShotB->Evaluate(Dt, OutB);
		TestTrue(TEXT("identical rigs over identical dt are bitwise identical (no hidden clock/RNG)"),
			OutA.FinalOrientation == OutB.FinalOrientation && OutA.FinalPosition == OutB.FinalPosition);
		TestTrue(TEXT("orientation sway bounded by amplitude"),
			FMath::Abs(OutA.OrientationCorrection.Pitch) <= 2.f + kTol
			&& FMath::Abs(OutA.OrientationCorrection.Yaw) <= 2.f + kTol
			&& FMath::Abs(OutA.OrientationCorrection.Roll) <= 1.f + kTol);
		TestTrue(TEXT("position sway bounded by amplitude"),
			OutA.PositionCorrection.GetAbsMax() <= 3.f + kTol);
	}
	const FRotator EndOrientation = OutA.FinalOrientation;

	// Reset restarts the phase: replaying the same dt sequence lands on the same end state.
	NoiseA->ResetState();
	for (const float Dt : Dts)
	{
		OutA = FOCFPipelineState();
		ShotA->Evaluate(Dt, OutA);
	}
	TestTrue(TEXT("reset + identical dt sequence replays the identical trajectory"),
		OutA.FinalOrientation == EndOrientation);
	return true;
}

// ── ② Pitch limiter: an out-of-range composite lands exactly on the clamp with yaw preserved;
//       an in-range frame passes through as a bit-exact identity ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFStageLibPitchLimitTest,
	"OCF.Runtime.StageLibrary.PitchLimitClampsExactlyAndPassesInRange",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFStageLibPitchLimitTest::RunTest(const FString& /*Parameters*/)
{
	// Out of range: pose pitch -80 clamps to -45; yaw rides through.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedOrientation = FRotator(-80, 20, 0);
		Shot->PoseSolver = Pose;
		UOCFPitchLimitFinalizeSolver* Limit = NewObject<UOCFPitchLimitFinalizeSolver>(Shot);
		Limit->MinPitch = -45.f;
		Limit->MaxPitch = 45.f;
		Shot->FinalizeSolver = Limit;

		FOCFPipelineState Out;
		TestTrue(TEXT("pipeline evaluates"), Shot->Evaluate(kDT, Out));
		TestEqual(TEXT("composite pitch lands exactly on the clamp"), Out.FinalOrientation.Pitch, -45.0, 0.01);
		TestEqual(TEXT("yaw passes through the limiter"), Out.FinalOrientation.Yaw, 20.0, 0.01);
	}

	// In range: the limiter is a bit-exact identity (correction stays zero).
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedOrientation = FRotator(-30, 10, 0);
		Shot->PoseSolver = Pose;
		UOCFPitchLimitFinalizeSolver* Limit = NewObject<UOCFPitchLimitFinalizeSolver>(Shot);
		Limit->MinPitch = -45.f;
		Limit->MaxPitch = 45.f;
		Shot->FinalizeSolver = Limit;

		FOCFPipelineState Out;
		TestTrue(TEXT("pipeline evaluates"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("in-range frame: correction untouched (bit-exact identity — the limiter's contract)"),
			Out.OrientationCorrection == FRotator::ZeroRotator);
		// ComputeFinal's own rotator→quat→rotator round trip is not bitwise; the limiter adds nothing.
		TestTrue(TEXT("in-range frame: final equals raw within compose round-trip epsilon"),
			Out.FinalOrientation.Equals(Out.RawOrientation, 1.e-6));
	}

	// Full three-stage composition: sway plus limiter — the composite never leaves the clamp.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedOrientation = FRotator(-44, 0, 0);   // sway pushes past the clamp some frames
		Shot->PoseSolver = Pose;
		UOCFHandheldNoiseSolver* Noise = NewObject<UOCFHandheldNoiseSolver>(Shot);
		Noise->RotationAmplitude = FRotator(5.f, 0.f, 0.f);
		Noise->Frequency = 2.f;
		Shot->NoiseSolver = Noise;
		UOCFPitchLimitFinalizeSolver* Limit = NewObject<UOCFPitchLimitFinalizeSolver>(Shot);
		Limit->MinPitch = -45.f;
		Limit->MaxPitch = 45.f;
		Shot->FinalizeSolver = Limit;

		FOCFPipelineState Out;
		for (int32 i = 0; i < 30; ++i)
		{
			Out = FOCFPipelineState();
			Shot->Evaluate(kDT, Out);
			TestTrue(TEXT("three-stage composite never leaves the pitch clamp"),
				Out.FinalOrientation.Pitch >= -45.0 - kTol && Out.FinalOrientation.Pitch <= 45.0 + kTol);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

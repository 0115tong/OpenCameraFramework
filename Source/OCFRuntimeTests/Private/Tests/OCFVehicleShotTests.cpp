// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "Core/OCFPipelineState.h"
#include "Core/OCFSolverDataTraits.h"
#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "Solvers/OCFVehicleChasePoseSolver.h"
#include "Solvers/OCFVehicleOrbitPoseSolver.h"
#include "Tests/OCFPoseTestFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const float kDT = 1.0f / 60.0f;
	const float kTol = 0.01f;

	// Tests that simulate frame gaps mutate the global GFrameCounter — always restore it.
	struct FScopedFrameCounter
	{
		const uint64 Saved;
		FScopedFrameCounter() : Saved(GFrameCounter) {}
		~FScopedFrameCounter() { GFrameCounter = Saved; }
	};

	// FreeLook shot with a deterministic pan-look Pose solver (fixed position, world-anchored
	// pan/tilt — FinalOrientation.Yaw reads the accumulated pan directly). Keeps the input-sample /
	// recenter assertions free of heading machinery.
	UOCFTestVehicleFreeLookShot* MakeFreeLook(bool bRecenter, float RecenterWait = 0.f, bool bPoseSelfEvict = false)
	{
		UOCFTestVehicleFreeLookShot* Shot = NewObject<UOCFTestVehicleFreeLookShot>();

		UOCFTestPanLookPoseSolver* Pose = NewObject<UOCFTestPanLookPoseSolver>(Shot);
		Pose->FixedPosition = FVector(100.f, 0.f, 0.f);
		Pose->bSelfEvict = bPoseSelfEvict;
		Pose->bEnableRecentering = bRecenter;
		Pose->RecenterWaitTime = RecenterWait;
		Pose->RecenterSmoothingTime = 0.f; // snap, so a single idle frame fully recenters
		Shot->PoseSolver = Pose;

		return Shot;
	}
}

// ── 1. AimInput sample: same-frame pushes accumulate; active = "a push happened", not "delta != 0" ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotAimInputAccumulateTest,
	"OCF.Runtime.VehicleShot.AimInputSameFrameAccumulate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotAimInputAccumulateTest::RunTest(const FString& /*Parameters*/)
{
	UOCFVehicleFreeLookShot* Shot = NewObject<UOCFVehicleFreeLookShot>();
	Shot->AddAimInput(FVector2D(2.f, 1.f));
	Shot->AddAimInput(FVector2D(3.f, -1.f));

	const FOCFAimInputSample Sample = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
	TestTrue(TEXT("same-frame pushes accumulate"), Sample.Delta.Equals(FVector2D(5.f, 0.f), kTol));
	TestTrue(TEXT("pushed shot is active"), Sample.bActive);
	TestFalse(TEXT("sample is consumed atomically"),
		IOCFAimInputTrait::Execute_ConsumeAimInput(Shot).bActive);

	// Zero-delta push still counts as active input (active is NOT inferred from Delta != 0).
	UOCFVehicleFreeLookShot* ZeroPush = NewObject<UOCFVehicleFreeLookShot>();
	ZeroPush->AddAimInput(FVector2D::ZeroVector);
	const FOCFAimInputSample ZeroSample = IOCFAimInputTrait::Execute_ConsumeAimInput(ZeroPush);
	TestTrue(TEXT("zero-delta push is still active"), ZeroSample.bActive);
	TestTrue(TEXT("zero-delta push reads zero delta"),
		ZeroSample.Delta.Equals(FVector2D::ZeroVector, kTol));

	UOCFVehicleFreeLookShot* NoPush = NewObject<UOCFVehicleFreeLookShot>();
	TestFalse(TEXT("never-pushed shot is inactive"),
		IOCFAimInputTrait::Execute_ConsumeAimInput(NoPush).bActive);
	return true;
}

// ── 2. Pending sample: cross-frame push OVERWRITES (no cross-frame accumulation); stale sample
//       (older than the 1-frame tolerance) expires instead of burst-applying ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotAimInputExpiryTest,
	"OCF.Runtime.VehicleShot.AimInputOverwriteAndExpiry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotAimInputExpiryTest::RunTest(const FString& /*Parameters*/)
{
	FScopedFrameCounter Guard;
	UOCFVehicleFreeLookShot* Shot = NewObject<UOCFVehicleFreeLookShot>();

	// Suspended-gap simulation: pushes land on successive frames with no Evaluate between.
	Shot->AddAimInput(FVector2D(10.f, 4.f));
	GFrameCounter += 1;
	Shot->AddAimInput(FVector2D(1.f, 2.f));

	const FOCFAimInputSample Sample = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
	TestTrue(TEXT("new frame's push overwrites (capped at one frame's worth)"),
		Sample.Delta.Equals(FVector2D(1.f, 2.f), kTol));

	UOCFVehicleFreeLookShot* Stale = NewObject<UOCFVehicleFreeLookShot>();
	Stale->AddAimInput(FVector2D(7.f, 3.f));
	GFrameCounter += 2;
	const FOCFAimInputSample StaleSample = IOCFAimInputTrait::Execute_ConsumeAimInput(Stale);
	TestFalse(TEXT("2-frame-old sample is inactive"), StaleSample.bActive);
	TestTrue(TEXT("2-frame-old sample reads zero"),
		StaleSample.Delta.Equals(FVector2D::ZeroVector, kTol));
	return true;
}

// ── 3. Consume-once: Evaluate consumes the pending sample and clears it; a second Evaluate without
//       a new push must NOT re-apply the same delta ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotConsumeOnceTest,
	"OCF.Runtime.VehicleShot.AimInputConsumeOnce",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotConsumeOnceTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestVehicleFreeLookShot* Shot = MakeFreeLook(/*bRecenter*/ false);

	Shot->AddAimInput(FVector2D(5.f, 0.f));

	FOCFPipelineState Out;
	TestTrue(TEXT("frame 1 produces"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("frame 1: pan applied once (yaw = 5)"),
		FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 5.f, kTol));

	const FOCFAimInputSample Consumed = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
	TestTrue(TEXT("pending sample cleared when the Pose solver consumed it"),
		Consumed.Delta.Equals(FVector2D::ZeroVector, kTol));
	TestFalse(TEXT("inactive after solver consumption"), Consumed.bActive);

	// No new push: the same delta must not be integrated again (recenter is off, offset persists).
	TestTrue(TEXT("frame 2 produces"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("frame 2: offset unchanged (yaw stays 5, not 10)"),
		FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 5.f, kTol));
	return true;
}

// ── 4. Failed-frame consume-once on the REAL VehicleOrbitPoseSolver: a frame that fails AFTER
//       the solver is invoked (invalid target) forfeits its look input. The solver consumes the sample before
//       the target guard, so the next valid frame — still inside the 1-frame freshness window —
//       does NOT replay the dead frame's delta (the N+1 replay window the old contract forbade). ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotFailedFrameForfeitsInputTest,
	"OCF.Runtime.VehicleShot.AimInputForfeitedOnFailedFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotFailedFrameForfeitsInputTest::RunTest(const FString& /*Parameters*/)
{
	FScopedFrameCounter Guard;
	AddExpectedMessage(TEXT("Self-Eviction"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Host = World->SpawnActor<AActor>();

	// Real orbit solver, recenter OFF → PanTilt only moves if an aim delta is actually integrated.
	UOCFTestVehicleFreeLookShot* Shot = NewObject<UOCFTestVehicleFreeLookShot>();
	UOCFVehicleOrbitPoseSolver* Orbit = NewObject<UOCFVehicleOrbitPoseSolver>(Shot);
	Orbit->bEnableRecentering = false;
	Shot->PoseSolver = Orbit;

	FOCFPipelineState Out;

	// Frame N: push input, but the target is invalid this frame. The solver consumes the pending
	// sample before the target guard fails the pipeline. No offset is integrated.
	Shot->FollowTarget = nullptr;
	Shot->AddAimInput(FVector2D(5.f, 0.f));
	TestFalse(TEXT("frame N: invalid target fails the pipeline"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("frame N: failed frame integrates no offset"), Orbit->PanTilt.IsNearlyZero(kTol));

	// Frame N+1: target restored; the dead frame's delta is one frame old (still fresh by the
	// 1-frame tolerance). Because the failed frame already consumed it, nothing replays — PanTilt holds 0.
	GFrameCounter += 1;
	Shot->FollowTarget = Host;
	TestTrue(TEXT("frame N+1: valid target produces"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("frame N+1: forfeited input does NOT replay (PanTilt still zero)"),
		Orbit->PanTilt.IsNearlyZero(kTol));
	return true;
}

// ── 5. Recenter gating end-to-end through the trait: an active frame holds the offset,
//       the first idle frame (wait elapsed) recenters it ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotRecenterGatingTest,
	"OCF.Runtime.VehicleShot.AimInputRecenterGating",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotRecenterGatingTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestVehicleFreeLookShot* Shot = MakeFreeLook(/*bRecenter*/ true, /*RecenterWait*/ 0.f);

	FOCFPipelineState Out;

	// Active frame: push gates recentering off, offset applies.
	Shot->AddAimInput(FVector2D(30.f, 0.f));
	TestTrue(TEXT("active frame produces"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("active frame holds the offset (yaw = 30)"),
		FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 30.f, kTol));

	// Idle frame: no pending sample → inactive → wait (0s) elapsed → snap recenter to the anchor.
	TestTrue(TEXT("idle frame produces"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("idle frame recenters (yaw = 0)"),
		FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 0.f, kTol));
	return true;
}

// (The intended-default-assembly validation test moved to OCFEditorTests/OCFShotAssemblyValidationTests.cpp:
// GatherShotIssues lives in OCFEditor, which this runtime module must not link.)

#endif // WITH_DEV_AUTOMATION_TESTS

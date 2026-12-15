// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFCameraClaim.h"
#include "Core/OCFTypes.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Quality-selected expression (evaluate-then-select, "clear shot" style): a Claim probes every
// candidate angle speculatively, scores the probe outputs, and picks one — WITHOUT polluting loser state
// (transactional evaluation discipline) and WITHOUT touching Manager ordering. Hysteresis (IncumbentBonus)
// is the explicit warm/stale tie-break.
// ─────────────────────────────────────────────────────────────

namespace OCFQualitySelectionTestUtil
{
	constexpr float kDT = 1.f / 60.f;

	static UOCFTestShot* MakeDriftMember(UObject* Outer, UOCFTestDriftPoseSolver*& OutDrift)
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>(Outer);
		OutDrift = NewObject<UOCFTestDriftPoseSolver>(Shot);
		Shot->PoseSolver = OutDrift;
		return Shot;
	}

	static UOCFTestShot* MakeFixedMember(UObject* Outer, const FVector& Pos)
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>(Outer);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedPosition = Pos;
		Shot->PoseSolver = Pose;
		return Shot;
	}
}

// ── ① Occlusion-driven pick, loser zero-pollution, and the switch declaring Cut ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFQualitySelectionOcclusionTest,
	"OCF.Runtime.QualitySelection.PicksVisibleAngleWithZeroLoserPollution",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFQualitySelectionOcclusionTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFQualitySelectionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Subject = World->SpawnActor<AActor>();
	AActor* Anchor0 = World->SpawnActor<AActor>();
	AActor* Anchor1 = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("subject spawned"), Subject)) return false;

	UOCFTestBestWatchClaimProxy* Claim = NewObject<UOCFTestBestWatchClaimProxy>(World);
	UOCFTestDriftPoseSolver* Drift0 = nullptr;
	UOCFTestDriftPoseSolver* Drift1 = nullptr;
	Claim->AngleAnchors = { Anchor0, Anchor1 };
	Claim->PrefabAngles = { MakeDriftMember(Claim, Drift0), MakeDriftMember(Claim, Drift1) };
	Claim->WatchedSubject = Subject;
	Claim->DistanceWeight = 0.f;            // isolate the occlusion term
	Claim->OccludedAngleIndices = { 0 };    // angle 0 cannot see the subject

	// Frame 1: probes roll back (losers pristine), the visible angle wins, real eval advances it ONCE.
	const FOCFClaimEvalResult R1 = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("frame 1 produced"), R1.bProduced);
	TestTrue(TEXT("the visible angle was picked"),
		R1.PrincipalShotRef.Get() == Claim->TestGetAngleInstance(1));
	TestEqual(TEXT("loser probe fully rolled back — zero state pollution"), Drift0->FramesSinceReset, 0);
	TestEqual(TEXT("winner advanced exactly once (its probe rolled back; the real eval kept)"),
		Drift1->FramesSinceReset, 1);

	// Frame 2: steady — incumbent retained, Continuous, loser still pristine.
	const FOCFClaimEvalResult R2 = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("steady frame is Continuous"), (int32)R2.Continuity, (int32)EOCFOutputContinuity::Continuous);
	TestEqual(TEXT("loser still pristine after repeated probing"), Drift0->FramesSinceReset, 0);
	TestEqual(TEXT("winner keeps advancing once per frame"), Drift1->FramesSinceReset, 2);

	// Flip visibility: the pick switches (hard cut by default) and declares Cut via the boundary.
	Claim->OccludedAngleIndices = { 1 };
	const FOCFClaimEvalResult R3 = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("pick switched to the newly visible angle"),
		R3.PrincipalShotRef.Get() == Claim->TestGetAngleInstance(0));
	TestEqual(TEXT("quality-driven hard switch declares Cut"), (int32)R3.Continuity, (int32)EOCFOutputContinuity::Cut);
	TestEqual(TEXT("incoming angle up-promoted from reset"), Drift0->FramesSinceReset, 1);
	TestEqual(TEXT("outgoing angle frozen after leaving the contribution set"), Drift1->FramesSinceReset, 2);
	return true;
}

// ── ② Hysteresis: the incumbent holds against a small challenger advantage and yields to a large one ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFQualitySelectionHysteresisTest,
	"OCF.Runtime.QualitySelection.IncumbentHysteresis",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFQualitySelectionHysteresisTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFQualitySelectionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Subject = World->SpawnActor<AActor>();   // at origin
	AActor* Anchor0 = World->SpawnActor<AActor>();
	AActor* Anchor1 = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("subject spawned"), Subject)) return false;

	UOCFTestBestWatchClaimProxy* Claim = NewObject<UOCFTestBestWatchClaimProxy>(World);
	Claim->AngleAnchors = { Anchor0, Anchor1 };
	// Angle 0 sits at the preferred distance (fit penalty 0); angle 1 slightly off (penalty 0.1).
	UOCFTestShot* M0 = MakeFixedMember(Claim, FVector(500, 0, 0));
	UOCFTestShot* M1 = MakeFixedMember(Claim, FVector(550, 0, 0));
	Claim->PrefabAngles = { M0, M1 };
	Claim->WatchedSubject = Subject;
	Claim->PreferredDistance = 500.f;
	Claim->DistanceWeight = 1.f;
	Claim->IncumbentBonus = 0.25f;

	// Make the slightly-worse angle 1 the incumbent by occluding angle 0 for one frame.
	Claim->OccludedAngleIndices = { 0 };
	Claim->TestEvaluate(kDT);
	Claim->OccludedAngleIndices.Reset();

	// Challenger advantage (0.1) < IncumbentBonus (0.25): the incumbent holds — no churn.
	const FOCFClaimEvalResult RHold = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("incumbent holds against a sub-margin challenger"), RHold.PrincipalShotRef.Get() == M1);
	TestEqual(TEXT("no switch — Continuous"), (int32)RHold.Continuity, (int32)EOCFOutputContinuity::Continuous);

	// Push the incumbent's misfit past the bonus (penalty 0.8 > 0.25): the challenger takes over.
	Cast<UOCFTestPoseSolver>(M1->PoseSolver)->FixedPosition = FVector(900, 0, 0);
	const FOCFClaimEvalResult RYield = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("incumbent yields once beaten past the margin"), RYield.PrincipalShotRef.Get() == M0);
	TestEqual(TEXT("the takeover is a declared Cut"), (int32)RYield.Continuity, (int32)EOCFOutputContinuity::Cut);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

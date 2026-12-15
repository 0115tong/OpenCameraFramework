// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFCameraClaim.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Multi-member orchestration. A Claim drives N member Shots, collapses to one boundary result,
// and:
//   • reports the contribution set (= kept-state set): only the active member is evaluated and kept;
//     the inactive member is never evaluated, so its short-state stays clean;
//   • exposes the principal member as a diagnostic only;
//   • declares Cut on a hard member switch via the producer Continuity: an intra-Claim member change is a
//     producer-declared discontinuity, not a Manager member-identity diff.
// ─────────────────────────────────────────────────────────────

namespace OCFMultiMemberClaimTestUtil
{
	constexpr float kDT = 1.f / 60.f;

	static UOCFTestShot* MakeCommitMember(UObject* Outer, UOCFTestCommitPoseSolver*& OutSolver)
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>(Outer);
		OutSolver = NewObject<UOCFTestCommitPoseSolver>(Shot);
		Shot->PoseSolver = OutSolver;
		return Shot;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFMultiMemberContributionAndSwitchTest,
	"OCF.Runtime.MultiMember.ContributionCommitAndSwitchCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFMultiMemberContributionAndSwitchTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFMultiMemberClaimTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	UOCFTestCommitPoseSolver* Pose0 = nullptr;
	UOCFTestCommitPoseSolver* Pose1 = nullptr;
	UOCFTestShot* M0 = MakeCommitMember(Claim, Pose0);
	UOCFTestShot* M1 = MakeCommitMember(Claim, Pose1);
	Claim->Members = { M0, M1 };
	Claim->SelectedIndex = 0;

	// Frame 1: member 0 active. First production declares Cut. Only member 0 contributes and keeps state.
	const FOCFClaimEvalResult R1 = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("frame 1 produced"), R1.bProduced);
	TestTrue(TEXT("principal is member 0"), R1.PrincipalShotRef.Get() == M0);
	TestEqual(TEXT("exactly one contributor"), R1.ContributingExpressions.Num(), 1);
	TestTrue(TEXT("contributor is member 0"), R1.ContributingExpressions[0].ShotRef.Get() == M0);
	TestEqual(TEXT("first frame declares Cut"), (int32)R1.Continuity, (int32)EOCFOutputContinuity::Cut);
	TestEqual(TEXT("member 0 state kept"), Pose0->Accum, 10.f);
	TestEqual(TEXT("member 1 never evaluated -> clean"), Pose1->Accum, 0.f);

	// Frame 2: still member 0 — steady, Continuous. Member 1 still untouched.
	const FOCFClaimEvalResult R2 = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("steady frame is Continuous"), (int32)R2.Continuity, (int32)EOCFOutputContinuity::Continuous);
	TestEqual(TEXT("member 0 state kept again"), Pose0->Accum, 20.f);
	TestEqual(TEXT("member 1 still clean (kept set = contribution set)"), Pose1->Accum, 0.f);

	// Frame 3: switch to member 1 — a hard member switch declares Cut via the boundary (no Manager diff).
	Claim->SelectedIndex = 1;
	const FOCFClaimEvalResult R3 = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("principal now member 1"), R3.PrincipalShotRef.Get() == M1);
	TestTrue(TEXT("contributor now member 1"), R3.ContributingExpressions[0].ShotRef.Get() == M1);
	TestEqual(TEXT("member switch declares Cut"), (int32)R3.Continuity, (int32)EOCFOutputContinuity::Cut);
	TestEqual(TEXT("incoming member 1 up-promoted (reset) then kept -> 10"), Pose1->Accum, 10.f);
	TestEqual(TEXT("outgoing member 0 frozen after leaving the contribution set"), Pose0->Accum, 20.f);

	// Frame 4: settled on member 1 — Continuous again.
	const FOCFClaimEvalResult R4 = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("settled frame is Continuous"), (int32)R4.Continuity, (int32)EOCFOutputContinuity::Continuous);
	TestEqual(TEXT("member 1 advances"), Pose1->Accum, 20.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Claims/OCFThirdPersonClaim.h"
#include "Director/OCFDirectorAsset.h"
#include "Director/OCFTransitionPolicyAsset.h"
#include "Shots/OCFThirdPersonShot.h"
#include "OCFSyntheticTags.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Director / TransitionPolicy runtime API: a runtime-spawned Manager can be given (and stripped of)
// its Director and TransitionPolicy at runtime, not only through class defaults.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;
}

// ── ① SetTransitionPolicyAsset at runtime: the next winner switch consults the freshly-set rules ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRuntimeApiTransitionPolicyTest,
	"OCF.Runtime.RuntimeApi.SetTransitionPolicyTakesEffect",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRuntimeApiTransitionPolicyTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FGameplayTag TagA = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.RuntimeApi.A"));
	const FGameplayTag TagB = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.RuntimeApi.B"));

	UOCFTestSingleMemberClaim* A = Fix.MakeFixedClaim(FVector(100, 0, 0), 100);
	A->ClaimIdentityTag = TagA;
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(900, 0, 0), 50);
	B->ClaimIdentityTag = TagB;
	B->BlendPolicy.BlendDuration = 1.f;   // the fallback the policy must override

	Fix.Tick(kDT);   // A wins

	// Runtime-authored policy: A→B is a HARD CUT (the claim's own fallback would blend 1s).
	UOCFTransitionPolicyAsset* Policy = NewObject<UOCFTransitionPolicyAsset>();
	FOCFTransitionRule Rule;
	Rule.FromTag = TagA;
	Rule.ToTag = TagB;
	Rule.bHardCut = true;
	Policy->Rules = { Rule };
	Fix.Manager->SetTransitionPolicyAsset(Policy);
	TestEqual(TEXT("getter reflects the runtime-set policy"),
		Fix.Manager->GetTransitionPolicyAsset(), Policy);

	B->Priority = 200;
	Fix.Tick(kDT);
	TestTrue(TEXT("the runtime-set rule decided the transition (hard cut, not the 1s fallback blend)"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestFalse(TEXT("no blend session under the hard-cut rule"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("camera snapped to the destination"),
		Fix.Manager->GetCameraLocation().Equals(FVector(900, 0, 0), kTol));
	return true;
}

// ── ② SetActiveDirector at runtime isolates; clearing it lifts Director suspensions
//       unconditionally (no director = no isolation concept to re-ask about) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRuntimeApiDirectorTest,
	"OCF.Runtime.RuntimeApi.SetAndClearDirector",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRuntimeApiDirectorTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// K1: mode-agnostic fallback. K2: requires a mode no director will activate, prefers Suspend.
	// Both use hard-cut fallbacks so each handover is same-frame assertable (the default would run a
	// smooth FromFrozen blend and the camera would still sit on the frozen pose on the switch frame).
	UOCFTestSingleMemberClaim* K1 = Fix.MakeFixedClaim(FVector(100, 0, 0), 50);
	K1->BlendPolicy.bHardCut = true;
	UOCFTestSingleMemberClaim* K2 = Fix.MakeFixedClaim(FVector(300, 0, 0), 100);
	K2->BlendPolicy.bHardCut = true;
	K2->RequiredDirectorModeTag = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.RuntimeApi.Mode"));

	Fix.Tick(kDT);
	TestTrue(TEXT("no director: the mode-restricted claim wins on priority"),
		Fix.Manager->GetCameraLocation().Equals(FVector(300, 0, 0), kTol));

	// Runtime-set director whose active set does NOT include K2's mode → K2 suspends, K1 takes over.
	UOCFDirectorAsset* Director = NewObject<UOCFDirectorAsset>();
	Fix.Manager->SetActiveDirector(Director);
	TestEqual(TEXT("getter reflects the runtime-set director"),
		Fix.Manager->GetActiveDirector(), Director);
	Fix.Tick(kDT);
	TestEqual(TEXT("the mode-restricted claim suspended under the director"),
		K2->CandidateStatus, EOCFCandidateStatus::Standby);
	TestTrue(TEXT("the mode-agnostic claim owns the camera"),
		Fix.Manager->GetCameraLocation().Equals(FVector(100, 0, 0), kTol));

	// Clearing the director lifts the suspension unconditionally.
	Fix.Manager->SetActiveDirector(nullptr);
	TestEqual(TEXT("suspension lifted at the setter (no stranded Suspended state)"),
		K2->CandidateStatus, EOCFCandidateStatus::Candidate);
	Fix.Tick(kDT);
	TestTrue(TEXT("the restored claim wins again"),
		Fix.Manager->GetCameraLocation().Equals(FVector(300, 0, 0), kTol));
	return true;
}

// ── ③ Transition rule provenance: ActiveBlendSession records exact matched rule index/tier vs BlendPolicy fallback ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFTransitionRuleProvenanceTest,
	"OCF.Runtime.RuntimeApi.TransitionRuleProvenance",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFTransitionRuleProvenanceTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FGameplayTag TagA = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Prov.A"));
	const FGameplayTag TagB = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Prov.B"));
	const FGameplayTag TagC = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Prov.C"));

	UOCFTestSingleMemberClaim* A = Fix.MakeFixedClaim(FVector(100, 0, 0), 100);
	A->ClaimIdentityTag = TagA;
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(500, 0, 0), 120);
	B->ClaimIdentityTag = TagB;
	B->StandDown(TEXT("HoldB"));
	UOCFTestSingleMemberClaim* C = Fix.MakeFixedClaim(FVector(900, 0, 0), 140);
	C->ClaimIdentityTag = TagC;
	C->BlendPolicy.BlendDuration = 0.75f;
	C->StandDown(TEXT("HoldC"));

	UOCFTransitionPolicyAsset* Policy = NewObject<UOCFTransitionPolicyAsset>();
	FOCFTransitionRule Dummy;
	Dummy.FromTag = TagB;
	Dummy.ToTag = TagA;
	Dummy.BlendDuration = 0.4f;
	FOCFTransitionRule ExactAB;
	ExactAB.FromTag = TagA;
	ExactAB.ToTag = TagB;
	ExactAB.BlendDuration = 0.5f;
	Policy->Rules = { Dummy, ExactAB };
	Fix.Manager->SetTransitionPolicyAsset(Policy);

	Fix.Tick(kDT);   // A wins initially

	B->Engage(TEXT("HoldB"));
	Fix.Tick(kDT);   // A -> B matches Rules[1] Exact
	TestTrue(TEXT("blend session active for A->B"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("provenance names Rules[1] Exact"),
		Fix.Manager->ReadActiveBlendSession().RuleProvenance.Contains(TEXT("TransitionPolicy.Rules[1](Exact:")));

	C->Engage(TEXT("HoldC"));
	Fix.Tick(kDT);   // -> C has no matching rule in Policy -> falls back to C's BlendPolicy
	TestTrue(TEXT("blend session active for ->C"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("provenance names Claim BlendPolicy fallback"),
		Fix.Manager->ReadActiveBlendSession().RuleProvenance.Contains(TEXT("BlendPolicy(no-policy-match)")));
	return true;
}

// ── ④ DiagnoseClaim: reports the exact first blocking gate across every participation & arbitration threshold ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFDiagnoseClaimGatesTest,
	"OCF.Runtime.RuntimeApi.DiagnoseClaimAllGates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFDiagnoseClaimGatesTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	FString Reason;

	// Null Claim
	TestEqual(TEXT("null claim -> InvalidClaim"),
		Fix.Manager->DiagnoseClaim(nullptr, Reason), EOCFClaimBlockReason::InvalidClaim);

	// Unregistered Claim
	AActor* UnregHost = Fix.World->SpawnActor<AActor>();
	UOCFTestSingleMemberClaim* Unreg = NewObject<UOCFTestSingleMemberClaim>(UnregHost);
	Unreg->bAutoRegisterOnBeginPlay = false;
	Unreg->RegisterComponent();
	TestEqual(TEXT("unregistered -> NotRegistered"),
		Fix.Manager->DiagnoseClaim(Unreg, Reason), EOCFClaimBlockReason::NotRegistered);

	// Winner Claim (prio 100) + Lower-priority Claim (prio 50) + Tied-priority earlier Claim
	UOCFTestSingleMemberClaim* EarlyTie = Fix.MakeFixedClaim(FVector(10, 0, 0), 100);
	UOCFTestSingleMemberClaim* Winner = Fix.MakeFixedClaim(FVector(20, 0, 0), 100);   // registered after EarlyTie -> higher ActivationOrder
	UOCFTestSingleMemberClaim* Lower = Fix.MakeFixedClaim(FVector(30, 0, 0), 50);

	// Unpossessed Pawn Claim (NotLocallyPossessed)
	APawn* ParkedPawn = Fix.World->SpawnActor<AOCFTestPawn>(FVector(200, 0, 0), FRotator::ZeroRotator);
	UOCFThirdPersonClaim* Parked = NewObject<UOCFThirdPersonClaim>(ParkedPawn);
	Parked->MemberShotClass = UOCFThirdPersonShot::StaticClass();
	Parked->RegisterComponent();

	// Stood-down by gameplay reason
	UOCFTestSingleMemberClaim* Stood = Fix.MakeFixedClaim(FVector(40, 0, 0), 200);
	Stood->StandDown(TEXT("MenuOpen"));

	// Missing gameplay data (ThirdPersonClaim on possessed pawn with null MemberShotClass)
	UOCFThirdPersonClaim* NoData = NewObject<UOCFThirdPersonClaim>(Fix.Pawn);
	NoData->Priority = 200;
	NoData->MemberShotClass = nullptr;
	NoData->RegisterComponent();

	// Engaged Claim whose Shot evaluation fails (PoseSolver returns false) -> NoProposalProduced
	UOCFTestSingleMemberClaim* FailingShotClaim = Fix.MakeFixedClaim(FVector(50, 0, 0), 200);
	CastChecked<UOCFTestPoseSolver>(FailingShotClaim->GetMemberShotInstance()->PoseSolver)->bSelfEvict = true;

	Fix.Tick(kDT);

	TestEqual(TEXT("winner -> None"), Fix.Manager->DiagnoseClaim(Winner, Reason), EOCFClaimBlockReason::None);
	TestEqual(TEXT("winner explanation is WINNER"), Reason, FString(TEXT("WINNER")));
	TestEqual(TEXT("lower priority -> LowerPriority"),
		Fix.Manager->DiagnoseClaim(Lower, Reason), EOCFClaimBlockReason::LowerPriority);
	TestEqual(TEXT("tied priority lower order -> TieBreakActivationOrder"),
		Fix.Manager->DiagnoseClaim(EarlyTie, Reason), EOCFClaimBlockReason::TieBreakActivationOrder);
	TestEqual(TEXT("parked pawn -> NotLocallyPossessed"),
		Fix.Manager->DiagnoseClaim(Parked, Reason), EOCFClaimBlockReason::NotLocallyPossessed);
	TestEqual(TEXT("stood down -> StoodDownByGameplay"),
		Fix.Manager->DiagnoseClaim(Stood, Reason), EOCFClaimBlockReason::StoodDownByGameplay);
	TestTrue(TEXT("stood down explanation names MenuOpen"), Reason.Contains(TEXT("MenuOpen")));
	TestEqual(TEXT("missing MemberShotClass -> MissingGameplayData"),
		Fix.Manager->DiagnoseClaim(NoData, Reason), EOCFClaimBlockReason::MissingGameplayData);
	TestEqual(TEXT("failing shot solver -> NoProposalProduced"),
		Fix.Manager->DiagnoseClaim(FailingShotClaim, Reason), EOCFClaimBlockReason::NoProposalProduced);

	// Director isolation
	Winner->RequiredDirectorModeTag = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Diag.Gameplay"));
	UOCFDirectorAsset* Dir = NewObject<UOCFDirectorAsset>();
	Dir->DirectorModeTag = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Diag.Broadcast"));
	Fix.Manager->SetActiveDirector(Dir);
	Fix.Tick(kDT);
	TestEqual(TEXT("excluded by director -> DirectorIsolated"),
		Fix.Manager->DiagnoseClaim(Winner, Reason), EOCFClaimBlockReason::DirectorIsolated);

	// External takeover
	FOCFExternalTakeoverHandle H = Fix.Manager->AcquireExternalTakeover(TEXT("PhotoMode"));
	Fix.Tick(kDT);
	TestEqual(TEXT("active takeover -> ExternalTakeover"),
		Fix.Manager->DiagnoseClaim(EarlyTie, Reason), EOCFClaimBlockReason::ExternalTakeover);
	TestTrue(TEXT("takeover explanation names PhotoMode"), Reason.Contains(TEXT("PhotoMode")));
	Fix.Manager->ReleaseExternalTakeover(H);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

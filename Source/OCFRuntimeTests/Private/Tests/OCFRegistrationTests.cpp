// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Registration semantics: per-Manager pending-removal bookkeeping and the SINGLE-RESIDENCY
// contract — a same-frame Unregister→Register cancels cleanly, a second same-world
// Manager's registration is rejected while the Claim is resident, an already-pending removal hands
// residency over atomically, and self-eviction releases residency so the Claim can re-home.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;
}

// ── ① Same-frame Unregister→Register: the Claim never leaves — no drop, no re-entry side effects ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationSameFrameCancelTest,
	"OCF.Runtime.Registration.SameFrameUnregisterRegisterKeepsClaim",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationSameFrameCancelTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	Claim->ActivationOrder = 42;
	Fix.Tick(kDT);   // Claim wins

	// Gameplay churn inside one frame: unregister then immediately re-register.
	Fix.Manager->UnregisterClaim(Claim);
	Fix.Manager->RegisterClaim(Claim);

	Fix.Tick(kDT);
	TestEqual(TEXT("the Claim is still a Candidate (no silent drop one frame later)"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	TestTrue(TEXT("still the live winner"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);
	TestTrue(TEXT("camera stayed on the Claim's solve"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	TestFalse(TEXT("cancelling is not a re-entry: no cut, continuity unbroken"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("idempotent re-register did not restamp the activation identity"),
		Claim->ActivationOrder, (int64)42);

	Fix.Tick(kDT);
	TestEqual(TEXT("still resident a frame later"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	return true;
}

// ── ② Plain Unregister still removes at the next arbitration (the baseline the cancel must not break) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationUnregisterRemovesTest,
	"OCF.Runtime.Registration.UnregisterRemovesNextArbitration",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationUnregisterRemovesTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	Fix.Tick(kDT);

	Fix.Manager->UnregisterClaim(Claim);
	Fix.Tick(kDT);
	TestEqual(TEXT("removed claim is Disabled"), Claim->CandidateStatus, EOCFCandidateStatus::Disabled);
	TestEqual(TEXT("winner departure froze the endpoint"),
		Fix.Manager->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::FrozenSnapshot);
	TestTrue(TEXT("camera holds the frozen output"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ③ Single-residency gate: registering a RESIDENT Claim with a second same-world
//       Manager is rejected outright — identity untouched, the first Manager unaffected ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationSingleResidencyGateTest,
	"OCF.Runtime.Registration.SecondManagerRegistrationRejected",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationSingleResidencyGateTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("RegisterClaim rejected"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	Fix.Tick(kDT);   // resident + winning in the engine-driven Manager (M1)
	const int64 StampedOrder = Claim->ActivationOrder;

	AOCFManagerTestProxy* M2 = Fix.World->SpawnActor<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("second manager"), M2)) return false;

	M2->RegisterClaim(Claim);   // gate: resident in M1 → rejected
	M2->RunArbitrationForTest(kDT);
	TestTrue(TEXT("M2 did not adopt the resident claim"),
		M2->ReadLastActiveEndpoint().ClaimRef.Get() != Claim);
	TestEqual(TEXT("the rejected registration did not restamp the activation identity"),
		Claim->ActivationOrder, StampedOrder);
	TestEqual(TEXT("still M1's candidate"), Claim->CandidateStatus, EOCFCandidateStatus::Candidate);

	Fix.Tick(kDT);
	TestTrue(TEXT("M1 is unaffected — still the live winner there"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);
	TestTrue(TEXT("M1 camera stays on the Claim's solve"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ③b Atomic handover: Unregister requested at M1, then a registration at M2 — M1's removal completes
//       INSIDE RegisterClaim (frozen endpoint, no dual-resident frame) and M2 adopts the Claim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationHandoverTest,
	"OCF.Runtime.Registration.UnregisterThenRegisterElsewhereHandsOver",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationHandoverTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	Fix.Tick(kDT);   // resident + winning in M1

	AOCFManagerTestProxy* M2 = Fix.World->SpawnActor<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("second manager"), M2)) return false;

	Fix.Manager->UnregisterClaim(Claim);   // removal requested, not yet processed
	M2->RegisterClaim(Claim);              // handover: completes M1's removal atomically, then adopts

	TestEqual(TEXT("M1's removal completed at the handover (endpoint froze immediately)"),
		Fix.Manager->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::FrozenSnapshot);
	TestEqual(TEXT("M2 stamped a fresh candidate identity"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);

	M2->RunArbitrationForTest(kDT);
	TestTrue(TEXT("M2 adopted the claim"),
		M2->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);

	Fix.Tick(kDT);
	TestTrue(TEXT("M1 holds the frozen output after its own arbitration"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ④ Self-evict → removal → fresh re-registration recovers smoothly: the FromFrozen transition
//       blends off the frozen snapshot, and the destination's re-entry Cut is weight-gated at
//       alpha 0 — recovery is seamless, never a renderer cut ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationEvictReRegisterTest,
	"OCF.Runtime.Registration.SelfEvictReRegisterRecoversSmoothly",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationEvictReRegisterTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	Fix.Tick(kDT);

	Claim->SelfEvict();
	Fix.Tick(kDT);
	TestEqual(TEXT("evicted claim is Disabled"), Claim->CandidateStatus, EOCFCandidateStatus::Disabled);
	TestEqual(TEXT("eviction froze the endpoint"),
		Fix.Manager->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::FrozenSnapshot);

	// Fresh registration is the ONLY thing that resets the eviction mark.
	Fix.Manager->RegisterClaim(Claim);
	Fix.Tick(kDT);
	TestEqual(TEXT("re-registered claim is a Candidate again"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	TestTrue(TEXT("re-elected after re-registration"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);
	TestTrue(TEXT("recovery runs as a FromFrozen blend session"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	TestFalse(TEXT("the re-entry Cut is weight-gated at alpha 0 — no renderer cut"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("camera seamless on the Claim (frozen source == destination pose)"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ⑤ Residency lifecycle across eviction: while resident the gate rejects other Managers; the
//       processed eviction RELEASES residency, so a fresh registration elsewhere re-homes the Claim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFRegistrationEvictReleasesResidencyTest,
	"OCF.Runtime.Registration.SelfEvictReleasesResidencyForRehoming",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFRegistrationEvictReleasesResidencyTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("RegisterClaim rejected"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// Two white-box Managers so processing order is explicit.
	AOCFManagerTestProxy* M2 = Fix.World->SpawnActor<AOCFManagerTestProxy>();
	AOCFManagerTestProxy* M3 = Fix.World->SpawnActor<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("M2"), M2) || !TestNotNull(TEXT("M3"), M3)) return false;

	UOCFTestShot* Member = NewObject<UOCFTestShot>(Fix.World);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = FVector(300, 0, 0);
	Member->PoseSolver = Pose;
	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
	Claim->SetMemberInstance(Member);
	M2->RegisterClaim(Claim);
	Claim->Priority = 100;

	M2->RunArbitrationForTest(kDT);
	TestTrue(TEXT("winner in M2"), M2->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);

	// While resident in M2, the gate holds.
	M3->RegisterClaim(Claim);
	M3->RunArbitrationForTest(kDT);
	TestTrue(TEXT("M3 rejected while the claim is resident in M2"),
		M3->ReadLastActiveEndpoint().ClaimRef.Get() != Claim);

	// Eviction is processed by the resident Manager and releases residency.
	Claim->SelfEvict();
	M2->RunArbitrationForTest(kDT);
	TestEqual(TEXT("M2 froze its endpoint on eviction"),
		M2->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::FrozenSnapshot);
	TestEqual(TEXT("evicted claim is Disabled"), Claim->CandidateStatus, EOCFCandidateStatus::Disabled);

	// A fresh registration elsewhere now succeeds — and it resets the eviction mark (re-entry).
	M3->RegisterClaim(Claim);
	TestEqual(TEXT("re-homed claim is a Candidate again"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	M3->RunArbitrationForTest(kDT);
	TestTrue(TEXT("M3 adopted the freed claim"),
		M3->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Lifecycle contract: possession is DECOUPLED from Claim residency (the framework
// notifies, never evicts), a stale registration re-arms on component re-registration (the seamless-
// travel carry shape), and the null-view-target produce semantics are an explicit contract.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;
}

// ── ① Possession hook: the owner pawn's controller changes are forwarded to the Claim, and the
//       Claim's residency is untouched in both directions ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFLifecyclePossessionHookTest,
	"OCF.Runtime.Lifecycle.PossessionHookNotifiesWithoutEvicting",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFLifecyclePossessionHookTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// Pawn host carrying a recording Claim.
	APawn* HostPawn = Fix.World->SpawnActor<AOCFTestPawn>(FVector(0, 0, 0), FRotator::ZeroRotator);
	UOCFTestShot* Member = NewObject<UOCFTestShot>(HostPawn);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = FVector(300, 0, 0);
	Member->PoseSolver = Pose;

	UOCFTestPossessionRecordingClaim* Claim = NewObject<UOCFTestPossessionRecordingClaim>(HostPawn);
	Claim->SetMemberInstance(Member);
	Claim->RegisterComponent();          // BeginPlay binds the possession hook
	Fix.Manager->RegisterClaim(Claim);
	Claim->Priority = 100;
	Fix.Tick(kDT);
	TestEqual(TEXT("no possession change yet"), Claim->ChangeCount, 0);

	// Possess the host pawn: old=none, new=PC.
	APawn* OriginalPawn = Fix.Pawn;
	Fix.PC->Possess(HostPawn);
	Fix.Tick(kDT);
	TestEqual(TEXT("hook fired on possess"), Claim->ChangeCount, 1);
	TestTrue(TEXT("possess reports the new controller"), Claim->LastNew.Get() == Fix.PC);
	TestEqual(TEXT("residency untouched by possession"), Claim->CandidateStatus, EOCFCandidateStatus::Candidate);

	// Possess back the original pawn: the host pawn is RELEASED — old=PC, new=none.
	Fix.PC->Possess(OriginalPawn);
	Fix.Tick(kDT);
	TestEqual(TEXT("hook fired on release"), Claim->ChangeCount, 2);
	TestTrue(TEXT("release reports the old controller"), Claim->LastOld.Get() == Fix.PC);
	TestFalse(TEXT("release reports no new controller"), Claim->LastNew.IsValid());
	TestEqual(TEXT("released pawn's Claim still resident (decoupled contract)"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	TestTrue(TEXT("and still the producing winner"),
		Fix.Manager->GetCameraLocation().Equals(FVector(300, 0, 0), kTol));
	return true;
}

// ── ② Stale-registration re-arm (the seamless-travel carry shape): a component re-registration
//       with begun play and a dead RegisteredManager restarts the bounded retry ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFLifecycleTravelReArmTest,
	"OCF.Runtime.Lifecycle.ReRegistrationReArmsAfterManagerLoss",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFLifecycleTravelReArmTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// A second manager that will die — the stand-in for the OLD world's manager.
	AOCFManagerTestProxy* DyingManager = Fix.World->SpawnActor<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("dying manager"), DyingManager)) return false;

	AActor* Host = Fix.World->SpawnActor<AActor>();
	UOCFTestShot* Member = NewObject<UOCFTestShot>(Host);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = FVector(700, 0, 0);
	Member->PoseSolver = Pose;

	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Host);
	Claim->SetMemberInstance(Member);
	Claim->bAutoRegisterOnBeginPlay = false;   // keep BeginPlay from grabbing the live manager
	Claim->RegisterComponent();
	Claim->RegisterWithManager(DyingManager);  // registration now points at the doomed manager
	Claim->Priority = 100;

	DyingManager->Destroy();                   // ...which dies (the travel-carry aftermath)
	Claim->bAutoRegisterOnBeginPlay = true;    // the claim is framework-managed from here on

	// The carry shape: UnregisterComponent never fires EndPlay, so re-registration happens with
	// bHasBegunPlay still true — exactly what a seamless travel does to a carried component.
	Claim->UnregisterComponent();
	Claim->RegisterComponent();

	Fix.Tick(kDT);
	TestEqual(TEXT("re-arm resolved the live manager and re-registered"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	TestTrue(TEXT("the re-registered claim is producing through the live manager"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == Claim);
	TestTrue(TEXT("camera carries its solve"),
		Fix.Manager->GetCameraLocation().Equals(FVector(700, 0, 0), kTol));
	return true;
}

// ── ③ ShouldOCFProduceForTarget contract: null = engine has no opinion → OCF produces; own
//       PC/pawn = produce; anything else = yield ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFLifecycleProduceTargetContractTest,
	"OCF.Runtime.Lifecycle.ProduceForTargetContract",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFLifecycleProduceTargetContractTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	TestTrue(TEXT("null target: the engine expresses no opinion — OCF stays the producer"),
		Fix.Manager->CallShouldProduceForTarget(nullptr));
	TestTrue(TEXT("own player controller: produce"),
		Fix.Manager->CallShouldProduceForTarget(Fix.PC));
	TestTrue(TEXT("possessed pawn: produce"),
		Fix.Manager->CallShouldProduceForTarget(Fix.Pawn));

	AActor* Foreign = Fix.World->SpawnActor<AActor>();
	TestFalse(TEXT("foreign actor: yield to the engine"),
		Fix.Manager->CallShouldProduceForTarget(Foreign));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

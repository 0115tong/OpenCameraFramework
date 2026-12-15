// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "Extensions/OCFImpulseListenerExtension.h"
#include "Claims/OCFCockpitClaim.h"
#include "Claims/OCFThirdPersonClaim.h"
#include "Claims/OCFVehicleClaim.h"
#include "Shots/OCFCockpitShot.h"
#include "Shots/OCFDollyWatchShot.h"
#include "Shots/OCFFixedViewShot.h"
#include "Shots/OCFMultiTargetShot.h"
#include "Shots/OCFSurveillanceShot.h"
#include "Shots/OCFThirdPersonShot.h"
#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "Shots/OCFWatchShot.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Registration convenience + Claim-level one-shot input:
//   • a RegisterWithManager() that cannot resolve a Manager yet is queued (bounded retry), goes through
//     RegisterClaim once the Manager resolves, is cancelled by UnregisterFromManager, and gives up with a warning;
//   • the leaf-Claim opt-in bStandDownUnlessLocallyPossessed stands the Claim down unless a local player possesses
//     its pawn, never touches residency or Priority, and composes with gameplay's own stand-down reasons;
//   • Claim::AddImpulse travels through the frame-input snapshot to the selected member's Impulse Listener
//     exactly once.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;

	UOCFTestDeferredResolveClaim* MakeDeferredClaim(UWorld* World, const FVector& Position)
	{
		AActor* Host = World->SpawnActor<AActor>();
		UOCFTestShot* Member = NewObject<UOCFTestShot>(Host);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
		Pose->FixedPosition = Position;
		Member->PoseSolver = Pose;

		UOCFTestDeferredResolveClaim* Claim = NewObject<UOCFTestDeferredResolveClaim>(Host);
		Claim->SetMemberInstance(Member);
		Claim->Priority = 100;
		Claim->bAutoRegisterOnBeginPlay = false;   // explicit opt-out: registration is triggered manually below
		Claim->RegisterComponent();
		return Claim;
	}
}

// ── ① Queued registration resolves later, through RegisterClaim, and lands on screen ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFQueuedRegistrationResolvesTest,
	"OCF.Runtime.Registration.QueuedRegistrationResolvesLater",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFQueuedRegistrationResolvesTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(400, -200, 60);
	UOCFTestDeferredResolveClaim* Claim = MakeDeferredClaim(Fix.World, ClaimPos);

	Claim->RegisterWithManager();   // no resolvable Manager → queued, not dropped
	Fix.Tick(kDT);
	Fix.Tick(kDT);
	TestFalse(TEXT("still waiting while no Manager resolves"), Fix.Manager->HasCandidateForTest(Claim));

	Claim->ResolveTo = Fix.Manager;
	Fix.Tick(kDT);
	Fix.Tick(kDT);
	TestTrue(TEXT("queued request registered once the Manager resolved"), Fix.Manager->HasCandidateForTest(Claim));
	TestTrue(TEXT("the late-registered Claim's solve reached the camera"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ② UnregisterFromManager cancels a queued request; an exhausted retry gives up with a warning ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFQueuedRegistrationCancelTest,
	"OCF.Runtime.Registration.QueuedRegistrationCancelAndGiveUp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFQueuedRegistrationCancelTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// Cancel: queue, unregister, then let the Manager become resolvable — nothing may register.
	UOCFTestDeferredResolveClaim* Cancelled = MakeDeferredClaim(Fix.World, FVector(100, 0, 0));
	Cancelled->RegisterWithManager();
	Cancelled->UnregisterFromManager();
	Cancelled->ResolveTo = Fix.Manager;
	for (int32 i = 0; i < 4; ++i) Fix.Tick(kDT);
	TestFalse(TEXT("cancelled request never registers"), Fix.Manager->HasCandidateForTest(Cancelled));

	// Give up: the bounded retry runs out while nothing resolves → one warning, and a Manager appearing
	// afterwards no longer registers the Claim.
	AddExpectedMessage(TEXT("queued registration given up"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UOCFTestDeferredResolveClaim* Abandoned = MakeDeferredClaim(Fix.World, FVector(200, 0, 0));
	Abandoned->RegisterWithManager();
	for (int32 i = 0; i < 15; ++i) Fix.Tick(kDT);
	Abandoned->ResolveTo = Fix.Manager;
	for (int32 i = 0; i < 3; ++i) Fix.Tick(kDT);
	TestFalse(TEXT("a given-up request stays given up"), Fix.Manager->HasCandidateForTest(Abandoned));
	return true;
}

// ── ③ Leaf-Claim possession opt-in: the Claim stands down unless a LOCAL player possesses its pawn (incl. already
//       possessed at BeginPlay). Residency and the authored Priority never move, and gameplay's own stand-down
//       reasons COMPOSE with the Claim's response — neither side can release the other's hold ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPossessionStandDownTest,
	"OCF.Runtime.Registration.LeafClaimStandsDownUnlessLocallyPossessed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPossessionStandDownTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
	APawn* OriginalPawn = Fix.Pawn;

	auto MakeClaim = [&Fix](APawn* Host, bool bOptIn)
	{
		UOCFThirdPersonClaim* Claim = NewObject<UOCFThirdPersonClaim>(Host);
		Claim->Priority = 50;                                   // authored value
		Claim->bStandDownUnlessLocallyPossessed = bOptIn;
		Claim->RegisterComponent();
		Claim->RegisterWithManager(Fix.Manager);                // lifecycle registration, independent of possession
		return Claim;
	};

	UOCFThirdPersonClaim* OnPossessed = MakeClaim(OriginalPawn, true);       // possessed before it began play
	APawn* HostPawn = Fix.World->SpawnActor<AOCFTestPawn>(FVector(1000, 0, 0), FRotator::ZeroRotator);
	UOCFThirdPersonClaim* Parked = MakeClaim(HostPawn, true);
	UOCFThirdPersonClaim* OptedOut = MakeClaim(HostPawn, false);
	Fix.Tick(kDT);
	TestFalse(TEXT("possessed-at-BeginPlay Claim is not stood down"), OnPossessed->IsStoodDown());
	TestTrue(TEXT("unpossessed host's Claim is stood down"), Parked->IsStoodDown());
	TestFalse(TEXT("opt-out Claim is left alone"), OptedOut->IsStoodDown());

	Fix.PC->Possess(HostPawn);
	Fix.Tick(kDT);
	TestFalse(TEXT("possession releases the new pawn's Claim"), Parked->IsStoodDown());
	TestTrue(TEXT("release stands the old pawn's Claim down"), OnPossessed->IsStoodDown());
	TestFalse(TEXT("opt-out Claim ignores possession"), OptedOut->IsStoodDown());

	// Gameplay adds its own reason on top of the Claim's possession response.
	const FName NotAiming(TEXT("NotAiming"));
	Parked->StandDown(NotAiming);
	TestTrue(TEXT("a gameplay reason stands a possessed Claim down"), Parked->IsStoodDown());

	Fix.PC->Possess(OriginalPawn);
	Fix.Tick(kDT);
	Parked->Engage(NotAiming);
	TestTrue(TEXT("releasing the gameplay reason cannot engage a Claim whose pawn is not possessed"), Parked->IsStoodDown());

	Parked->StandDown(NotAiming);
	Fix.PC->Possess(HostPawn);
	Fix.Tick(kDT);
	TestTrue(TEXT("possession cannot release a reason gameplay still holds"), Parked->IsStoodDown());
	Parked->Engage(FName(TEXT("SomeoneElsesReason")));
	TestTrue(TEXT("releasing a reason that is not held does nothing"), Parked->IsStoodDown());
	Parked->Engage(NotAiming);
	TestFalse(TEXT("with every hold released the Claim is no longer stood down"), Parked->IsStoodDown());

	// Neither axis was used to say any of this.
	TestEqual(TEXT("authored Priority untouched (possessed)"), OnPossessed->Priority, 50);
	TestEqual(TEXT("authored Priority untouched (parked)"), Parked->Priority, 50);
	TestTrue(TEXT("original pawn's Claim still resident"), Fix.Manager->HasCandidateForTest(OnPossessed));
	TestTrue(TEXT("released pawn's Claim still resident"), Fix.Manager->HasCandidateForTest(Parked));
	TestTrue(TEXT("opt-out Claim still resident"), Fix.Manager->HasCandidateForTest(OptedOut));
	return true;
}

// ── ④ Claim::AddImpulse → frame-input snapshot → selected member's Impulse Listener, exactly once ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimImpulseInputTest,
	"OCF.Runtime.Registration.ClaimImpulseReachesListenerOnce",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFClaimImpulseInputTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestVehicleClaimProxy* Vehicle = NewObject<UOCFTestVehicleClaimProxy>(World);
	Vehicle->ChaseShotClass = UOCFVehicleChaseShot::StaticClass();
	Vehicle->FreeLookShotClass = UOCFVehicleFreeLookShot::StaticClass();
	UOCFShot* Chase = Vehicle->TestSelect();
	if (!TestNotNull(TEXT("chase instance created"), Chase)) return false;
	UOCFImpulseListenerExtension* Listener = NewObject<UOCFImpulseListenerExtension>(Chase);
	Chase->Extensions.Add(Listener);

	// Two gameplay impulses in one frame accumulate into one snapshot impulse.
	Vehicle->AddImpulse(FVector(0, 0, 10));
	Vehicle->AddImpulse(FVector(5, 0, 0));
	Vehicle->TestCaptureFrameInput();
	Vehicle->TestInject(Chase);
	TestTrue(TEXT("listener received the frame's summed impulse"),
		Listener->AccumulatedImpulse.Equals(FVector(5, 0, 10), KINDA_SMALL_NUMBER));

	// Next frame: no new impulse → the snapshot is cleared, nothing is replayed.
	Vehicle->TestCaptureFrameInput();
	Vehicle->TestInject(Chase);
	TestTrue(TEXT("impulse is one-shot (not replayed next frame)"),
		Listener->AccumulatedImpulse.Equals(FVector(5, 0, 10), KINDA_SMALL_NUMBER));
	return true;
}

// ── ⑤ Out-of-the-box ergonomics: auto-register & Pawn possession defaults are ON, StartStandDownReason isolates
//       named initial holds from bare Engage(), StandDown is an idempotent set, and bare C++ Shots are HideDropdown ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFErgonomicDefaultsAndNamedStartStandDownTest,
	"OCF.Runtime.Registration.ErgonomicDefaultsAndNamedStartStandDown",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFErgonomicDefaultsAndNamedStartStandDownTest::RunTest(const FString& /*Parameters*/)
{
	// 1) Defaults match 95% Pawn onboarding path.
	TestTrue(TEXT("ThirdPersonClaim defaults bAutoRegisterOnBeginPlay = true"),
		GetDefault<UOCFThirdPersonClaim>()->bAutoRegisterOnBeginPlay);
	TestTrue(TEXT("ThirdPersonClaim defaults bStandDownUnlessLocallyPossessed = true"),
		GetDefault<UOCFThirdPersonClaim>()->bStandDownUnlessLocallyPossessed);
	TestTrue(TEXT("VehicleClaim defaults bStandDownUnlessLocallyPossessed = true"),
		GetDefault<UOCFVehicleClaim>()->bStandDownUnlessLocallyPossessed);
	TestTrue(TEXT("CockpitClaim defaults bStandDownUnlessLocallyPossessed = true"),
		GetDefault<UOCFCockpitClaim>()->bStandDownUnlessLocallyPossessed);

	// 2) Bare C++ Shot classes stay concrete (test-instantiable & Blueprintable) while hidden from property dropdowns.
	const UClass* BareShots[] = {
		UOCFThirdPersonShot::StaticClass(),
		UOCFVehicleChaseShot::StaticClass(),
		UOCFVehicleFreeLookShot::StaticClass(),
		UOCFCockpitShot::StaticClass(),
		UOCFWatchShot::StaticClass(),
		UOCFDollyWatchShot::StaticClass(),
		UOCFFixedViewShot::StaticClass(),
		UOCFSurveillanceShot::StaticClass(),
		UOCFMultiTargetShot::StaticClass(),
	};
	for (const UClass* ShotCls : BareShots)
	{
		TestTrue(FString::Printf(TEXT("%s has CLASS_HideDropDown"), *ShotCls->GetName()),
			ShotCls->HasAnyClassFlags(CLASS_HideDropDown));
		TestFalse(FString::Printf(TEXT("%s is not Abstract"), *ShotCls->GetName()),
			ShotCls->HasAnyClassFlags(CLASS_Abstract));
	}

	// 3) Named StartStandDownReason + idempotent set semantics.
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	AActor* Host = Fix.World->SpawnActor<AActor>();
	UOCFTestShot* Member = NewObject<UOCFTestShot>(Host);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = FVector(320, 0, 80);
	Member->PoseSolver = Pose;

	const FName AimReason(TEXT("NotAiming"));
	UOCFTestSingleMemberClaim* AimClaim = NewObject<UOCFTestSingleMemberClaim>(Host);
	AimClaim->SetMemberInstance(Member);
	AimClaim->Priority = 120;
	AimClaim->bStartStoodDown = true;
	AimClaim->StartStandDownReason = AimReason;
	AimClaim->RegisterComponent();   // BeginPlay auto-registers + inserts StartStandDownReason

	Fix.Tick(kDT);
	TestTrue(TEXT("auto-registered on BeginPlay by default"), Fix.Manager->HasCandidateForTest(AimClaim));
	TestTrue(TEXT("starts stood down under named reason"), AimClaim->HasStandDownReason(AimReason));

	// A bare Engage() (NAME_None) from another system must NOT release the named initial hold.
	AimClaim->Engage();
	TestTrue(TEXT("bare Engage() does not release named StartStandDownReason"), AimClaim->IsStoodDown());

	// Idempotent set semantics: calling StandDown(AimReason) again does not stack a second count.
	AimClaim->StandDown(AimReason);
	TestEqual(TEXT("StandDownReasons is a deduplicated set"), AimClaim->GetStandDownReasons().Num(), 1);

	// A single Engage(AimReason) clears it cleanly.
	AimClaim->Engage(AimReason);
	TestFalse(TEXT("Engage(StartStandDownReason) releases the hold"), AimClaim->IsStoodDown());
	Fix.Tick(kDT);
	TestEqual(TEXT("AimClaim is now engaged Candidate"), AimClaim->CandidateStatus, EOCFCandidateStatus::Candidate);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

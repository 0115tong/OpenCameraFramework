// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Chaos injection: hostile mid-blend events — actor destruction, forced garbage
// collection, possession swaps, time dilation — against the destruction semantics, beyond the polite
// SelfEvict path. Every scenario must survive, recover continuously (meter-verified),
// and never produce an undeclared discontinuity.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;

	// Claim as a real component on a host actor (the production carrier), member owned by the claim —
	// destroying the host takes the whole expression graph with it, exactly like production.
	UOCFTestSingleMemberClaim* MakeComponentClaim(
		FOCFGameWorldFixture& Fix, AActor* Host, const FVector& Position, int32 Priority)
	{
		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Host);
		UOCFTestShot* Member = NewObject<UOCFTestShot>(Claim);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
		Pose->FixedPosition = Position;
		Member->PoseSolver = Pose;
		Claim->SetMemberInstance(Member);
		Claim->RegisterComponent();
		Fix.Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		return Claim;
	}
}

// ── ① DestroyActor on the blend DESTINATION mid-blend: dest-abort, frozen mid-state capture, and a
//       continuous recovery blend back to the surviving claim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChaosDestroyDestinationTest,
	"OCF.Runtime.Chaos.DestroyBlendDestinationMidBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChaosDestroyDestinationTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	AddExpectedMessage(TEXT("aborting blend"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UOCFTestSingleMemberClaim* A = Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	A->BlendPolicy.BlendDuration = 0.5f;
	A->BlendPolicy.BlendType = EOCFBlendType::Linear;   // recovery blend uses A's policy (FromFrozen)

	AActor* HostB = Fix.World->SpawnActor<AActor>();
	UOCFTestSingleMemberClaim* B = MakeComponentClaim(Fix, HostB, FVector(500, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 1.f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	// A→B at 500 uu/s; the recovery blend is far slower. Meter bound: blend speed + margin.
	FOCFContinuityMeter Meter(600.f);

	Fix.Tick(kDT);            // InitialClaim (the only declared cut in this scenario)
	Meter.Sample(Fix, kDT);
	B->Priority = 200;
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);   // blend A→B starts
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);   // mid-blend

	HostB->Destroy();         // hostile: the WINNING destination's whole actor dies mid-blend
	Fix.Tick(kDT);
	TestTrue(TEXT("recovery frame is continuous (frozen mid-state, no snap)"), Meter.Sample(Fix, kDT));
	TestTrue(TEXT("a replacement blend from the frozen mid-state is running"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("its source is the interrupted-blend snapshot"),
		Fix.Manager->ReadActiveBlendSession().bWasInterrupted);
	TestTrue(TEXT("the surviving claim is the winner again"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == A);

	for (int32 i = 0; i < 40; ++i)   // ride the 0.5s recovery blend out
	{
		Fix.Tick(kDT);
		TestTrue(TEXT("recovery stays continuous"), Meter.Sample(Fix, kDT));
	}
	TestEqual(TEXT("no undeclared discontinuity through destruction + recovery"), Meter.Violations, 0);
	TestEqual(TEXT("exactly one declared cut (the InitialClaim)"), Meter.DeclaredCutFrames, 1);
	TestTrue(TEXT("camera recovered onto the surviving claim"),
		Fix.Manager->GetCameraLocation().Equals(FVector(0, 0, 0), kTol));
	return true;
}

// ── ② DestroyActor on the blend SOURCE + forced CollectGarbage mid-blend: the snapshot locks, the
//       blend rides it to completion, and GC'ing the dead graph mid-flight changes nothing ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChaosDestroySourceWithGCTest,
	"OCF.Runtime.Chaos.DestroySourceThenGarbageCollectMidBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChaosDestroySourceWithGCTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	AddExpectedMessage(TEXT("snapshot locked, blend continues"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	AActor* HostA = Fix.World->SpawnActor<AActor>();
	MakeComponentClaim(Fix, HostA, FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(800, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 1.f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	FOCFContinuityMeter Meter(900.f);   // 800 uu/s Linear + margin

	Fix.Tick(kDT);            // InitialClaim onto A
	Meter.Sample(Fix, kDT);
	B->Priority = 200;
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);   // blend A→B starts
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);   // mid-blend

	// Hostile: kill the source's whole actor, then force a GC pass — the manager's candidate entry
	// and the session's source ref are now dead/collected while the blend is mid-flight.
	HostA->Destroy();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	for (int32 i = 0; i < 70; ++i)   // ride the 1s blend to completion
	{
		Fix.Tick(kDT);
		TestTrue(TEXT("locked-snapshot blend stays continuous"), Meter.Sample(Fix, kDT));
	}
	TestEqual(TEXT("no undeclared discontinuity through source death + GC"), Meter.Violations, 0);
	TestEqual(TEXT("exactly one declared cut (the InitialClaim)"), Meter.DeclaredCutFrames, 1);
	TestFalse(TEXT("blend completed"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("camera completed onto the destination"),
		Fix.Manager->GetCameraLocation().Equals(FVector(800, 0, 0), kTol));
	return true;
}

// ── ③ Time dilation scales the blend clock: the camera update consumes DILATED time, so a dilated
//       world blends proportionally slower — and resumes full speed when dilation lifts ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChaosTimeDilationTest,
	"OCF.Runtime.Chaos.TimeDilationScalesBlendClock",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChaosTimeDilationTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(1000, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	Fix.Tick(kDT);
	B->Priority = 200;
	Fix.Tick(kDT);   // switch frame: alpha 0, camera on the source
	TestTrue(TEXT("switch frame outputs the source"),
		Fix.Manager->GetCameraLocation().Equals(FVector(0, 0, 0), kTol));

	AWorldSettings* Settings = Fix.World->GetWorldSettings();
	Settings->SetTimeDilation(0.5f);

	Fix.Tick(0.2f);   // world consumes 0.1s dilated → alpha 0.2
	TestEqual(TEXT("dilated frame advanced the blend by HALF the wall dt"),
		Fix.Manager->GetCameraLocation().X, 200.0, 1.0);
	Fix.Tick(0.2f);   // another 0.1s → alpha 0.4
	TestEqual(TEXT("second dilated frame keeps the halved clock"),
		Fix.Manager->GetCameraLocation().X, 400.0, 1.0);

	Settings->SetTimeDilation(1.f);
	Fix.Tick(0.2f);   // full-rate 0.2s → alpha 0.8
	TestEqual(TEXT("full-rate frame advances at wall speed again"),
		Fix.Manager->GetCameraLocation().X, 800.0, 1.0);
	Fix.Tick(0.2f);   // overruns the duration → complete
	TestFalse(TEXT("blend completed"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("endpoint-exact completion"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000, 0, 0), kTol));
	return true;
}

// ── ④ Possession swap + forced GC mid-blend: the camera pipeline neither yields nor resets — the
//       blend keeps advancing across both events and completes on schedule ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChaosPossessionGCMidBlendTest,
	"OCF.Runtime.Chaos.PossessionSwapAndGCMidBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChaosPossessionGCMidBlendTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(1000, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	FOCFContinuityMeter Meter(2100.f);   // 2000 uu/s Linear + margin

	Fix.Tick(kDT);
	Meter.Sample(Fix, kDT);
	B->Priority = 200;
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);
	Fix.Tick(kDT); Meter.Sample(Fix, kDT);   // mid-blend

	// Hostile pair: swap the possessed pawn AND force a GC pass mid-blend.
	APawn* SecondPawn = Fix.World->SpawnActor<AOCFTestPawn>(FVector(3000, 0, 0), FRotator::ZeroRotator);
	Fix.PC->Possess(SecondPawn);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	Fix.Tick(kDT);
	TestTrue(TEXT("frame after possession+GC is continuous"), Meter.Sample(Fix, kDT));
	TestEqual(TEXT("still Active — possession is not a takeover, GC collected nothing live"),
		Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Active);
	TestTrue(TEXT("the blend session survived both events"),
		Fix.Manager->ReadActiveBlendSession().bActive);

	for (int32 i = 0; i < 30; ++i)
	{
		Fix.Tick(kDT);
		TestTrue(TEXT("ride-out stays continuous"), Meter.Sample(Fix, kDT));
	}
	TestEqual(TEXT("no undeclared discontinuity"), Meter.Violations, 0);
	TestEqual(TEXT("controller ended on the new pawn"), Fix.PC->GetPawn(), SecondPawn);
	TestTrue(TEXT("blend completed on the destination"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000, 0, 0), kTol));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

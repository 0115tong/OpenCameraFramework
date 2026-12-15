// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Continuity measurement: full blends run under hitchy dt trajectories with the
// FOCFContinuityMeter watching every frame — non-Cut frames must satisfy |Δpos| ≤ v_max·dt, and every
// discontinuity must land on a frame that DECLARED bGameCameraCutThisFrame. "Continuity is declared"
// becomes "continuity is measured".
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;

	// Hitchy dt trajectory: 240fps micro-frames up to 4fps spikes (all inside the world's dt clamp).
	constexpr float kHitchyDts[] =
		{ 1.f / 60.f, 1.f / 240.f, 0.2f, 1.f / 30.f, 1.f / 120.f, 0.25f, 1.f / 15.f, 1.f / 60.f };
}

// ── ① Static-endpoint Linear blend under hitchy dt: bounded every non-cut frame, exactly one
//       declared cut (the InitialClaim), endpoint-exact completion ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFContinuityLinearBlendTest,
	"OCF.Runtime.Continuity.LinearBlendBoundedUnderHitchyDt",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFContinuityLinearBlendTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(1000, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	// Linear 0..1000 over 0.5s → exact camera speed 2000 uu/s while blending; 5% margin.
	FOCFContinuityMeter Meter(2100.f);

	Fix.Tick(kDT);            // InitialClaim hard cut — the one declared discontinuity
	Meter.Sample(Fix, kDT);

	B->Priority = 200;
	float Elapsed = 0.f;
	for (const float Dt : kHitchyDts)   // sums ≈ 0.85s — well past the 0.5s duration
	{
		Fix.Tick(Dt);
		Elapsed += Dt;
		TestTrue(FString::Printf(TEXT("non-cut frame bounded at elapsed %.3fs (max observed %.0f uu/s)"),
			Elapsed, Meter.MaxObservedSpeed), Meter.Sample(Fix, Dt));
	}

	TestEqual(TEXT("no undeclared discontinuity over the whole blend"), Meter.Violations, 0);
	TestEqual(TEXT("exactly one declared cut (the InitialClaim)"), Meter.DeclaredCutFrames, 1);
	TestFalse(TEXT("blend completed"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("endpoint-exact completion on the destination"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000, 0, 0), kTol));
	return true;
}

// ── ② Moving hosts: a follow-to-follow blend where BOTH endpoints travel while the blend closes the
//       gap — the composite motion stays bounded on every non-cut frame under hitchy dt ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFContinuityMovingHostsTest,
	"OCF.Runtime.Continuity.MovingHostsBlendBounded",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFContinuityMovingHostsTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	AOCFTestMovingActor* HostA = Fix.World->SpawnActor<AOCFTestMovingActor>();
	HostA->SetActorLocation(FVector(0, 0, 0));
	HostA->Velocity = FVector(0, 900, 0);
	AOCFTestMovingActor* HostB = Fix.World->SpawnActor<AOCFTestMovingActor>();
	HostB->SetActorLocation(FVector(1200, 0, 0));
	HostB->Velocity = FVector(600, 0, 0);

	auto MakeFollowClaim = [&Fix](AActor* Host, int32 Priority) -> UOCFTestSingleMemberClaim*
	{
		UOCFTestShot* Member = NewObject<UOCFTestShot>(Fix.World);
		UOCFTestFollowHostPoseSolver* Follow = NewObject<UOCFTestFollowHostPoseSolver>(Member);
		Follow->Host = Host;
		Member->PoseSolver = Follow;
		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
		Claim->SetMemberInstance(Member);
		Fix.Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		return Claim;
	};

	MakeFollowClaim(HostA, 100);
	UOCFTestSingleMemberClaim* B = MakeFollowClaim(HostB, 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	// Bound: |(1-α)·V_A + α·V_B| ≤ 900, plus α'·|P_B - P_A| ≤ (1/0.5) · ~1600 over the run → ~4100;
	// 10% margin. A snap of the endpoint gap (~1200+) inside one micro-frame would exceed this by
	// orders of magnitude.
	FOCFContinuityMeter Meter(4500.f);

	Fix.Tick(kDT);            // InitialClaim hard cut onto A's follow camera
	Meter.Sample(Fix, kDT);

	B->Priority = 200;
	for (const float Dt : kHitchyDts)
	{
		Fix.Tick(Dt);
		TestTrue(FString::Printf(TEXT("moving-host blend bounded (max observed %.0f uu/s)"),
			Meter.MaxObservedSpeed), Meter.Sample(Fix, Dt));
	}

	TestEqual(TEXT("no undeclared discontinuity"), Meter.Violations, 0);
	TestEqual(TEXT("exactly one declared cut (the InitialClaim)"), Meter.DeclaredCutFrames, 1);
	TestFalse(TEXT("blend completed"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("camera rides the destination host after completion"),
		Fix.Manager->GetCameraLocation().Equals(HostB->GetActorLocation(), kTol));
	return true;
}

// ── ③ The inverse guarantee: a genuine jump (hard cut) may ONLY happen on a declared-cut frame —
//       the meter sees the snap land exactly on the flagged frame and nowhere else ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFContinuityHardCutDeclaredTest,
	"OCF.Runtime.Continuity.HardCutDeclaredNeverSilent",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFContinuityHardCutDeclaredTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* C = Fix.MakeFixedClaim(FVector(4000, 0, 0), 50);
	C->BlendPolicy.bHardCut = true;

	// Both claims are static — any real motion at all is a discontinuity unless declared.
	FOCFContinuityMeter Meter(10.f);

	Fix.Tick(kDT);
	Meter.Sample(Fix, kDT);   // declared cut #1: InitialClaim
	Fix.Tick(kDT);
	Meter.Sample(Fix, kDT);   // steady frame: no motion

	C->Priority = 200;        // declared cut #2: the hard-cut switch carries the 4000-unit snap
	Fix.Tick(kDT);
	TestTrue(TEXT("the snap frame is flagged, so the meter exempts it"), Meter.Sample(Fix, kDT));
	TestTrue(TEXT("the snap actually happened"),
		Fix.Manager->GetCameraLocation().Equals(FVector(4000, 0, 0), kTol));

	Fix.Tick(kDT);
	Meter.Sample(Fix, kDT);   // steady on the new winner

	TestEqual(TEXT("zero undeclared violations — jumps only ever occur on declared frames"),
		Meter.Violations, 0);
	TestEqual(TEXT("exactly the two declared cuts (InitialClaim + hard cut)"),
		Meter.DeclaredCutFrames, 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

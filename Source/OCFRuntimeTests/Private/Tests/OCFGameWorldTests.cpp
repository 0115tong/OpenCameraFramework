// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Engine-application-path coverage: everything here runs through World->Tick →
// APlayerController::UpdateCameraManager → AOCFManager::DoUpdateCamera / UpdateViewTargetInternal —
// the layer no white-box test touches. Assertions read the REAL camera cache (GetCameraLocation),
// so ToMinimalViewInfo → OutVT.POV → FillCameraCache is part of every pass.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;
}

// ── ① Engine seed before any Claim, then the first Claim lands as an InitialClaim hard cut that
//       reaches the real camera cache ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldEngineSeedTest,
	"OCF.Runtime.GameWorld.EngineSeedThenFirstClaimCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldEngineSeedTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready (engine-spawned PC / pawn / OCF manager)"), Fix.IsReady())) return false;

	// Frame 1: no Claims. The engine produces its natural pawn POV; the Manager seeds the frozen
	// fallback endpoint from it (SeedLastActiveEndpointFromPOV).
	Fix.Tick(kDT);
	TestEqual(TEXT("view target is the possessed pawn"),
		Fix.PC->GetViewTarget(), Cast<AActor>(Fix.Pawn));
	TestEqual(TEXT("produce status Active while the VT is ours"),
		Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Active);
	TestEqual(TEXT("LastActiveEndpoint is the EngineSeed"),
		Fix.Manager->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::EngineSeed);
	TestTrue(TEXT("seed pose == the engine's natural pawn view"),
		Fix.Manager->ReadLastActiveEndpoint().PipelineState.FinalPosition.Equals(
			Fix.Pawn->GetPawnViewLocation(), kTol));

	// Frame 2: first Claim → InitialClaim hard cut; the Claim's solve reaches the engine camera
	// cache through ToMinimalViewInfo → OutVT.POV.
	const FVector ClaimPos(300, -150, 80);
	Fix.MakeFixedClaim(ClaimPos, 100);
	Fix.Tick(kDT);
	TestTrue(TEXT("InitialClaim flags the engine camera cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("engine camera cache carries the Claim's solve"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));

	// Frame 3: the renderer boundary cleared the flag; a steady same-winner frame is continuous.
	Fix.Tick(kDT);
	TestFalse(TEXT("steady same-winner frame is not a cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("camera holds the Claim's solve"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ② Tick order: actor ticks run before the camera update inside one World->Tick, so a follow
//       camera sees THIS frame's host movement — never a frame behind ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldTickOrderTest,
	"OCF.Runtime.GameWorld.CameraSeesSameFrameActorMovement",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldTickOrderTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	AOCFTestMovingActor* Host = Fix.World->SpawnActor<AOCFTestMovingActor>();
	Host->SetActorLocation(FVector(1000, 0, 0));
	Host->Velocity = FVector(600, 0, 0);   // 10 units per 1/60 frame

	UOCFTestShot* Member = NewObject<UOCFTestShot>(Fix.World);
	UOCFTestFollowHostPoseSolver* Follow = NewObject<UOCFTestFollowHostPoseSolver>(Member);
	Follow->Host = Host;
	Member->PoseSolver = Follow;
	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
	Claim->SetMemberInstance(Member);
	Fix.Manager->RegisterClaim(Claim);
	Claim->Priority = 100;

	Fix.Tick(kDT);
	TestTrue(TEXT("frame 1 camera includes frame 1's host movement (same-frame, not lagged)"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000.0 + 600.0 * kDT, 0, 0), kTol));

	Fix.Tick(kDT);
	TestTrue(TEXT("frame 2 camera includes frame 2's host movement"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000.0 + 2.0 * 600.0 * kDT, 0, 0), kTol));
	return true;
}

// ── ③ Component lifecycle against the engine-spawned Manager: BeginPlay auto-registration resolves
//       the real PlayerCameraManager; host destruction unregisters through EndPlay and the Manager
//       freezes the last output without a cut ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldClaimLifecycleTest,
	"OCF.Runtime.GameWorld.ClaimAutoRegisterAndHostDestroyFreeze",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldClaimLifecycleTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(500, 250, 40);
	AActor* Host = Fix.World->SpawnActor<AActor>();
	UOCFTestShot* Member = NewObject<UOCFTestShot>(Host);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = ClaimPos;
	Member->PoseSolver = Pose;

	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Host);
	Claim->SetMemberInstance(Member);
	Claim->bAutoRegisterOnBeginPlay = true;
	Claim->Priority = 100;
	Claim->RegisterComponent();   // world has begun play → BeginPlay fires → TryRegister resolves the
	                              // first player controller's camera manager (the engine-spawned one)

	Fix.Tick(kDT);
	TestEqual(TEXT("BeginPlay self-registration landed in the Candidate set"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	TestTrue(TEXT("the self-registered Claim's solve reached the camera"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));

	// Destroy the host: component EndPlay → UnregisterFromManager; next frame the Manager's stale
	// cleanup + removal path freezes the previous complete output. No cut — freezing is continuous.
	Host->Destroy();
	Fix.Tick(kDT);
	TestEqual(TEXT("winner departure froze the endpoint"),
		Fix.Manager->ReadLastActiveEndpoint().Kind, EOCFTransitionEndpointKind::FrozenSnapshot);
	TestTrue(TEXT("camera holds the frozen output after the host died"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	TestFalse(TEXT("freezing on departure is not a cut"), Fix.Manager->bGameCameraCutThisFrame);
	return true;
}

// ── ④ Passive takeover against a REAL engine view target, and the BlendingIn return path ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldPassiveTakeoverTest,
	"OCF.Runtime.GameWorld.PassiveTakeoverRealViewTarget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldPassiveTakeoverTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	Fix.MakeFixedClaim(ClaimPos, 100);
	UOCFTestTakeoverRecorder* Recorder = NewObject<UOCFTestTakeoverRecorder>();
	Recorder->Bind(Fix.Manager);

	Fix.Tick(kDT);
	TestTrue(TEXT("OCF owns the camera before the takeover"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));

	// A foreign view target (instant switch): the engine now renders that actor's view; OCF yields
	// passively and reports the external target.
	AOCFTestMovingActor* Other = Fix.World->SpawnActor<AOCFTestMovingActor>();
	Other->SetActorLocation(FVector(5000, 0, 0));
	Fix.PC->SetViewTarget(Other);
	Fix.Tick(kDT);
	TestEqual(TEXT("foreign VT yields"), Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Yielded);
	TestEqual(TEXT("takeover began exactly once"), Recorder->BeganCount, 1);
	TestEqual(TEXT("passive track"), Recorder->LastBegan.Track, EOCFTakeoverTrack::PassiveEngineViewTarget);
	TestEqual(TEXT("external target captured"), Recorder->LastBegan.ExternalTarget.Get(), Cast<AActor>(Other));
	TestTrue(TEXT("engine renders the foreign target's view"),
		Fix.Manager->GetCameraLocation().Equals(FVector(5000, 0, 0), kTol));
	TestEqual(TEXT("influence weight 0 while yielded"), Fix.Manager->ReadInfluenceWeight(), 0.f);

	// Return with an engine blend: the first blending frame ends the takeover (status leaves
	// Yielded), OCF produces for the pending VT, and the engine mixes the two POVs.
	FViewTargetTransitionParams Blend;
	Blend.BlendTime = 0.25f;
	Fix.PC->SetViewTarget(Fix.Pawn, Blend);
	Fix.Tick(kDT);
	TestEqual(TEXT("returning through an engine blend is BlendingIn"),
		Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::BlendingIn);
	TestEqual(TEXT("takeover ended on the first non-yielded frame"), Recorder->EndedCount, 1);
	TestEqual(TEXT("ended because the engine view target returned"),
		Recorder->LastEnded.EndReason, EOCFTakeoverEndReason::EngineViewTargetReturnedToOCF);
	const float MidWeight = Fix.Manager->ReadInfluenceWeight();
	TestTrue(TEXT("influence weight strictly inside (0,1) mid-blend"), MidWeight > 0.f && MidWeight < 1.f);
	const double MidX = Fix.Manager->GetCameraLocation().X;
	TestTrue(TEXT("camera strictly between the foreign view and the Claim"), MidX > 310.0 && MidX < 4990.0);

	// Ride the engine blend out: full OCF authority restored.
	for (int32 i = 0; i < 25; ++i) { Fix.Tick(kDT); }
	TestEqual(TEXT("Active after the engine blend completes"),
		Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Active);
	TestEqual(TEXT("influence weight 1 when Active"), Fix.Manager->ReadInfluenceWeight(), 1.f);
	TestTrue(TEXT("camera returned to the Claim's solve"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ⑤ Active-declaration takeover: OCF yields on our own view target, then restores ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldActiveTakeoverTest,
	"OCF.Runtime.GameWorld.ActiveDeclarationTakeover",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldActiveTakeoverTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	Fix.MakeFixedClaim(ClaimPos, 100);
	UOCFTestTakeoverRecorder* Recorder = NewObject<UOCFTestTakeoverRecorder>();
	Recorder->Bind(Fix.Manager);
	Fix.Tick(kDT);

	const FOCFExternalTakeoverHandle Handle = Fix.Manager->AcquireExternalTakeover(FName("TestCinematic"));
	Fix.Tick(kDT);
	TestEqual(TEXT("declaration yields"), Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Yielded);
	TestEqual(TEXT("began once"), Recorder->BeganCount, 1);
	TestEqual(TEXT("active-declaration track"), Recorder->LastBegan.Track, EOCFTakeoverTrack::ActiveDeclaration);
	TestEqual(TEXT("declarer identity reported"), Recorder->LastBegan.SourceIdentity, FName("TestCinematic"));
	TestTrue(TEXT("engine's natural pawn view while yielded (VT is still ours)"),
		Fix.Manager->GetCameraLocation().Equals(Fix.Pawn->GetPawnViewLocation(), kTol));

	Fix.Manager->ReleaseExternalTakeover(Handle);
	Fix.Tick(kDT);
	TestEqual(TEXT("ended once"), Recorder->EndedCount, 1);
	TestEqual(TEXT("ended by declaration release"),
		Recorder->LastEnded.EndReason, EOCFTakeoverEndReason::ActiveDeclarationsReleased);
	TestEqual(TEXT("Active restored"), Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Active);
	TestTrue(TEXT("OCF re-applied its output on the restore frame"),
		Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	return true;
}

// ── ⑥ Possession swap: the view target follows the new pawn, OCF keeps producing, no takeover
//       fires, and the old pawn's Claim stays registered (the CURRENT lifecycle contract — eviction
//       /migration policy is an open architecture decision, deliberately not asserted here) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldPossessionSwapTest,
	"OCF.Runtime.GameWorld.PossessionSwapKeepsProducing",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldPossessionSwapTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	const FVector ClaimPos(300, 0, 0);
	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(ClaimPos, 100);
	UOCFTestTakeoverRecorder* Recorder = NewObject<UOCFTestTakeoverRecorder>();
	Recorder->Bind(Fix.Manager);
	Fix.Tick(kDT);

	APawn* SecondPawn = Fix.World->SpawnActor<AOCFTestPawn>(FVector(2000, 0, 0), FRotator::ZeroRotator);
	Fix.PC->Possess(SecondPawn);
	Fix.Tick(kDT);

	TestEqual(TEXT("controller possesses the new pawn"), Fix.PC->GetPawn(), SecondPawn);
	TestEqual(TEXT("view target followed the possession"), Fix.PC->GetViewTarget(), Cast<AActor>(SecondPawn));
	TestEqual(TEXT("OCF stays Active across possession"), Fix.Manager->ReadProduceStatus(), EOCFProduceStatus::Active);
	TestTrue(TEXT("OCF still owns the camera"), Fix.Manager->GetCameraLocation().Equals(ClaimPos, kTol));
	TestEqual(TEXT("possession is not a takeover"), Recorder->BeganCount, 0);
	TestEqual(TEXT("the Claim stayed a Candidate (current contract: no possession-driven eviction)"),
		Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
	return true;
}

// ── ⑦ Variable-dt blend: a Claim-to-Claim blend driven by an irregular real-tick dt sequence tracks
//       accumulated time exactly and completes on schedule ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGameWorldVariableDtBlendTest,
	"OCF.Runtime.GameWorld.VariableDtBlendCompletion",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFGameWorldVariableDtBlendTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	Fix.MakeFixedClaim(FVector(0, 0, 0), 100);
	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(1000, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;   // linear → position is directly checkable

	Fix.Tick(kDT);   // A wins (InitialClaim)

	// Winner switch: the blend starts at alpha 0 — the switch frame still shows the source end.
	B->Priority = 200;
	Fix.Tick(kDT);
	TestFalse(TEXT("smooth switch is not a cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("switch frame outputs the source end (alpha 0)"),
		Fix.Manager->GetCameraLocation().Equals(FVector(0, 0, 0), kTol));

	// Hitchy dt trajectory: every frame the camera must sit exactly at alpha = elapsed / 0.5.
	const float DtSequence[] = { 1.f / 60.f, 1.f / 30.f, 1.f / 240.f, 0.25f, 1.f / 15.f, 1.f / 120.f, 0.1f, 0.05f };
	float Elapsed = 0.f;
	for (const float Dt : DtSequence)
	{
		Fix.Tick(Dt);
		Elapsed += Dt;
		const float Alpha = FMath::Min(Elapsed / 0.5f, 1.f);
		const double ExpectedX = 1000.0 * Alpha;
		TestEqual(TEXT("blend position tracks accumulated variable dt exactly"),
			Fix.Manager->GetCameraLocation().X, ExpectedX, 0.5);
		TestFalse(TEXT("no cut while blending"), Fix.Manager->bGameCameraCutThisFrame);
	}

	// The sequence sums past the 0.5s duration — the blend must have completed on the destination.
	TestTrue(TEXT("dt sequence overran the duration (test premise)"), Elapsed >= 0.5f);
	TestFalse(TEXT("blend session ended"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("camera rests on the destination"),
		Fix.Manager->GetCameraLocation().Equals(FVector(1000, 0, 0), kTol));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

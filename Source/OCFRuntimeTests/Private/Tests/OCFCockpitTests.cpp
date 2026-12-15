// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"

#include "Core/OCFPipelineState.h"
#include "Core/OCFSolverDataTraits.h"
#include "Shots/OCFCockpitShot.h"
#include "Solvers/OCFCockpitPoseSolver.h"
#include "Tests/OCFPoseTestFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// Socket-HIT path needs a skeletal mesh asset (heavy / brittle in automation) — that path is
// client-verified on the vehicle harness. Automation locks the actor-transform fallback chain,
// the anchor × offset math and the Shot AimInput wiring.

namespace
{
	// Tests that simulate frame gaps mutate the global GFrameCounter — always restore it.
	struct FScopedFrameCounter
	{
		const uint64 Saved;
		FScopedFrameCounter() : Saved(GFrameCounter) {}
		~FScopedFrameCounter() { GFrameCounter = Saved; }
	};

	AActor* SpawnCockpitHost(UWorld* World, const FVector& Location, const FRotator& Rotation)
	{
		AActor* A = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(A, TEXT("Root"));
		A->SetRootComponent(Root);
		Root->RegisterComponent();
		A->SetActorLocation(Location);
		A->SetActorRotation(Rotation);
		return A;
	}

	UOCFTestCockpitShot* MakeCockpit(AActor* Host, bool bRecenter)
	{
		UOCFTestCockpitShot* Shot = NewObject<UOCFTestCockpitShot>();
		Shot->FollowTarget = Host;

		UOCFCockpitPoseSolver* Pose = NewObject<UOCFCockpitPoseSolver>(Shot);
		Pose->bEnableRecentering = bRecenter;
		Pose->RecenterWaitTime = 0.f;
		Pose->RecenterSmoothingTime = 0.f;   // snap, so a single idle frame fully recenters
		Shot->PoseSolver = Pose;

		return Shot;
	}

	const float kDT = 1.0f / 60.0f;
	const float kTol = 0.05f;
}

// ── ① Anchor fallback + anchor×offset coupling: no skeletal mesh → actor transform anchors
//      the pose; the look offset rides ON TOP of the host attitude ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFCockpitAnchorTest,
	"OCF.Runtime.Cockpit.AnchorFallbackAndOffset",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFCockpitAnchorTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// Host at (100, 0, 50), yawed 90 — a turned vehicle / character.
	AActor* Host = SpawnCockpitHost(World, FVector(100.0, 0.0, 50.0), FRotator(0.0, 90.0, 0.0));
	UOCFCockpitShot* Shot = NewObject<UOCFCockpitShot>();
	Shot->FollowTarget = Host;

	UOCFCockpitPoseSolver* Pose = NewObject<UOCFCockpitPoseSolver>();

	// (a) No mesh, no socket, no input → position == actor location, orientation == actor attitude.
	{
		FOCFPipelineState S;
		TestTrue(TEXT("CockpitPose evaluates"), Pose->Evaluate_Implementation(Shot, S, kDT));
		S.NormalizeReferenceAfterPoseStage();
		TestTrue(TEXT("Fallback anchor: position == actor location"),
			S.RawPosition.Equals(FVector(100.0, 0.0, 50.0), kTol));
		TestTrue(TEXT("Fallback anchor: orientation == actor attitude"),
			S.RawOrientation.Equals(FRotator(0.0, 90.0, 0.0), kTol));
		TestTrue(TEXT("ReferenceUp == anchor up (flat host → world up)"),
			S.ReferenceUp.Equals(FVector::UpVector, 1.e-3f));
	}

	// (b) Anchor-space LocalOffset rotates with the host attitude.
	{
		UOCFCockpitPoseSolver* P2 = NewObject<UOCFCockpitPoseSolver>();
		P2->LocalOffset = FVector(0.0, 50.0, 0.0);   // anchor-space +Y → world -X under yaw90
		FOCFPipelineState S;
		P2->Evaluate_Implementation(Shot, S, kDT);
		TestTrue(TEXT("LocalOffset rotates with the anchor (yaw90: +Y → -X)"),
			S.RawPosition.Equals(FVector(100.0 - 50.0, 0.0, 50.0), kTol));
	}

	// (c) Active pan +30 on the yawed host → orientation == anchor × offset (head-turn rides
	//     the attitude, never a world-absolute look).
	{
		UOCFTestCockpitShot* LookShot = MakeCockpit(Host, /*bRecenter*/ false);
		UOCFCockpitPoseSolver* P3 = Cast<UOCFCockpitPoseSolver>(LookShot->PoseSolver);

		LookShot->AddAimInput(FVector2D(30.0, 0.0));
		FOCFPipelineState Out;
		TestTrue(TEXT("cockpit shot produces"), LookShot->Evaluate(kDT, Out));
		TestTrue(TEXT("Pan offset accumulated"), FMath::IsNearlyEqual(P3->PanTilt.X, 30.f, 0.5f));
		TestTrue(TEXT("Orientation == anchor × offset (yaw 90 + 30 = 120)"),
			Out.FinalOrientation.Equals(FRotator(0.0, 120.0, 0.0), 0.5f));
		// Head-turn is orientation-only: the camera stays mounted on the anchor.
		TestTrue(TEXT("Position stays on the mount (head turns, does not orbit)"),
			Out.FinalPosition.Equals(FVector(100.0, 0.0, 50.0), kTol));
	}

	return true;
}

// ── ② AimInput wiring end-to-end on CockpitShot: consume-once + recenter gating ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFCockpitAimInputTest,
	"OCF.Runtime.Cockpit.AimInputConsumeOnceAndRecenter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFCockpitAimInputTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Host = SpawnCockpitHost(World, FVector::ZeroVector, FRotator::ZeroRotator);

	// (a) Consume-once: one push is integrated exactly once (recenter off → offset persists).
	{
		UOCFTestCockpitShot* Shot = MakeCockpit(Host, /*bRecenter*/ false);
		Shot->AddAimInput(FVector2D(5.f, 0.f));

		FOCFPipelineState Out;
		TestTrue(TEXT("frame 1 produces"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("frame 1: pan applied once (yaw = 5)"),
			FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 5.f, kTol));

		const FOCFAimInputSample Consumed = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
		TestTrue(TEXT("pending sample cleared when the Pose solver consumed it"),
			Consumed.Delta.Equals(FVector2D::ZeroVector, kTol));
		TestFalse(TEXT("inactive after solver consumption"), Consumed.bActive);

		// No new push: the same delta must not be integrated again.
		TestTrue(TEXT("frame 2 produces"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("frame 2: offset unchanged (yaw stays 5, not 10)"),
			FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 5.f, kTol));
	}

	// (b) Recenter gating: an active frame holds the offset; the first idle frame (wait 0,
	//     snap smoothing) recenters back along the anchor.
	{
		UOCFTestCockpitShot* Shot = MakeCockpit(Host, /*bRecenter*/ true);

		FOCFPipelineState Out;
		Shot->AddAimInput(FVector2D(30.f, 0.f));
		TestTrue(TEXT("active frame produces"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("active frame holds the offset (yaw = 30)"),
			FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 30.f, kTol));

		TestTrue(TEXT("idle frame produces"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("idle frame recenters (yaw = 0, back along the socket)"),
			FMath::IsNearlyEqual(Out.FinalOrientation.Yaw, 0.f, kTol));
	}

	// (c) Failed-frame consume-once on the real CockpitPoseSolver: a frame that fails AFTER the solver is invoked
	//     (invalid target) forfeits its look input. The next valid frame — still inside the
	//     1-frame freshness window — must NOT replay the dead frame's delta (the N+1 window).
	{
		FScopedFrameCounter Guard;
		AddExpectedMessage(TEXT("Self-Eviction"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		UOCFTestCockpitShot* Shot = MakeCockpit(Host, /*bRecenter*/ false);
		UOCFCockpitPoseSolver* Pose = Cast<UOCFCockpitPoseSolver>(Shot->PoseSolver);

		FOCFPipelineState Out;

		// Frame N: push input, but the target is invalid → the solver consumes the pending sample
		// before the target guard fails the pipeline. No offset is integrated.
		Shot->FollowTarget = nullptr;
		Shot->AddAimInput(FVector2D(5.f, 0.f));
		TestFalse(TEXT("frame N: invalid target fails the pipeline"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("frame N: failed frame integrates no offset"), Pose->PanTilt.IsNearlyZero(kTol));

		// Frame N+1: target restored; the dead frame's delta is one frame old (still fresh). Because
		// the failed frame consumed it, nothing replays — PanTilt holds 0 and the pose stays on the anchor.
		GFrameCounter += 1;
		Shot->FollowTarget = Host;
		TestTrue(TEXT("frame N+1: valid target produces"), Shot->Evaluate(kDT, Out));
		TestTrue(TEXT("frame N+1: forfeited input does NOT replay (PanTilt still zero)"),
			Pose->PanTilt.IsNearlyZero(kTol));
		TestTrue(TEXT("frame N+1: orientation stays on the unrotated anchor"),
			Out.FinalOrientation.Equals(FRotator::ZeroRotator, kTol));
	}

	return true;
}

// (The intended-default-assembly validation test moved to OCFEditorTests/OCFShotAssemblyValidationTests.cpp:
// GatherShotIssues lives in OCFEditor, which this runtime module must not link.)

#endif // WITH_DEV_AUTOMATION_TESTS

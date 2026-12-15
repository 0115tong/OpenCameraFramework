// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"

#include "Core/OCFPipelineState.h"
#include "Core/OCFTypes.h"
#include "Extensions/OCFImpulseListenerExtension.h"
#include "Extensions/OCFDeoccluderExtension.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const float kExtDT = 1.0f / 60.0f;

	AActor* SpawnExtActor(UWorld* World, const FVector& Location)
	{
		AActor* A = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(A, TEXT("Root"));
		A->SetRootComponent(Root);
		Root->RegisterComponent();
		A->SetActorLocation(Location);
		return A;
	}
}

// ── ImpulseListener: AddImpulse → frame-rate-independent exp decay toward zero ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFImpulseDecayTest,
	"OCF.Runtime.ImpulseDecay",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFImpulseDecayTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFImpulseListenerExtension* Imp = NewObject<UOCFImpulseListenerExtension>();
	Imp->DecayTime = 0.1f;
	Imp->Gain = 1.f;
	Imp->AddImpulse(FVector(10.0, 0.0, 0.0));

	// One frame: impulse partially decayed, correction applied (Noise stage).
	FOCFPipelineState S1;
	Imp->OnPostStage_Implementation(Shot, EOCFStage::Noise, S1, kExtDT);
	const float After1 = static_cast<float>(Imp->AccumulatedImpulse.X);
	TestTrue(TEXT("Impulse decays but is not yet zero"), After1 > 0.f && After1 < 10.f);
	TestTrue(TEXT("Correction applied to PositionCorrection"), S1.PositionCorrection.X > 0.f);

	// Wrong stage → no-op (ImpulseListener only runs on Noise).
	FOCFPipelineState SWrong;
	const float Before = static_cast<float>(Imp->AccumulatedImpulse.X);
	Imp->OnPostStage_Implementation(Shot, EOCFStage::Finalize, SWrong, kExtDT);
	TestTrue(TEXT("Non-Noise stage is a no-op"),
		FMath::IsNearlyEqual(static_cast<float>(Imp->AccumulatedImpulse.X), Before, 1.e-4f)
		&& SWrong.PositionCorrection.IsNearlyZero());

	// Many frames → decays toward zero (monotonic envelope).
	for (int32 i = 0; i < 120; ++i)
	{
		FOCFPipelineState S; Imp->OnPostStage_Implementation(Shot, EOCFStage::Noise, S, kExtDT);
	}
	TestTrue(TEXT("Impulse decays toward zero"), Imp->AccumulatedImpulse.Size() < 0.5f);

	return true;
}

// ── Deoccluder: recovery (pull-OUT) is SMOOTHED, not instant ──
//    (Instant pull-IN is collision-dependent → client-verified; here we lock the smoothed-recovery
//    branch, which is the asymmetry's other half, deterministically with no blocker geometry.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFDeoccluderRecoveryTest,
	"OCF.Runtime.DeoccluderRecovery",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFDeoccluderRecoveryTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// Host actor gives the Shot a valid GetWorld() for the sweep call.
	AActor* Host = World->SpawnActor<AActor>();
	UOCFTestShot* Shot = NewObject<UOCFTestShot>(Host);
	Shot->TestFollowTarget = SpawnExtActor(World, FVector::ZeroVector);

	UOCFDeoccluderExtension* Deo = NewObject<UOCFDeoccluderExtension>(Host);
	Deo->RecoverySmoothingTime = 0.15f;
	Deo->CurrentPullback = 100.f;   // simulate the camera having been pulled in by a prior occlusion

	// No blocker between target (origin) and camera → sweep misses → Want = 0 → recovery path.
	FOCFPipelineState S;
	S.RawPosition = FVector(500.0, 0.0, 0.0);
	Deo->OnPostStage_Implementation(Shot, EOCFStage::Finalize, S, kExtDT);

	// Recovery must be SMOOTHED: pullback eased down a little, NOT snapped to zero.
	TestTrue(TEXT("Recovery is smoothed (eased, not snapped to 0)"),
		Deo->CurrentPullback < 100.f && Deo->CurrentPullback > 60.f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

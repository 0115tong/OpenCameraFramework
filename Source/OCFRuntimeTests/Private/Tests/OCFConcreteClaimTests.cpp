// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "Shots/OCFWatchShot.h"
#include "Shots/OCFFixedViewShot.h"
#include "GameFramework/Actor.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Concrete multi-member intent Claim wiring: the Vehicle Claim selects its chase vs free-look expression by
// the bFreeLookActive flag (selection reads no member output), and preserves a STABLE per-expression
// instance across selection changes (state continuity).
// ─────────────────────────────────────────────────────────────
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleClaimSelectionTest,
	"OCF.Runtime.ConcreteClaim.VehicleChaseFreeLookSelection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFVehicleClaimSelectionTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestVehicleClaimProxy* Vehicle = NewObject<UOCFTestVehicleClaimProxy>(World);
	Vehicle->ChaseShotClass = UOCFVehicleChaseShot::StaticClass();
	Vehicle->FreeLookShotClass = UOCFVehicleFreeLookShot::StaticClass();

	// Chase mode.
	Vehicle->bFreeLookActive = false;
	UOCFShot* Chase = Vehicle->TestSelect();
	if (!TestNotNull(TEXT("chase instance created"), Chase)) return false;
	TestTrue(TEXT("chase selection is a Vehicle Chase Shot"), Chase->IsA<UOCFVehicleChaseShot>());
	TestTrue(TEXT("chase instance is stable across calls"), Vehicle->TestSelect() == Chase);

	// Free-look mode -> a distinct, stable instance.
	Vehicle->bFreeLookActive = true;
	UOCFShot* FreeLook = Vehicle->TestSelect();
	if (!TestNotNull(TEXT("free-look instance created"), FreeLook)) return false;
	TestTrue(TEXT("free-look selection is a Vehicle Free Look Shot"), FreeLook->IsA<UOCFVehicleFreeLookShot>());
	TestTrue(TEXT("free-look is a distinct instance from chase"), FreeLook != Chase);
	TestTrue(TEXT("free-look instance is stable across calls"), Vehicle->TestSelect() == FreeLook);

	// Switching back preserves the original chase instance (per-expression state continuity).
	Vehicle->bFreeLookActive = false;
	TestTrue(TEXT("chase instance preserved across the round trip"), Vehicle->TestSelect() == Chase);
	return true;
}

// ─────────────────────────────────────────────────────────────
// Concrete multi-member Fixed-Camera-Zone Claim wiring: each zone slot instantiates its authored angle Shot
// type (stable per-slot instance), and InjectSelectedMemberInput routes the per-angle position source + the
// shared WatchedSubject into the correct member by type.
// ─────────────────────────────────────────────────────────────
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFFixedZoneClaimSlotInjectionTest,
	"OCF.Runtime.ConcreteClaim.FixedZoneSlotInjection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFFixedZoneClaimSlotInjectionTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Subject = World->SpawnActor<AActor>();
	AActor* Anchor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("subject spawned"), Subject)) return false;

	UOCFTestFixedZoneClaimProxy* Zone = NewObject<UOCFTestFixedZoneClaimProxy>(World);
	Zone->WatchedSubject = Subject;

	FOCFZoneCameraSlot WatchSlot;
	WatchSlot.ShotClass = UOCFWatchShot::StaticClass();
	WatchSlot.CameraAnchor = Anchor;

	FOCFZoneCameraSlot FixedSlot;
	FixedSlot.ShotClass = UOCFFixedViewShot::StaticClass();
	FixedSlot.CameraTransform = FTransform(FVector(500.f, 0.f, 0.f));

	Zone->Slots = { WatchSlot, FixedSlot };

	// Slot 0 -> a Watch angle; injection routes the anchor (position) + the shared subject (look-at).
	UOCFShot* M0 = Zone->TestEnsureSlot(0);
	if (!TestNotNull(TEXT("slot 0 instance"), M0)) return false;
	TestTrue(TEXT("slot 0 is a Watch Shot"), M0->IsA<UOCFWatchShot>());
	TestTrue(TEXT("slot 0 instance is stable"), Zone->TestEnsureSlot(0) == M0);
	Zone->TestInject(M0);
	if (UOCFWatchShot* Watch = Cast<UOCFWatchShot>(M0))
	{
		TestTrue(TEXT("Watch got the slot anchor"), Watch->CameraAnchor == Anchor);
		TestTrue(TEXT("Watch got the shared subject as look-at"), Watch->LookAtTarget == Subject);
	}

	// Slot 1 -> a FixedView angle; injection routes the authored transform (a distinct instance).
	UOCFShot* M1 = Zone->TestEnsureSlot(1);
	if (!TestNotNull(TEXT("slot 1 instance"), M1)) return false;
	TestTrue(TEXT("slot 1 is a Fixed View Shot"), M1->IsA<UOCFFixedViewShot>());
	TestTrue(TEXT("slots are distinct instances"), M1 != M0);
	Zone->TestInject(M1);
	if (UOCFFixedViewShot* Fixed = Cast<UOCFFixedViewShot>(M1))
	{
		TestTrue(TEXT("FixedView got the slot transform"),
			Fixed->CameraTransform.GetLocation().Equals(FVector(500.f, 0.f, 0.f)));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

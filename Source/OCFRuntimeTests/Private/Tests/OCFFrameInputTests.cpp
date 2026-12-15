// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFCameraClaim.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Frame-input snapshot contract: the Claim captures the pending one-shot input ONCE at the
// frame boundary and clears pending. The captured snapshot is read-only — reading it (e.g. feeding several
// candidate members) never clears it, so two candidates in the same frame see the same input (B-5). The
// snapshot is not replayed to the next frame.
// ─────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFFrameInputSnapshotContractTest,
	"OCF.Runtime.FrameInput.SnapshotCaptureClearReadOnly",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFFrameInputSnapshotContractTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(World);

	// Gameplay pushes input; the Claim captures it at the frame head.
	Claim->AddAimInput(FVector2D(10.f, 5.f), true);
	Claim->TestCaptureFrameInput();

	const FOCFFrameInputSnapshot A = Claim->TestReadFrameInput();
	TestEqual(TEXT("captured aim delta X"), A.AimDelta.X, 10.0, 0.001);
	TestEqual(TEXT("captured aim delta Y"), A.AimDelta.Y, 5.0, 0.001);
	TestTrue(TEXT("captured active flag"), A.bAimActive);

	// Reading again returns the SAME snapshot — a candidate read never clears it (B-5: candidate A reading
	// the input must not stop candidate B from seeing the same input this frame).
	const FOCFFrameInputSnapshot B = Claim->TestReadFrameInput();
	TestEqual(TEXT("second read is identical (read-only)"), B.AimDelta.X, 10.0, 0.001);
	TestTrue(TEXT("second read still active"), B.bAimActive);

	// Pending was cleared at capture and is NOT replayed: a fresh capture with no new input is empty.
	Claim->TestCaptureFrameInput();
	const FOCFFrameInputSnapshot C = Claim->TestReadFrameInput();
	TestEqual(TEXT("no replay: empty X after re-capture"), C.AimDelta.X, 0.0, 0.001);
	TestFalse(TEXT("no replay: inactive after re-capture"), C.bAimActive);

	// Multiple pushes within a frame accumulate, then a single capture takes the sum (active if any active).
	Claim->AddAimInput(FVector2D(1.f, 0.f), false);
	Claim->AddAimInput(FVector2D(2.f, 0.f), true);
	Claim->TestCaptureFrameInput();
	const FOCFFrameInputSnapshot D = Claim->TestReadFrameInput();
	TestEqual(TEXT("accumulated delta within a frame"), D.AimDelta.X, 3.0, 0.001);
	TestTrue(TEXT("active if any push was active"), D.bAimActive);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

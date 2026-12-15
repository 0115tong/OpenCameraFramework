// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Core/OCFPipelineState.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Channel enforcement: a per-stage channel violation is not merely recorded — the
// illegal channels are structurally restored from the pre-call snapshot, so an ill-behaved solver or
// extension can never corrupt what it does not own. Detected violations log an Error (Shipping is
// never silent); diff-invisible mutations are rolled back all the same.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.01f;
}

// ── ① A Noise solver's illegal Raw write is reverted; its legal Correction survives ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChannelRogueSolverRevertTest,
	"OCF.Runtime.ChannelEnforcement.RogueSolverRawWriteReverted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChannelRogueSolverRevertTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF L0 Channel Violation"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
	Pose->FixedPosition = FVector(100, 0, 0);
	Shot->PoseSolver = Pose;
	UOCFTestRogueNoiseSolver* Rogue = NewObject<UOCFTestRogueNoiseSolver>(Shot);
	Rogue->bWriteIllegalRaw = true;
	Shot->NoiseSolver = Rogue;

	FOCFPipelineState Out;
	TestTrue(TEXT("pipeline still evaluates"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("the illegal Raw write was reverted — Pose's solve is intact"),
		Out.RawPosition.Equals(FVector(100, 0, 0), kTol));
	TestTrue(TEXT("the legal Correction write survived enforcement"),
		Out.PositionCorrection.Equals(FVector(0, 0, 5), kTol));
	TestTrue(TEXT("the final composite reflects legal writes only"),
		Out.FinalPosition.Equals(FVector(100, 0, 5), kTol));
	return true;
}

// ── ② An Extension writing outside its Correction-only contract is reverted ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChannelRogueExtensionRevertTest,
	"OCF.Runtime.ChannelEnforcement.RogueExtensionOrientationReverted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChannelRogueExtensionRevertTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF L0 Channel Violation"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
	Pose->FixedOrientation = FRotator(0, 30, 0);
	Shot->PoseSolver = Pose;
	Shot->Extensions.Add(NewObject<UOCFTestRogueExtension>(Shot));

	FOCFPipelineState Out;
	TestTrue(TEXT("pipeline still evaluates"), Shot->Evaluate(kDT, Out));
	TestTrue(TEXT("the extension's illegal RawOrientation write was reverted"),
		Out.RawOrientation.Equals(FRotator(0, 30, 0), kTol));
	TestTrue(TEXT("no orientation corruption reaches the final composite"),
		Out.FinalOrientation.Equals(FRotator(0, 30, 0), kTol));
	return true;
}

// ── ③ An illegal PostProcess ADD in Noise is reverted (detected by the fingerprint) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChannelIllegalPPAddRevertTest,
	"OCF.Runtime.ChannelEnforcement.IllegalPostProcessAddReverted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChannelIllegalPPAddRevertTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF L0 Channel Violation"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
	Shot->PoseSolver = Pose;
	UOCFTestRogueNoiseSolver* Rogue = NewObject<UOCFTestRogueNoiseSolver>(Shot);
	Rogue->bAddIllegalPostProcess = true;
	Shot->NoiseSolver = Rogue;

	FOCFPipelineState Out;
	TestTrue(TEXT("pipeline still evaluates"), Shot->Evaluate(kDT, Out));
	TestEqual(TEXT("the illegally added PostProcess entry was reverted"),
		Out.PostProcessBlends.Num(), 0);
	return true;
}

// ── ④ In-place PostProcess mutation is STRUCTURALLY IMPOSSIBLE for a mask-external writer: the
//       enforcement snapshot moves the PP payload out for the call, so the rogue sees an empty
//       array (nothing to mutate) and the legal entry propagates untouched — protection without
//       detection, and without per-call deep copies ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChannelInvisibleMutationRevertTest,
	"OCF.Runtime.ChannelEnforcement.PostProcessUnreachableOutsideMask",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChannelInvisibleMutationRevertTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestPostProcessPoseSolver* Pose = NewObject<UOCFTestPostProcessPoseSolver>(Shot);
	Pose->VignetteIntensity = 0.8f;   // legal Pose-stage PP entry
	Shot->PoseSolver = Pose;
	UOCFTestRogueNoiseSolver* Rogue = NewObject<UOCFTestRogueNoiseSolver>(Shot);
	Rogue->bMutatePostProcessInPlace = true;   // the attempt — it will find nothing to mutate
	Shot->NoiseSolver = Rogue;

	FOCFPipelineState Out;
	TestTrue(TEXT("pipeline still evaluates"), Shot->Evaluate(kDT, Out));
	TestEqual(TEXT("the mask-external call saw an EMPTY PostProcess array (moved out for the call)"),
		Rogue->ObservedPPCountDuringEval, 0);
	TestEqual(TEXT("the legal PP entry survived"), Out.PostProcessBlends.Num(), 1);
	TestEqual(TEXT("its settings propagate untouched"),
		Out.PostProcessBlends[0].Settings.VignetteIntensity, 0.8f, kTol);
	return true;
}

// ── ⑤ Lens channel enforcement: a Noise solver writing the lens block is detected per
//       field and reverted — the Shot-authored lens reaches the engine boundary intact ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFChannelRogueLensRevertTest,
	"OCF.Runtime.ChannelEnforcement.RogueLensWriteReverted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFChannelRogueLensRevertTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF L0 Channel Violation"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 4);

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->DefaultAspectRatio = 1.5f;
	Shot->DefaultOrthoWidth = 640.f;
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
	Pose->FixedPosition = FVector(100, 0, 0);
	Shot->PoseSolver = Pose;
	UOCFTestRogueNoiseSolver* Rogue = NewObject<UOCFTestRogueNoiseSolver>(Shot);
	Rogue->bWriteIllegalLens = true;
	Shot->NoiseSolver = Rogue;

	FOCFPipelineState Out;
	TestTrue(TEXT("pipeline still evaluates"), Shot->Evaluate(kDT, Out));
	TestEqual(TEXT("AspectRatio reverted to the Shot's authored lens"), Out.AspectRatio, 1.5f, kTol);
	TestFalse(TEXT("bConstrainAspectRatio reverted"), Out.bConstrainAspectRatio);
	TestTrue(TEXT("ProjectionMode reverted"), Out.ProjectionMode == ECameraProjectionMode::Perspective);
	TestEqual(TEXT("OrthoWidth reverted"), Out.OrthoWidth, 640.f, kTol);
	TestTrue(TEXT("the legal Correction write survived"),
		Out.PositionCorrection.Equals(FVector(0, 0, 5), kTol));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

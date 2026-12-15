// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#include "Core/OCFPipelineState.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// POV channel completeness: OCF owns the FULL view while it produces — lens block
// (AspectRatio / constrain / projection / OrthoWidth) and the weighted PostProcess stack survive the
// engine boundary in both directions (write-out AND engine-seed capture) instead of being silently
// re-defaulted.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.01f;
}

// ── ① The Shot's lens config reaches the REAL engine camera cache in full ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVLensWriteOutTest,
	"OCF.Runtime.POVChannel.LensConfigReachesCameraCache",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVLensWriteOutTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(FVector(300, 0, 0), 100);
	UOCFShot* Member = Claim->GetMemberShotInstance();
	Member->DefaultFOV = 65.f;
	Member->DefaultAspectRatio = 2.35f;
	Member->bDefaultConstrainAspectRatio = true;

	Fix.Tick(kDT);
	const FMinimalViewInfo& POV = Fix.Manager->ReadCachedView();
	TestEqual(TEXT("FOV carried"), POV.FOV, 65.f, kTol);
	TestEqual(TEXT("aspect ratio carried (was silently reset to struct default before)"),
		POV.AspectRatio, 2.35f, kTol);
	TestTrue(TEXT("aspect constraint carried"), POV.bConstrainAspectRatio);
	TestEqual(TEXT("projection stays perspective by default"),
		POV.ProjectionMode, TEnumAsByte<ECameraProjectionMode::Type>(ECameraProjectionMode::Perspective));
	return true;
}

// ── ② Orthographic lens carried end-to-end ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVOrthoLensTest,
	"OCF.Runtime.POVChannel.OrthographicLensCarried",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVOrthoLensTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestSingleMemberClaim* Claim = Fix.MakeFixedClaim(FVector(300, 0, 0), 100);
	UOCFShot* Member = Claim->GetMemberShotInstance();
	Member->DefaultProjectionMode = ECameraProjectionMode::Orthographic;
	Member->DefaultOrthoWidth = 1024.f;

	Fix.Tick(kDT);
	const FMinimalViewInfo& POV = Fix.Manager->ReadCachedView();
	TestEqual(TEXT("orthographic projection carried"),
		POV.ProjectionMode, TEnumAsByte<ECameraProjectionMode::Type>(ECameraProjectionMode::Orthographic));
	TestEqual(TEXT("ortho width carried"), POV.OrthoWidth, 1024.f, kTol);
	return true;
}

// ── ③ Lens blend math: engine-precedent rules + endpoint exactness (pure math, no world) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVLensBlendMathTest,
	"OCF.Runtime.POVChannel.LensBlendRules",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVLensBlendMathTest::RunTest(const FString& /*Parameters*/)
{
	FOCFPipelineState A;
	A.AspectRatio = 1.f;
	A.bConstrainAspectRatio = false;
	A.ProjectionMode = ECameraProjectionMode::Perspective;
	A.OrthoWidth = 400.f;
	FOCFWeightedPostProcess PPA;
	PPA.Settings.bOverride_VignetteIntensity = true;
	PPA.Settings.VignetteIntensity = 1.f;
	PPA.Weight = 1.f;
	A.PostProcessBlends.Add(PPA);

	FOCFPipelineState B;
	B.AspectRatio = 2.f;
	B.bConstrainAspectRatio = true;
	B.ProjectionMode = ECameraProjectionMode::Orthographic;
	B.OrthoWidth = 800.f;

	// Mid frames: aspect lerps, constrain ORs, projection steps at the midpoint, ortho width lerps,
	// A's PP entry fades with (1-alpha).
	const FOCFPipelineState Quarter = FOCFPipelineState::Blend(A, B, 0.25f);
	TestEqual(TEXT("aspect lerps"), Quarter.AspectRatio, 1.25f, KINDA_SMALL_NUMBER);
	TestTrue(TEXT("constrain ORs (engine BlendViewInfo precedent)"), Quarter.bConstrainAspectRatio);
	TestEqual(TEXT("projection holds the source side below the midpoint"),
		Quarter.ProjectionMode, TEnumAsByte<ECameraProjectionMode::Type>(ECameraProjectionMode::Perspective));
	TestEqual(TEXT("ortho width lerps"), Quarter.OrthoWidth, 500.f, KINDA_SMALL_NUMBER);
	TestEqual(TEXT("single-sided PP keeps one entry"), Quarter.PostProcessBlends.Num(), 1);
	TestEqual(TEXT("PP weight scales by (1-alpha)"), Quarter.PostProcessBlends[0].Weight, 0.75f, KINDA_SMALL_NUMBER);

	const FOCFPipelineState PastMid = FOCFPipelineState::Blend(A, B, 0.75f);
	TestEqual(TEXT("projection steps to the destination at/after the midpoint"),
		PastMid.ProjectionMode, TEnumAsByte<ECameraProjectionMode::Type>(ECameraProjectionMode::Orthographic));

	// Endpoint exactness extends to the new channels.
	const FOCFPipelineState AtA = FOCFPipelineState::Blend(A, B, 0.f);
	TestEqual(TEXT("alpha 0: exact source aspect"), AtA.AspectRatio, 1.f, KINDA_SMALL_NUMBER);
	TestFalse(TEXT("alpha 0: exact source constrain (no OR bleed)"), AtA.bConstrainAspectRatio);
	TestEqual(TEXT("alpha 0: exact source PP entry at full weight"), AtA.PostProcessBlends.Num(), 1);
	TestEqual(TEXT("alpha 0: PP weight untouched"), AtA.PostProcessBlends[0].Weight, 1.f, KINDA_SMALL_NUMBER);
	const FOCFPipelineState AtB = FOCFPipelineState::Blend(A, B, 1.f);
	TestEqual(TEXT("alpha 1: exact destination aspect"), AtB.AspectRatio, 2.f, KINDA_SMALL_NUMBER);
	TestEqual(TEXT("alpha 1: destination has no PP entries"), AtB.PostProcessBlends.Num(), 0);
	return true;
}

// ── ④ A Pose-solved PostProcess entry rides to the real camera cache ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVPostProcessWriteOutTest,
	"OCF.Runtime.POVChannel.PostProcessReachesCameraCache",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVPostProcessWriteOutTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestShot* Member = NewObject<UOCFTestShot>(Fix.World);
	UOCFTestPostProcessPoseSolver* Pose = NewObject<UOCFTestPostProcessPoseSolver>(Member);
	Pose->FixedPosition = FVector(300, 0, 0);
	Pose->VignetteIntensity = 0.8f;
	Member->PoseSolver = Pose;
	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
	Claim->SetMemberInstance(Member);
	Fix.Manager->RegisterClaim(Claim);
	Claim->Priority = 100;

	Fix.Tick(kDT);
	const FMinimalViewInfo& POV = Fix.Manager->ReadCachedView();
	TestEqual(TEXT("PP weight carried on the POV"), POV.PostProcessBlendWeight, 1.f, kTol);
	TestTrue(TEXT("the override flag survived the boundary"), (bool)POV.PostProcessSettings.bOverride_VignetteIntensity);
	TestEqual(TEXT("the override value survived the boundary"),
		POV.PostProcessSettings.VignetteIntensity, 0.8f, kTol);
	return true;
}

// ── ⑤ PostProcess crossfades through a Manager blend: the entry's weight follows (1-alpha) and
//       vanishes with its claim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVPostProcessCrossfadeTest,
	"OCF.Runtime.POVChannel.PostProcessCrossfadesInBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVPostProcessCrossfadeTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// A publishes PP; B does not.
	UOCFTestShot* MemberA = NewObject<UOCFTestShot>(Fix.World);
	UOCFTestPostProcessPoseSolver* PoseA = NewObject<UOCFTestPostProcessPoseSolver>(MemberA);
	PoseA->FixedPosition = FVector(0, 0, 0);
	MemberA->PoseSolver = PoseA;
	UOCFTestSingleMemberClaim* A = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
	A->SetMemberInstance(MemberA);
	Fix.Manager->RegisterClaim(A);
	A->Priority = 100;

	UOCFTestSingleMemberClaim* B = Fix.MakeFixedClaim(FVector(1000, 0, 0), 50);
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	Fix.Tick(kDT);   // A wins, PP at full weight
	TestEqual(TEXT("full PP weight while A owns the view"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 1.f, kTol);

	B->Priority = 200;
	Fix.Tick(kDT);   // switch frame: alpha 0 → endpoint-exact, PP still full
	TestEqual(TEXT("alpha 0 keeps the source PP exact"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 1.f, kTol);

	Fix.Tick(kDT);   // alpha = (1/60)/0.5 → PP weight = 1 - alpha
	const float ExpectedWeight = 1.f - (kDT / 0.5f);
	TestEqual(TEXT("mid-blend PP weight follows (1-alpha)"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, ExpectedWeight, 0.01f);

	for (int32 i = 0; i < 40; ++i) { Fix.Tick(kDT); }   // ride out
	TestEqual(TEXT("PP gone once the PP-less destination owns the view"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 0.f, kTol);
	return true;
}

// ── ⑥ The engine seed captures the REAL engine lens (manager defaults), not struct defaults ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPOVSeedCapturesLensTest,
	"OCF.Runtime.POVChannel.EngineSeedCapturesLens",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPOVSeedCapturesLensTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// Give the manager a distinctive default so the capture is provable.
	Fix.Manager->DefaultAspectRatio = 2.39f;

	Fix.Tick(kDT);   // no claims: engine POV produced, seed captured
	TestEqual(TEXT("seed captured the manager's default aspect ratio from the real POV"),
		Fix.Manager->ReadLastActiveEndpoint().PipelineState.AspectRatio, 2.39f, kTol);
	TestEqual(TEXT("seed FOV captured (manager default)"),
		Fix.Manager->ReadLastActiveEndpoint().PipelineState.FOV, Fix.Manager->DefaultFOV, kTol);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

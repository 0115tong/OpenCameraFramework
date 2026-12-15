// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Core/OCFBlendTypes.h"
#include "Camera/PlayerCameraManager.h"

#if WITH_DEV_AUTOMATION_TESTS

// ── FOCFBlendSession::GetAlpha — eased curves (pure) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendSessionAlphaTest,
	"OCF.Runtime.BlendSessionAlpha",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFBlendSessionAlphaTest::RunTest(const FString& /*Parameters*/)
{
	FOCFBlendSession S;

	// Degenerate duration short-circuits to fully blended.
	S.Duration = 0.f;
	TestEqual(TEXT("Zero-duration alpha is 1"), S.GetAlpha(), 1.f, KINDA_SMALL_NUMBER);

	S.Duration = 1.f;

	// Linear is the identity over the normalized time fraction.
	S.BlendType = EOCFBlendType::Linear;
	S.ElapsedTime = 0.25f;
	TestEqual(TEXT("Linear at 0.25"), S.GetAlpha(), 0.25f, KINDA_SMALL_NUMBER);

	// EaseInOut (exp 2) is non-linear: 0.5*pow(2t,2) below the midpoint.
	S.BlendType = EOCFBlendType::EaseInOut;
	S.ElapsedTime = 0.25f;
	TestNotEqual(TEXT("EaseInOut at 0.25 is eased (non-linear)"), S.GetAlpha(), 0.25f);
	TestEqual(TEXT("EaseInOut at 0.25 == 0.125"), S.GetAlpha(), 0.125f, 1e-4f);
	S.ElapsedTime = 0.5f;
	TestEqual(TEXT("EaseInOut midpoint == 0.5"), S.GetAlpha(), 0.5f, 1e-4f);
	S.ElapsedTime = 1.f;
	TestEqual(TEXT("EaseInOut endpoint == 1"), S.GetAlpha(), 1.f, 1e-4f);

	// Clamping past the end.
	S.ElapsedTime = 2.f;
	TestEqual(TEXT("Alpha clamps to 1 past duration"), S.GetAlpha(), 1.f, 1e-4f);

	return true;
}

// ── FViewTargetTransitionParams::GetBlendAlpha — Cubic easing (pure) ──
// Locks the contract ComputeOCFInfluenceWeight relies on: the engine composites
// POV with an eased (default Cubic) alpha, NOT raw linear time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFViewTargetCubicAlphaTest,
	"OCF.Runtime.ViewTargetBlendAlphaCubic",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFViewTargetCubicAlphaTest::RunTest(const FString& /*Parameters*/)
{
	FViewTargetTransitionParams P;
	P.BlendTime = 1.f;
	P.BlendFunction = VTBlend_Cubic;

	// CubicInterp(0,0,1,0,t) = 3t^2 - 2t^3
	const float A25 = P.GetBlendAlpha(0.25f);
	const float A75 = P.GetBlendAlpha(0.75f);

	TestNotEqual(TEXT("Cubic alpha at 0.25 is non-linear"), A25, 0.25f);
	TestEqual(TEXT("Cubic alpha at 0.25 == 0.15625"), A25, 0.15625f, 1e-3f);
	TestEqual(TEXT("Cubic alpha at 0.75 == 0.84375"), A75, 0.84375f, 1e-3f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

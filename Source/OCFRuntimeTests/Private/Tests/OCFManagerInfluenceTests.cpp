// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Camera/PlayerCameraManager.h"

#include "Tests/OCFManagerTestProxy.h"

#if WITH_DEV_AUTOMATION_TESTS

// ComputeOCFInfluenceWeight must report the engine's *eased* composite weight
// (BlendParams.GetBlendAlpha, default Cubic), not raw linear time. This locks
// the InfluenceWeight fix and guards against regression to linear DurationPct.
//
// The computation reads only manager members (produce status + engine blend
// params), so the proxy is created with NewObject — no world / spawn needed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFInfluenceWeightTest,
	"OCF.Runtime.InfluenceWeightEased",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFInfluenceWeightTest::RunTest(const FString& /*Parameters*/)
{
	AOCFManagerTestProxy* Mgr = NewObject<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("manager proxy created"), Mgr))
	{
		return false;
	}

	// DurationPct = 1 - BlendTimeToGo/BlendTime = 1 - 0.75 = 0.25 ; Cubic(0.25)=0.15625.
	Mgr->BlendParams.BlendTime = 1.0f;
	Mgr->BlendParams.BlendFunction = VTBlend_Cubic;
	Mgr->BlendTimeToGo = 0.75f;

	const float ExpectedEased = Mgr->BlendParams.GetBlendAlpha(0.25f); // 0.15625

	// Active / Yielded are hard endpoints regardless of blend state.
	Mgr->SetProduceStatus(EOCFProduceStatus::Active);
	TestEqual(TEXT("Active -> 1"), Mgr->ReadInfluenceWeight(), 1.0f, KINDA_SMALL_NUMBER);

	Mgr->SetProduceStatus(EOCFProduceStatus::Yielded);
	TestEqual(TEXT("Yielded -> 0"), Mgr->ReadInfluenceWeight(), 0.0f, KINDA_SMALL_NUMBER);

	// BlendingIn -> eased alpha (NOT linear 0.25).
	Mgr->SetProduceStatus(EOCFProduceStatus::BlendingIn);
	const float In = Mgr->ReadInfluenceWeight();
	TestEqual(TEXT("BlendingIn == eased alpha"), In, ExpectedEased, 1e-3f);
	TestNotEqual(TEXT("BlendingIn is eased, not raw linear 0.25"), In, 0.25f);
	TestEqual(TEXT("BlendingIn == 0.15625 (Cubic)"), In, 0.15625f, 1e-3f);

	// BlendingOut -> 1 - eased alpha.
	Mgr->SetProduceStatus(EOCFProduceStatus::BlendingOut);
	const float Out = Mgr->ReadInfluenceWeight();
	TestEqual(TEXT("BlendingOut == 1 - eased alpha"), Out, 1.0f - ExpectedEased, 1e-3f);
	TestEqual(TEXT("BlendingOut == 0.84375 (Cubic)"), Out, 0.84375f, 1e-3f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

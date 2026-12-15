// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Core/OCFPipelineState.h"
#include "Core/OCFTypes.h"
#include "Core/OCFBlendTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// FOCFPipelineState::Blend boundary math. The producer-declared continuity model
// rests on Blend(From, To, 0) == From EXACTLY — including under the hint-derived orientation paths that
// would otherwise violate it (PreserveLookAtFocus re-derives orientation; NoOrientationBlend snaps to B). Also
// locks the degenerate-focus fallback and the deterministic CustomBlendables merge.
// ─────────────────────────────────────────────────────────────

namespace OCFBlendMathTestUtil
{
	static FOCFPipelineState MakeEnd(const FVector& Pos, const FRotator& Rot, float FOV)
	{
		FOCFPipelineState S;
		S.RawPosition = Pos;
		S.FinalPosition = Pos;
		S.RawOrientation = Rot;
		S.FinalOrientation = Rot;
		S.FOV = FOV;
		return S;
	}

	static FOCFCustomBlendableEntry MakeBlendable(FName Key, float Value)
	{
		FOCFCustomBlendableEntry E;
		E.Key = Key;
		E.Value = Value;
		E.BlendRule = EOCFBlendableBlendRule::Lerp;
		return E;
	}
}

// ── ① Endpoint exactness under the hint paths: alpha 0 == A / alpha 1 == B, verbatim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendEndpointExactnessTest,
	"OCF.Runtime.BlendMath.EndpointExactUnderHints",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFBlendEndpointExactnessTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFBlendMathTestUtil;

	// A watches a focus WITH a composition offset: its actual orientation is NOT "look at focus", so a
	// focus-derived orientation at alpha 0 would visibly differ from A — the exact bug class this locks out.
	FOCFPipelineState A = MakeEnd(FVector(0, 0, 0), FRotator(0.f, 30.f, 0.f), 70.f);
	A.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);
	A.ReferenceLookAt.bValid = true;
	A.ReferenceLookAt.Value = FVector(1000, 0, 0);   // focus due +X; A's yaw 30 is offset from it

	FOCFPipelineState B = MakeEnd(FVector(500, 500, 0), FRotator(10.f, -90.f, 0.f), 90.f);
	B.ReferenceLookAt.bValid = true;
	B.ReferenceLookAt.Value = FVector(500, -500, 0);

	const FOCFPipelineState At0 = FOCFPipelineState::Blend(A, B, 0.f);
	TestTrue(TEXT("alpha 0 position == A"), At0.FinalPosition.Equals(A.FinalPosition, 0.f));
	TestTrue(TEXT("alpha 0 orientation == A (NOT focus-derived)"),
		At0.FinalOrientation.Equals(A.FinalOrientation, 1.e-6f));
	TestEqual(TEXT("alpha 0 FOV == A"), At0.FOV, A.FOV);
	TestEqual(TEXT("alpha 0 hint comes from A alone (no OR with B)"), At0.BlendHint, A.BlendHint);
	TestTrue(TEXT("alpha 0 carries A's focus"),
		At0.ReferenceLookAt.bValid && At0.ReferenceLookAt.Value.Equals(A.ReferenceLookAt.Value, 0.f));
	TestTrue(TEXT("alpha 0 is a normalized blend product (Raw == Final)"),
		At0.RawPosition.Equals(At0.FinalPosition, 0.f));
	TestTrue(TEXT("alpha 0 Correction == 0"), At0.PositionCorrection.IsNearlyZero());

	const FOCFPipelineState At1 = FOCFPipelineState::Blend(A, B, 1.f);
	TestTrue(TEXT("alpha 1 position == B"), At1.FinalPosition.Equals(B.FinalPosition, 0.f));
	TestTrue(TEXT("alpha 1 orientation == B"), At1.FinalOrientation.Equals(B.FinalOrientation, 1.e-6f));
	TestEqual(TEXT("alpha 1 FOV == B"), At1.FOV, B.FOV);
	TestEqual(TEXT("alpha 1 hint comes from B alone"), At1.BlendHint, B.BlendHint);

	// NoOrientationBlend snaps mid frames to B by design — but the alpha-0 endpoint must still be A.
	FOCFPipelineState A2 = MakeEnd(FVector(0, 0, 0), FRotator(0.f, 45.f, 0.f), 90.f);
	FOCFPipelineState B2 = MakeEnd(FVector(100, 0, 0), FRotator(0.f, -45.f, 0.f), 90.f);
	B2.BlendHint = static_cast<uint8>(EOCFBlendHint::NoOrientationBlend);

	const FOCFPipelineState N0 = FOCFPipelineState::Blend(A2, B2, 0.f);
	TestTrue(TEXT("NoOrientationBlend alpha 0 orientation == A"),
		N0.FinalOrientation.Equals(A2.FinalOrientation, 1.e-6f));
	const FOCFPipelineState NMid = FOCFPipelineState::Blend(A2, B2, 0.5f);
	TestTrue(TEXT("NoOrientationBlend mid frame orientation == B (the hint's own semantics)"),
		NMid.FinalOrientation.Equals(B2.FinalOrientation, 1.e-6f));
	return true;
}

// ── ② PreserveLookAtFocus degenerate geometry falls back to slerp (no NaN, no garbage basis) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendDegenerateFocusTest,
	"OCF.Runtime.BlendMath.DegenerateFocusFallsBackToSlerp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFBlendDegenerateFocusTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFBlendMathTestUtil;

	// Crossing endpoints: at alpha 0.5 the blended position and the blended focus coincide exactly.
	FOCFPipelineState A = MakeEnd(FVector(0, 0, 0), FRotator(0.f, 0.f, 0.f), 90.f);
	A.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);
	A.ReferenceLookAt.bValid = true;
	A.ReferenceLookAt.Value = FVector(100, 0, 0);

	FOCFPipelineState B = MakeEnd(FVector(100, 0, 0), FRotator(0.f, 90.f, 0.f), 90.f);
	B.ReferenceLookAt.bValid = true;
	B.ReferenceLookAt.Value = FVector(0, 0, 0);

	const FOCFPipelineState Mid = FOCFPipelineState::Blend(A, B, 0.5f);
	TestFalse(TEXT("camera-on-focus produces no NaN"), Mid.FinalOrientation.ContainsNaN());
	const FRotator ExpectedSlerp = FRotator(
		FQuat::Slerp(A.FinalOrientation.Quaternion(), B.FinalOrientation.Quaternion(), 0.5f));
	TestTrue(TEXT("camera-on-focus falls back to the plain slerp"),
		Mid.FinalOrientation.Equals(ExpectedSlerp, 1.e-3f));

	// Focus (nearly) straight above the camera: view axis parallel to the blended up → same fallback.
	FOCFPipelineState C = MakeEnd(FVector(0, 0, 0), FRotator(10.f, 0.f, 0.f), 90.f);
	C.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);
	C.ReferenceLookAt.bValid = true;
	C.ReferenceLookAt.Value = FVector(0, 0, 1000);

	FOCFPipelineState D = MakeEnd(FVector(0, 0, 0), FRotator(20.f, 0.f, 0.f), 90.f);
	D.ReferenceLookAt.bValid = true;
	D.ReferenceLookAt.Value = FVector(0, 0, 1000);

	const FOCFPipelineState UpMid = FOCFPipelineState::Blend(C, D, 0.5f);
	TestFalse(TEXT("focus-parallel-to-up produces no NaN"), UpMid.FinalOrientation.ContainsNaN());
	const FRotator ExpectedUpSlerp = FRotator(
		FQuat::Slerp(C.FinalOrientation.Quaternion(), D.FinalOrientation.Quaternion(), 0.5f));
	TestTrue(TEXT("focus-parallel-to-up falls back to the plain slerp"),
		UpMid.FinalOrientation.Equals(ExpectedUpSlerp, 1.e-3f));
	return true;
}

// ── ③ CustomBlendables: deterministic merge order + endpoint copy carries that end's entries verbatim ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendCustomBlendablesDeterminismTest,
	"OCF.Runtime.BlendMath.CustomBlendablesDeterministicMerge",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFBlendCustomBlendablesDeterminismTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFBlendMathTestUtil;

	FOCFPipelineState A = MakeEnd(FVector::ZeroVector, FRotator::ZeroRotator, 90.f);
	A.CustomBlendables = { MakeBlendable("X", 10.f), MakeBlendable("Y", 20.f) };

	FOCFPipelineState B = MakeEnd(FVector(100, 0, 0), FRotator::ZeroRotator, 90.f);
	B.CustomBlendables = { MakeBlendable("Y", 40.f), MakeBlendable("Z", 8.f) };

	// Mid frame: A-order first (merged), then B-only — same inputs, same order, every time.
	const FOCFPipelineState Mid = FOCFPipelineState::Blend(A, B, 0.5f);
	if (!TestEqual(TEXT("merged entry count"), Mid.CustomBlendables.Num(), 3)) return false;
	TestEqual(TEXT("order [0] = X (A order)"), Mid.CustomBlendables[0].Key, FName("X"));
	TestEqual(TEXT("order [1] = Y (A order, merged with B)"), Mid.CustomBlendables[1].Key, FName("Y"));
	TestEqual(TEXT("order [2] = Z (B-only appended in B order)"), Mid.CustomBlendables[2].Key, FName("Z"));
	TestEqual(TEXT("A-only lerps toward neutral 0"), Mid.CustomBlendables[0].Value, 5.f, 1.e-4f);
	TestEqual(TEXT("shared key lerps A->B"), Mid.CustomBlendables[1].Value, 30.f, 1.e-4f);
	TestEqual(TEXT("B-only lerps from neutral 0"), Mid.CustomBlendables[2].Value, 4.f, 1.e-4f);

	// Endpoints: exactly that end's own entries — no merged/faded phantoms from the other end.
	const FOCFPipelineState At0 = FOCFPipelineState::Blend(A, B, 0.f);
	if (!TestEqual(TEXT("alpha 0 entry count == A's"), At0.CustomBlendables.Num(), 2)) return false;
	TestEqual(TEXT("alpha 0 [0] = X at A's value"), At0.CustomBlendables[0].Value, 10.f, 1.e-4f);
	TestEqual(TEXT("alpha 0 [1] = Y at A's value"), At0.CustomBlendables[1].Value, 20.f, 1.e-4f);

	const FOCFPipelineState At1 = FOCFPipelineState::Blend(A, B, 1.f);
	if (!TestEqual(TEXT("alpha 1 entry count == B's"), At1.CustomBlendables.Num(), 2)) return false;
	TestEqual(TEXT("alpha 1 [0] = Y at B's value"), At1.CustomBlendables[0].Value, 40.f, 1.e-4f);
	TestEqual(TEXT("alpha 1 [1] = Z at B's value"), At1.CustomBlendables[1].Value, 8.f, 1.e-4f);
	return true;
}

// ── ④ Eased-alpha endpoint forcing: a custom curve that misses (0,0)/(1,1) cannot break the blend
// endpoint passthrough from ANY FOCFBlendPolicy source (policy rule / Claim fallback / intra-Claim
// pair) — every source funnels through OCFBlend::EaseAlpha. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendEasedAlphaEndpointForcingTest,
	"OCF.Runtime.BlendMath.CustomCurveEasedAlphaEndpointForced",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFBlendEasedAlphaEndpointForcingTest::RunTest(const FString& /*Parameters*/)
{
	FRuntimeFloatCurve BadCurve;
	FRichCurve* Rich = BadCurve.GetRichCurve();
	Rich->AddKey(0.f, 0.2f);   // misses (0,0)
	Rich->AddKey(1.f, 0.8f);   // misses (1,1)

	TestEqual(TEXT("T=0 forced to exactly 0"),
		OCFBlend::EaseAlpha(EOCFBlendType::Custom, BadCurve, 0.f), 0.f);
	TestEqual(TEXT("T=1 forced to exactly 1"),
		OCFBlend::EaseAlpha(EOCFBlendType::Custom, BadCurve, 1.f), 1.f);
	TestEqual(TEXT("negative T clamps to 0"),
		OCFBlend::EaseAlpha(EOCFBlendType::Custom, BadCurve, -0.5f), 0.f);
	TestEqual(TEXT("T past 1 clamps to 1"),
		OCFBlend::EaseAlpha(EOCFBlendType::Custom, BadCurve, 2.f), 1.f);
	TestEqual(TEXT("mid still follows the authored curve"),
		OCFBlend::EaseAlpha(EOCFBlendType::Custom, BadCurve, 0.5f), 0.5f, 1.e-3f);
	return true;
}

// ── ⑤ Same-side duplicate keys collapse deterministically: first-occurrence position,
// last-writer value — on the merge path AND the endpoint passthrough. A by-key consumer always reads
// one stable value; blend products never carry duplicate keys. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendDuplicateKeyCollapseTest,
	"OCF.Runtime.BlendMath.DuplicateKeysCollapseOrdered",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFBlendDuplicateKeyCollapseTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFBlendMathTestUtil;

	FOCFPipelineState A = MakeEnd(FVector::ZeroVector, FRotator::ZeroRotator, 90.f);
	A.CustomBlendables = { MakeBlendable("X", 1.f), MakeBlendable("Y", 2.f), MakeBlendable("X", 5.f) };

	FOCFPipelineState B = MakeEnd(FVector(100, 0, 0), FRotator::ZeroRotator, 90.f);
	B.CustomBlendables = { MakeBlendable("Y", 10.f) };

	// Merge path: X collapses to its LAST value (5) before blending against the absent side (neutral 0).
	const FOCFPipelineState Mid = FOCFPipelineState::Blend(A, B, 0.5f);
	if (!TestEqual(TEXT("no duplicate keys in the merged product"), Mid.CustomBlendables.Num(), 2)) return false;
	TestEqual(TEXT("[0] = X at first-occurrence position"), Mid.CustomBlendables[0].Key, FName("X"));
	TestEqual(TEXT("X blends from its LAST-writer value (5 -> 0 at 0.5)"), Mid.CustomBlendables[0].Value, 2.5f, 1.e-4f);
	TestEqual(TEXT("[1] = Y merged A->B"), Mid.CustomBlendables[1].Value, 6.f, 1.e-4f);

	// Endpoint passthrough: the same collapse applies — one X entry carrying the last-writer value.
	const FOCFPipelineState At0 = FOCFPipelineState::Blend(A, B, 0.f);
	if (!TestEqual(TEXT("endpoint product carries no duplicates"), At0.CustomBlendables.Num(), 2)) return false;
	TestEqual(TEXT("endpoint X = last writer"), At0.CustomBlendables[0].Value, 5.f, 1.e-4f);
	TestEqual(TEXT("endpoint Y untouched"), At0.CustomBlendables[1].Value, 2.f, 1.e-4f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

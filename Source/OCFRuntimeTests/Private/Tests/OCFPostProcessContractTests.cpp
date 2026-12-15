// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "Engine/Scene.h"
#include "UObject/UnrealType.h"

#include "Core/OCFRuntimeSettings.h"
#include "Core/OCFViewBoundPostProcess.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// PostProcess contract: engine-handoff weight clamp, array-order application (Base cached
// entries 0..N-2 + the LAST entry on the POV), camera-modifier coexistence, the view-bound
// contribution sanitizer (both produce paths, attribution dedup, blendable bypass), the EngineSeed
// passthrough exemption, and allowlist ↔ engine reflection integrity.
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.01f;

	FOCFWeightedPostProcess MakeVignetteEntry(float Intensity, float Weight)
	{
		FOCFWeightedPostProcess Entry;
		Entry.Settings.bOverride_VignetteIntensity = true;
		Entry.Settings.VignetteIntensity = Intensity;
		Entry.Weight = Weight;
		return Entry;
	}

	// Single-member claim wrapping a UOCFTestPPStackPoseSolver, registered with the fixture Manager.
	UOCFTestSingleMemberClaim* MakeStackClaim(FOCFGameWorldFixture& Fix, int32 Priority,
		UOCFTestPPStackPoseSolver*& OutSolver, const FVector& Position = FVector(300, 0, 0))
	{
		UOCFTestShot* Member = NewObject<UOCFTestShot>(Fix.World);
		OutSolver = NewObject<UOCFTestPPStackPoseSolver>(Member);
		OutSolver->FixedPosition = Position;
		Member->PoseSolver = OutSolver;
		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
		Claim->SetMemberInstance(Member);
		Fix.Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		return Claim;
	}
}

// ── ① Engine-handoff clamp: >1 clamps, negative and NaN deliver 0 — while the Pipeline State keeps
//       the authored value (blending / snapshots / diagnostics see what was written) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPHandoffClampTest,
	"OCF.Runtime.PostProcess.EngineHandoffClampsWeightButPreservesAuthoredValue",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPHandoffClampTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);

	Solver->Entries = { MakeVignetteEntry(0.8f, 2.f) };
	Fix.Tick(kDT);
	TestEqual(TEXT("weight >1 clamps to 1 at the handoff"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 1.f, kTol);
	TestEqual(TEXT("the authored value survives inside the Pipeline State"),
		Fix.Manager->ReadFinalPipelineState().PostProcessBlends[0].Weight, 2.f, kTol);

	Solver->Entries[0].Weight = -0.5f;
	Fix.Tick(kDT);
	TestEqual(TEXT("negative weight delivers 0"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 0.f, kTol);

	Solver->Entries[0].Weight = FMath::Sqrt(-1.f);   // NaN
	Fix.Tick(kDT);
	TestEqual(TEXT("non-finite weight delivers 0"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, 0.f, kTol);
	TestTrue(TEXT("the non-finite authored value is still visible internally"),
		FMath::IsNaN(Fix.Manager->ReadFinalPipelineState().PostProcessBlends[0].Weight));
	return true;
}

// ── ② Array order IS application order: a two-entry stack puts the LAST entry on the POV (applied
//       last by the engine) and entry 0 into the cached stack as Base (applied first) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPArrayOrderTest,
	"OCF.Runtime.PostProcess.ArrayOrderIsApplicationOrder",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPArrayOrderTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);
	Solver->Entries = { MakeVignetteEntry(0.3f, 1.f), MakeVignetteEntry(0.7f, 1.f) };

	Fix.Tick(kDT);
	TestEqual(TEXT("the LAST entry rides the POV (top of the stack)"),
		Fix.Manager->ReadCachedView().PostProcessSettings.VignetteIntensity, 0.7f, kTol);

	TArray<FPostProcessSettings> const* CachedSettings = nullptr;
	TArray<float> const* CachedWeights = nullptr;
	TArray<EViewTargetBlendOrder> const* CachedOrders = nullptr;
	Fix.Manager->GetCachedPostProcessBlends(CachedSettings, CachedWeights, CachedOrders);
	if (!TestEqual(TEXT("exactly one cached extra"), CachedSettings->Num(), 1)) return false;
	TestEqual(TEXT("entry 0 is the cached extra"), (*CachedSettings)[0].VignetteIntensity, 0.3f, kTol);
	TestEqual(TEXT("cached extra keeps its weight"), (*CachedWeights)[0], 1.f, kTol);
	TestEqual(TEXT("cached extra is VTBlendOrder_Base (applied before the POV entry)"),
		(int32)(*CachedOrders)[0], (int32)VTBlendOrder_Base);
	return true;
}

// ── ③ Blend crossfade under array-order application: mid-blend the DESTINATION entry rides the POV
//       (incoming arrives on top — the engine's own precedent) and the source fades in the cache ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPCrossfadeTailTest,
	"OCF.Runtime.PostProcess.BlendPutsDestinationOnTop",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPCrossfadeTailTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestPPStackPoseSolver* SolverA = nullptr;
	MakeStackClaim(Fix, 100, SolverA, FVector(0, 0, 0));
	SolverA->Entries = { MakeVignetteEntry(0.8f, 1.f) };

	UOCFTestPPStackPoseSolver* SolverB = nullptr;
	UOCFTestSingleMemberClaim* B = MakeStackClaim(Fix, 50, SolverB, FVector(1000, 0, 0));
	SolverB->Entries = { MakeVignetteEntry(0.2f, 1.f) };
	B->BlendPolicy.BlendDuration = 0.5f;
	B->BlendPolicy.BlendType = EOCFBlendType::Linear;

	Fix.Tick(kDT);   // A owns the view
	TestEqual(TEXT("A's entry rides the POV while A owns the view"),
		Fix.Manager->ReadCachedView().PostProcessSettings.VignetteIntensity, 0.8f, kTol);

	B->Priority = 200;
	Fix.Tick(kDT);   // switch frame: alpha 0 → endpoint-exact, still A
	TestEqual(TEXT("alpha 0 keeps the source exact on the POV"),
		Fix.Manager->ReadCachedView().PostProcessSettings.VignetteIntensity, 0.8f, kTol);

	Fix.Tick(kDT);   // mid-blend: alpha = kDT / 0.5
	const float Alpha = kDT / 0.5f;
	TestEqual(TEXT("mid-blend the DESTINATION entry rides the POV"),
		Fix.Manager->ReadCachedView().PostProcessSettings.VignetteIntensity, 0.2f, kTol);
	TestEqual(TEXT("POV weight follows alpha (incoming fades in on top)"),
		Fix.Manager->ReadCachedView().PostProcessBlendWeight, Alpha, kTol);

	TArray<FPostProcessSettings> const* CachedSettings = nullptr;
	TArray<float> const* CachedWeights = nullptr;
	TArray<EViewTargetBlendOrder> const* CachedOrders = nullptr;
	Fix.Manager->GetCachedPostProcessBlends(CachedSettings, CachedWeights, CachedOrders);
	if (!TestEqual(TEXT("the fading source is the one cached extra"), CachedSettings->Num(), 1)) return false;
	TestEqual(TEXT("cached source entry"), (*CachedSettings)[0].VignetteIntensity, 0.8f, kTol);
	TestEqual(TEXT("source weight follows (1-alpha)"), (*CachedWeights)[0], 1.f - Alpha, kTol);
	TestEqual(TEXT("source enters as Base (under the incoming POV entry)"),
		(int32)(*CachedOrders)[0], (int32)VTBlendOrder_Base);
	return true;
}

// ── ④ Camera-modifier coexistence: a UCameraModifier PP entry (the engine's gameplay screen FX
//       path) survives next to OCF's cached extra — modifiers land first, OCF appends after ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPModifierCoexistenceTest,
	"OCF.Runtime.PostProcess.CameraModifierEntriesCoexist",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPModifierCoexistenceTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UCameraModifier* Modifier = Fix.Manager->AddNewCameraModifier(UOCFTestPPCameraModifier::StaticClass());
	if (!TestNotNull(TEXT("modifier added"), Modifier)) return false;

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);
	Solver->Entries = { MakeVignetteEntry(0.3f, 1.f), MakeVignetteEntry(0.7f, 1.f) };

	Fix.Tick(kDT);
	TArray<FPostProcessSettings> const* CachedSettings = nullptr;
	TArray<float> const* CachedWeights = nullptr;
	TArray<EViewTargetBlendOrder> const* CachedOrders = nullptr;
	Fix.Manager->GetCachedPostProcessBlends(CachedSettings, CachedWeights, CachedOrders);
	if (!TestEqual(TEXT("modifier entry + OCF extra coexist in the cache"), CachedSettings->Num(), 2)) return false;
	TestEqual(TEXT("the modifier's entry lands first (added during Super)"),
		(*CachedSettings)[0].VignetteIntensity, 0.33f, kTol);
	TestEqual(TEXT("OCF's extra appends after"), (*CachedSettings)[1].VignetteIntensity, 0.3f, kTol);
	TestEqual(TEXT("OCF's POV entry is untouched by the modifier"),
		Fix.Manager->ReadCachedView().PostProcessSettings.VignetteIntensity, 0.7f, kTol);
	return true;
}

// ── ⑤ View-bound sanitizer: a non-view-bound override and a WeightedBlendable are structurally
//       stripped from the produced state (POV and internal alike), the allowed field survives, and
//       the attributed Error dedups per (claim, element) across frames ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPSanitizerStripsTest,
	"OCF.Runtime.PostProcess.SanitizerStripsNonViewBoundAuthoring",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPSanitizerStripsTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF view-bound PP boundary"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 2);

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);

	FOCFWeightedPostProcess Entry = MakeVignetteEntry(0.8f, 1.f);   // allowed field
	Entry.Settings.bOverride_WhiteTemp = true;                      // NOT view-bound (world grading)
	Entry.Settings.WhiteTemp = 10000.f;
	FWeightedBlendable Blendable;                                   // no override gate in the engine
	Blendable.Weight = 1.f;
	Blendable.Object = Solver;                                      // any object — stripped regardless
	Entry.Settings.WeightedBlendables.Array.Add(Blendable);
	Solver->Entries = { Entry };

	for (int32 i = 0; i < 3; ++i) { Fix.Tick(kDT); }   // three frames — the two Errors must not repeat

	const FMinimalViewInfo& POV = Fix.Manager->ReadCachedView();
	TestFalse(TEXT("the world-grading override was stripped from the POV"),
		(bool)POV.PostProcessSettings.bOverride_WhiteTemp);
	TestTrue(TEXT("the allowed view-bound field survived"),
		(bool)POV.PostProcessSettings.bOverride_VignetteIntensity);
	TestEqual(TEXT("its value is intact"), POV.PostProcessSettings.VignetteIntensity, 0.8f, kTol);
	TestEqual(TEXT("the blendable bypass was emptied"),
		POV.PostProcessSettings.WeightedBlendables.Array.Num(), 0);
	TestFalse(TEXT("the strip happened at production — the internal state is clean too"),
		(bool)Fix.Manager->ReadFinalPipelineState().PostProcessBlends[0].Settings.bOverride_WhiteTemp);
	return true;
}

// ── ⑥ The same-frame re-evaluation path is sanitized too: a resetting transition's re-produced
//       destination output crosses the same choke point (ProduceAndRecord), never a side door ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPSanitizerReEvalPathTest,
	"OCF.Runtime.PostProcess.SanitizerCoversSameFrameReEvaluation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPSanitizerReEvalPathTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF view-bound PP boundary"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestSingleMemberClaim* Source = Fix.MakeFixedClaim(FVector(0, 0, 0), 100);   // no PP
	(void)Source;

	UOCFTestPPStackPoseSolver* DestSolver = nullptr;
	UOCFTestSingleMemberClaim* Dest = MakeStackClaim(Fix, 50, DestSolver, FVector(500, 0, 0));
	FOCFWeightedPostProcess Entry = MakeVignetteEntry(0.6f, 1.f);
	Entry.Settings.bOverride_WhiteTemp = true;   // the illegal element — reported ONCE despite two paths
	Entry.Settings.WhiteTemp = 4000.f;
	DestSolver->Entries = { Entry };
	Dest->BlendPolicy.bHardCut = true;
	Dest->BlendPolicy.bResetDestNodeStates = true;   // forces the same-frame re-evaluation on the switch

	Fix.Tick(kDT);       // source wins; dest already produced (first sanitized path)
	Dest->Priority = 200;
	Fix.Tick(kDT);       // hard cut + reset → ReEvaluateClaim → ReplaceProposalForClaim ships

	TestTrue(TEXT("the destination owns the view after the hard cut"),
		Fix.Manager->GetCameraLocation().Equals(FVector(500, 0, 0), 0.1f));
	TestFalse(TEXT("the re-evaluated shipped frame is sanitized"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_WhiteTemp);
	TestTrue(TEXT("its allowed field survived the re-evaluation"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_VignetteIntensity);
	return true;
}

// ── ⑦ EngineSeed passthrough: seed capture is NOT sanitized — engine reality (world overrides,
//       blendables) crosses the boundary untouched, per the three-way split ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPSeedPassthroughTest,
	"OCF.Runtime.PostProcess.EngineSeedPassesThroughUnsanitized",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPSeedPassthroughTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	FMinimalViewInfo POV;
	POV.Location = FVector(1, 2, 3);
	POV.PostProcessBlendWeight = 1.f;
	POV.PostProcessSettings.bOverride_WhiteTemp = true;
	POV.PostProcessSettings.WhiteTemp = 9000.f;
	FWeightedBlendable Blendable;
	Blendable.Weight = 0.5f;
	Blendable.Object = Fix.Manager;
	POV.PostProcessSettings.WeightedBlendables.Array.Add(Blendable);

	Fix.Manager->SeedFromPOVForTest(POV);
	const FOCFPipelineState& Seeded = Fix.Manager->ReadLastActiveEndpoint().PipelineState;
	if (!TestEqual(TEXT("seed captured the POV post process"), Seeded.PostProcessBlends.Num(), 1)) return false;
	TestTrue(TEXT("world override passes through the seed untouched"),
		(bool)Seeded.PostProcessBlends[0].Settings.bOverride_WhiteTemp);
	TestEqual(TEXT("blendables pass through the seed untouched"),
		Seeded.PostProcessBlends[0].Settings.WeightedBlendables.Array.Num(), 1);
	return true;
}

// ── ⑧b Project widening takes effect: a validated bOverride_ name added in settings survives the
//        sanitizer — crossing the default boundary is possible, but only as a recorded config act ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPWideningTakesEffectTest,
	"OCF.Runtime.PostProcess.ProjectWideningTakesEffect",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPWideningTakesEffectTest::RunTest(const FString& /*Parameters*/)
{
	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFRuntimeSettings* Settings = GetMutableDefault<UOCFRuntimeSettings>();
	const TArray<FName> Saved = Settings->AdditionalViewBoundPostProcessOverrides;
	ON_SCOPE_EXIT { GetMutableDefault<UOCFRuntimeSettings>()->AdditionalViewBoundPostProcessOverrides = Saved; };
	Settings->AdditionalViewBoundPostProcessOverrides = { FName(TEXT("bOverride_ColorSaturation")) };

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);
	FOCFWeightedPostProcess Entry = MakeVignetteEntry(0.8f, 1.f);
	Entry.Settings.bOverride_ColorSaturation = true;   // grading — default-excluded, project-widened
	Entry.Settings.ColorSaturation = FVector4(2.f, 1.f, 1.f, 1.f);
	Solver->Entries = { Entry };

	Fix.Tick(kDT);
	TestTrue(TEXT("the widened grading field survives the sanitizer"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_ColorSaturation);
	TestTrue(TEXT("the default-allowed field is unaffected"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_VignetteIntensity);
	return true;
}

// ── ⑧c Invalid widening entries are rejected LOUDLY and fail CLOSED: the config Error names the
//        entry once (per config change, not per frame), and the intended field stays stripped ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPWideningValidationTest,
	"OCF.Runtime.PostProcess.InvalidWideningRejectedFailClosed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPWideningValidationTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedMessage(TEXT("OCF view-bound PP config"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 2);
	AddExpectedMessage(TEXT("OCF view-bound PP boundary"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFRuntimeSettings* Settings = GetMutableDefault<UOCFRuntimeSettings>();
	const TArray<FName> Saved = Settings->AdditionalViewBoundPostProcessOverrides;
	ON_SCOPE_EXIT { GetMutableDefault<UOCFRuntimeSettings>()->AdditionalViewBoundPostProcessOverrides = Saved; };
	Settings->AdditionalViewBoundPostProcessOverrides = {
		FName(TEXT("bOverride_ColourSaturation")),   // typo — resolves to nothing
		FName(TEXT("WhiteTemp")),                    // the VALUE field, not the bOverride_ flag
	};

	UOCFTestPPStackPoseSolver* Solver = nullptr;
	MakeStackClaim(Fix, 100, Solver);
	FOCFWeightedPostProcess Entry = MakeVignetteEntry(0.8f, 1.f);
	Entry.Settings.bOverride_WhiteTemp = true;   // the field the user THOUGHT "WhiteTemp" widened
	Entry.Settings.WhiteTemp = 9000.f;
	Solver->Entries = { Entry };

	for (int32 i = 0; i < 3; ++i) { Fix.Tick(kDT); }   // config Errors once per change, never per frame

	TestFalse(TEXT("fail-closed: the intended field is still stripped"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_WhiteTemp);
	TestTrue(TEXT("the default-allowed field is unaffected"),
		(bool)Fix.Manager->ReadCachedView().PostProcessSettings.bOverride_VignetteIntensity);
	return true;
}

// ── ⑧ Allowlist ↔ engine integrity: every framework-default name resolves to a real bOverride_
//       FBoolProperty on this engine version's FPostProcessSettings (renames fail HERE, not silently) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPPAllowlistResolvesTest,
	"OCF.Runtime.PostProcess.AllowlistResolves",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFPPAllowlistResolvesTest::RunTest(const FString& /*Parameters*/)
{
	const TArray<FName>& Allowlist = OCFViewBoundPP::GetFrameworkDefaultAllowlist();
	TestTrue(TEXT("allowlist is non-trivial"), Allowlist.Num() > 20);
	for (const FName& Name : Allowlist)
	{
		TestTrue(*FString::Printf(TEXT("[%s] is a bOverride_ name"), *Name.ToString()),
			Name.ToString().StartsWith(TEXT("bOverride_")));
		const FBoolProperty* Property = FindFProperty<FBoolProperty>(FPostProcessSettings::StaticStruct(), Name);
		TestNotNull(*FString::Printf(TEXT("[%s] resolves on FPostProcessSettings (engine rename?)"), *Name.ToString()),
			(const void*)Property);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

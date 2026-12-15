// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFCameraClaim.h"
#include "Claims/OCFMultiMemberCameraClaim.h"
#include "Claims/OCFVehicleClaim.h"
#include "Claims/OCFFixedCameraZoneClaim.h"
#include "Claims/OCFBestWatchClaim.h"
#include "Claims/OCFThirdPersonClaim.h"
#include "Manager/OCFManager.h"
#include "Core/OCFTypes.h"
#include "Core/OCFSolverDataTraits.h"
#include "GameFramework/Controller.h"
#include "OCFTestShotFixtures.generated.h"

class USplineComponent;

// ─────────────────────────────────────────────────────────────
// Test-only Shot fixture implementing multiple Solver Data Traits with
// configurable, deterministic NON-ZERO sources. Avoids UOCFThirdPersonShot's
// possess dependency (its GetControlRotation returns ZeroRotator unless the
// FollowTarget is a possessed APawn — which would make a first-frame snap test
// indistinguishable from the old zero-start damping bug).
// ─────────────────────────────────────────────────────────────

UCLASS()
class UOCFTestShot : public UOCFShot,
	public IOCFLookAtTargetTrait,
	public IOCFControlRotationSourceTrait,
	public IOCFTargetGroupTrait,
	public IOCFFollowTargetTrait,
	public IOCFAimInputTrait,
	public IOCFFixedTransformTrait,
	public IOCFSplineSourceTrait
{
	GENERATED_BODY()

public:
	// Test-only full-pipeline access (the snapshot determinism gate drives Pose -> Noise -> Finalize
	// through the real Shot entry, not a bare solver call).
	using UOCFShot::Evaluate;

	UPROPERTY()
	TObjectPtr<AActor> TestLookAtTarget = nullptr;

	FVector TestLookAtOffset = FVector::ZeroVector;

	FRotator TestControlRotation = FRotator::ZeroRotator;

	UPROPERTY()
	TArray<TObjectPtr<AActor>> TestGroup;

	TArray<float> TestWeights;

	UPROPERTY()
	TObjectPtr<AActor> TestFollowTarget = nullptr;

	FVector TestFollowOffset = FVector::ZeroVector;

	FVector2D TestAimInputDelta = FVector2D::ZeroVector;
	bool TestAimInputActive = false;

	FTransform TestFixedTransform = FTransform::Identity;

	UPROPERTY()
	TObjectPtr<USplineComponent> TestSpline = nullptr;

	float TestSplinePosition = 0.f;

	// IOCFLookAtTargetTrait
	virtual AActor* GetLookAtTarget_Implementation() const override { return TestLookAtTarget; }
	virtual FVector GetLookAtOffset_Implementation() const override { return TestLookAtOffset; }

	// IOCFFollowTargetTrait
	virtual AActor* GetFollowTarget_Implementation() const override { return TestFollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return TestFollowOffset; }

	// IOCFControlRotationSourceTrait
	virtual FRotator GetControlRotation_Implementation() const override { return TestControlRotation; }

	// IOCFAimInputTrait
	virtual FOCFAimInputSample ConsumeAimInput_Implementation() override
	{
		FOCFAimInputSample Sample;
		Sample.Delta = TestAimInputDelta;
		Sample.bActive = TestAimInputActive;
		TestAimInputDelta = FVector2D::ZeroVector;
		TestAimInputActive = false;
		return Sample;
	}

	// IOCFFixedTransformTrait
	virtual FTransform GetFixedTransform_Implementation() const override { return TestFixedTransform; }

	// IOCFSplineSourceTrait
	virtual USplineComponent* GetSplineSource_Implementation() const override { return TestSpline; }
	virtual float GetSplinePosition_Implementation() const override { return TestSplinePosition; }

	// IOCFTargetGroupTrait
	virtual TArray<AActor*> GetTargetGroup_Implementation() const override
	{
		TArray<AActor*> Out;
		Out.Reserve(TestGroup.Num());
		for (const TObjectPtr<AActor>& A : TestGroup)
		{
			Out.Add(A);
		}
		return Out;
	}
	virtual TArray<float> GetTargetWeights_Implementation() const override { return TestWeights; }

};

// ─────────────────────────────────────────────────────────────
// Test-only single-member Claim: the Manager Candidate that wraps a directly-assigned member Shot.
// Tests build the member instance by hand (rather than via MemberShotClass) and assign it, then drive the
// root's default single-member EvaluateClaim path. Candidate identity (Priority / ActivationOrder /
// BlendPolicy / CandidateStatus) is set on the Claim.
// ─────────────────────────────────────────────────────────────
UCLASS()
class UOCFTestSingleMemberClaim : public UOCFCameraClaim
{
	GENERATED_BODY()
public:
	void SetMemberInstance(UOCFShot* InMember) { MemberShotInstance = InMember; }

	// Test hook: drive the pre-evaluate reset on the winning Claim. The next EvaluateClaim then declares
	// Cut (continuity broken by the reset) with no Manager-level winner switch — exercises the Manager's
	// continuity composition.
	void ForceReset() { RequestPreEvaluateReset(); }

	// Test hooks for the frame-input snapshot contract.
	void TestCaptureFrameInput() { CaptureFrameInput(); }
	FOCFFrameInputSnapshot TestReadFrameInput() const { return GetFrameInput(); }
};

// Queued-registration fixture: Manager discovery is scripted (ResolveTo), so a test can hold the Claim in
// the "no resolvable Manager yet" state and release it at a chosen frame.
UCLASS()
class UOCFTestDeferredResolveClaim : public UOCFTestSingleMemberClaim
{
	GENERATED_BODY()
public:
	TWeakObjectPtr<AOCFManager> ResolveTo;

protected:
	virtual AOCFManager* ResolveManager() const override { return ResolveTo.Get(); }
};


// ─────────────────────────────────────────────────────────────
// Test-only multi-member Claim: orchestrates a fixed Members array, switching by SelectedIndex.
// The Members are stable instances (built once by the test) so reference identity detects a switch.
// ─────────────────────────────────────────────────────────────
UCLASS()
class UOCFTestTwoMemberClaim : public UOCFMultiMemberCameraClaim
{
	GENERATED_BODY()
public:
	UOCFTestTwoMemberClaim()
	{
		// Default = hard switch (so the step-6 contribution/switch-cut test sees a hard switch). Step-7
		// smooth-transition tests set IntraPolicy to a blend explicitly.
		IntraPolicy.bHardCut = true;
		IntraPolicy.BlendDuration = 0.f;
	}

	UPROPERTY()
	TArray<TObjectPtr<UOCFShot>> Members;

	int32 SelectedIndex = 0;
	FOCFBlendPolicy IntraPolicy;

	// Drive a full Claim evaluate (capture input + produce) and return the boundary result for inspection.
	FOCFClaimEvalResult TestEvaluate(float DeltaTime)
	{
		FOCFClaimEvalResult Result;
		EvaluateClaim(DeltaTime, Result);
		return Result;
	}

	// Test hook: a pre-evaluate reset request (a resetting transition / the first evaluation after a gap)
	// arriving between frames — exercises the local-blend dirty handling.
	void TestForceReset() { RequestPreEvaluateReset(); }

	// Set the final-output weight and fire the visible became/ceased — mirrors the Manager's post-output pass
	// (UpdateExpressionVisibility), so callback gating can be exercised without a live Manager. Call AFTER
	// TestEvaluate (which records this frame's contribution set).
	void TestDriveCallbacks(float Weight = 1.f)
	{
		FOCFClaimFrameContext Ctx;
		Ctx.ScreenRole = Weight > 0.f ? EOCFClaimScreenRole::Winner : EOCFClaimScreenRole::NotVisible;
		Ctx.FinalOutputWeight = Weight;
		SetFrameContext(Ctx);
		DriveExpressionCallbacks();
	}

protected:
	virtual UOCFShot* SelectActiveShot() override
	{
		return Members.IsValidIndex(SelectedIndex) ? Members[SelectedIndex].Get() : nullptr;
	}

	virtual FOCFBlendPolicy GetIntraTransitionPolicy(const UOCFShot* /*From*/, const UOCFShot* /*To*/) const override
	{
		return IntraPolicy;
	}
};

// Records the owner-possession hook (lifecycle-contract tests).
UCLASS()
class UOCFTestPossessionRecordingClaim : public UOCFTestSingleMemberClaim
{
	GENERATED_BODY()
public:
	int32 ChangeCount = 0;
	TWeakObjectPtr<AController> LastOld;
	TWeakObjectPtr<AController> LastNew;

protected:
	virtual void OnOwnerControllerChanged_Implementation(
		APawn* /*OwnerPawn*/, AController* OldController, AController* NewController) override
	{
		++ChangeCount;
		LastOld = OldController;
		LastNew = NewController;
	}
};

// Records expression became/ceased callbacks for the visible-contribution tests.
UCLASS()
class UOCFTestRecordingShot : public UOCFShot
{
	GENERATED_BODY()
public:
	int32 BecameCount = 0;
	int32 CeasedCount = 0;
	virtual void OnBecameActiveExpression_Implementation() override { ++BecameCount; }
	virtual void OnCeasedActiveExpression_Implementation() override { ++CeasedCount; }
};

// Produces a valid PipelineState but leaves Continuity Unknown — the dev-slip path the Manager must
// ensure on and conservatively treat as Cut. Deliberately bypasses the base single-member flow.
UCLASS()
class UOCFTestUnknownContinuityClaim : public UOCFCameraClaim
{
	GENERATED_BODY()
protected:
	virtual bool ProduceProposal(float /*DeltaTime*/, FOCFClaimEvalResult& OutResult) override
	{
		OutResult = FOCFClaimEvalResult();
		OutResult.PipelineState.RawPosition = FVector(42, 0, 0);
		OutResult.PipelineState.FinalPosition = FVector(42, 0, 0);
		OutResult.bProduced = true;
		// Continuity deliberately left Unknown.
		return true;
	}
};

// Exposes the concrete Vehicle Claim's protected expression-selection for a runtime selection test.
UCLASS()
class UOCFTestVehicleClaimProxy : public UOCFVehicleClaim
{
	GENERATED_BODY()
public:
	UOCFShot* TestSelect() { return SelectActiveShot(); }
	void TestCaptureFrameInput() { CaptureFrameInput(); }
	void TestInject(UOCFShot* Member) { InjectSelectedMemberInput(Member); }
};

// Exposes the Fixed-Camera-Zone Claim's protected slot creation + per-angle injection for a runtime test
// (drives EnsureSlotInstance / FindSlotForInstance / InjectSelectedMemberInput by index, avoiding the
// FGameplayTag-registration friction of the tag-based zone selection).
UCLASS()
class UOCFTestFixedZoneClaimProxy : public UOCFFixedCameraZoneClaim
{
	GENERATED_BODY()
public:
	UOCFShot* TestEnsureSlot(int32 Index) { return EnsureSlotInstance(Index); }
	void TestInject(UOCFShot* Member) { InjectSelectedMemberInput(Member); }
};

// Drives UOCFBestWatchClaim's probe-then-select pipeline with fixture members (PrefabAngles substitute the
// production AngleShotClass instancing) and scripted per-angle visibility — no collision world needed.
UCLASS()
class UOCFTestBestWatchClaimProxy : public UOCFBestWatchClaim
{
	GENERATED_BODY()
public:
	// Index-aligned with AngleAnchors; consumed by the CreateAngleInstance override below.
	UPROPERTY()
	TArray<TObjectPtr<UOCFShot>> PrefabAngles;

	// Angles scripted as "subject occluded" for IsSubjectVisibleFrom.
	TSet<int32> OccludedAngleIndices;

	FOCFClaimEvalResult TestEvaluate(float DeltaTime)
	{
		FOCFClaimEvalResult Result;
		EvaluateClaim(DeltaTime, Result);
		return Result;
	}

	UOCFShot* TestGetAngleInstance(int32 Index) { return EnsureAngleInstance(Index); }

protected:
	virtual UOCFShot* CreateAngleInstance(int32 Index) override
	{
		return PrefabAngles.IsValidIndex(Index) ? PrefabAngles[Index].Get() : nullptr;
	}

	virtual bool IsSubjectVisibleFrom(const UOCFShot* Member, const FVector& /*ViewPosition*/) const override
	{
		const int32 Index = AngleInstances.IndexOfByPredicate(
			[Member](const TObjectPtr<UOCFShot>& Entry) { return Entry.Get() == Member; });
		return !OccludedAngleIndices.Contains(Index);
	}
};

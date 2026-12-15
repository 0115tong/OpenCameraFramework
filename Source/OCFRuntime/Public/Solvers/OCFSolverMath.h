// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameFramework/Actor.h"
#include "OCFSolverMath.generated.h"

// ─────────────────────────────────────────────────────────────
// Shared solver math toolbox.
//
// Pose solvers are written per gameplay intent and do NOT share base classes
// (Solvers are standalone, not built for reuse); the math they have in common
// lives here as stateless statics instead. BlueprintCallable so BP-subclassed
// Pose solvers can reach the same primitives (the Blueprint extension path).
//
// Everything here is a pure function of its inputs — cross-frame state
// (damped caches, accumulated offsets) stays inside the calling solver.
// ─────────────────────────────────────────────────────────────

UCLASS()
class OCFRUNTIME_API UOCFSolverMath : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Look orientation from a camera position toward a focus point, solved in the
	// given up frame (never the implicit world Z).
	UFUNCTION(BlueprintPure, Category = "OCF|SolverMath")
	static FRotator SolveLookAtOrientation(const FVector& From, const FVector& Focus, const FVector& Up)
	{
		return FRotationMatrix::MakeFromXZ(Focus - From, Up).Rotator();
	}

	// Frame-rate-independent exponential orientation damping (quaternion slerp).
	// SmoothingTime <= 0 → snap to Ideal.
	static FQuat ExpSlerp(const FQuat& Current, const FQuat& Ideal, float DeltaTime, float SmoothingTime)
	{
		if (SmoothingTime <= 0.f) return Ideal;
		const float Alpha = 1.f - FMath::Exp(-DeltaTime / SmoothingTime);
		return FQuat::Slerp(Current, Ideal, Alpha);
	}

	UFUNCTION(BlueprintPure, Category = "OCF|SolverMath")
	static FRotator ExpSlerpRotator(const FRotator& Current, const FRotator& Ideal, float DeltaTime, float SmoothingTime)
	{
		return ExpSlerp(Current.Quaternion(), Ideal.Quaternion(), DeltaTime, SmoothingTime).Rotator();
	}

	// Weighted centroid of a target group. Invalid actors are skipped; missing weights
	// default to 1. Returns false when no valid weighted target exists.
	UFUNCTION(BlueprintPure, Category = "OCF|SolverMath")
	static bool WeightedCentroid(const TArray<AActor*>& Targets, const TArray<float>& Weights, FVector& OutCentroid)
	{
		FVector Centroid = FVector::ZeroVector;
		float TotalWeight = 0.f;
		for (int32 i = 0; i < Targets.Num(); ++i)
		{
			if (!IsValid(Targets[i])) continue;
			const float W = Weights.IsValidIndex(i) ? FMath::Max(Weights[i], 0.f) : 1.f;
			Centroid += Targets[i]->GetActorLocation() * W;
			TotalWeight += W;
		}
		if (TotalWeight <= 0.f) return false;
		OutCentroid = Centroid / TotalWeight;
		return true;
	}

	// ZoomOnly group-framing FOV fit: projects each target into the camera basis and fits the
	// group's tangent extent into the frame. Targets at or behind MinFitDepth are excluded
	// (they would blow the FOV up / go negative). Returns false when nothing is fittable —
	// the caller decides the hold-last-good policy.
	UFUNCTION(BlueprintPure, Category = "OCF|SolverMath")
	static bool FitGroupFOV(const TArray<AActor*>& Targets, const FTransform& CameraTransform,
		float AssumedTargetRadius, float AspectRatio, float FramingSize,
		float MinFOV, float MaxFOV, float MinFitDepth, float& OutFOV)
	{
		float MaxTanH = 0.f, MaxTanV = 0.f;
		bool bAnyFit = false;
		for (AActor* Target : Targets)
		{
			if (!IsValid(Target)) continue;
			const FVector Local = CameraTransform.InverseTransformPosition(Target->GetActorLocation());
			if (Local.X <= MinFitDepth) continue;
			bAnyFit = true;
			const float InvDepth = 1.f / Local.X;
			MaxTanH = FMath::Max(MaxTanH, (FMath::Abs(Local.Y) + AssumedTargetRadius) * InvDepth);
			MaxTanV = FMath::Max(MaxTanV, (FMath::Abs(Local.Z) + AssumedTargetRadius) * InvDepth);
		}
		if (!bAnyFit) return false;

		// Tangent-space fit (stable at large angles): vertical extent needs Aspect× more horizontal
		// tangent to fit the horizontal FOV. FramingSize divides the tangent.
		const float Framing = FMath::Max(FramingSize, 0.01f);
		const float RequiredTanHalf = FMath::Max(MaxTanH, MaxTanV * AspectRatio) / Framing;
		OutFOV = FMath::Clamp(FMath::RadiansToDegrees(2.f * FMath::Atan(RequiredTanHalf)), MinFOV, MaxFOV);
		return true;
	}

	// One integration step for a solver-owned pan/tilt look offset: accumulate the active delta
	// (or run the idle/recenter path), clamp tilt to the pitch limits, wrap pan into (-180, 180]
	// so it never accumulates unbounded and recentering always takes the short arc.
	UFUNCTION(BlueprintCallable, Category = "OCF|SolverMath")
	static void IntegratePanTilt(UPARAM(ref) FVector2D& PanTilt, UPARAM(ref) float& IdleTime,
		const FVector2D& Delta, bool bActive, float DeltaTime,
		bool bEnableRecentering, float RecenterWaitTime, float RecenterSmoothingTime,
		float MinPitch, float MaxPitch)
	{
		if (bActive)
		{
			PanTilt += Delta;
			IdleTime = 0.f;
		}
		else
		{
			IdleTime += DeltaTime;
			if (bEnableRecentering && IdleTime >= RecenterWaitTime)
			{
				FMath::ExponentialSmoothingApprox(PanTilt, FVector2D::ZeroVector, DeltaTime, RecenterSmoothingTime);
			}
		}
		PanTilt.Y = FMath::Clamp(PanTilt.Y, MinPitch, MaxPitch);
		PanTilt.X = FRotator::NormalizeAxis(PanTilt.X);
	}
};

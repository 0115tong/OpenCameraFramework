// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ClassViewerFilter.h"
#include "Core/OCFTypes.h"

// ─────────────────────────────────────────────────────────────
// L1 Picker Filters
//   Injected into the inline-new class picker of a UOCFShot's solver slots
//   via FPropertyRestriction::AddClassFilter. The owning IDetailCustomization
//   knows each slot's Stage statically (slot position == Stage identity), so
//   the Stage dimension is passed in per slot; the Trait dimension is read from
//   the candidate's CDO and matched against the owning Shot's implemented Traits.
// ─────────────────────────────────────────────────────────────

// Stage + Trait dimension filter for the four UOCFSolver slots.
class FOCFSolverPickerFilter : public IClassViewerFilter
{
public:
	FOCFSolverPickerFilter(EOCFStage InTargetStage, TWeakObjectPtr<UClass> InShotClass)
		: TargetStage(InTargetStage)
		, ShotClass(InShotClass)
	{}

	virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions,
		const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override;

	virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions,
		const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
		TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override;

private:
	EOCFStage TargetStage;
	TWeakObjectPtr<UClass> ShotClass;
};

// Trait-only filter for the Extensions array (no Stage dimension).
class FOCFExtensionPickerFilter : public IClassViewerFilter
{
public:
	explicit FOCFExtensionPickerFilter(TWeakObjectPtr<UClass> InShotClass)
		: ShotClass(InShotClass)
	{}

	virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions,
		const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override;

	virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions,
		const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
		TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override;

private:
	TWeakObjectPtr<UClass> ShotClass;
};

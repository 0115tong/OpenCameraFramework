// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "OCFSolverPickerFilter.h"
#include "Core/OCFSolver.h"
#include "Core/OCFExtension.h"

namespace
{
	bool IsSelectableConcreteClass(const UClass* InClass)
	{
		return InClass
			&& !InClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists);
	}

	// AND across all required Traits: the owning Shot class must implement each one.
	bool ShotImplementsAllTraits(const UClass* ShotClass, const TArray<UClass*>& RequiredTraits)
	{
		if (!ShotClass) return false;
		for (const UClass* Trait : RequiredTraits)
		{
			if (!Trait) continue;
			if (!ShotClass->ImplementsInterface(Trait)) return false;
		}
		return true;
	}
}

// ── Solver filter ──

bool FOCFSolverPickerFilter::IsClassAllowed(const FClassViewerInitializationOptions& /*InInitOptions*/,
	const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> /*InFilterFuncs*/)
{
	// Manual guard — ClassViewer filters are AND, but execution order is not guaranteed,
	// so do not assume the built-in inline filter already excluded non-Solver candidates.
	if (!InClass || !InClass->IsChildOf(UOCFSolver::StaticClass())) return false;
	if (!IsSelectableConcreteClass(InClass)) return false;

	const UOCFSolver* CDO = InClass->GetDefaultObject<UOCFSolver>();
	if (!CDO) return false;

	// Stage dimension: candidate's declared Stage must match this slot's Stage.
	if (CDO->GetStage() != TargetStage) return false;

	// Trait dimension: Shot must implement every Trait the Solver requires.
	return ShotImplementsAllTraits(ShotClass.Get(), CDO->GetRequiredTraits());
}

bool FOCFSolverPickerFilter::IsUnloadedClassAllowed(const FClassViewerInitializationOptions& /*InInitOptions*/,
	const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
	TSharedRef<FClassViewerFilterFuncs> /*InFilterFuncs*/)
{
	// Unloaded BP: no CDO to read Stage/Traits. Lenient pass on base-class membership only;
	// L2 inline warning + L3 save-time validation are the backstop once the class is loaded.
	return InUnloadedClassData->IsChildOf(UOCFSolver::StaticClass());
}

// ── Extension filter ──

bool FOCFExtensionPickerFilter::IsClassAllowed(const FClassViewerInitializationOptions& /*InInitOptions*/,
	const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> /*InFilterFuncs*/)
{
	if (!InClass || !InClass->IsChildOf(UOCFExtension::StaticClass())) return false;
	if (!IsSelectableConcreteClass(InClass)) return false;

	const UOCFExtension* CDO = InClass->GetDefaultObject<UOCFExtension>();
	if (!CDO) return false;

	// Extensions have no Stage dimension — Trait dimension only.
	return ShotImplementsAllTraits(ShotClass.Get(), CDO->GetRequiredTraits());
}

bool FOCFExtensionPickerFilter::IsUnloadedClassAllowed(const FClassViewerInitializationOptions& /*InInitOptions*/,
	const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
	TSharedRef<FClassViewerFilterFuncs> /*InFilterFuncs*/)
{
	return InUnloadedClassData->IsChildOf(UOCFExtension::StaticClass());
}

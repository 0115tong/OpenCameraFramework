// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class IDetailLayoutBuilder;

// ─────────────────────────────────────────────────────────────
// L1 Picker Filter + L2 Inline correction for UOCFShot.
//   Registered on the UOCFShot base class, so it applies to every C++/BP subclass.
//   - L1: injects per-slot IClassViewerFilter restrictions (Stage + Trait dimensions).
//   - L2: adds category-level warning rows for empty required slots, empty identity
//         tag, and Trait mismatches on assembled Solvers/Extensions.
// ─────────────────────────────────────────────────────────────
class FOCFShotDetailsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};

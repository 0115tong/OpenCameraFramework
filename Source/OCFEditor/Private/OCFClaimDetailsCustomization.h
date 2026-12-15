// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

// ─────────────────────────────────────────────────────────────
// L2 Details Customization for UOCFCameraClaim (and all subclasses)
//   Renders inline validation hints/warnings from OCFClaimValidation::GatherClaimIssues
//   directly inside the Details panel while authoring Claim components in Blueprints or levels.
// ─────────────────────────────────────────────────────────────
class FOCFClaimDetailsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};

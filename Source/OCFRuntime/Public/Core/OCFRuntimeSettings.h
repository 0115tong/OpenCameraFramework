// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "OCFRuntimeSettings.generated.h"

// ─────────────────────────────────────────────────────────────
// Project-facing OCF runtime configuration (Project Settings → Plugins → Open Camera Framework).
// ─────────────────────────────────────────────────────────────

UCLASS(config = Game, defaultconfig, meta = (DisplayName = "Open Camera Framework"))
class OCFRUNTIME_API UOCFRuntimeSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return FName(TEXT("Plugins")); }

	// WIDENS the view-bound PostProcess boundary: OCF Claims may only author the
	// view-bound slice of FPostProcessSettings — the framework's default allowlist covers ARTISTIC
	// EXPRESSION parameters (DoF, vignette, film grain, bloom intensity + dirt, lens flares,
	// chromatic aberration, physical camera exposure, motion blur feel) and deliberately EXCLUDES
	// color grading / white balance / LUTs / every world-look field AND renderer policy switches
	// (quality tiers, algorithm selections, performance thresholds — e.g. bOverride_MobileHQGaussian,
	// bOverride_DepthOfFieldUseHairDepth, bOverride_MotionBlurPerObjectSize). Crossing either line is
	// a per-project decision, recorded here as additional bOverride_ flag names
	// (e.g. "bOverride_ColorSaturation"). Entries are VALIDATED at first use: a name that is not a
	// real bOverride_ flag of this engine version's FPostProcessSettings is ignored with an Error
	// (fail-closed — bad config can never open the boundary). Everything outside the combined
	// allowlist is structurally stripped from Claim output at production time with an attributed Error.
	UPROPERTY(EditAnywhere, config, Category = "View-Bound PostProcess")
	TArray<FName> AdditionalViewBoundPostProcessOverrides;
};

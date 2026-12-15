// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Core/OCFViewBoundPostProcess.h"

#include "Core/OCFPipelineState.h"
#include "Core/OCFRuntimeSettings.h"
#include "Engine/Scene.h"
#include "UObject/UnrealType.h"
#include "OCFRuntimeModule.h"

namespace
{
	// Every bOverride_ FBoolProperty of FPostProcessSettings, reflected once. FBoolProperty handles
	// the bitfield layout, so reads/writes below are mask-correct.
	struct FOverrideFlagCache
	{
		TArray<FBoolProperty*> Flags;

		FOverrideFlagCache()
		{
			for (TFieldIterator<FProperty> It(FPostProcessSettings::StaticStruct()); It; ++It)
			{
				FBoolProperty* Bool = CastField<FBoolProperty>(*It);
				if (Bool && Bool->GetName().StartsWith(TEXT("bOverride_")))
				{
					Flags.Add(Bool);
				}
			}
		}
	};

	FOverrideFlagCache& GetFlagCache()
	{
		static FOverrideFlagCache Cache;
		return Cache;
	}

	// Combined allowlist = framework default + VALIDATED project widening. Rebuilt when the settings
	// array changes (editor iteration); the snapshot compare is a few FNames per call. Game-thread only.
	const TSet<FName>& GetAllowedSet()
	{
		static TSet<FName> Allowed;
		static TArray<FName> WideningSnapshot;
		static bool bBuilt = false;

		const TArray<FName>& Widening = GetDefault<UOCFRuntimeSettings>()->AdditionalViewBoundPostProcessOverrides;
		if (!bBuilt || WideningSnapshot != Widening)
		{
			bBuilt = true;
			WideningSnapshot = Widening;
			Allowed.Reset();
			Allowed.Append(OCFViewBoundPP::GetFrameworkDefaultAllowlist());

			// Project widening is validated, never trusted: a name must be a real bOverride_ flag of
			// THIS engine version's FPostProcessSettings. Anything else — typo, missing prefix, a
			// field renamed by an engine upgrade — is rejected LOUDLY: a silent dead entry would read
			// as "widened" while the sanitizer keeps stripping the intended field. Fail-closed either
			// way: bad config can only fail to widen, never open the boundary. Logged once per
			// rebuild (i.e. once per config change), so a mistake cannot spam per frame.
			for (const FName& Name : Widening)
			{
				const bool bResolvesToOverrideFlag =
					Name.ToString().StartsWith(TEXT("bOverride_")) &&
					FindFProperty<FBoolProperty>(FPostProcessSettings::StaticStruct(), Name) != nullptr;
				if (bResolvesToOverrideFlag)
				{
					Allowed.Add(Name);
				}
				else
				{
					UE_LOG(LogOpenCamera, Error,
						TEXT("OCF view-bound PP config: AdditionalViewBoundPostProcessOverrides entry [%s] is not a bOverride_ flag of FPostProcessSettings on this engine version — ignored (typo? missing bOverride_ prefix? renamed by an engine upgrade?)."),
						*Name.ToString());
					ensureMsgf(GIsAutomationTesting,
						TEXT("OCF view-bound PP config: invalid widening entry [%s]."), *Name.ToString());
				}
			}
		}
		return Allowed;
	}
}

const TArray<FName>& OCFViewBoundPP::GetFrameworkDefaultAllowlist()
{
	// SELECTION CRITERION: an entry must be an ARTISTIC EXPRESSION parameter — meaningful to
	// interpolate, plausibly different per shot. Algorithm selections, quality tiers and performance
	// thresholds are renderer/TA policy and stay OUT even when the engine files them under a "Lens"
	// category (precedents: bMobileHQGaussian is a mobile quality tier, DepthOfFieldUseHairDepth a
	// CoC depth-source algorithm choice, MotionBlurPerObjectSize a velocity-pass draw-call
	// threshold — projects that need them widen explicitly). Deliberately absent likewise: color
	// grading, white balance, LUTs, tonemapper/film, exposure METHOD/metering, AO/GI/reflections,
	// path tracing — the world-look surface. Every name is verified against the engine's
	// FPostProcessSettings by OCF.Runtime.PostProcess.AllowlistResolves.
	static const TArray<FName> List = {
		// Vignette / fringe
		FName(TEXT("bOverride_VignetteIntensity")),
		FName(TEXT("bOverride_SceneFringeIntensity")),
		FName(TEXT("bOverride_ChromaticAberrationStartOffset")),
		// Film grain
		FName(TEXT("bOverride_FilmGrainIntensity")),
		FName(TEXT("bOverride_FilmGrainIntensityShadows")),
		FName(TEXT("bOverride_FilmGrainIntensityMidtones")),
		FName(TEXT("bOverride_FilmGrainIntensityHighlights")),
		FName(TEXT("bOverride_FilmGrainShadowsMax")),
		FName(TEXT("bOverride_FilmGrainHighlightsMin")),
		FName(TEXT("bOverride_FilmGrainHighlightsMax")),
		FName(TEXT("bOverride_FilmGrainTexelSize")),
		FName(TEXT("bOverride_FilmGrainTexture")),
		// Bloom intensity + lens dirt (not the bloom METHOD — that is a rendering decision)
		FName(TEXT("bOverride_BloomIntensity")),
		FName(TEXT("bOverride_BloomThreshold")),
		FName(TEXT("bOverride_BloomDirtMask")),
		FName(TEXT("bOverride_BloomDirtMaskIntensity")),
		FName(TEXT("bOverride_BloomDirtMaskTint")),
		// Lens flares
		FName(TEXT("bOverride_LensFlareIntensity")),
		FName(TEXT("bOverride_LensFlareTint")),
		FName(TEXT("bOverride_LensFlareTints")),
		FName(TEXT("bOverride_LensFlareBokehSize")),
		FName(TEXT("bOverride_LensFlareBokehShape")),
		FName(TEXT("bOverride_LensFlareThreshold")),
		// Depth of field (the whole focus expression)
		FName(TEXT("bOverride_DepthOfFieldFocalDistance")),
		FName(TEXT("bOverride_DepthOfFieldFstop")),
		FName(TEXT("bOverride_DepthOfFieldMinFstop")),
		FName(TEXT("bOverride_DepthOfFieldBladeCount")),
		FName(TEXT("bOverride_DepthOfFieldSensorWidth")),
		FName(TEXT("bOverride_DepthOfFieldSqueezeFactor")),
		FName(TEXT("bOverride_DepthOfFieldDepthBlurRadius")),
		FName(TEXT("bOverride_DepthOfFieldDepthBlurAmount")),
		FName(TEXT("bOverride_DepthOfFieldFocalRegion")),
		FName(TEXT("bOverride_DepthOfFieldNearTransitionRegion")),
		FName(TEXT("bOverride_DepthOfFieldFarTransitionRegion")),
		FName(TEXT("bOverride_DepthOfFieldScale")),
		FName(TEXT("bOverride_DepthOfFieldNearBlurSize")),
		FName(TEXT("bOverride_DepthOfFieldFarBlurSize")),
		FName(TEXT("bOverride_DepthOfFieldOcclusion")),
		FName(TEXT("bOverride_DepthOfFieldSkyFocusDistance")),
		FName(TEXT("bOverride_DepthOfFieldVignetteSize")),
		// Physical camera exposure expression (not the exposure method / metering)
		FName(TEXT("bOverride_CameraShutterSpeed")),
		FName(TEXT("bOverride_CameraISO")),
		FName(TEXT("bOverride_AutoExposureBias")),
		// Motion blur (shutter feel; TargetFPS is the film-look normalization, an expression choice)
		FName(TEXT("bOverride_MotionBlurAmount")),
		FName(TEXT("bOverride_MotionBlurMax")),
		FName(TEXT("bOverride_MotionBlurTargetFPS")),
	};
	return List;
}

void OCFViewBoundPP::SanitizeAuthoredContribution(FOCFPipelineState& State, TArray<FName>& OutStripped)
{
	const TSet<FName>& Allowed = GetAllowedSet();
	for (FOCFWeightedPostProcess& Entry : State.PostProcessBlends)
	{
		for (FBoolProperty* Flag : GetFlagCache().Flags)
		{
			if (Flag->GetPropertyValue_InContainer(&Entry.Settings) && !Allowed.Contains(Flag->GetFName()))
			{
				Flag->SetPropertyValue_InContainer(&Entry.Settings, false);
				OutStripped.AddUnique(Flag->GetFName());
			}
		}

		// WeightedBlendables carry NO override gate — the engine executes any IBlendableInterface in
		// them unconditionally (FSceneView::OverridePostProcessSettings). An authored contribution
		// never ships blendables; the volume / modifier systems own that surface.
		if (Entry.Settings.WeightedBlendables.Array.Num() > 0)
		{
			Entry.Settings.WeightedBlendables.Array.Empty();
			OutStripped.AddUnique(FName(TEXT("WeightedBlendables")));
		}

#if WITH_EDITORONLY_DATA
		// Editor-only, transient preview hook — defensively cleared so an editor session can never
		// leak a previewed blendable through a Claim's output.
		if (Entry.Settings.PreviewBlendable)
		{
			Entry.Settings.PreviewBlendable = nullptr;
			OutStripped.AddUnique(FName(TEXT("PreviewBlendable")));
		}
#endif
	}
}

// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Core/OCFPipelineState.h"
#include "OCFRuntimeModule.h"

// ─────────────────────────────────────────────────────────────
// FOCFChannelSnapshot
// ─────────────────────────────────────────────────────────────

void FOCFChannelSnapshot::CaptureFrom(FOCFPipelineState& State, uint8 LegalChannelMask)
{
	RawPosition = State.RawPosition;
	RawOrientation = State.RawOrientation;
	PositionCorrection = State.PositionCorrection;
	OrientationCorrection = State.OrientationCorrection;
	ReferenceUp = State.ReferenceUp;             // 'Reference' channel
	ReferenceLookAt = State.ReferenceLookAt;
	AspectRatio = State.AspectRatio;             // Lens channel
	bConstrainAspectRatio = State.bConstrainAspectRatio;
	ProjectionMode = State.ProjectionMode;
	OrthoWidth = State.OrthoWidth;

	// PostProcess is MOVED, never deep-copied (multi-KB payload; see the field comment). Mask-external
	// call: the callee runs against an empty array — unreadable and exactly diffable. Mask-legal call:
	// nothing to capture, the channel needs no diff or rollback.
	if (!(LegalChannelMask & OCFChannel::PostProcess))
	{
		PostProcessBlends = MoveTemp(State.PostProcessBlends);
		State.PostProcessBlends.Reset();
	}
}

TArray<FName> FOCFChannelSnapshot::DiffAgainst(const FOCFPipelineState& State, uint8 LegalChannelMask) const
{
	TArray<FName> Violations;

	if (!(LegalChannelMask & OCFChannel::RawPosition) && !RawPosition.Equals(State.RawPosition))
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, RawPosition));
	}
	if (!(LegalChannelMask & OCFChannel::RawOrientation) && !RawOrientation.Equals(State.RawOrientation))
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, RawOrientation));
	}
	if (!(LegalChannelMask & OCFChannel::CorrectionPosition) && !PositionCorrection.Equals(State.PositionCorrection))
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, PositionCorrection));
	}
	if (!(LegalChannelMask & OCFChannel::CorrectionOrientation) && !OrientationCorrection.Equals(State.OrientationCorrection))
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, OrientationCorrection));
	}

	// 'Reference' channel over-reach (ownership: only Pose writes ReferenceUp / ReferenceLookAt).
	if (!(LegalChannelMask & OCFChannel::ReferenceUp) && ReferenceUp != State.ReferenceUp)
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, ReferenceUp));
	}
	if (!(LegalChannelMask & OCFChannel::ReferenceLookAt) &&
		(ReferenceLookAt.bValid != State.ReferenceLookAt.bValid || ReferenceLookAt.Value != State.ReferenceLookAt.Value))
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, ReferenceLookAt));
	}

	// Lens channel over-reach — per-field diagnostics like the transform channels.
	if (!(LegalChannelMask & OCFChannel::Lens))
	{
		if (AspectRatio != State.AspectRatio)
		{
			Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, AspectRatio));
		}
		if (bConstrainAspectRatio != State.bConstrainAspectRatio)
		{
			Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, bConstrainAspectRatio));
		}
		if (ProjectionMode != State.ProjectionMode)
		{
			Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, ProjectionMode));
		}
		if (OrthoWidth != State.OrthoWidth)
		{
			Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, OrthoWidth));
		}
	}

	// PostProcess channel over-reach: capture moved the array out for a mask-external call, so the
	// callee started empty — ANY entry present now was authored by the callee. This detection is
	// exact (in-place mutation of the originals is structurally impossible: they were not there).
	if (!(LegalChannelMask & OCFChannel::PostProcess) && State.PostProcessBlends.Num() > 0)
	{
		Violations.Add(GET_MEMBER_NAME_CHECKED(FOCFPipelineState, PostProcessBlends));
	}

	return Violations;
}

void FOCFChannelSnapshot::RestoreIllegalChannels(FOCFPipelineState& State, uint8 LegalChannelMask)
{
	if (!(LegalChannelMask & OCFChannel::RawPosition))           { State.RawPosition = RawPosition; }
	if (!(LegalChannelMask & OCFChannel::RawOrientation))        { State.RawOrientation = RawOrientation; }
	if (!(LegalChannelMask & OCFChannel::CorrectionPosition))    { State.PositionCorrection = PositionCorrection; }
	if (!(LegalChannelMask & OCFChannel::CorrectionOrientation)) { State.OrientationCorrection = OrientationCorrection; }
	if (!(LegalChannelMask & OCFChannel::ReferenceUp))           { State.ReferenceUp = ReferenceUp; }
	if (!(LegalChannelMask & OCFChannel::ReferenceLookAt))       { State.ReferenceLookAt = ReferenceLookAt; }
	if (!(LegalChannelMask & OCFChannel::Lens))
	{
		State.AspectRatio = AspectRatio;
		State.bConstrainAspectRatio = bConstrainAspectRatio;
		State.ProjectionMode = ProjectionMode;
		State.OrthoWidth = OrthoWidth;
	}
	// Hand the moved-out PostProcess payload back (discarding anything the callee wrote — that is the
	// rollback). Zero copies on both the capture and the restore side.
	if (!(LegalChannelMask & OCFChannel::PostProcess))
	{
		State.PostProcessBlends = MoveTemp(PostProcessBlends);
	}
}

// ─────────────────────────────────────────────────────────────
// FOCFWriteTracker
// ─────────────────────────────────────────────────────────────

void FOCFWriteTracker::BeginCall(const FOCFPipelineState& State)
{
	PreCallFOV = State.FOV;
}

void FOCFWriteTracker::EndCall(const FOCFPipelineState& State, FName WriterName)
{
	if (!FMath::IsNearlyEqual(PreCallFOV, State.FOV))
	{
		if (LastFOVWriter != NAME_None && LastFOVWriter != WriterName)
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("OCF FOV multi-writer: [%s] overwrote FOV previously set by [%s]"),
				*WriterName.ToString(), *LastFOVWriter.ToString());
		}
		LastFOVWriter = WriterName;
	}
}

void FOCFWriteTracker::ResetPerStage()
{
	LastCorrectionWriter = NAME_None;
}

void FOCFWriteTracker::TrackCorrectionWrite(const FOCFChannelSnapshot& Pre,
	const FOCFPipelineState& Post, FName WriterName, EOCFStage Stage)
{
	const bool bCorrectionChanged =
		!Pre.PositionCorrection.Equals(Post.PositionCorrection) ||
		!Pre.OrientationCorrection.Equals(Post.OrientationCorrection);

	if (bCorrectionChanged)
	{
		if (LastCorrectionWriter != NAME_None && LastCorrectionWriter != WriterName)
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("OCF Correction multi-writer at Stage %s: [%s] overwrote Correction previously set by [%s]"),
				*UEnum::GetValueAsString(Stage), *WriterName.ToString(), *LastCorrectionWriter.ToString());
		}
		LastCorrectionWriter = WriterName;
	}
}

// ─────────────────────────────────────────────────────────────
// FOCFPipelineState::Blend (the shared composite operator)
// ─────────────────────────────────────────────────────────────

namespace
{
	// Same-side duplicate keys collapse deterministically: FIRST-occurrence position, LAST-writer value —
	// matching the FOV last-writer-wins rule and plain TMap overwrite semantics. Applied to
	// every blend product (the merge below AND the endpoint passthrough), so composites never carry
	// duplicate keys and a by-key consumer reads one stable value.
	TArray<FOCFCustomBlendableEntry> CollapseBlendablesByKey(const TArray<FOCFCustomBlendableEntry>& Entries)
	{
		TArray<FOCFCustomBlendableEntry> Out;
		for (const FOCFCustomBlendableEntry& Entry : Entries)
		{
			if (FOCFCustomBlendableEntry* Existing = Out.FindByPredicate(
				[&Entry](const FOCFCustomBlendableEntry& E) { return E.Key == Entry.Key; }))
			{
				*Existing = Entry;   // last writer wins, first position kept
			}
			else
			{
				Out.Add(Entry);
			}
		}
		return Out;
	}

	// Deterministic CustomBlendables merge: A's entries in A's order (merged with B's same-key entries),
	// then B-only entries in B's order — no TMap iteration, so the same inputs always produce the same
	// output order (blending must be deterministic). An entry absent on one side lerps
	// against a neutral 0 (fade-in / fade-out) — an explicit semantic choice: consumers must treat 0 as
	// the neutral value of their blendable.
	void BlendCustomBlendables(
		const TArray<FOCFCustomBlendableEntry>& InSource,
		const TArray<FOCFCustomBlendableEntry>& InDestination,
		float Alpha,
		TArray<FOCFCustomBlendableEntry>& Out)
	{
		const TArray<FOCFCustomBlendableEntry> Source = CollapseBlendablesByKey(InSource);
		const TArray<FOCFCustomBlendableEntry> Destination = CollapseBlendablesByKey(InDestination);

		auto FindByKey = [](const TArray<FOCFCustomBlendableEntry>& Entries, FName Key)
			-> const FOCFCustomBlendableEntry*
		{
			return Entries.FindByPredicate(
				[Key](const FOCFCustomBlendableEntry& E) { return E.Key == Key; });
		};

		auto BlendPair = [Alpha](FName Key,
			const FOCFCustomBlendableEntry* S, const FOCFCustomBlendableEntry* D)
		{
			FOCFCustomBlendableEntry Result;
			Result.Key = Key;
			// Rule precedence (declared semantics): the DESTINATION side's declared rule
			// wins when both ends carry the key — the end being blended toward owns how it arrives.
			Result.BlendRule = D ? D->BlendRule : S->BlendRule;
			const float SourceValue = S ? S->Value : 0.f;
			const float DestinationValue = D ? D->Value : 0.f;
			Result.Value = Result.BlendRule == EOCFBlendableBlendRule::Step
				? (Alpha >= 0.5f ? DestinationValue : SourceValue)
				: FMath::Lerp(SourceValue, DestinationValue, Alpha);
			return Result;
		};

		for (const FOCFCustomBlendableEntry& S : Source)
		{
			Out.Add(BlendPair(S.Key, &S, FindByKey(Destination, S.Key)));
		}
		for (const FOCFCustomBlendableEntry& D : Destination)
		{
			if (!FindByKey(Source, D.Key))
			{
				Out.Add(BlendPair(D.Key, nullptr, &D));
			}
		}
	}

	// Endpoint passthrough (structural continuity): a blend product at Alpha <= 0 / >= 1 must equal
	// that end EXACTLY in Final / 'Reference' / lens space — every transition's Continuous declaration
	// rests on Blend(From, To, 0) == From. The hint-derived orientation paths in Blend do NOT satisfy
	// that (PreserveLookAtFocus re-derives orientation from position + focus; NoOrientationBlend snaps
	// to the Destination), so endpoints never enter them. The copy is normalized like every blend
	// product (Raw = Final, Correction = 0); hints and blendables come from that end alone —
	// the other end contributes nothing at zero weight.
	FOCFPipelineState MakeNormalizedEndpointCopy(const FOCFPipelineState& End)
	{
		FOCFPipelineState Result;
		Result.FinalPosition = End.FinalPosition;
		Result.FinalOrientation = End.FinalOrientation;
		Result.RawPosition = End.FinalPosition;
		Result.RawOrientation = End.FinalOrientation;
		Result.FOV = End.FOV;
		Result.BlendHint = End.BlendHint;
		Result.ReferenceUp = OCFSafeUp(End.ReferenceUp);
		Result.ReferenceLookAt = End.ReferenceLookAt;
		Result.AspectRatio = End.AspectRatio;
		Result.bConstrainAspectRatio = End.bConstrainAspectRatio;
		Result.ProjectionMode = End.ProjectionMode;
		Result.OrthoWidth = End.OrthoWidth;
		Result.PostProcessBlends = End.PostProcessBlends;
		// Blendables get the same duplicate-key collapse as the merge — a blend product never carries
		// duplicate keys on any path, endpoints included (well-formed producers are unaffected).
		Result.CustomBlendables = CollapseBlendablesByKey(End.CustomBlendables);
		return Result;
	}
}

FOCFPipelineState FOCFPipelineState::Blend(
	const FOCFPipelineState& A, const FOCFPipelineState& B, float Alpha)
{
	// Endpoint exactness — see MakeNormalizedEndpointCopy.
	if (Alpha <= 0.f) { return MakeNormalizedEndpointCopy(A); }
	if (Alpha >= 1.f) { return MakeNormalizedEndpointCopy(B); }

	FOCFPipelineState Result;
	Result.FinalPosition = FMath::Lerp(A.FinalPosition, B.FinalPosition, Alpha);

	const FVector UpA = OCFSafeUp(A.ReferenceUp);
	const FVector UpB = OCFSafeUp(B.ReferenceUp);
	Result.ReferenceUp = OCFSafeUp(FMath::Lerp(UpA, UpB, Alpha));
	if (A.ReferenceLookAt.bValid && B.ReferenceLookAt.bValid)
	{
		// Focus carries through only when BOTH ends publish one (explicit decision): a single-end focus
		// would make PreserveLookAtFocus snap in/out mid-blend. At the exact endpoints the passthrough
		// above already carries that end's own focus regardless.
		Result.ReferenceLookAt.bValid = true;
		Result.ReferenceLookAt.Value =
			FMath::Lerp(A.ReferenceLookAt.Value, B.ReferenceLookAt.Value, Alpha);
	}
	const uint8 Hints = A.BlendHint | B.BlendHint;

	// PreserveLookAtFocus derives orientation from the blended position + focus. Degenerate geometry —
	// the camera sitting (nearly) on the focus, or the view axis (nearly) parallel to the blended up —
	// has no stable derived orientation; fall back to the plain slerp instead of feeding MakeFromXZ a
	// zero / collinear axis.
	constexpr float MinFocusDistanceSq = 1.f;   // closer than 1 cm to the focus = degenerate
	constexpr float MaxUpAlignment = 0.999f;    // view axis within ~2.6° of the up axis = degenerate
	const FVector ToFocus = Result.ReferenceLookAt.bValid
		? Result.ReferenceLookAt.Value - Result.FinalPosition
		: FVector::ZeroVector;
	const bool bFocusUsable = Result.ReferenceLookAt.bValid
		&& ToFocus.SizeSquared() > MinFocusDistanceSq
		&& FMath::Abs(FVector::DotProduct(ToFocus.GetSafeNormal(), Result.ReferenceUp)) < MaxUpAlignment;

	if ((Hints & static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus)) && bFocusUsable)
	{
		Result.FinalOrientation =
			FRotationMatrix::MakeFromXZ(ToFocus, Result.ReferenceUp).Rotator();
	}
	else if (Hints & static_cast<uint8>(EOCFBlendHint::NoOrientationBlend))
	{
		// The hint's own semantics: orientation is not interpolated, the Destination end wins for every
		// mid frame (seamless blend END). The orientation snap this implies lands on the first mid
		// frame; it pairs naturally with near-aligned endpoint orientations.
		Result.FinalOrientation = B.FinalOrientation;
	}
	else
	{
		Result.FinalOrientation = FRotator(
			FQuat::Slerp(A.FinalOrientation.Quaternion(), B.FinalOrientation.Quaternion(), Alpha));
	}

	Result.RawPosition = Result.FinalPosition;
	Result.RawOrientation = Result.FinalOrientation;
	Result.FOV = FMath::Lerp(A.FOV, B.FOV, Alpha);
	Result.BlendHint = Hints;

	// Lens block. Rules follow the engine's own FMinimalViewInfo::BlendViewInfo
	// precedent where one exists: AspectRatio lerps, bConstrainAspectRatio ORs. Projection cannot
	// interpolate (the engine does not even try) — Step at the midpoint, deterministic like the
	// Step blendable rule; endpoint passthrough carries each end's own mode exactly.
	Result.AspectRatio = FMath::Lerp(A.AspectRatio, B.AspectRatio, Alpha);
	Result.bConstrainAspectRatio = A.bConstrainAspectRatio || B.bConstrainAspectRatio;
	Result.ProjectionMode = Alpha >= 0.5f ? B.ProjectionMode : A.ProjectionMode;
	Result.OrthoWidth = FMath::Lerp(A.OrthoWidth, B.OrthoWidth, Alpha);

	// PostProcess: weighted-stack composition — A's entries at (1-Alpha), B's at Alpha, settings
	// never merged (the renderer consumes a weighted stack; FPostProcessSettings has no member-wise
	// lerp). Entries whose scaled weight vanishes drop out.
	Result.PostProcessBlends.Reserve(A.PostProcessBlends.Num() + B.PostProcessBlends.Num());
	auto AppendScaled = [&Result](const TArray<FOCFWeightedPostProcess>& Entries, float Scale)
	{
		for (const FOCFWeightedPostProcess& Entry : Entries)
		{
			const float Scaled = Entry.Weight * Scale;
			if (Scaled > KINDA_SMALL_NUMBER)
			{
				FOCFWeightedPostProcess Out = Entry;
				Out.Weight = Scaled;
				Result.PostProcessBlends.Add(MoveTemp(Out));
			}
		}
	};
	AppendScaled(A.PostProcessBlends, 1.f - Alpha);
	AppendScaled(B.PostProcessBlends, Alpha);

	BlendCustomBlendables(A.CustomBlendables, B.CustomBlendables, Alpha, Result.CustomBlendables);
	return Result;
}

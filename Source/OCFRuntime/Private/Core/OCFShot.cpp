// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Core/OCFShot.h"
#include "OCFRuntimeModule.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

bool UOCFShot::Evaluate(float DeltaTime, FOCFPipelineState& OutState)
{
	FOCFPipelineState State;
	InitializePipelineStateFromConfig(State);
	FOCFWriteTracker WriteTracker;

	// Stage failure returns false; the owning Claim decides member failure -> NoProposal / dirty /
	// Self-Eviction. The Shot carries no candidate-removal state.
	if (!ExecuteStage(EOCFStage::Pose, PoseSolver, State, DeltaTime, WriteTracker))
	{
		return false;
	}

	// ReferenceUp invariant: SafeUp clamp; solvers that publish no up keep WorldUp.
	State.NormalizeReferenceAfterPoseStage();

	if (!ExecuteStage(EOCFStage::Noise, NoiseSolver, State, DeltaTime, WriteTracker))
	{
		return false;
	}
	if (!ExecuteStage(EOCFStage::Finalize, FinalizeSolver, State, DeltaTime, WriteTracker))
	{
		return false;
	}

	State.ComputeFinal();
	OutState = State;
	return true;
}

void UOCFShot::Commit()
{
	// Optional staged-state write-back. The built-in path is eager Evaluate + capture/restore rollback;
	// this hook remains for custom solvers/extensions that deliberately stage instead of mutating eagerly.
	if (PoseSolver)     PoseSolver->CommitState();
	if (NoiseSolver)    NoiseSolver->CommitState();
	if (FinalizeSolver) FinalizeSolver->CommitState();
	for (UOCFExtension* Ext : Extensions)
	{
		if (IsValid(Ext)) Ext->CommitState();
	}
}

void UOCFShot::SerializeSolverState(FArchive& Ar)
{
	if (PoseSolver)     PoseSolver->SerializeState(Ar);
	if (NoiseSolver)    NoiseSolver->SerializeState(Ar);
	if (FinalizeSolver) FinalizeSolver->SerializeState(Ar);
	for (UOCFExtension* Ext : Extensions)
	{
		if (IsValid(Ext)) Ext->SerializeState(Ar);
	}
}

void UOCFShot::CaptureSolverState(TArray<uint8>& OutBytes)
{
	OutBytes.Reset();
	FMemoryWriter Writer(OutBytes);
	SerializeSolverState(Writer);
}

void UOCFShot::RestoreSolverState(const TArray<uint8>& InBytes)
{
	FMemoryReader Reader(InBytes);
	SerializeSolverState(Reader);
}

bool UOCFShot::ExecuteStage(EOCFStage Stage, UOCFSolver* Solver,
	FOCFPipelineState& InOutState, float DeltaTime, FOCFWriteTracker& WriteTracker)
{
	const bool bMandatory = (Stage == EOCFStage::Pose);
	const uint8 SlotLegalMask = OCFChannel::GetLegalMaskForStage(Stage);

	// ── Solver ──
	if (!Solver)
	{
		if (bMandatory)
		{
			ensureMsgf(false, TEXT("OCF L0: Shot [%s] Tag [%s] — mandatory Stage [%s] has null Solver. Assemble the Shot: built-in C++ Shots are field + trait carriers, use an assembled asset such as a BP_OCF*Shot preset."),
				*GetName(), *ShotIdentityTag.ToString(), *UEnum::GetValueAsString(Stage));
			return false;
		}
	}
	else
	{
		if (Solver->GetStage() != Stage)
		{
			UE_LOG(LogOpenCamera, Error,
				TEXT("OCF L0: Solver [%s] declares Stage [%s] but installed in [%s] slot of Shot [%s]."),
				*Solver->GetClass()->GetName(),
				*UEnum::GetValueAsString(Solver->GetStage()),
				*UEnum::GetValueAsString(Stage), *GetName());
		}

		FOCFChannelSnapshot PreSnapshot;
		PreSnapshot.CaptureFrom(InOutState, SlotLegalMask);
		WriteTracker.BeginCall(InOutState);

		const bool bOK = Solver->Evaluate(this, InOutState, DeltaTime);

		const FName SolverName = Solver->GetClass()->GetFName();
		WriteTracker.EndCall(InOutState, SolverName);
		EnforceChannelWrites(PreSnapshot, InOutState, SlotLegalMask, SolverName, Stage, TEXT("Solver"));

		// A solver that cannot solve makes the MEMBER unavailable this frame (the owning Claim decides what that
		// means). EDGE-triggered report: one Warning when the stage starts failing, silence while it keeps
		// failing, re-armed once it solves again — a persistent data problem must not log per frame.
		const uint8 StageBit = uint8(1u << uint8(Stage));
		if (!bOK)
		{
			if ((SolverFailureReportedMask & StageBit) == 0)
			{
				SolverFailureReportedMask |= StageBit;
				UE_LOG(LogOpenCamera, Warning, TEXT("OCF L0: Solver [%s] Self-Eviction at Stage [%s] in Shot [%s] (reported once until it solves again)."),
					*SolverName.ToString(), *UEnum::GetValueAsString(Stage), *GetName());
			}
			return false;
		}
		SolverFailureReportedMask &= ~StageBit;
	}

	// ── Extensions ──
	WriteTracker.ResetPerStage();
	for (UOCFExtension* Ext : Extensions)
	{
		if (!IsValid(Ext) || !Ext->IsInterestedInStage(Stage)) continue;

		FOCFChannelSnapshot PreExtSnapshot;
		PreExtSnapshot.CaptureFrom(InOutState, OCFChannel::Correction);
		WriteTracker.BeginCall(InOutState);

		Ext->OnPostStage(this, Stage, InOutState, DeltaTime);

		const FName ExtName = Ext->GetClass()->GetFName();
		WriteTracker.EndCall(InOutState, ExtName);
		WriteTracker.TrackCorrectionWrite(PreExtSnapshot, InOutState, ExtName, Stage);
		EnforceChannelWrites(PreExtSnapshot, InOutState, OCFChannel::Correction, ExtName, Stage, TEXT("Extension"));
	}

	return true;
}

void UOCFShot::EnforceChannelWrites(FOCFChannelSnapshot& Pre, FOCFPipelineState& Post,
	uint8 Mask, FName Writer, EOCFStage Stage, const TCHAR* Cat)
{
	// Diagnose: always-on Error (Shipping is never silent) plus a dev-time ensure targeting a human
	// at the debugger — suppressed under automation, where the structural rollback below IS the
	// tested runtime contract (the EnsureContinuityDeclared style).
	for (const FName& F : Pre.DiffAgainst(Post, Mask))
	{
		UE_LOG(LogOpenCamera, Error,
			TEXT("OCF L0 Channel Violation (reverted): %s [%s] at [%s] in Shot [%s] illegally wrote [%s]. Mask: 0x%02X."),
			Cat, *Writer.ToString(), *UEnum::GetValueAsString(Stage),
			*GetName(), *F.ToString(), Mask);
		ensureMsgf(GIsAutomationTesting,
			TEXT("OCF L0 Channel Violation (reverted): %s [%s] at [%s] in Shot [%s] illegally wrote [%s]."),
			Cat, *Writer.ToString(), *UEnum::GetValueAsString(Stage),
			*GetName(), *F.ToString());
	}

	// Structural enforcement: unconditionally restore every illegal channel from the pre-call
	// snapshot — identity when the writer behaved, rollback when it did not. The PostProcess payload
	// is handed back by move (it was never visible to a mask-external callee in the first place).
	Pre.RestoreIllegalChannels(Post, Mask);
}

#if !UE_BUILD_SHIPPING
#include "DrawDebugHelpers.h"

// L0 runtime debug — Pipeline State spatial visualization. Base draws the solved camera pose; subclasses
// may override to overlay solver-specific aux geometry on top. Draw helpers are themselves no-ops
// when ENABLE_DRAW_DEBUG is off, so this is doubly safe.
void UOCFShot::DrawDebugPose(const UWorld* World, const FOCFPipelineState& State) const
{
	if (!World) { return; }

	const FVector Pos = State.FinalPosition;
	const FRotator Rot = State.FinalOrientation;

	// Camera frustum + body at the solved pose (orientation reads from the frustum direction).
	DrawDebugCamera(World, Pos, Rot, State.FOV, /*Scale*/ 1.f, FColor(60, 200, 255));

	// ReferenceUp direction line — makes roll / banking visible (the 'Reference' channel up).
	DrawDebugLine(World, Pos, Pos + State.ReferenceUp.GetSafeNormal() * 50.f, FColor(120, 255, 120));

	// ReferenceLookAt focus line — only when a focus is published (bValid gate, never a special placeholder).
	if (State.ReferenceLookAt.bValid)
	{
		DrawDebugLine(World, Pos, State.ReferenceLookAt.Value, FColor(255, 200, 60));
		DrawDebugPoint(World, State.ReferenceLookAt.Value, 8.f, FColor(255, 200, 60));
	}
}
#endif // !UE_BUILD_SHIPPING

# 02 — Architecture & Design

> **Language**: **English** | [简体中文](zh-CN/02-Architecture.md) · [Back to Plugin README](../README.md)

This document explains the core principles and architectural contracts that govern OpenCameraFramework.

---

## 1. Core Separation: Intent (`Claim`) vs Expression (`Shot`)

Most camera frameworks conflate *who wants the camera* with *how the camera is computed*. OCF splits them into two strict layers:

| Layer | Base Class | Responsibility |
|---|---|---|
| **Arbitration Hub** | `AOCFManager` (`APlayerCameraManager`) | Holds the resident Candidate set of Claims, updates participation, collects one Proposal per Claim, elects one Winner per frame, runs Claim-to-Claim blends, writes final POV + cached post-process, and handles external takeover. |
| **Camera Intent** | `UOCFCameraClaim` (`UActorComponent`) | The Manager's **only** Candidate unit. Owns `ClaimIdentityTag`, live-evaluated `Priority`, `ActivationOrder`, `CandidateStatus`, `RequiredDirectorModeTag`, `StandbyMode`, `BlendPolicy`, and frame input (`AddAimInput` / `AddImpulse`). Drives one or more member Shots and collapses them into **at most one `FOCFProposal` per frame**. |
| **Camera Expression** | `UOCFShot` (`UObject`) | A pure solve leaf. Owns `ShotIdentityTag`, lens defaults (`DefaultFOV`, `DefaultAspectRatio`, `DefaultProjectionMode`, etc.), and the fixed **Pose → Noise → Finalize** solver pipeline plus `Extensions`. Never registered directly with `AOCFManager`. |

### Authoring Boundary (C++ vs Blueprint)

- **Claim production is C++-only by design**: `ProduceProposal`, speculative member snapshots, and `FOCFClaimEvalResult` are intentionally unreflected so production state remains visible to the reset/rollback machinery.
- **Blueprint authors Configuration & Reaction**: Blueprint can add/configure any Claim component, override lifecycle events (`OnBecameWinner`, `OnCeasedWinner`, `OnDirectorModeIsolation`, `OnDirectorModeRestored`, `OnOwnerControllerChanged`), and author full `UOCFShot`, `UOCFSolver`, and `UOCFExtension` subclasses.

---

## 2. The Three-Axis Camera Model

OCF separates three gameplay facts that are commonly tangled together:

| Gameplay Question | Mechanism | Lifecycle / Mutability |
|---|---|---|
| **Does this camera exist?** | **Registration** (`bAutoRegisterOnBeginPlay`, `RegisterWithManager` / `UnregisterFromManager` / `SelfEvict`) | Follows host actor lifetime (`BeginPlay` → `EndPlay`). |
| **Does it compete for the frame right now?** | **Participation** (`StandDown(Reason)` / `Engage(Reason)`, `bStandDownUnlessLocallyPossessed`, `HasGameplayReason()`, `UOCFDirectorAsset`) | Dynamic runtime gameplay state. |
| **How does it rank among competitors?** | **Priority** + **ActivationOrder** | `Priority` is read live every frame (authored statically or updated dynamically by gameplay; OCF itself never modifies it); ties break deterministically by `ActivationOrder` (higher wins). |

### Single-Residency Contract

A `UOCFCameraClaim` can reside in **at most one `AOCFManager`** from `RegisterClaim` until removal completes. Attempting to register an already-resident Claim with a second Manager in the same world is rejected (unless removal is pending, in which case handover is atomic). For split-screen / multi-viewer setups in Beta, instantiate one Claim per viewer/Manager.

### Deterministic Election (`Priority DESC → ActivationOrder DESC`)

Every `AOCFManager` maintains a monotonic serial (`NextActivationOrder`) instead of wall-clock timestamps. Registering (and re-engaging after a gameplay standby; mutating `Priority` does not restamp) stamps `ActivationOrder`, making camera tie-breaking reproducible across replays and lockstep simulations.

---

## 3. Fixed Shot Pipeline & Channel Write-Protection

Every `UOCFShot::Evaluate` executes a non-virtual, fixed three-stage sequence:

```text
InitializePipelineStateFromConfig (Lens defaults, FOV, BlendHint)
  │
  ├─► Stage 1: PoseSolver       ──► Extensions interested in Pose
  ├─► Stage 2: NoiseSolver      ──► Extensions interested in Noise
  └─► Stage 3: FinalizeSolver   ──► Extensions interested in Finalize
  │
  └─► ComputeFinal() (FinalPosition = RawPosition + PositionCorrection;
                      FinalOrientation = RawOrientation * OrientationCorrection)
```

### Channel Write-Permission Matrix

Defined in `OCFChannel::GetLegalMaskForStage` (`Core/OCFTypes.h`):

| Pipeline Channel | Fields | Pose | Noise | Finalize | Extensions |
|---|---|---|---|---|---|
| **Raw** | `RawPosition`, `RawOrientation` | Read / Write | Read-only | Read-only | Read-only |
| **Correction** | `PositionCorrection`, `OrientationCorrection` | Read-only | Read / Write | Read / Write | Read / Write (post-stage) |
| **Reference** | `ReferenceUp`, `ReferenceLookAt` | Read / Write | Read-only | Read-only | Read-only |
| **Lens** | `AspectRatio`, `bConstrainAspectRatio`, `ProjectionMode`, `OrthoWidth` | Read / Write | Read-only | Read / Write | Read-only |
| **PostProcess** | `PostProcessBlends` | Read / Write | **Hidden (empty)** | Read / Write | **Hidden (empty)** |
| **FOV / BlendHint / CustomBlendables** | `FOV`, `BlendHint`, `CustomBlendables` | Read / Write | Read / Write | Read / Write | Read / Write |

- **Structural Rollback (Shipping Included)**: After every Solver or Extension call, `UOCFShot::EnforceChannelWrites` restores all channels outside the legal mask from the pre-call `FOCFChannelSnapshot`. Illegal writes log an Error (with dev `ensure`) and can never leak downstream.
- **Zero-Copy PostProcess Isolation**: When `PostProcess` is outside the legal mask (Noise stage and all Extensions), `PostProcessBlends` is moved out of `FOCFPipelineState` before the call and moved back afterward — avoiding multi-KB `FPostProcessSettings` copies while structurally preventing unauthorized reads or in-place mutations.
- **Multi-Writer Diagnostics**: `FOCFWriteTracker` flags unexpected multi-writes to `FOV` or same-stage `Correction`.

---

## 4. Per-Frame Input Snapshot & Speculative Safety

- **Atomic Frame-Head Input Capture**: Gameplay pushes look/aim deltas (`AddAimInput`) and one-shot impulses (`AddImpulse`) onto the Claim. At the start of `EvaluateClaim`, the Claim captures pending input once into an immutable `FOCFFrameInputSnapshot` and clears pending accumulators. Every candidate member probed during that frame reads the exact same snapshot; input is never double-applied or replayed on the next frame.
- **Speculative Evaluation (`EvaluateMemberSpeculative` / `DiscardSpeculativeEval`)**: Multi-member Claims (e.g. `UOCFBestWatchClaim`) can snapshot every solver's and extension's cross-frame state via `SerializeState`, evaluate eagerly to score a candidate, and roll back non-contributing members so discarded probes leave zero damping/history drift.

---

## 5. Continuity Declaration

OCF never guesses camera cuts by diffing member identities. Instead, every producing Claim explicitly declares `EOCFOutputContinuity` (`Continuous` or `Cut`) on its `FOCFClaimEvalResult`:

- Steady evaluation of the same active contributor(s), or a smooth intra-Claim blend → `Continuous`.
- First production, post-gap resume, post-reset evaluation, or hard member switch → `Cut`.
- `AOCFManager::ComposeContinuityCut()` combines Manager hard cuts and weight-gated Claim `Cut` declarations into Unreal's `bGameCameraCutThisFrame` flag (ensuring TAA/motion-blur history resets properly on cuts and never resets spuriously during smooth blends).

---

## 6. View-Bound Post-Process Three-Way Split

Camera post-processing in Unreal projects is cleanly partitioned across three owners:

1. **World / Technical-Art Look** (global color grading, LUTs, lighting look) → stays with level `PostProcessVolume` actors.
2. **Gameplay Screen FX** (damage flashes, status overlays, camera shakes) → stays with `UCameraModifier` (fully coexists with OCF).
3. **View-Bound Lens Expression** (DoF, vignette, film grain, bloom intensity & dirt, lens flare, chromatic aberration, physical camera exposure, motion blur feel) → authored by Claims via `FOCFPipelineState::PostProcessBlends`.

### Enforcement & Blending

- At the single choke point `UOCFCameraClaim::ProduceAndRecord`, `OCFViewBoundPP::SanitizeAuthoredContribution` strips any `bOverride_` flag outside the default **46-field allowlist** (as well as `WeightedBlendables`) and logs a deduplicated error.
- Projects that intentionally need extra `FPostProcessSettings` fields can whitelist additional `bOverride_*` property names in **Project Settings → Plugins → Open Camera Framework → Additional View-Bound PostProcess Overrides** (`UOCFRuntimeSettings`). Invalid names fail closed with an error.
- During a blend, entries from Source and Destination are scaled by `(1 - α)` and `α` respectively (settings structs are never merged field-by-field). Array order equals application order: entries `0..N-2` are injected into the engine's cached post-process stack (`Base`), and the final entry rides `FMinimalViewInfo`.

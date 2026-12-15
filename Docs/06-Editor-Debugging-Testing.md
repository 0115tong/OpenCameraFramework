# 06 — Editor, Debugging & Testing

> **Language**: **English** | [简体中文](zh-CN/06-Editor-Debugging-Testing.md) · [Back to Plugin README](../README.md)

OCF ships with three layers of Editor feedback (`OCFEditor`), an in-game debug overlay (`showdebug OCF`) + `AOCFManager::DiagnoseClaim`, and a 144-test automation suite (`OCFRuntimeTests` + `OCFEditorTests`).

---

## 1. Editor Authoring & Validation (L1 / L2 / L3)

The `OCFEditor` module integrates with Unreal Engine's **DataValidation** subsystem so broken camera setups are caught before they reach PIE or Shipping builds.

- **L1 — Smart Class Pickers (`OCFSolverPickerFilter` + Shot `HideDropdown`)**:
  - Filters `PoseSolver`, `NoiseSolver`, and `FinalizeSolver` dropdowns on `UOCFShot` assets by matching both `EOCFStage` and `GetRequiredTraits()`. Incompatible Solvers do not appear in the slot picker.
  - Built-in bare C++ Shot base classes (`UOCFThirdPersonShot`, `UOCFCockpitShot`, etc.) are marked `HideDropdown` so Claim `ShotClass` pickers only present assembled presets (`BP_OCF*Shot`) and concrete custom subclasses, while remaining `Blueprintable` in Content Browser.
- **L2 — Shot & Claim Details Customizations (`OCFShotDetailsCustomization`, `OCFClaimDetailsCustomization`)**:
  - **On Shots**: Displays inline hints in the Details panel when a required slot (such as `PoseSolver`) is empty, when a trait mismatch exists, or when `ShotIdentityTag` is unset.
  - **On Claims**: Displays inline warnings/errors for empty `PoseSolver` on a referenced `ShotClass`, non-Pawn hosts with `bStandDownUnlessLocallyPossessed` enabled, zone/target configuration errors, and an inline info note when `bAutoRegisterOnBeginPlay` is disabled.
- **L3 — Save-Time & Data Validation Assets (`Validators/`)**:
  - **`UOCFShotAssetValidator`**: Flags missing `PoseSolver`, Stage mismatches, unsatisfied `GetRequiredTraits()` on Solvers/Extensions, and invalid `Custom` blend curve endpoints.
  - **`UOCFClaimAssetValidator`**: Runs across Blueprint Claim subclasses, Actor Blueprint native CDO components, and Blueprint SCS component templates. Flags:
    - Any referenced `ShotClass` (`MemberShotClass`, `ChaseShotClass`, `FreeLookShotClass`, `AngleShotClass`, `Slots[i].ShotClass`) whose defaults leave `PoseSolver` empty
    - Warning when `bStandDownUnlessLocallyPossessed` is left enabled on a non-`APawn` Actor host
    - `UOCFFixedCameraZoneClaim`: duplicate `ZoneKey` or null slot `ShotClass`
    - `UOCFBestWatchClaim`: empty `AngleAnchors` or null `AngleShotClass`
    - `UOCFMultiTargetClaim`: empty `Targets` or `Weights`/`Targets` length mismatch
  - **`UOCFTransitionPolicyAssetValidator`**: Audits transition rules for invalid durations, malformed `CustomBlendCurve`, or redundant entries.

Run validation anytime via **Content Browser → Right-click asset → Asset Actions → Validate Assets** (or automatically on asset save).

---

## 2. Runtime Debugging (`showdebug OCF`)

Available in all non-Shipping builds (`!UE_BUILD_SHIPPING`).

### Console Commands & CVars

| Command / CVar | Default | Purpose |
|---|---|---|
| `showdebug OCF` | off | Toggles OCF's L0 viewport overlay (`ProduceStatus`, participation summary, active Director, Winner, active `BlendSession` + exact matched rule provenance, `LastTransition`, active multi-member `IntraBlend`, and `EngineViewTargetBlend`). |
| `ocf.Debug.Pipeline` | `1` (`true`) | Shows the Pipeline State section (Final position/rotation, FOV, `BlendHint`, world frustum). |
| `ocf.Debug.Candidates` | `0` (`false`) | Shows the full resident Candidate Claim table (`CandidateStatus` with `(warm/drain)` vs `(idle)`, `Priority`, `ActivationOrder`, `ClaimIdentityTag`, and exact `DiagnoseClaim` blocking reason). |
| `ocf.Debug.Verbose` | `0` (`false`) | Expands `Raw` vs `Correction` transform channels inside the Pipeline section. |

### "Why Is My Camera Not Winning?" (`AOCFManager::DiagnoseClaim`)

Call `AOCFManager::DiagnoseClaim(Claim, OutExplanation)` in Blueprint or C++ (also rendered per row under `ocf.Debug.Candidates 1`) to get the exact first gate blocking any Claim (`EOCFClaimBlockReason`):

- `None` (`"WINNER"`) — Currently the elected Winner.
- `ExternalTakeover` — OCF yielded to Sequencer, an external `ViewTarget`, or `AcquireExternalTakeover`.
- `NotRegistered` / `PendingRemoval` — Not registered with this Manager (e.g. `bAutoRegisterOnBeginPlay = false`), or pending removal.
- `NotLocallyPossessed` — `bStandDownUnlessLocallyPossessed` is enabled and the owning Pawn is not locally possessed.
- `StoodDownByGameplay` — Lists every active `StandDown` reason token (`StoodDown [NotAiming, MenuOpen]`).
- `MissingGameplayData` — `HasGameplayReason()` returned `false` (missing `ShotClass`, target, anchor, or active zone).
- `DirectorIsolated` — Excluded by `ActiveDirector`.
- `NoProposalProduced` — Engaged, but Shot evaluation failed (e.g. missing `PoseSolver` or solver returned `false`).
- `LowerPriority` / `TieBreakActivationOrder` — Names the winning Claim and compares `Priority` / `ActivationOrder`.

### Participation Cost Inspection (C++ / Blueprint)

Query live evaluation counts from `AOCFManager::GetParticipationStats()`:

- `Resident`: Total registered Claims.
- `Engaged`: Actively competing Claims (`Candidate`).
- `StandbyEvaluated`: Standby Claims still evaluated this frame (`Warm` standby, or `Cold` standby currently feeding an outgoing blend).
- `StandbyIdle`: Zero-cost `Cold` standby Claims.

Total member evaluations per frame = `Engaged + StandbyEvaluated`.

### World-Space Debug Pose

`UOCFShot::DrawDebugPose(const UWorld* World, const FOCFPipelineState& State)` visualizes a Shot's frustum, `ReferenceUp` axis, and `ReferenceLookAt` focus line in non-Shipping builds.

---

## 3. Automation Tests (144 Tests)

OCF includes **144** Unreal Automation tests across two test modules:

- **`OCFRuntimeTests` (131 tests)**: Loads in both Editor and `-game` builds. Covers arbitration, single-residency, StandDown/Standby/Participation, ergonomic defaults & named `StartStandDownReason`, `DiagnoseClaim` & transition rule provenance, blend math, intra-Claim transitions, speculative snapshots (with reflection completeness audit across every non-abstract Solver & Extension), channel rollback enforcement, view-bound PostProcess contracts, Reference channels, external takeover, and full-chain `FOCFGameWorldFixture` runs.
- **`OCFEditorTests` (13 tests)**: Covers L1/L2/L3 Shot assembly validation, Claim validation across CDO/SCS/non-Pawn host forms, and TransitionPolicy validation.

Both test modules are excluded from `Test` and `Shipping` configurations via `OpenCameraFramework.uplugin`.

### Running Tests

- **In Editor**: **Tools → Session Frontend → Automation** → filter `OCF.` → **Start Tests**.
- **Command Line (Editor)**:

```powershell
UnrealEditor-Cmd.exe "<PathToProject>.uproject" -ExecCmds="Automation RunTests OCF; Quit" -unattended -nopause -nullrhi -nosplash
```

- **Command Line (`-game`, Runtime tests only)**:

```powershell
UnrealEditor-Cmd.exe "<PathToProject>.uproject" -game -ExecCmds="Automation RunTests OCF.Runtime; Quit" -unattended -nopause -nullrhi -nosplash
```

---

## 4. Beta Status, Scope & FAQ

### Known Scope Boundaries (Beta / V2)

- **Split-screen / Multi-viewer Residency**: Under the single-residency contract, a single `UOCFCameraClaim` component resides in at most one `AOCFManager`. For local split-screen or spectator cameras, create one Claim instance per viewer/Manager sharing the same Shot configuration.
- **Unreal Engine Version Support**: Verified on **UE 5.5 / Win64** only; other UE 5.x versions and Mac / Linux are not yet verified. UE 6.0 removes Blueprint and will be supported on a separate branch.

### FAQ

**Q: Why don't I see `BP_OCFThirdPersonShot` in `MemberShotClass` (or why did my custom C++ Shot fail validation)?**  
A: Built-in bare C++ Shot classes (`UOCFThirdPersonShot`, etc.) define trait properties only (`PoseSolver = nullptr`) and are marked `HideDropdown`. Enable *Show Plugin Content* in the class picker's settings gear to select the assembled `BP_OCF*Shot` presets from `Plugins/OpenCameraFramework/Content`, or populate `PoseSolver` in your own Shot subclass.

**Q: Why is a camera on a non-Pawn Actor staying on Standby?**  
A: Pawn-centric Claims (`UOCFThirdPersonClaim`, `UOCFVehicleClaim`, `UOCFCockpitClaim`) enable `bStandDownUnlessLocallyPossessed = true` by default so Pawn possession handoffs work out of the box. If you place one of those Claims on a non-Pawn Actor, uncheck `bStandDownUnlessLocallyPossessed` (or use a world Claim such as `UOCFFixedCameraZoneClaim` / `UOCFBestWatchClaim`).

**Q: Why was my `ColorGrading` / `LUT` setting stripped from a Claim's PostProcess?**  
A: OCF enforces a view-bound PostProcess boundary so world look stays with level `PostProcessVolume`s. If your project deliberately wants a Claim to drive an extra `FPostProcessSettings` property, add its `bOverride_*` property name in **Project Settings → Plugins → Open Camera Framework → Additional View-Bound PostProcess Overrides**.

**Q: Do `UCameraModifier` and `UCameraShakeBase` still work with OCF?**  
A: Yes. `AOCFManager` inherits from `APlayerCameraManager` and preserves Unreal's modifier and camera-shake pipeline alongside OCF's view-bound PostProcess stack.

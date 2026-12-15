# Changelog — OpenCameraFramework Plugin

All notable changes to the **OpenCameraFramework** plugin are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [1.0.0-beta] — 2026-12-15

Initial public Beta release of the **OpenCameraFramework** Unreal Engine plugin (verified on UE 5.5 / Win64; MIT License).

### Added
- **Core Runtime (`OCFRuntime`)**:
  - `AOCFManager` (`APlayerCameraManager` subclass) with deterministic `Priority DESC → ActivationOrder DESC` arbitration, single-residency enforcement, flat `FOCFBlendSession` management, continuity cut composition, and dual-track external takeover (passive Sequencer / `SetViewTargetWithBlend` yield + stackable `AcquireExternalTakeover` handles).
  - `UOCFCameraClaim` and `UOCFMultiMemberCameraClaim` with three-axis control (Registration / Participation / Priority), named-reason set `StandDown` / `Engage` (`StartStandDownReason`), `Cold` vs. `Warm` standby modes, atomic frame-input snapshots, flat intra-Claim transitions, and byte-snapshot speculative probing.
  - `UOCFShot` fixed `Pose → Noise → Finalize` pipeline with Shipping-active channel write-permission rollback, zero-copy `PostProcessBlends` isolation, and `FOCFWriteTracker` multi-writer detection.
  - View-bound Post-Process boundary sanitizer (`OCFViewBoundPP`, default 46-field allowlist + fail-closed `UOCFRuntimeSettings` project widening) and array-order Base+POV engine handoff.
  - `UOCFTransitionPolicyAsset` centralized transition rules and `UOCFDirectorAsset` mode isolation.
  - **6 Claims**, **9 Shots & Blueprint presets (`BP_OCF*Shot`)**, **11 Solvers** (9 Pose, 1 Noise, 1 Finalize), **2 Extensions** (`Deoccluder`, `ImpulseListener`), **8 Data Trait interfaces**, `BP_OCFThirdPersonClaim`, `BP_OCFManager`, and `DA_OCFDirector_Example`.
- **Editor & Validation (`OCFEditor`)**:
  - L1 `OCFSolverPickerFilter` + `HideDropdown` on bare C++ Shots, L2 `OCFShotDetailsCustomization` & `OCFClaimDetailsCustomization`, L3 DataValidation asset validators (`Shot`, `Claim`, `TransitionPolicy`), and extensible `FOCFExtensionValidationRegistry`.
- **Diagnostics & Tests (`OCFRuntimeTests`, `OCFEditorTests`)**:
  - `showdebug OCF` overlay (with transition rule provenance & per-candidate block diagnosis) + `AOCFManager::DiagnoseClaim` + CVars + `DrawDebugPose` + `GetParticipationStats()`.
  - 144 automated tests (131 Runtime + 13 Editor), excluded from `Test` and `Shipping` builds.
- **Documentation & Packaging**:
  - Complete bilingual documentation (`Docs/` & `Docs/zh-CN/`), plugin icon (`Resources/Icon128.png`), and Fab/packaging filter (`Config/FilterPlugin.ini`).

### Known Beta Scope
- Single-residency contract: one `UOCFCameraClaim` is resident in at most one `AOCFManager` at a time (use one Claim instance per viewer for split-screen / multi-viewer setups).
- Verified on UE 5.5 / Win64 only; other UE 5.x versions and Mac / Linux are not yet verified (UE 6.0 will be supported on a separate branch).

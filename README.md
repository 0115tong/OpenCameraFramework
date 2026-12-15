<p align="center">
  <img src="Resources/Icon128.png" width="96" height="96" alt="OpenCameraFramework Logo" />
</p>

<h1 align="center">OpenCameraFramework (OCF) — Beta</h1>

<p align="center">
  <strong>Status: Beta (<code>v1.0-beta</code>)</strong> · <strong>License: MIT</strong> · <strong>Unreal Engine: 5.5 (verified)</strong> · <strong>Platforms: Win64 (verified)</strong>
  <br />
  <strong>Language</strong>: <strong>English</strong> | <a href="README.zh-CN.md">简体中文</a>
</p>

**OpenCameraFramework (OCF)** is an open-source runtime camera framework for Unreal Engine that lets exploration, aim, vehicle, trigger-zone, and cutscene cameras coexist cleanly under one deterministic arbitration pipeline — without scattered `SetViewTarget` glue code.

### Three Concepts, Minimal Wiring

1. **`AOCFManager`** (`APlayerCameraManager`) — Set once on your `PlayerController`; elects one winning camera per frame and blends transitions.
2. **`UOCFCameraClaim`** (`UActorComponent`) — Drop onto any Character, Vehicle, or Trigger Actor to register a camera candidate; `AOCFManager` arbitrates live `Priority` every frame, while **`Engage` / `StandDown`** gates participation and idle cost (`Cold` / `Warm`).
3. **`UOCFShot`** (`UObject` / `BP_OCF*Shot` preset) — Reusable camera rig (**Pose → Noise → Finalize** + **Extensions** like sphere-sweep Deoccluder).

```cpp
// 1. PlayerController constructor
PlayerCameraManagerClass = AOCFManager::StaticClass();

// 2. Character constructor — auto-registers & follows local possession out of the box
ThirdPersonClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("ThirdPersonClaim"));
ThirdPersonClaim->Priority = 100;
ThirdPersonClaim->MemberShotClass = UMyThirdPersonShot::StaticClass(); // or BP_OCFThirdPersonShot in BP

AimClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("AimClaim"));
AimClaim->Priority = 120;
AimClaim->bStartStoodDown = true;
AimClaim->StartStandDownReason = TEXT("NotAiming");
AimClaim->MemberShotClass = UMyAimShot::StaticClass();

// 3. Toggle participation via Engage / StandDown (or drive Priority dynamically at runtime — see Docs/03)
void AMyCharacter::StartAim() { AimClaim->Engage(TEXT("NotAiming")); }
void AMyCharacter::StopAim()  { AimClaim->StandDown(TEXT("NotAiming")); }
```

In **Blueprint**, the workflow is identical: set `Player Camera Manager Class` to `BP_OCFManager`, add an **OCF Third Person Claim** component to your Pawn, pick `BP_OCFThirdPersonShot` as `Member Shot Class`, and call **Engage** / **Stand Down** from your input events.

---

## Design Philosophy: A Framework, Not a Turnkey Template

**OCF focuses on the underlying arbitration architecture and solve pipeline**, hardening the camera infrastructure that usually rots as a project grows (multi-system contention, lifecycle vs. standby cost, stage/channel safety, cross-rig transitions, and Sequencer handoff):

- **Built-ins = Architecture Validation & Reference Baseline**: The bundled Claims, Shots, Solvers, and Extensions exist to validate the pipeline end to end and give you working building blocks on day one.
- **Your Game Owns the Camera Feel**: Camera feel defines a game's identity. For production projects, **we encourage you to design your own project-specific `UOCFSolver`, `UOCFExtension`, `UOCFShot`, and `UOCFCameraClaim` nodes** (in C++ or Blueprint) rather than bending your gameplay around stock presets.

---

## Key Capabilities

- **C++ & Blueprint Ready**: Spawnable Claim components, `EditInlineNew` Shots/Solvers/Extensions, ready-made `BP_OCF*Shot` presets, and zero engine source modifications.
- **Live Priority Arbitration & Zero-Cost Standby**:
  - `AOCFManager` reads `Priority` live every frame — supporting both fixed priority bands and runtime dynamic scoring (see [03 — Claims & Lifecycle](Docs/03-Claims-and-Lifecycle.md#2-priority--tie-breaking)) — while Claims auto-register for their host actor's lifetime (`bAutoRegisterOnBeginPlay = true`) and pawn Claims automatically track local possession (`bStandDownUnlessLocallyPossessed = true`).
  - Independent gameplay systems compose standby holds via a **named reason set** (`StandDown("MenuOpen")`, `StandDown("NotAiming")`), with explicit **`Cold`** (zero idle CPU cost) or **`Warm`** (live background tracking) standby.
- **Centralized Blends & Director Modes**:
  - Author all cross-Claim transition times and curves once in a `UOCFTransitionPolicyAsset`.
  - Isolate entire camera groups (e.g. Broadcast, Spectator, Photo Mode) via `UOCFDirectorAsset` without unregistering gameplay cameras.
- **Zero-Wiring Sequencer & Cutscene Yield**: Automatically yields when Sequencer Camera Cuts or `SetViewTargetWithBlend` take over (`Active → BlendingOut → Yielded → BlendingIn`), plus stackable `AcquireExternalTakeover` handles for custom cinematic tools.
- **Editor Guardrails & Instant Runtime Diagnosis**:
  - Stage/Trait-filtered Solver pickers, bare C++ Shot classes hidden from dropdowns (`HideDropdown`), inline Details warnings, and save-time DataValidation.
  - `showdebug OCF` + `ocf.Debug.Candidates 1` (and `AOCFManager::DiagnoseClaim`) pinpoint the exact blocking gate for every camera and the exact transition rule matched.
- **Production-Hardened Architecture**: Deterministic replay-safe tie-breaking, per-stage channel write-protection, state-free multi-angle probing (`UOCFBestWatchClaim`), and a 46-field view-bound PostProcess boundary so cameras never overwrite level lighting/LUTs — covered by **144 automation tests** (see [02 — Architecture & Design](Docs/02-Architecture.md)).

---

## Documentation

| Document | Topic | 中文 |
|---|---|---|
| [01 — Getting Started](Docs/01-Getting-Started.md) | Installation, Manager setup, first camera in 5 minutes (BP & C++) | [快速开始](Docs/zh-CN/01-Getting-Started.md) |
| [02 — Architecture & Design](Docs/02-Architecture.md) | Claim vs Shot separation, three-axis model, pipeline channels, PP boundary | [架构与设计理念](Docs/zh-CN/02-Architecture.md) |
| [03 — Claims & Lifecycle](Docs/03-Claims-and-Lifecycle.md) | Registration, Priority & tie-breaking, named-reason `StandDown`/`Engage`, StandbyMode, 6 built-in Claims | [Claim 与生命周期](Docs/zh-CN/03-Claims-and-Lifecycle.md) |
| [04 — Shots, Solvers & Extensions](Docs/04-Shots-Solvers-Extensions.md) | Built-in Shots/Solvers/Extensions, data traits, writing custom Solvers & Extensions | [Shot、Solver 与 Extension](Docs/zh-CN/04-Shots-Solvers-Extensions.md) |
| [05 — Transitions, Directors & Takeover](Docs/05-Transitions-Directors-Takeover.md) | Transition policy rules, BlendHints, Director modes, Sequencer & external takeover | [过渡、导演模式与外部接管](Docs/zh-CN/05-Transitions-Directors-Takeover.md) |
| [06 — Editor, Debugging & Testing](Docs/06-Editor-Debugging-Testing.md) | Editor validation, `showdebug OCF` & `DiagnoseClaim`, 144 tests, Beta notes & FAQ | [编辑器、调试与测试](Docs/zh-CN/06-Editor-Debugging-Testing.md) |
| [07 — Integration Guide & Best Practices](Docs/07-Integration-Guide.md) | Priority bands & dynamic priority trade-offs, Cold/Warm budgeting, multi-pawn handoffs, anti-patterns | [实际项目接入指南](Docs/zh-CN/07-Integration-Guide.md) |

---

## Runnable Showcase Project (`OCF_Showcase`)

Want to explore a complete playable UE 5.5 project exercising all 11 interactive stations (on-foot orbit, deoccluder maze, shoulder aim, vehicle enter/exit possession handoff, chase/free-look/cockpit, impact impulses, fixed camera zones, dynamic BestWatch probing, Sequencer cutscene yield, and trackside Broadcast Director)?

- Download **`OCF_Showcase_UE5.5_v1.0.0-beta.zip`** from [**GitHub Releases**](https://github.com/0115tong/OpenCameraFramework/releases), unzip, open `DEMO_OCF.uproject`, and press **Play**.
- Distributing the binary showcase assets via GitHub Releases keeps this Git repository pure source + lightweight presets (**~130 KB, zero Git LFS required**).

---

## Installation

OCF depends only on stock Unreal Engine modules and the built-in **DataValidation** plugin.

### Option 1: Git Submodule (recommended for Git projects)

Add this repository directly into your project's `Plugins/` directory (no Git LFS required):

```bash
git submodule add https://github.com/0115tong/OpenCameraFramework.git Plugins/OpenCameraFramework
```

Regenerate project files and build.

### Option 2: Download ZIP / Manual Source Copy

Download this repository (or clone it) into `<YourProject>/Plugins/OpenCameraFramework` and regenerate project files.

### Option 3: Fab Marketplace (Planned)

A pre-packaged Fab release is planned after the Beta stabilization window.

<details>
<summary><strong>Packaging & Module Notes</strong></summary>

- **Enabled by default**: `OpenCameraFramework.uplugin` sets `"EnabledByDefault": true`, so the plugin activates automatically once placed in `<YourProject>/Plugins/`. Uncheck it in **Edit → Plugins** to disable it in a specific `.uproject`.
- **Test module in Development game builds**: `OCFRuntimeTests` is excluded from `Test` and `Shipping` configurations, and kept loadable in `Development` / `DebugGame` so runtime tests can run under `-game`. To exclude it from standalone `Development` game builds as well, add `"TargetDenyList": [ "Game", "Client", "Server" ]` to the `OCFRuntimeTests` entry in `OpenCameraFramework.uplugin`.
</details>

---

## Built-in Content Summary

> Shipped nodes serve as both a ready-to-run baseline and reference implementations of OCF's contracts — mix, subclass, or replace them freely with your own project-specific nodes (see [04 — Shots, Solvers & Extensions](Docs/04-Shots-Solvers-Extensions.md)).

- **Claims (`UOCFCameraClaim`)**: `UOCFThirdPersonClaim`, `UOCFVehicleClaim` (Chase + Free-look multi-member), `UOCFCockpitClaim`, `UOCFMultiTargetClaim`, `UOCFFixedCameraZoneClaim`, `UOCFBestWatchClaim`.
- **Assembled Shot Presets (`Content/BP_OCF*Shot` & `UOCF*Shot` C++ bases)**: Third Person, Vehicle Chase, Vehicle Free Look, Cockpit, Watch, Dolly Watch, Fixed View, Surveillance, Multi-Target.
- **Solvers (`UOCFSolver`)**:
  - **Pose (9)**: Orbit, Vehicle Chase, Vehicle Orbit, Cockpit, Fixed, Fixed Watch, Watch, Dolly Watch, Group Framing.
  - **Noise (1)**: Handheld Sway.
  - **Finalize (1)**: Pitch Limit.
- **Extensions (`UOCFExtension`)**: Deoccluder (sphere sweep: instant pull-in, smooth recovery), Impulse Listener (exponentially decaying camera impulse).

---

## Debugging & Tests

- **Runtime HUD**: `showdebug OCF` (with `ocf.Debug.Candidates 1` to see every Claim's blocking gate and matched transition rule; `ocf.Debug.Pipeline` and `ocf.Debug.Verbose` for channel breakdown), plus `AOCFManager::DiagnoseClaim` in Blueprint/C++.
- **Automation Tests**: **144 tests** (`131` in `OCFRuntimeTests`, `13` in `OCFEditorTests`). Run via **Tools → Session Frontend → Automation** with filter `OCF.`.

---

## Status & Engine Compatibility

- **Beta (`IsBetaVersion = true`)**: Core runtime architecture and contracts are tested and stable; public API details, editor UX, and packaging defaults may still be refined based on community feedback prior to `1.0` GA.
- **Unreal Engine Support**: Verified on **Unreal Engine 5.5 / Win64** only. Other UE 5.x versions and Mac / Linux will be listed once verified. Unreal Engine 6.0 removes Blueprint and will be supported on a separate branch.

---

## License

Licensed under the [MIT License](LICENSE).

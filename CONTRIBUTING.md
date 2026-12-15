# Contributing to OpenCameraFramework (OCF)

Thank you for your interest in contributing to **OpenCameraFramework**! Issues, bug reports, documentation improvements, tests, and pull requests are all welcome.

> 中文贡献者也可以直接使用中文提交 Issue 或 Pull Request。

---

## Repository & Showcase Distribution

- **`main` branch** — Standalone **OpenCameraFramework** Unreal Engine plugin (plugin root at repository root, zero Git LFS dependencies). Place directly under `<YourProject>/Plugins/OpenCameraFramework/` to develop and test.
- **GitHub Releases** — Pre-packaged **`OCF_Showcase`** playable UE 5.5 example project archive (`DEMO_OCF.uproject`, 11 interactive camera stations, procedural map builder, and `-OCFAutoTour` runner).

---

## Core Architectural Invariants

Before modifying `OCFRuntime` or `OCFEditor`, please review [02 — Architecture & Design](Docs/02-Architecture.md) and preserve these contracts:

1. **Zero Engine Modifications**: `OCFRuntime` must depend only on stock Unreal Engine modules (`Core`, `CoreUObject`, `Engine`, `GameplayTags`, `DeveloperSettings`).
2. **Claim vs. Shot Separation**:
   - `AOCFManager` arbitrates `UOCFCameraClaim` candidates only and never evaluates `UOCFShot` directly.
   - Claim production (`ProduceProposal`, `FOCFClaimEvalResult`) stays C++-only; Blueprint authors configure Claims, react to `BlueprintNativeEvent` callbacks, and author `UOCFShot` / `UOCFSolver` / `UOCFExtension`.
3. **Three Orthogonal Axes**:
   - **Registration** follows actor / streaming-level lifetime (`BeginPlay` / `EndPlay`) and enforces the single-residency gate.
   - **Participation** uses named-reason set `StandDown(Reason)` / `Engage(Reason)`, `HasGameplayReason()`, `StandbyMode` (`Cold` / `Warm`), and `UOCFDirectorAsset`.
   - **Ranking** reads `Priority` live every frame (the framework itself never writes to a Claim's `Priority`) and breaks ties via deterministic per-Manager monotonic `ActivationOrder` (never wall-clock timestamps).
4. **Fixed Shot Pipeline & Channel Safety**:
   - Keep `Pose → Noise → Finalize` stage ordering and structural channel rollback (active in Shipping builds too).
   - Keep `PostProcessBlends` zero-copy move-isolated outside `Pose` and `Finalize`.
5. **Speculative Snapshot Contract (`SerializeState`)**:
   - Every new native C++ `UOCFSolver` or `UOCFExtension` must explicitly override `SerializeState(FArchive& Ar)` (use `OCFState::Ser(Ar, bFlag)` for `bool`, or provide an empty override if stateless). This is enforced by reflection completeness tests.
6. **View-Bound Post-Process Boundary**:
   - Never add world-look fields (color grading, LUTs, tonemapper, GI/AO) or renderer policy switches to the default allowlist in `OCFViewBoundPostProcess.cpp`.

---

## Coding Conventions

- Include the standard license header at the top of every `.h`, `.cpp`, and `.cs` file:
  ```cpp
  // Copyright OpenCameraFramework Contributors. All Rights Reserved.
  ```
- Keep internal runtime structs/enums out of Blueprint (`UENUM()` / `USTRUCT()` without `BlueprintType`) unless they are an intentional Blueprint API surface.
- Access Solver Data Traits via static dispatch only (`IOCFXxxTrait::Execute_GetXxx(Shot)`), never direct virtual calls.
- Avoid `TODO` / `FIXME` / `HACK` comments or machine-local paths in committed code.
- Place runtime unit/integration tests in `OCFRuntimeTests` (must remain loadable in `-game` with no editor dependencies) and editor/validation tests in `OCFEditorTests`.

---

## Building & Running Automated Tests

1. Place this repository at `<YourProject>/Plugins/OpenCameraFramework/` (for example inside the `DEMO_OCF` showcase project from Releases) and build your Editor target (`Win64`, UE 5.5).
2. Run the full OCF automation suite (**144 tests** across `OCFRuntimeTests` and `OCFEditorTests`):

   ```powershell
   UnrealEditor-Cmd.exe "<YourProject>.uproject" -ExecCmds="Automation RunTests OCF; Quit" -unattended -nopause -nullrhi -nosplash
   ```

3. Optionally verify `-game` runtime tests without the editor:

   ```powershell
   UnrealEditor-Cmd.exe "<YourProject>.uproject" -game -ExecCmds="Automation RunTests OCF.Runtime; Quit" -unattended -nopause -nullrhi -nosplash
   ```

4. If your change affects public APIs, asset presets, or workflows, update both English and Simplified Chinese docs under `Docs/` and `Docs/zh-CN/`.

---

## Reporting Bugs & Requesting Features

- Use the [Bug Report](.github/ISSUE_TEMPLATE/bug_report.yml) or [Feature Request](.github/ISSUE_TEMPLATE/feature_request.yml) issue forms.
- For runtime camera bugs, capturing `showdebug OCF` output (with `ocf.Debug.Candidates 1` if relevant) and `LogOpenCamera` log lines makes diagnosis much faster.

---

## License

By contributing, you agree that your contributions will be licensed under the [MIT License](LICENSE).

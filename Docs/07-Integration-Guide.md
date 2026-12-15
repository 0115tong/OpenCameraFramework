# 07 — Real-World Integration Guide & Best Practices

> **Language**: **English** | [简体中文](zh-CN/07-Integration-Guide.md) · [Back to Plugin README](../README.md)

This guide distills the production patterns demonstrated in the `OCF_Showcase` example project into concrete rules and conventions for integrating OpenCameraFramework into a real Unreal Engine project.

---

## 1. The Golden Rule: Three Separate Axes

Keep these three concerns strictly separated across your entire codebase:

1. **Existence = Registration (`BeginPlay` → `EndPlay`)**
   - Keep `bAutoRegisterOnBeginPlay = true` (the default) on Claims owned by Pawns, Vehicles, Trigger Areas, or World Rigs.
   - Never call `RegisterWithManager()` / `UnregisterFromManager()` just to toggle a camera mode on or off — registration belongs to actor and level-streaming lifetime.
2. **Competition = Stand-Down / Engage (`StandDown` / `Engage` + `bStandDownUnlessLocallyPossessed`)**
   - Toggle temporary modes (aiming, cockpit view, dialogue close-up, trigger zones, broadcast mode) with `Engage(Reason)` and `StandDown(Reason)`.
   - Always prefer named `FName` reasons (`StandDown(TEXT("NotAiming"))`, `StandDown(TEXT("InventoryOpen"))`, plus `StartStandDownReason` when `bStartStoodDown = true`). Reasons form an **idempotent set** (`AddUnique` / `Remove`), so each system safely asserts and releases its own token without clobbering others.
3. **Ranking = Live Priority Arbitration (`Priority`)**
   - `AOCFManager` reads `Priority` live every frame (supporting both fixed priority bands and runtime dynamic scoring; OCF itself never modifies `Priority`). Note that lowering `Priority` alone leaves a Claim evaluated every frame and does not restamp `ActivationOrder` — pair with `StandDown` / `Engage` when turning an inactive camera off (see [03 — Claims & Lifecycle](03-Claims-and-Lifecycle.md#2-priority--tie-breaking)).

### Example Priority Band Table

Define one shared priority header or DataTable for your project:

| Band | Example Value | Camera Category |
|---|---|---|
| Base Gameplay | `100` | On-foot exploration (`Character`), vehicle chase/free-look (`Vehicle`) |
| Pawn Mode Overlay | `110 – 130` | Cockpit toggle (`110`), shoulder aim (`120`), lock-on / melee focus (`130`) |
| World-Anchored Areas | `150` | Fixed camera zones (`FixedZone`), dynamic clear-shot rooms (`BestWatch`), boss arena framing |
| Global Overrides / Directors | `200+` | Broadcast / spectator rigs (`200`), photo mode, killcam |

Leaving gaps of `10–20` between bands lets designers insert intermediate modes without renumbering existing assets.

---

## 2. Budgeting StandbyMode: `Cold` vs `Warm`

Every resident Claim has an explicit `StandbyMode`:

- **Default to `Cold`** (`EOCFStandbyMode::Cold`).
  - Zero per-frame evaluation cost while stood down (once any outgoing blend finishes).
  - Resets solver/extension state cleanly before the next Engage — ideal for aim cameras, parked vehicles, cockpit toggles, trigger zones, and broadcast rigs.
  - Because a `Cold` Claim is not evaluated while idle, you do not need to keep populating its runtime targets while it is stood down.
- **Opt into `Warm` deliberately** (`EOCFStandbyMode::Warm`).
  - Use `Warm` only for cameras whose damping/orbit state must stay alive while another camera temporarily wins — e.g. a character's main exploration camera stays `Warm` while driving a car so exiting the car blends smoothly into a live orbit camera.
  - Monitor total per-frame evaluations with `AOCFManager::GetParticipationStats()` (`Engaged + StandbyEvaluated`) during profiling.

---

## 3. Pawn Possession & Multi-Pawn Handoffs

OCF never moves or evicts Claims on `Possess()`. Instead:

1. Keep `bStandDownUnlessLocallyPossessed = true` (the default) on every Pawn-owned Claim (`ThirdPerson`, `Aim`, `Vehicle`, `Cockpit`).
2. Secondary toggles on the Pawn (like `AimClaim` or `CockpitClaim`) additionally set `bStartStoodDown = true` with a named `StartStandDownReason` (e.g. `"NotAiming"`, `"CockpitOff"`) and manage their own gameplay hold (`Engage(Reason)` / `StandDown(Reason)`).
3. Because the Claim's built-in possession hold (`bStoodDownByClaim`) is stored separately from gameplay reasons, your controller only has to call `Possess(NewPawn)`:
   - The released Pawn's Claims stand down automatically (while still feeding the outgoing transition blend cleanly).
   - The newly possessed Pawn's main Claim engages automatically.
   - `AOCFManager` resolves the `Character → Vehicle` or `Vehicle → Character` rule from `UOCFTransitionPolicyAsset` automatically.
4. **Input cleanup**: Still clean up Enhanced Input mapping contexts and transient pawn states (such as calling `StopAim()` when unpossessed) in `NotifyControllerChanged()`.

---

## 4. Organizing GameplayTags & Transition Policy

### Tag Naming Convention

Keep three clean namespaces under your project prefix:

- **Claim Identities**: `<Project>.Claim.<Name>` (e.g. `OCFDemo.Claim.Character`, `OCFDemo.Claim.Aim`, `OCFDemo.Claim.Vehicle`) — used exclusively as `FromTag` / `ToTag` keys in `UOCFTransitionPolicyAsset`.
- **Zone / Slot Keys**: `<Project>.Zone.<Name>` (e.g. `OCFDemo.Zone.1`) — used by `UOCFFixedCameraZoneClaim::Slots`.
- **Director & Mode Tags**: `<Project>.Mode.<Name>` (on Claim `RequiredDirectorModeTag` and Director `ActiveShotModeTags`) and `<Project>.Director.<Name>` (on `UOCFDirectorAsset::DirectorModeTag`).

### Centralize Transition Rules in One Asset

- Put cross-Claim blend rules in a single `UOCFTransitionPolicyAsset` assigned on `AOCFManager` (via `PlayerController::BeginPlay` or `BP_OCFManager` defaults).
- Reserve each Claim's local `BlendPolicy` strictly as a sensible fallback when no explicit rule matches.
- Remember: **intra-Claim** member switches (like `VehicleClaim`'s Chase ↔ Free-Look or `FixedCameraZoneClaim` room cuts) do **not** read `UOCFTransitionPolicyAsset`; configure them on the multi-member Claim itself (`ChaseFreeLookBlend`, `AngleSwitchPolicy`).

---

## 5. Level Streaming, World Cameras & Directors

- **Level Streaming**: Because `bStartStoodDown` (`StartStandDownReason`) is re-applied on `BeginPlay` and `EndPlay` unregisters the Claim, streaming a sublevel out cleanly removes its world cameras, and streaming it back in restores the authored initial state.
- **World Trigger Areas**: Bind `WatchedSubject` and update `ActiveZoneKey` before calling `Engage(Reason)`, and call `StandDown(Reason)` on exit.
- **Directors (`UOCFDirectorAsset`)**: Tag gameplay Claims with `Mode.Gameplay`. When entering a global mode such as Broadcast, Replay, or Spectator, activate a Director whose `ActiveShotModeTags` lists only that mode's tag. All gameplay Claims drop into standby without losing residency, and automatically resume when `SetActiveDirector(nullptr)` is called.

---

## 6. Working with Cinematics & Art Pipelines

- **Sequencer**: No special setup required. Sequencer Camera Cuts automatically trigger OCF's passive yield (`BlendingOut → Yielded → BlendingIn`). Bind `AOCFManager::OnTakeoverBegan` / `OnTakeoverEnded` to hide gameplay HUD or pause gameplay camera hints during cutscenes.
- **Custom Cutscene / Replay Tools**: Always pair `AcquireExternalTakeover(DeclarerIdentity)` with `ReleaseExternalTakeover(Handle)` (including on actor `EndPlay` / abort paths) so a leaked handle cannot permanently freeze OCF.
- **Art / Post-Process Ownership**: Let environment artists own global grading/LUTs via `PostProcessVolume`. Use Claim `PostProcessBlends` strictly for lens effects (DoF, vignette, exposure shifts, subtle bloom/chromatic aberration). If your project intentionally allows a Claim to drive an extra field, whitelist it once in `Project Settings → Plugins → Open Camera Framework`.

---

## 7. Common Anti-Patterns to Avoid

| Anti-Pattern | Why It Breaks | Do This Instead |
|---|---|---|
| Lowering `Claim->Priority` expecting an inactive camera to stop evaluating | A low-Priority Claim remains `Candidate`: it still evaluates every frame (requiring valid target data), can still win if nothing higher is active, and writing `Priority` does not restamp `ActivationOrder` | Drive `Priority` dynamically when ranking active competitors, and use `StandDown(Reason)` / `Engage(Reason)` when a camera should step out of competition or rest in `Cold` standby |
| Registering / unregistering Claims every time the player aims or toggles cockpit | Unnecessary residency churn; breaks single-residency assumptions and loses clean standby control | Keep `bAutoRegisterOnBeginPlay = true`; toggle with `StandDown` / `Engage` |
| Setting `MemberShotClass` to a bare C++ `UOCF*Shot` class | Bare C++ Shot classes have `PoseSolver = nullptr` and fail Editor Data Validation | Assign `BP_OCF*Shot` presets or your own assembled Shot subclass |
| Putting `Warm` standby on dozens of parked vehicles or distant zone cameras | Wastes CPU evaluating cameras the player is nowhere near | Keep `StandbyMode = Cold` (default) everywhere except a few deliberate handoff cameras |
| Feeding the same mouse look delta into both `ControlRotation` and `AddAimInput` | Double-counts player input on rig-anchored Shots | Use `ControlRotation` for orbit Shots and `AddAimInput` strictly for rig-relative look offsets |
| Driving world color grading / LUTs from a Shot's PostProcess | Stripped by the view-bound PP sanitizer and fights level lighting | Author world look in `PostProcessVolume`; reserve Claim PP for view-bound lens expression |

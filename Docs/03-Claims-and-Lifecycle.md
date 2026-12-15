# 03 — Claims & Lifecycle

> **Language**: **English** | [简体中文](zh-CN/03-Claims-and-Lifecycle.md) · [Back to Plugin README](../README.md)

`UOCFCameraClaim` is the actor component that represents a camera intent and participates in `AOCFManager` arbitration.

---

## 1. Registration & Residency

| API / Property | Behavior |
|---|---|
| `bAutoRegisterOnBeginPlay` (default `true`) | Automatically calls `RegisterWithManager()` in `BeginPlay` and unregisters in `EndPlay`. Set `false` only when driving `RegisterWithManager()` manually. |
| `RegisterWithManager(AOCFManager* InManager = nullptr)` | Registers into the target Manager. When `InManager` is null, resolves via `ResolveManager()` (owner's `PlayerController` → first local `PlayerController`). If the Manager does not exist yet during early `BeginPlay`, queues a bounded tick retry instead of silently dropping the request. |
| `UnregisterFromManager()` | Removes this Claim from the Manager's Candidate set (cancels any queued registration). |
| `SelfEvict()` | Claim-level self-removal for permanent existence failure. |

**Seamless Travel**: When a host actor travels seamlessly into a new `UWorld` without re-running `BeginPlay`, `UOCFCameraClaim::OnRegister()` detects the dead-world Manager and re-arms registration for Claims with `bAutoRegisterOnBeginPlay = true`.

**Possession Decoupling**: OCF *never* automatically unregisters or migrates a Claim when a Pawn is possessed or unpossessed. Instead, it forwards pawn controller changes to `OnOwnerControllerChanged(APawn*, AController* Old, AController* New)`.

---

## 2. Priority & Tie-Breaking

`UOCFCameraClaim::Priority` (`int32`, `EditAnywhere, BlueprintReadWrite`) is the primary election key among all engaged Claims:

- **Live per-frame reading**: `AOCFManager::CollectProposals()` reads `Claim->Priority` live every frame, and `ElectWinner()` sorts proposals by **`Priority DESC → ActivationOrder DESC`**.
- **Transitions are cause-agnostic**: Whenever the elected Winner changes — whether from a runtime `Priority` write, an `Engage` / `StandDown` call, registration/removal, or a Director change — `AOCFManager` runs the exact same `UOCFTransitionPolicyAsset` transition pipeline.
- **Framework non-mutation invariant**: OCF itself never modifies a Claim's `Priority` (including during possession changes, standby transitions, or Director isolation). Gameplay is free to use fixed priority bands, dynamic runtime scoring, or a hybrid of both.

### Choosing Between Dynamic `Priority` and `StandDown` / `Engage`

Both runtime `Priority` updates and `StandDown` / `Engage` are valid, tested workflows, with two concrete behavioral differences to keep in mind:

1. **Evaluation Cost & Eligibility (`Candidate` vs. `Standby`)**:
   - Lowering `Priority` leaves the Claim in `EOCFCandidateStatus::Candidate`: it continues to evaluate its Shot pipeline every frame (requiring valid gameplay targets) and can still win if no higher-Priority Claim is currently engaged.
   - Calling `StandDown(Reason)` puts the Claim on `EOCFCandidateStatus::Standby`: it is never electable, and in `Cold` mode (default) costs **zero** per-frame evaluations once any outgoing blend finishes.
2. **Equal-Priority Tie-Breaking (`ActivationOrder`)**:
   - Writing `Claim->Priority` does **not** restamp `ActivationOrder`. `ActivationOrder` is stamped on `RegisterClaim` and restamped only when re-engaging from a gameplay-caused standby (`Engage`).
   - Consequently, if two engaged Claims end up at the **same** `Priority`, the tie breaks by registration / last-`Engage` recency — **not** by which Claim raised its `Priority` last.

---

## 3. Stand-Down / Engage Axis

Once registered, a Claim is either **Engaged** (`EOCFCandidateStatus::Candidate` — evaluated and eligible to win) or on **Standby** (`EOCFCandidateStatus::Standby` — never eligible to win).

### Push Control: Named Reason Set (`StandDown` / `Engage`)

```cpp
Claim->StandDown(TEXT("MenuOpen"));   // Named reason (recommended)
Claim->Engage(TEXT("MenuOpen"));      // Releases only "MenuOpen"
bool bOut = Claim->IsStoodDown();
bool bHas = Claim->HasStandDownReason(TEXT("MenuOpen"));
TArray<FName> Held = Claim->GetStandDownReasons();
```

- **Idempotent set semantics (not an integer ref-count)**: `StandDown(Reason)` uses `AddUnique` and `Engage(Reason)` uses `Remove`. Calling `StandDown("MenuOpen")` twice and `Engage("MenuOpen")` once clears `"MenuOpen"`. Independent gameplay systems compose safely by passing distinct `FName` reasons.
- The Claim stays stood down as long as **any** gameplay reason is held **or** the Claim's internal response (`bStoodDownByClaim`, queryable via `IsStoodDownByClaimResponse()`) is active.
- **`bStartStoodDown`** (default `false`) + **`StartStandDownReason`** (default `NAME_None`): Applied on every `BeginPlay` by inserting `StartStandDownReason`, ensuring streamed-in levels always start from their authored initial state. Set `StartStandDownReason` to a named token (e.g. `"NotAiming"`, `"OutsideArea"`) so bare `Engage()` calls from other systems cannot accidentally release the initial hold, and wake it via `Engage(StartStandDownReason)`.

### Built-In Possession Response (`bStandDownUnlessLocallyPossessed`)

Enabled by default (`true`) on pawn-centric Claims (`UOCFThirdPersonClaim`, `UOCFVehicleClaim`, `UOCFCockpitClaim`):

- When enabled, the Claim engages only while a **local `APlayerController`** possesses its owning Pawn, and stands down otherwise (checked on `BeginPlay` and every `OnOwnerControllerChanged`). Uncheck it only when hosting one of these Claims on a non-Pawn Actor (`OCFEditor` warns if left enabled on a non-Pawn host).
- Stored separately from gameplay `StandDownReasons`: calling `Engage()` on a secondary mode (such as `AimClaim` or `CockpitClaim`) can never engage a camera whose Pawn is not currently locally possessed, and releasing possession never clobbers gameplay reasons.

### Pull Control: `HasGameplayReason()`

A virtual, side-effect-free predicate queried by `AOCFManager` before evaluation:

- Concrete Claims return `false` when required gameplay data is missing (e.g., no `FollowTarget`, no `WatchedSubject`, or no valid `ActiveZoneKey` slot).
- Returning `false` puts the Claim into **Cold Standby** regardless of `StandbyMode` (nothing valid to evaluate) and prevents evaluating invalid state.
- `OnDirectorModeRestored` also defaults to `HasGameplayReason()`.

---

## 4. StandbyMode: `Cold` vs `Warm`

Authored per Claim via `EOCFStandbyMode StandbyMode` (default `Cold`):

| Mode | Cost While on Standby | Behavior on Re-Engage | Typical Use Cases |
|---|---|---|---|
| **`Cold`** (default) | **Zero** (not evaluated once no longer feeding an active blend) | Resets member solver/extension states before first evaluation; starts cleanly from ideal pose | Aim cameras, parked vehicles, cockpit toggles, fixed zones, broadcast rigs |
| **`Warm`** | 1 evaluation per frame (while data is valid and no Director isolates it) | Continues smoothly from live tracked solver state | Main on-foot exploration camera while temporarily driving a vehicle |

> **Handover guarantee**: Even a `Cold` Claim keeps evaluating while it is actively feeding an outgoing Manager blend (`BlendSource`), so transitions out of it remain live instead of freezing mid-motion.

Inspect live evaluation cost via `AOCFManager::GetParticipationStats()` (`FOCFParticipationStats`: `Resident`, `Engaged`, `StandbyEvaluated`, `StandbyIdle`).

---

## 5. Claim Callbacks & Input

### BlueprintNativeEvent Callbacks

- `OnBecameWinner()` / `OnCeasedWinner()` — Claim-level Manager election events.
- `OnDirectorModeIsolation(const FGameplayTag& DirectorModeTag)` — Notification when an active Director excludes this Claim (the Manager places it on standby; isolation never removes residency).
- `OnDirectorModeRestored(const FGameplayTag& DirectorModeTag)` — Returns whether the Claim is ready to resume (defaults to `HasGameplayReason()`).
- `OnOwnerControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController)` — Fired when the owning Pawn changes controller.

### Per-Frame Input Forwarding

- `AddAimInput(FVector2D Delta, bool bActive = true)` — Pushes local pan/tilt look offset for the current frame (forwarded by `UOCFVehicleClaim` and `UOCFCockpitClaim`).
- `AddImpulse(FVector Impulse)` — Pushes a one-shot world-space camera impulse in cm (forwarded by `UOCFThirdPersonClaim`, `UOCFVehicleClaim`, and `UOCFCockpitClaim` to any `UOCFImpulseListenerExtension` on the active member Shot).

---

## 6. Built-In Claims Reference

All built-in Claims are Blueprint-spawnable components under category `OCF`.

| Claim Class | Display Name | Member Structure | Key Properties |
|---|---|---|---|
| `UOCFThirdPersonClaim` | OCF Third Person Claim | Single member (`MemberShotClass` → `UOCFThirdPersonShot`) | `FollowTarget` (defaults to owner), `bStandDownUnlessLocallyPossessed` |
| `UOCFVehicleClaim` | OCF Vehicle Claim | Multi-member (`ChaseShotClass` + `FreeLookShotClass`) | `Vehicle` (defaults to owner), `bFreeLookActive`, `ChaseFreeLookBlend`, `bStandDownUnlessLocallyPossessed` |
| `UOCFCockpitClaim` | OCF Cockpit Claim | Single member (`MemberShotClass` → `UOCFCockpitShot`) | `MountHost` (defaults to owner), `CameraSocketName`, `bStandDownUnlessLocallyPossessed` |
| `UOCFMultiTargetClaim` | OCF Multi-Target Claim | Single member (`MemberShotClass` → `UOCFMultiTargetShot`) | `FollowAnchor` (defaults to owner), `Targets`, `Weights` |
| `UOCFFixedCameraZoneClaim` | OCF Fixed Camera Zone Claim | Multi-member (`Slots`: `TArray<FOCFZoneCameraSlot>`) | `Slots` (`ZoneKey`, `ShotClass`, `CameraAnchor`, `SplineActor`, `CameraTransform`), `ActiveZoneKey`, `WatchedSubject` |
| `UOCFBestWatchClaim` | OCF Best Watch Claim | Multi-member (quality-probed `AngleShotClass` per anchor) | `AngleAnchors`, `WatchedSubject`, `AngleShotClass`, `OcclusionPenalty` (`10.0`), `PreferredDistance` (`600.0`), `DistanceWeight` (`1.0`), `IncumbentBonus` (`0.25`), `AngleSwitchPolicy` (default hard cut) |

### Multi-Member Intra-Claim Transitions

`UOCFMultiMemberCameraClaim` handles transitions between internal member Shots (e.g. `UOCFVehicleClaim`'s Chase ↔ Free-Look, or `UOCFFixedCameraZoneClaim` room cuts) **inside** the Claim:

- Intra-Claim transitions are governed by `GetIntraTransitionPolicy(From, To)` — not by `AOCFManager`'s `UOCFTransitionPolicyAsset`.
- Default intra-Claim policy is **hard cut** (matching fixed-camera zone and broadcast switching). `UOCFVehicleClaim` overrides this with `ChaseFreeLookBlend` for smooth Chase ↔ Free-Look transitions.
- Interrupted intra-Claim blends freeze the mid-blend state (`FrozenMidBlend`) and remain `Continuous` without popping.

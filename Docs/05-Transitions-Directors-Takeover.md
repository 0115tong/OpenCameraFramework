# 05 — Transitions, Directors & External Takeover

> **Language**: **English** | [简体中文](zh-CN/05-Transitions-Directors-Takeover.md) · [Back to Plugin README](../README.md)

This document covers how `AOCFManager` blends between winning Claims, isolates camera modes with Directors, and yields to Sequencer or custom cinematic tools.

---

## 1. Transition Policy (`UOCFTransitionPolicyAsset`)

When the winning `UOCFCameraClaim` changes, `AOCFManager` looks up a `FOCFTransitionRule` in its `TransitionPolicyAsset` using the outgoing and incoming Claims' `ClaimIdentityTag`:

### Rule Matching Precedence

`UOCFTransitionPolicyAsset::FindMatchingRule(FromTag, ToTag)` checks rules in strict specificity order:

1. **Exact match**: `Rule.FromTag == From` AND `Rule.ToTag == To`
2. **Single-sided wildcard**: exact `From` with empty `ToTag`, OR empty `FromTag` with exact `To`
3. **Global wildcard**: both `FromTag` and `ToTag` empty
4. **Fallback**: if no rule matches (or no policy asset is assigned), the incoming Claim's own `BlendPolicy` (`FOCFBlendPolicy`) is used.

> **First Winner**: When OCF transitions from `EngineSeed` (the very first valid OCF frame), it hard-cuts by default so the camera starts cleanly without dragging from world origin.

### Where Does a Blend Duration Come From?

Every camera transition duration comes from one of three OCF places (or the engine's own view-target blend during passive external takeover), all surfaced live in `showdebug OCF`:

1. **Cross-Claim Policy Rule**: `UOCFTransitionPolicyAsset` (`Blend:` / `LastTransition:` shows `TransitionPolicy.Rules[i](Exact|SingleWildcard|GlobalWildcard: From -> To)`).
2. **Cross-Claim Fallback**: Incoming Claim's `BlendPolicy` when no policy rule matches (`<Claim>.BlendPolicy(no-policy-match)`).
3. **Intra-Claim Member Switch**: `UOCFMultiMemberCameraClaim::GetIntraTransitionPolicy` (e.g. `UOCFVehicleClaim::ChaseFreeLookBlend`, shown under `IntraBlend:`).
4. *(External Takeover only)*: Unreal's `SetViewTargetWithBlend` `BlendTime` during `BlendingOut` / `BlendingIn` (shown under `EngineViewTargetBlend:`).

### Rule Fields (`FOCFTransitionRule` / `FOCFBlendPolicy`)

| Field | Purpose |
|---|---|
| `FromTag` / `ToTag` | `ClaimIdentityTag` pair (`FOCFTransitionRule` only; empty tag acts as wildcard). |
| `BlendDuration` | Blend length in seconds (ignored when `bHardCut = true`). |
| `BlendType` | `Linear`, `EaseIn`, `EaseOut`, `EaseInOut`, or `Custom`. |
| `CustomBlendCurve` | `FRuntimeFloatCurve` sampled when `BlendType == Custom` (Editor validator audits curve endpoints). |
| `bHardCut` | Instant switch; sets Unreal's `bGameCameraCutThisFrame`. |
| `bResetDestNodeStates` | Resets the destination Claim's active member solver/extension states and immediately re-evaluates it on the same frame (without re-capturing frame input) so the first blended frame never ships stale history. |

### Blend Hints (`EOCFBlendHint`)

Set on `UOCFShot::DefaultBlendHint` or dynamically on `FOCFPipelineState::BlendHint` (controls **orientation interpolation behavior only** — never blend duration):

- **`NoOrientationBlend`**: Skips orientation slerp; uses Destination's orientation throughout the blend.
- **`PreserveLookAtFocus`**: When both endpoints publish a valid `ReferenceLookAt`, interpolates the focus point and aims the blended camera at it (falling back to slerp on degenerate geometry).

### Interrupted Blends & Departure Snapshots

- If a new Winner takes over mid-blend, OCF captures the live mid-blend `FOCFPipelineState` as a `FrozenSnapshot` (`InterruptedBlend`) and starts the new blend smoothly from that exact frame — zero popping.
- If the outgoing `BlendSource` stops producing mid-blend (e.g. actor destroyed or unregistered), OCF freezes its last valid state (`ShotDeparture`) and finishes the blend cleanly.

### Runtime Configuration

```cpp
if (AOCFManager* Manager = Cast<AOCFManager>(PlayerCameraManager))
{
    Manager->SetTransitionPolicyAsset(MyPolicyAsset);
}
```

---

## 2. Director Modes (`UOCFDirectorAsset`)

A `UOCFDirectorAsset` controls which camera mode groups are allowed to compete globally:

- `DirectorModeTag`: Identifies the active Director mode (e.g. `OCFDemo.Director.Broadcast`).
- `ActiveShotModeTags`: `FGameplayTagContainer` listing allowed mode tags (e.g. `OCFDemo.Mode.Broadcast`).

### How Director Filtering Works

- **No active Director (`ActiveDirector == nullptr`)**: Nothing is filtered; all engaged Claims compete normally.
- **Active Director set**:
  - Claims whose `RequiredDirectorModeTag` is empty are unaffected.
  - Claims whose `RequiredDirectorModeTag` is **not** in `ActiveShotModeTags` are **Director-isolated**:
    - `AOCFManager` puts them on **Standby** (never removes residency) and invokes `OnDirectorModeIsolation(DirectorModeTag)`.
  - When the Director is cleared (`SetActiveDirector(nullptr)`) or switched to one that includes the tag, `AOCFManager` queries `OnDirectorModeRestored(DirectorModeTag)` (which defaults to `HasGameplayReason()`) and resumes eligible Claims.

```cpp
// Switch into Broadcast mode (isolates all Mode.Gameplay Claims)
Manager->SetActiveDirector(BroadcastDirector);

// Return to normal gameplay (restores isolated Claims)
Manager->SetActiveDirector(nullptr);
```

---

## 3. Cutscenes, Sequencer & External Takeover

OCF cooperates with Unreal's native camera takeover mechanisms via two tracks:

### Track 1: Passive Engine View-Target Yield (Sequencer & `SetViewTargetWithBlend`)

Zero wiring required. Whenever Sequencer's Camera Cut Track or gameplay calls `SetViewTargetWithBlend` to point the `PlayerController` at an external camera actor (a `CineCameraActor`, etc.):

1. `AOCFManager::ShouldOCFProduceForTarget(AActor* Target)` detects that the view target is no longer OCF-owned.
2. `EOCFProduceStatus` transitions cleanly through:
   - **`Active`** → OCF owns 100% of the frame (`OCFInfluenceWeight = 1.0`).
   - **`BlendingOut`** → Engine is blending from OCF to the external target (`OCFInfluenceWeight` ramps `1 → 0`).
   - **`Yielded`** → External target owns the frame; OCF skips arbitration and does not overwrite POV. Claim states remain preserved.
   - **`BlendingIn`** → Engine blends back to the player's Pawn (`OCFInfluenceWeight` ramps `0 → 1`) and OCF resumes seamlessly.

> **Null ViewTarget**: A `nullptr` view target means the engine has no camera opinion; `ShouldOCFProduceForTarget` returns `true` so OCF avoids producing a dead camera. Override `ShouldOCFProduceForTarget` in C++ to narrow or customize passive yield rules.

### Track 2: Active External Takeover Declaration

For custom cutscene runners, replay systems, photo modes, or third-party camera tools that drive the camera without swapping the engine ViewTarget:

```cpp
// Acquire (stackable — multiple systems may declare simultaneously)
FOCFExternalTakeoverHandle Handle = Manager->AcquireExternalTakeover(TEXT("PhotoMode"));

// Check validity in Blueprint via AOCFManager::IsTakeoverHandleValid(Handle)
// Check overall status via Manager->IsExternalTakeoverActive()

// Release when done — OCF resumes once the last active handle is released
Manager->ReleaseExternalTakeover(Handle);
```

### Takeover & View Delegates

Bindable in C++ and Blueprint on `AOCFManager`:

- `OnTakeoverBegan(const FOCFTakeoverInfo& Info)` — Reports `Track` (`PassiveEngineViewTarget` or `ActiveDeclaration`), `SourceIdentity`, `ExternalTarget`, and `ActiveDeclarationCount`.
- `OnTakeoverEnded(const FOCFTakeoverEndedInfo& Info)` — Reports `PreviousTakeover`, `EndReason` (`EngineViewTargetReturnedToOCF` or `ActiveDeclarationsReleased`), and `RestoredBy`.
- `OnViewResultApplied(EOCFProduceStatus Status, float OCFInfluenceWeight, const FOCFPipelineState& FinalState)` — Broadcast when OCF produces or blends (not broadcast while `Yielded`).

# 04 — Shots, Solvers & Extensions

> **Language**: **English** | [简体中文](zh-CN/04-Shots-Solvers-Extensions.md) · [Back to Plugin README](../README.md)

A `UOCFShot` is a pure expression / solve leaf driven by its owning `UOCFCameraClaim`. It combines **Data Traits** (interfaces providing gameplay inputs) with a **Pose → Noise → Finalize** Solver assembly and an ordered list of **Extensions**.

---

## 1. Solver Data Traits

Shots implement Data Trait `UInterface`s (`Core/OCFSolverDataTraits.h`); Solvers and Extensions declare required traits via `GetRequiredTraits()`. The Editor's L1 Solver picker automatically filters out incompatible Solvers, and L2/L3 validation catches mismatches before save.

| Trait Interface | Methods (use `Execute_*` static dispatch) | Typical Consumer |
|---|---|---|
| `IOCFFollowTargetTrait` | `GetFollowTarget()`, `GetFollowOffset()` | Orbit, Vehicle Chase/Orbit, Cockpit, Watch, Group Framing, Deoccluder |
| `IOCFLookAtTargetTrait` | `GetLookAtTarget()`, `GetLookAtOffset()` | Watch, Fixed Watch, Dolly Watch, Deoccluder fallback |
| `IOCFSplineSourceTrait` | `GetSplineSource()`, `GetSplinePosition()` | Dolly Watch |
| `IOCFTargetGroupTrait` | `GetTargetGroup()`, `GetTargetWeights()` | Group Framing |
| `IOCFControlRotationSourceTrait` | `GetControlRotation()` | Orbit |
| `IOCFFixedTransformTrait` | `GetFixedTransform()` | Fixed, Fixed Watch |
| `IOCFSocketNameTrait` | `GetSocketName()` | Cockpit |
| `IOCFAimInputTrait` | `ConsumeAimInput()` → `FOCFAimInputSample` | Vehicle Orbit, Cockpit |

> **Input separation rule**: `IOCFControlRotationSourceTrait` provides rig-positioning orientation (e.g., third-person orbit). `IOCFAimInputTrait` provides a local pan/tilt **offset** relative to a rig anchor (e.g., cockpit head-turn or vehicle free-look). Never feed the same physical look input into both traits on one Shot.

---

## 2. Built-In Shots & Blueprint Presets

The C++ Shot classes define data properties and trait implementations only — they intentionally leave `PoseSolver` null so you can subclass and assemble them in Blueprint or C++, and are marked `HideDropdown` so property pickers never offer an unassembled bare Shot alongside real presets. Ready-to-use assembled Blueprint presets live in `Plugins/OpenCameraFramework/Content/` (enable *Show Plugin Content* in the Content Browser / class picker):

| C++ Shot Class | Blueprint Preset | Implemented Traits | Intended Pose Solver |
|---|---|---|---|
| `UOCFThirdPersonShot` | `BP_OCFThirdPersonShot` | FollowTarget, ControlRotationSource | `UOCFOrbitPoseSolver` |
| `UOCFVehicleChaseShot` | `BP_OCFVehicleChaseShot` | FollowTarget | `UOCFVehicleChasePoseSolver` |
| `UOCFVehicleFreeLookShot` | `BP_OCFVehicleFreeLookShot` | FollowTarget, AimInput | `UOCFVehicleOrbitPoseSolver` |
| `UOCFCockpitShot` | `BP_OCFCockpitShot` | FollowTarget, SocketName, AimInput | `UOCFCockpitPoseSolver` |
| `UOCFWatchShot` | `BP_OCFWatchShot` | FollowTarget (Anchor), LookAtTarget | `UOCFWatchPoseSolver` |
| `UOCFDollyWatchShot` | `BP_OCFDollyWatchShot` | SplineSource, LookAtTarget | `UOCFDollyWatchPoseSolver` |
| `UOCFFixedViewShot` | `BP_OCFFixedViewShot` | FixedTransform | `UOCFFixedPoseSolver` |
| `UOCFSurveillanceShot` | `BP_OCFSurveillanceShot` | FixedTransform, LookAtTarget | `UOCFFixedWatchPoseSolver` |
| `UOCFMultiTargetShot` | `BP_OCFMultiTargetShot` | FollowTarget, TargetGroup | `UOCFGroupFramingPoseSolver` |

### Lens Configuration on `UOCFShot`

Every Shot seeds the full view lens block at the start of `Evaluate`:

- `DefaultFOV` (`90.0`)
- `DefaultBlendHint` (`EOCFBlendHint` bitmask)
- `DefaultAspectRatio` (`1.777778`)
- `bDefaultConstrainAspectRatio` (`false`)
- `DefaultProjectionMode` (`Perspective` / `Orthographic`)
- `DefaultOrthoWidth` (`512.0`)

### Member Expression Callbacks

- `OnBecameActiveExpression()` / `OnCeasedActiveExpression()`: `BlueprintNativeEvent` hooks fired by the owning Claim on the exact frame the member Shot's contribution to the final image crosses the visibility threshold (`FinalOutputWeight > epsilon`).

---

## 3. Built-In Solvers

### Pose Stage (`EOCFStage::Pose` — 9 Solvers)

| Solver Class | Display Name | Key Parameters | Notes |
|---|---|---|---|
| `UOCFOrbitPoseSolver` | Orbit (Pose) | `ArmLength` (400), `TargetOffset`, `SocketOffset`, `PivotSmoothingTime` (0), `RotationSmoothingTime` (0.06) | ControlRotation-driven third-person orbit |
| `UOCFVehicleChasePoseSolver` | Vehicle Chase (Pose) | `HeadingSource` (`Velocity` / `TargetForward`), `VelocityFilterStrength` (6), `ArmLength` (600), `PitchAngle` (10), `PivotSmoothingTime` (0.08), `RotationSmoothingTime` (0.12), `BankBlend` (0), `MaxTiltAngle` (30) | Speed/heading-aligned chase camera with optional chassis banking |
| `UOCFVehicleOrbitPoseSolver` | Vehicle Orbit (Pose) | Same chase/heading/banking params + `MinPitch` (-70), `MaxPitch` (70), `bEnableRecentering` (true), `RecenterWaitTime` (1.5), `RecenterSmoothingTime` (0.18) | Vehicle free-look orbit around rig heading with auto-recenter |
| `UOCFCockpitPoseSolver` | Cockpit (Pose) | `LocalOffset`, `PositionSmoothingTime` (0), `RotationSmoothingTime` (0), `MinPitch` (-70), `MaxPitch` (70), `bEnableRecentering` (true), `RecenterWaitTime` (1.5), `RecenterSmoothingTime` (0.18) | Socket-mounted interior/FP camera with head-turn |
| `UOCFFixedPoseSolver` | Fixed (Pose) | `OrientationSmoothingTime` (0) | Stationary fixed-transform camera |
| `UOCFFixedWatchPoseSolver` | Fixed Watch (Pose) | `OrientationSmoothingTime` (0.1) | Fixed world position tracking a moving `LookAtTarget` (surveillance) |
| `UOCFWatchPoseSolver` | Watch (Pose) | `PositionSmoothingTime` (0.08), `OrientationSmoothingTime` (0.1) | Anchor-positioned camera tracking `LookAtTarget` |
| `UOCFDollyWatchPoseSolver` | Dolly Watch (Pose) | `OrientationSmoothingTime` (0.1) | Rides a `USplineComponent` while tracking `LookAtTarget` |
| `UOCFGroupFramingPoseSolver` | Group Framing (Pose) | `PositionSmoothingTime` (0.08), `OrientationSmoothingTime` (0.1), `FramingSize` (0.7), `AssumedTargetRadius` (50), `AspectRatio` (16/9), `MinFOV` (20), `MaxFOV` (110), `FOVSmoothingTime` (0.2) | Frames a weighted group of targets by dynamically adapting FOV and look-at focus |

### Noise Stage (`EOCFStage::Noise` — 1 Solver)

| Solver Class | Display Name | Key Parameters | Notes |
|---|---|---|---|
| `UOCFHandheldNoiseSolver` | Handheld Sway (Noise) | `RotationAmplitude` (0.6, 0.6, 0.4), `PositionAmplitude`, `Frequency` (0.7), `PhaseOffset` (0) | Deterministic Perlin handheld motion using dt-accumulated phase (`NoiseTime`) |

### Finalize Stage (`EOCFStage::Finalize` — 1 Solver)

| Solver Class | Display Name | Key Parameters | Notes |
|---|---|---|---|
| `UOCFPitchLimitFinalizeSolver` | Pitch Limit (Finalize) | `MinPitch` (-75), `MaxPitch` (75) | Clamps composed pitch; bit-exact identity when already inside bounds |

---

## 4. Built-In Extensions

Extensions hook into `OnPostStage` for stages matching their `DeclaredStageInterests` bitmask (`EOCFStageMask`). They may write to `Correction`, `FOV`, `BlendHint`, and `CustomBlendables`.

| Extension Class | Stage Interest | Key Parameters | Behavior |
|---|---|---|---|
| `UOCFDeoccluderExtension` | `Finalize` | `CollisionChannel` (`ECC_Camera`), `CameraRadius` (12), `RecoverySmoothingTime` (0.2) | Sphere sweep from target (`FollowTarget` or fallback `LookAtTarget`) to solved camera position. Pulls in **instantly** to prevent clipping and recovers outward smoothly. |
| `UOCFImpulseListenerExtension` | `Noise` | `Gain` (1.0), `DecayTime` (0.1) | Exponentially decays accumulated world-space impulses (`AddImpulse`) into `PositionCorrection`. |

---

## 5. Authoring Custom Solvers & Extensions

Both `UOCFSolver` and `UOCFExtension` are `Blueprintable` and `EditInlineNew`.

### Custom Solver Checklist (C++ or Blueprint)

1. Override `GetStage()` to return `Pose`, `Noise`, or `Finalize`.
2. Override `GetRequiredTraits()` to return any `UOCFSolverDataTrait` interface classes your Solver reads.
3. Override `Evaluate(UOCFShot* OwningShot, FOCFPipelineState& InOutState, float DeltaTime)`:
   - Read traits via static dispatch (`IOCFFollowTargetTrait::Execute_GetFollowTarget(OwningShot)`).
   - Write **only** to channels legal for your stage (illegal writes are rolled back and logged).
   - Return `false` if required runtime data is missing or invalid.
4. Override `ResetState()` to clear any damping/integration history.
5. **Cross-frame state snapshot (`SerializeState`)**:
   - **Blueprint Solvers / Extensions**: Automatic! `UOCFSolver::SerializeState` and `UOCFExtension::SerializeState` default to `SerializeScriptProperties`, so Blueprint member variables automatically participate in speculative capture/restore.
   - **Native C++ Solvers / Extensions**: Override `SerializeState(FArchive& Ar)` explicitly — serialize every persistent runtime field (use `OCFState::Ser(Ar, bFlag)` for `bool`), or provide an empty override if stateless.

```cpp
void UMyCustomSolver::SerializeState(FArchive& Ar)
{
    Ar << DampedOffset;
    OCFState::Ser(Ar, bInitialized);
}
```

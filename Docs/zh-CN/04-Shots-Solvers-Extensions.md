# 04 — Shot、Solver 与 Extension

> **语言**：[English](../04-Shots-Solvers-Extensions.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

`UOCFShot` 是由所属 `UOCFCameraClaim` 驱动的纯粹表达与求解单元。它把 **Data Traits**（向求解器提供玩法数据的接口）、**Pose → Noise → Finalize** 三段 Solver 装配，以及有序的 **Extensions** 列表组合在一起。

---

## 1. Solver Data Traits（数据特征接口）

Shot 实现 Data Trait `UInterface`（`Core/OCFSolverDataTraits.h`），Solver 与 Extension 通过 `GetRequiredTraits()` 声明所需接口。编辑器 L1 选择器会自动过滤不兼容的 Solver，L2/L3 校验会在保存前捕获失配。

| Trait 接口 | 方法（务必用 `Execute_*` 静态派发） | 典型使用者 |
|---|---|---|
| `IOCFFollowTargetTrait` | `GetFollowTarget()`, `GetFollowOffset()` | Orbit、Vehicle Chase/Orbit、Cockpit、Watch、Group Framing、Deoccluder |
| `IOCFLookAtTargetTrait` | `GetLookAtTarget()`, `GetLookAtOffset()` | Watch、Fixed Watch、Dolly Watch、Deoccluder 兜底 |
| `IOCFSplineSourceTrait` | `GetSplineSource()`, `GetSplinePosition()` | Dolly Watch |
| `IOCFTargetGroupTrait` | `GetTargetGroup()`, `GetTargetWeights()` | Group Framing |
| `IOCFControlRotationSourceTrait` | `GetControlRotation()` | Orbit |
| `IOCFFixedTransformTrait` | `GetFixedTransform()` | Fixed、Fixed Watch |
| `IOCFSocketNameTrait` | `GetSocketName()` | Cockpit |
| `IOCFAimInputTrait` | `ConsumeAimInput()` → `FOCFAimInputSample` | Vehicle Orbit、Cockpit |

> **输入语义隔离原则**：`IOCFControlRotationSourceTrait` 是机位定位朝向（如第三人称环绕）；`IOCFAimInputTrait` 是相对机位锚点的局部偏航/俯仰**偏移**（如座舱转头、载具自由观察）。同一个 Shot 切勿将同一物理视角输入同时喂给两个 Trait，否则会被双重计数。

---

## 2. 内置 Shot 与蓝图预设

C++ Shot 类只包含数据属性和 Trait 实现，默认故意将 `PoseSolver` 留空以便在蓝图或 C++ 子类中自由装配，并标记了 `HideDropdown` 从属性下拉列表中隐藏，避免与已装配预设混淆。开箱即用的蓝图预设位于 `Plugins/OpenCameraFramework/Content/`（在选择器中勾选 *Show Plugin Content* 即可看到）：

| C++ Shot 类 | 蓝图预设 | 实现的 Traits | 默认配套 Pose Solver |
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

### `UOCFShot` 上的镜头默认配置

每次 `Evaluate` 入口都会从 Shot 全量播种镜头参数：

- `DefaultFOV`（`90.0`）
- `DefaultBlendHint`（`EOCFBlendHint` 位掩码）
- `DefaultAspectRatio`（`1.777778`）
- `bDefaultConstrainAspectRatio`（`false`）
- `DefaultProjectionMode`（`Perspective` / `Orthographic`）
- `DefaultOrthoWidth`（`512.0`）

### 成员表达可见性回调

- `OnBecameActiveExpression()` / `OnCeasedActiveExpression()`：`BlueprintNativeEvent` 钩子，由所属 Claim 在该成员 Shot 对最终画面的贡献权重跨越可见阈值（`FinalOutputWeight > epsilon`）的**当帧**精准触发。

---

## 3. 内置 Solver 参考

### Pose 阶段（`EOCFStage::Pose` — 9 个）

| Solver 类名 | 显示名 | 关键参数 | 说明 |
|---|---|---|---|
| `UOCFOrbitPoseSolver` | Orbit (Pose) | `ArmLength` (400), `TargetOffset`, `SocketOffset`, `PivotSmoothingTime` (0), `RotationSmoothingTime` (0.06) | 基于 ControlRotation 的第三人称环绕相机 |
| `UOCFVehicleChasePoseSolver` | Vehicle Chase (Pose) | `HeadingSource`（`Velocity` / `TargetForward`）, `VelocityFilterStrength` (6), `ArmLength` (600), `PitchAngle` (10), `PivotSmoothingTime` (0.08), `RotationSmoothingTime` (0.12), `BankBlend` (0), `MaxTiltAngle` (30) | 速度/车头朝向驱动的载具追尾相机，支持可选车身倾斜（Banking） |
| `UOCFVehicleOrbitPoseSolver` | Vehicle Orbit (Pose) | 包含上述追尾参数 + `MinPitch` (-70), `MaxPitch` (70), `bEnableRecentering` (true), `RecenterWaitTime` (1.5), `RecenterSmoothingTime` (0.18) | 载具自由观察环绕，支持自动回中 |
| `UOCFCockpitPoseSolver` | Cockpit (Pose) | `LocalOffset`, `PositionSmoothingTime` (0), `RotationSmoothingTime` (0), `MinPitch` (-70), `MaxPitch` (70), `bEnableRecentering` (true), `RecenterWaitTime` (1.5), `RecenterSmoothingTime` (0.18) | 骨骼 Socket 挂载的驾驶舱 / 第一人称转头相机 |
| `UOCFFixedPoseSolver` | Fixed (Pose) | `OrientationSmoothingTime` (0) | 固定世界位姿相机 |
| `UOCFFixedWatchPoseSolver` | Fixed Watch (Pose) | `OrientationSmoothingTime` (0.1) | 固定位置并注视移动目标的监视器相机 |
| `UOCFWatchPoseSolver` | Watch (Pose) | `PositionSmoothingTime` (0.08), `OrientationSmoothingTime` (0.1) | 跟随锚点位置并注视目标 |
| `UOCFDollyWatchPoseSolver` | Dolly Watch (Pose) | `OrientationSmoothingTime` (0.1) | 沿 `USplineComponent` 轨道滑动并注视目标 |
| `UOCFGroupFramingPoseSolver` | Group Framing (Pose) | `PositionSmoothingTime` (0.08), `OrientationSmoothingTime` (0.1), `FramingSize` (0.7), `AssumedTargetRadius` (50), `AspectRatio` (16/9), `MinFOV` (20), `MaxFOV` (110), `FOVSmoothingTime` (0.2) | 根据加权多目标动态调节 FOV 与焦点进行群像构图 |

### Noise 阶段（`EOCFStage::Noise` — 1 个）

| Solver 类名 | 显示名 | 关键参数 | 说明 |
|---|---|---|---|
| `UOCFHandheldNoiseSolver` | Handheld Sway (Noise) | `RotationAmplitude` (0.6, 0.6, 0.4), `PositionAmplitude`, `Frequency` (0.7), `PhaseOffset` (0) | 基于 `dt` 累积相位（`NoiseTime`）的确定性 Perlin 手持晃动 |

### Finalize 阶段（`EOCFStage::Finalize` — 1 个）

| Solver 类名 | 显示名 | 关键参数 | 说明 |
|---|---|---|---|
| `UOCFPitchLimitFinalizeSolver` | Pitch Limit (Finalize) | `MinPitch` (-75), `MaxPitch` (75) | 在合成俯仰角域进行限幅，处于区间内时逐位恒等 |

---

## 4. 内置 Extension 参考

Extension 通过 `DeclaredStageInterests`（`EOCFStageMask` 位掩码）挂载在对应阶段的 `OnPostStage` 上，可写 `Correction`、`FOV`、`BlendHint` 与 `CustomBlendables`。

| Extension 类名 | 订阅阶段 | 关键参数 | 行为说明 |
|---|---|---|---|
| `UOCFDeoccluderExtension` | `Finalize` | `CollisionChannel` (`ECC_Camera`), `CameraRadius` (12), `RecoverySmoothingTime` (0.2) | 从目标（`FollowTarget` 或兜底 `LookAtTarget`）向求解机位做球体扫描：**即时拉近**防穿墙，障碍离开后**平滑恢复**。 |
| `UOCFImpulseListenerExtension` | `Noise` | `Gain` (1.0), `DecayTime` (0.1) | 将累积的世界空间相机冲击（`AddImpulse`）按指数衰减施加到 `PositionCorrection`。 |

---

## 5. 编写自定义 Solver 与 Extension

`UOCFSolver` 与 `UOCFExtension` 均标记为 `Blueprintable` 与 `EditInlineNew`。

### 开发清单（C++ / Blueprint）

1. 覆写 `GetStage()`，返回 `Pose`、`Noise` 或 `Finalize`。
2. 覆写 `GetRequiredTraits()`，声明需要读取的 `UOCFSolverDataTrait` 接口列表。
3. 覆写 `Evaluate(UOCFShot* OwningShot, FOCFPipelineState& InOutState, float DeltaTime)`：
   - 务必使用静态派发读取 Trait（如 `IOCFFollowTargetTrait::Execute_GetFollowTarget(OwningShot)`）。
   - 只写入当前阶段合法的通道（越权写会被回滚并记录 Error）。
   - 运行时必要数据缺失时返回 `false`。
4. 覆写 `ResetState()`，清空跨帧阻尼或积分状态。
5. **跨帧状态快照（`SerializeState`）**：
   - **Blueprint 编写的 Solver / Extension**：**全自动支持**！基类默认通过 `SerializeScriptProperties` 序列化蓝图成员变量，自动满足投机探测的快照/回滚契约。
   - **C++ 编写的 Solver / Extension**：显式覆写 `SerializeState(FArchive& Ar)`，序列化所有跨帧成员（`bool` 使用 `OCFState::Ser(Ar, bFlag)`）；无状态则提供空覆写以明确声明。

```cpp
void UMyCustomSolver::SerializeState(FArchive& Ar)
{
    Ar << DampedOffset;
    OCFState::Ser(Ar, bInitialized);
}
```

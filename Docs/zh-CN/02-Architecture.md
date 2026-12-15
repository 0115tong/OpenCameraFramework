# 02 — 架构与设计理念

> **语言**：[English](../02-Architecture.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

本文档介绍 OpenCameraFramework 的核心分层理念与运行期契约。

---

## 1. 核心分层：相机意图（`Claim`）与镜头表达（`Shot`）

许多相机系统会把“谁想要控制相机”和“这个镜头怎么算出来”混在同一个类里。OCF 将两者严格拆分：

| 层级 | 基类 | 职责 |
|---|---|---|
| **裁决中枢** | `AOCFManager`（`APlayerCameraManager`） | 维护驻留的 Claim 候选集、每帧更新参与状态、收集每个 Claim 唯一的一份 Proposal、选举 Winner、执行 Claim-to-Claim 过渡混合、写出最终 POV 与缓存后处理，并管理外部接管。 |
| **相机意图** | `UOCFCameraClaim`（`UActorComponent`） | Manager 唯一可见的 Candidate 单元。持有 `ClaimIdentityTag`、每帧实时读取的 `Priority`、`ActivationOrder`、`CandidateStatus`、`RequiredDirectorModeTag`、`StandbyMode`、`BlendPolicy` 以及帧输入（`AddAimInput` / `AddImpulse`）。内部驱动单个或多个成员 Shot，并收束为**每帧至多一份 `FOCFProposal`**。 |
| **镜头表达** | `UOCFShot`（`UObject`） | 纯粹的表达与求解叶子。持有 `ShotIdentityTag`、镜头默认参数（`DefaultFOV`、`DefaultAspectRatio`、`DefaultProjectionMode` 等）以及固定的 **Pose → Noise → Finalize** 求解管线与 `Extensions`。永不直接注册进 `AOCFManager`。 |

### 创作边界（C++ vs Blueprint）

- **Claim 生产层刻意保持 C++ 专属**：`ProduceProposal`、投机探测字节快照及 `FOCFClaimEvalResult` 不暴露蓝图反射，确保生产期状态完全受控于 reset / 回滚机制。
- **Blueprint 负责配置与响应**：可在蓝图中挂载配置所有 Claim 组件、覆写生命周期回调（`OnBecameWinner`、`OnCeasedWinner`、`OnDirectorModeIsolation`、`OnDirectorModeRestored`、`OnOwnerControllerChanged`），并完整创作自定义 `UOCFShot`、`UOCFSolver` 和 `UOCFExtension`。

---

## 2. 三轴相机控制模型

OCF 把业务中容易混为一谈的三个问题拆成三条正交机制：

| 业务问题 | 对应机制 | 生命周期 / 可变性 |
|---|---|---|
| **这个相机是否存在？** | **注册（Registration）**（`bAutoRegisterOnBeginPlay`、`RegisterWithManager` / `UnregisterFromManager` / `SelfEvict`） | 严格跟随宿主生命周期（`BeginPlay` → `EndPlay`）。 |
| **它此刻是否参与竞争？** | **参与轴（Participation）**（`StandDown(Reason)` / `Engage(Reason)`、`bStandDownUnlessLocallyPossessed`、`HasGameplayReason()`、`UOCFDirectorAsset`） | 运行期动态玩法状态。 |
| **多个竞争者如何排序？** | **优先级（Priority）** + **激活序号（ActivationOrder）** | `Priority` 每帧实时读取（可静态分层配置，也可由玩法在运行时动态更新；框架自身从不改写）；同优先级由 `ActivationOrder` 确定性决胜（序号大者赢）。 |

### 单驻留契约（Single Residency）

一个 `UOCFCameraClaim` 从 `RegisterClaim` 到移除完成期间，**至多驻留于一个 `AOCFManager`**。同 world 内向第二个 Manager 重复注册会被门禁拒绝（若原 Manager 已有待移除标记则执行原子交接）。在 Beta 版本中，分屏 / 多观战场景应为每个 Viewer/Manager 各自实例化独立的 Claim。

### 确定性选举（`Priority DESC → ActivationOrder DESC`）

每个 `AOCFManager` 使用单调递增序号 `NextActivationOrder` 而非墙钟时间戳。首次注册与从玩法待机重新 Engage 时都会刷新 `ActivationOrder`（仅修改 `Priority` 不会重盖序号），保证同优先级决胜在回放与帧同步下具备完全确定性。

---

## 3. 固定 Shot 管线与通道写权限执法

每次 `UOCFShot::Evaluate` 都执行不可绕过的固定三阶段序列：

```text
InitializePipelineStateFromConfig（播种镜头默认参数、FOV、BlendHint）
  │
  ├─► Stage 1: PoseSolver       ──► 订阅了 Pose 的 Extensions
  ├─► Stage 2: NoiseSolver      ──► 订阅了 Noise 的 Extensions
  └─► Stage 3: FinalizeSolver   ──► 订阅了 Finalize 的 Extensions
  │
  └─► ComputeFinal()（FinalPosition = RawPosition + PositionCorrection；
                      FinalOrientation = RawOrientation * OrientationCorrection）
```

### 通道写权限矩阵

定义于 `OCFChannel::GetLegalMaskForStage`（`Core/OCFTypes.h`）：

| 管线通道 | 包含字段 | Pose | Noise | Finalize | Extensions |
|---|---|---|---|---|---|
| **Raw** | `RawPosition`, `RawOrientation` | 读写 | 只读 | 只读 | 只读 |
| **Correction** | `PositionCorrection`, `OrientationCorrection` | 只读 | 读写 | 读写 | 读写（PostStage） |
| **Reference** | `ReferenceUp`, `ReferenceLookAt` | 读写 | 只读 | 只读 | 只读 |
| **Lens** | `AspectRatio`, `bConstrainAspectRatio`, `ProjectionMode`, `OrthoWidth` | 读写 | 只读 | 读写 | 只读 |
| **PostProcess** | `PostProcessBlends` | 读写 | **不可见（空数组）** | 读写 | **不可见（空数组）** |
| **FOV / BlendHint / CustomBlendables** | `FOV`, `BlendHint`, `CustomBlendables` | 读写 | 读写 | 读写 | 读写 |

- **结构性回滚（含 Shipping 构建）**：每次 Solver 或 Extension 调用结束后，`UOCFShot::EnforceChannelWrites` 会依据调用前快照将越权通道无条件恢复，同时记录 Error（开发期触发 `ensure`），保证非法写入永不向下游传播。
- **PostProcess 零拷贝隔离**：在无权访问 PostProcess 的阶段（Noise 与全部 Extensions），框架通过 move 将 `PostProcessBlends` 暂移出 `FOCFPipelineState`，调用结束后再移回——既避免拷贝数 KB 的 `FPostProcessSettings`，又从结构上杜绝越权读取与原地修改。
- **多写诊断**：`FOCFWriteTracker` 自动检测并报告 `FOV` 或同阶段 `Correction` 的意外多重写入。

---

## 4. 帧输入快照与投机探测安全

- **帧首原子输入捕获**：业务层通过 `AddAimInput` / `AddImpulse` 向 Claim 写入当帧输入。`EvaluateClaim` 入口一次性捕获并清空待处理输入，生成只读的 `FOCFFrameInputSnapshot`。同帧内所有候选成员读取同一份输入，绝不会重复消费或泄露到下一帧。
- **投机求值与快照回滚（`EvaluateMemberSpeculative` / `DiscardSpeculativeEval`）**：多成员 Claim（如 `UOCFBestWatchClaim`）可先通过 `SerializeState` 保存所有 Solver/Extension 跨帧状态，直接执行求值打分，再回滚未入选成员的状态，保证探测过程不污染阻尼与积分历史。

---

## 5. 连续性显式声明

OCF 永不靠比对成员身份去“猜测”是否切镜，而是由生产者 Claim 在 `FOCFClaimEvalResult` 中显式声明 `EOCFOutputContinuity`（`Continuous` 或 `Cut`）：

- 同一贡献成员集稳态推进，或 Claim 内平滑过渡 → `Continuous`。
- 首次产出、休眠空档后恢复、reset 后首帧、或硬切换 → `Cut`。
- `AOCFManager::ComposeContinuityCut()` 将 Manager 硬切与按权重门控的 Claim `Cut` 声明组合进引擎的 `bGameCameraCutThisFrame`，确保切镜时 TAA / 运动模糊正确重置，平滑混合期间绝不误触发切镜。

---

## 6. View-Bound PostProcess 三分法

OCF 对 Unreal 渲染中的后处理所有权做明确三分：

1. **世界观感与美术基调**（全局调色、LUT、光照氛围）→ 归关卡 `PostProcessVolume`。
2. **玩法屏幕特效**（受击闪红、状态滤镜、相机震动）→ 归 `UCameraModifier`（与 OCF 完全共存）。
3. **视图绑定镜头表达**（景深 DoF、暗角、胶片颗粒、Bloom 强度与污渍、镜头光晕、色散、物理相机曝光、运动模糊手感）→ 由 Claim 通过 `FOCFPipelineState::PostProcessBlends` 写入。

### 边界执法与混合规则

- 在唯一汇合点 `UOCFCameraClaim::ProduceAndRecord` 中，框架按默认 **46 字段白名单**剥除越界的 `bOverride_` 开关及 `WeightedBlendables` 旁路，并输出去重后的 Error 日志。
- 若项目明确需要放宽个别字段，可在 **Project Settings → Plugins → Open Camera Framework → Additional View-Bound PostProcess Overrides**（`UOCFRuntimeSettings`）中填入 `bOverride_*` 属性名；非法属性名会被 fail-closed 拒绝并报错。
- 混合期间，Source 与 Destination 条目分别按 `(1 - α)` 与 `α` 缩放权重（永不逐字段合并 `FPostProcessSettings`）。数组顺序即渲染器应用顺序：条目 `0..N-2` 注入引擎 cached PP 栈（`Base`），尾条目随 `FMinimalViewInfo` 上 POV。

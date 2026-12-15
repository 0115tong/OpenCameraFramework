# 06 — 编辑器、调试与测试

> **语言**：[English](../06-Editor-Debugging-Testing.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

OCF 提供三层编辑器反馈机制（`OCFEditor`）、运行时调试浮层（`showdebug OCF`）与 `AOCFManager::DiagnoseClaim` 诊断接口，以及 144 项自动化测试（`OCFRuntimeTests` + `OCFEditorTests`）。

---

## 1. 编辑器反馈与数据校验（L1 / L2 / L3）

`OCFEditor` 模块深度接入 Unreal Engine 的 **DataValidation** 子系统，在编辑与保存阶段即可拦截错误配置，避免问题流入 PIE 或打包版本。

- **L1 — 智能选择器过滤（`OCFSolverPickerFilter` + 裸 Shot `HideDropdown`）**：
  - 在 `UOCFShot` 的 `PoseSolver`、`NoiseSolver`、`FinalizeSolver` 下拉菜单中，自动按 `EOCFStage` 与 `GetRequiredTraits()` 过滤不兼容的 Solver。
  - 内置裸 C++ Shot 基类（如 `UOCFThirdPersonShot`、`UOCFCockpitShot`）标记了 `HideDropdown`，不会在 Claim 的 `ShotClass` 下拉框中干扰用户，同时仍可在 Content Browser 中作为父类继承创建新蓝图。
- **L2 — Shot 与 Claim Details 面板实时提示（`OCFShotDetailsCustomization`、`OCFClaimDetailsCustomization`）**：
  - **Shot 面板**：当必填槽（如 `PoseSolver`）为空、Trait 失配或 `ShotIdentityTag` 未填时即时显示提示。
  - **Claim 面板**：当引用的 `ShotClass` 缺少 `PoseSolver`、在非 Pawn 宿主上开启了 `bStandDownUnlessLocallyPossessed`、区域/目标配置有误，或关闭了 `bAutoRegisterOnBeginPlay` 时，直接在对应分类下显示内联告警与提示。
- **L3 — 保存期与资产校验器（`Validators/`）**：
  - **`UOCFShotAssetValidator`**：校验必填 `PoseSolver`、Stage 归属、Solver/Extension 的 `GetRequiredTraits()` 满足情况，以及 `Custom` 混合曲线端点合法性。
  - **`UOCFClaimAssetValidator`**：覆盖三种蓝图形态（Claim 组件蓝图子类 CDO、Actor 蓝图原生 CDO 组件、蓝图 SCS 组件模板），拦截或告警以下问题：
    - 任一 `ShotClass` 属性（`MemberShotClass`、`ChaseShotClass`、`FreeLookShotClass`、`AngleShotClass`、`Slots[i].ShotClass`）引用的类默认 `PoseSolver` 为空
    - 在非 `APawn` Actor 宿主上保留了 `bStandDownUnlessLocallyPossessed = true`（Warning）
    - `UOCFFixedCameraZoneClaim`：重复的 `ZoneKey` 或空槽位 `ShotClass`
    - `UOCFBestWatchClaim`：`AngleAnchors` 为空或 `AngleShotClass` 为空
    - `UOCFMultiTargetClaim`：`Targets` 为空或 `Weights` 与 `Targets` 长度不一致
  - **`UOCFTransitionPolicyAssetValidator`**：检查无效时长、损坏的 `CustomBlendCurve` 或冗余规则。

可随时在 **Content Browser → 右键资产 → Asset Actions → Validate Assets** 手动触发，也会在保存资产时自动执行。

---

## 2. 运行时调试（`showdebug OCF`）

在所有非 Shipping 构建（`!UE_BUILD_SHIPPING`）中可用。

### 控制台命令与 CVar

| 命令 / CVar | 默认值 | 用途 |
|---|---|---|
| `showdebug OCF` | 关闭 | 开启/关闭 OCF L0 调试浮层（`ProduceStatus`、参与统计、激活 Director、Winner、活跃 `BlendSession` 及命中的具体规则来源、`LastTransition`、Claim 内部 `IntraBlend` 与引擎 `EngineViewTargetBlend`）。 |
| `ocf.Debug.Pipeline` | `1`（`true`） | 显示 Pipeline State 区块（最终位姿、FOV、`BlendHint`、视锥绘制）。 |
| `ocf.Debug.Candidates` | `0`（`false`） | 显示完整驻留 Candidate Claim 列表（含 `(warm/drain)` / `(idle)` 待机状态、`Priority`、`ActivationOrder`、`ClaimIdentityTag` 以及 `DiagnoseClaim` 给出的具体未当选原因）。 |
| `ocf.Debug.Verbose` | `0`（`false`） | 在 Pipeline 区块中展开 `Raw` 与 `Correction` 通道明细。 |

### 一键排查“镜头为什么不是我的”（`AOCFManager::DiagnoseClaim`）

在蓝图或 C++ 中调用 `AOCFManager::DiagnoseClaim(Claim, OutExplanation)`（开启 `ocf.Debug.Candidates 1` 时每行也会自动展示），可直接返回拦住该 Claim 的第一道门槛（`EOCFClaimBlockReason`）：

- `None`（`"WINNER"`）：当前已当选 Winner。
- `ExternalTakeover`：OCF 正向 Sequencer、外部 `ViewTarget` 或 `AcquireExternalTakeover` 让位。
- `NotRegistered` / `PendingRemoval`：尚未注册到当前 Manager（如关闭了 `bAutoRegisterOnBeginPlay`），或正在等待移除。
- `NotLocallyPossessed`：开启了 `bStandDownUnlessLocallyPossessed`，而宿主 Pawn 当前未被本地玩家附身。
- `StoodDownByGameplay`：直接列出当前持有的全部 `StandDown` 原因（如 `StoodDown [NotAiming, MenuOpen]`）。
- `MissingGameplayData`：`HasGameplayReason()` 返回 `false`（缺少 `ShotClass`、跟踪目标、锚点或有效 `ActiveZoneKey`）。
- `DirectorIsolated`：被当前 `ActiveDirector` 隔离。
- `NoProposalProduced`：已进入竞争，但 Shot 求值失败（如缺少 `PoseSolver` 或 Solver 返回 `false`）。
- `LowerPriority` / `TieBreakActivationOrder`：指明当前胜出的 Claim 名称，并对比双方的 `Priority` 或 `ActivationOrder`。

### 实时参与开销观测（C++ / Blueprint）

调用 `AOCFManager::GetParticipationStats()` 获取当帧统计（`FOCFParticipationStats`）：

- `Resident`：当前驻留的 Claim 总数。
- `Engaged`：正在参与竞争的 Claim 数（`Candidate`）。
- `StandbyEvaluated`：处于待机但本帧仍求值的 Claim 数（`Warm` 待机，或仍在作为混合源的 `Cold` 待机）。
- `StandbyIdle`：零开销的 `Cold` 待机 Claim 数。

每帧总成员求值次数 = `Engaged + StandbyEvaluated`。

### 空间位姿可视化

非 Shipping 构建下可调用 `UOCFShot::DrawDebugPose(const UWorld* World, const FOCFPipelineState& State)` 绘制视锥体、`ReferenceUp` 轴与 `ReferenceLookAt` 焦点连线。

---

## 3. 自动化测试（144 项）

OCF 内置 **144 项** Unreal 自动化测试，分布在两个独立测试模块中：

- **`OCFRuntimeTests`（131 项）**：支持在编辑器与 `-game` 模式下运行。覆盖裁决与平局定序、单驻留契约、StandDown/Standby/Participation、开箱默认值与具名 `StartStandDownReason`、`DiagnoseClaim` 与过渡规则来源追踪、混合数学、Claim 内局部过渡、投机快照（含反射完备性审计）、通道结构回滚、View-Bound PostProcess 契约、Reference 通道、外部接管，以及真实 `FOCFGameWorldFixture` 全链路测试。
- **`OCFEditorTests`（13 项）**：覆盖 L1/L2/L3 Shot 装配校验、三种蓝图形态及非 Pawn 宿主下的 Claim 校验，以及 TransitionPolicy 校验。

两个测试模块已在 `OpenCameraFramework.uplugin` 中配置为 `Test` 与 `Shipping` 构建自动剔除。

### 运行方式

- **编辑器内**：**Tools → Session Frontend → Automation** → 筛选 `OCF.` → **Start Tests**。
- **命令行（编辑器全量）**：

```powershell
UnrealEditor-Cmd.exe "<工程路径>.uproject" -ExecCmds="Automation RunTests OCF; Quit" -unattended -nopause -nullrhi -nosplash
```

- **命令行（`-game` 仅运行 Runtime 测试）**：

```powershell
UnrealEditor-Cmd.exe "<工程路径>.uproject" -game -ExecCmds="Automation RunTests OCF.Runtime; Quit" -unattended -nopause -nullrhi -nosplash
```

---

## 4. Beta 说明、边界与常见问题（FAQ）

### 已知范围边界（Beta / V2）

- **分屏 / 多 Viewer 驻留**：单驻留契约下，单个 `UOCFCameraClaim` 组件同一时刻只驻留于一个 `AOCFManager`。如需本地分屏或多观战视角，请为每个 Viewer/Manager 各自实例化独立 Claim，共用同一份 Shot 配置。
- **引擎版本规划**：目前仅在 **UE 5.5 / Win64** 上验证，其他 UE 5.x 版本与 Mac / Linux 尚未验证。由于 UE 6.0 将移除 Blueprint，6.0 支持将在独立分支上提供适配层。

### 常见问题

**Q：在 `MemberShotClass` 下拉框里找不到 `BP_OCFThirdPersonShot`（或自定义 C++ Shot 校验报错）？**  
A：内置裸 C++ Shot 类（如 `UOCFThirdPersonShot`）仅承载数据与 Trait（默认 `PoseSolver` 为空），已标记 `HideDropdown` 隐藏。请在选择器右上角齿轮菜单中勾选 *Show Plugin Content* 以选择 `Plugins/OpenCameraFramework/Content` 下的 `BP_OCF*Shot` 预设，或在自定义 Shot 子类中配置 `PoseSolver`。

**Q：把 `UOCFThirdPersonClaim` 挂在普通非 Pawn Actor 上时为什么一直处于 Standby？**  
A：面向 Pawn 的三个 Claim（`UOCFThirdPersonClaim`、`UOCFVehicleClaim`、`UOCFCockpitClaim`）默认开启 `bStandDownUnlessLocallyPossessed = true`，使角色与载具上下车交接开箱即用。若将其挂在非 Pawn Actor 上，请取消勾选该项（或改用 `UOCFFixedCameraZoneClaim` / `UOCFBestWatchClaim`）。

**Q：为什么我在 Claim 的 PostProcess 里写的 `ColorGrading` / `LUT` 被剥除了？**  
A：OCF 强制维护视图绑定 PostProcess 边界，以防相机覆盖美术的 `PostProcessVolume` 世界观感。若项目明确需要允许某些额外字段，请在 **Project Settings → Plugins → Open Camera Framework → Additional View-Bound PostProcess Overrides** 中添加对应的 `bOverride_*` 属性名。

**Q：`UCameraModifier` 和 `UCameraShakeBase` 还能继续和 OCF 一起用吗？**  
A：完全可以。`AOCFManager` 继承自 `APlayerCameraManager`，保留引擎原生的 Modifier 与 CameraShake 管线，并与 OCF 的视图绑定 PostProcess 栈无缝共存。

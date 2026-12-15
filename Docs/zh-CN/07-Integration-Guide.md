# 07 — 实际项目接入指南与开发规范

> **语言**：[English](../07-Integration-Guide.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

本文档将 `OCF_Showcase` 示例工程中验证过的工程实践提炼为一套可直接落地的项目接入规范，帮助团队在真实 UE 项目中高效、稳健地使用 OpenCameraFramework。

---

## 1. 黄金法则：严守三条正交轴

在整个项目代码库中，务必将以下三件事彻底拆开：

1. **存在性 = 注册（`BeginPlay` → `EndPlay`）**
   - 在角色、载具、区域触发器、世界机位等宿主上保持默认的 `bAutoRegisterOnBeginPlay = true`。
   - 切勿为了“开关某个相机模式”而反复调用 `RegisterWithManager()` / `UnregisterFromManager()`——注册只服务于 Actor 与流式关卡的生命周期。
2. **是否竞争 = `StandDown` / `Engage`（含内置附身响应）**
   - 所有临时相机模式（瞄准、驾驶舱、对话特写、触发区域、转播模式）一律使用 `Engage(Reason)` 与 `StandDown(Reason)` 控制。
   - 始终推荐使用具名 `FName`（如 `StandDown(TEXT("NotAiming"))`、`StandDown(TEXT("InventoryOpen"))`，搭配 `bStartStoodDown = true` 时同步指定 `StartStandDownReason`）。原因采用**同名幂等的集合语义**（`AddUnique` / `Remove`），各系统独立加锁解锁、互不覆盖。
3. **竞争排序 = 实时优先级裁决（`Priority`）**
   - `AOCFManager` 每帧实时读取 `Priority`（既支持固定优先级分层，也支持运行时动态算分；框架自身从不改写 `Priority`）。需注意：仅压低 `Priority` 的 Claim 仍每帧求值且不会重盖平局 `ActivationOrder`——若需将闲置相机挂起省去开销，请搭配 `StandDown` / `Engage`（详见 [03 — Claim 与生命周期](03-Claims-and-Lifecycle.md#2-优先级priority与平局决胜)）。

### 参考优先级分层表

建议在项目中维护唯一一份优先级分层常量表或 DataTable：

| 层级 | 建议数值 | 相机类别 |
|---|---|---|
| 基础玩法层 | `100` | 步行探索（`Character`）、载具追尾/自由观察（`Vehicle`） |
| 宿主局部模式层 | `110 – 130` | 驾驶舱切换（`110`）、越肩瞄准（`120`）、锁定/近战特写（`130`） |
| 世界空间区域层 | `150` | 固定机位区域（`FixedZone`）、自动择优房间（`BestWatch`）、Boss 战群像构图 |
| 全局覆写 / 导演层 | `200+` | 赛事转播/观战（`200`）、拍照模式、击杀回放 |

层与层之间预留 `10–20` 的间隔，便于后续策划插入新机位而不必重排旧资产。

---

## 2. StandbyMode 性能预算：`Cold` vs `Warm`

每个驻留 Claim 都显式选择 `StandbyMode`：

- **默认一律使用 `Cold`（`EOCFStandbyMode::Cold`）**：
  - 待机后（且不再作为离场混合源时）**每帧零求值开销**。
  - 下次 `Engage` 前自动重置成员 Solver/Extension 状态，从理想位姿干净起步——最适合瞄准相机、停放载具、驾驶舱开关、固定区域和转播机位。
  - 因为 `Cold` 待机期间不会求值，业务层也不需要在无人进入时强行喂数据。
- **仅对确有需求的相机显式开启 `Warm`（`EOCFStandbyMode::Warm`）**：
  - 仅用于“临时切走后仍需保持平滑阻尼/环绕活态”的主相机——例如玩家上车期间步行探索相机保持 `Warm`，确保下车时直接混合进鲜活的探索机位。
  - 性能分析时使用 `AOCFManager::GetParticipationStats()` 监控每帧实际求值数（`Engaged + StandbyEvaluated`）。

---

## 3. Pawn 附身与多载体交接规范

OCF 从不在 `Possess()` 时自动迁移或驱逐 Claim。标准做法如下：

1. 在所有 Pawn 所属 Claim（`ThirdPerson`、`Aim`、`Vehicle`、`Cockpit`）上保持默认的 `bStandDownUnlessLocallyPossessed = true`。
2. 宿主上的次级开关相机（如 `AimClaim`、`CockpitClaim`）额外设置 `bStartStoodDown = true` 及具名 `StartStandDownReason`（如 `"NotAiming"`、`"CockpitOff"`），由 Pawn 自身管理具名 `Engage(Reason)` / `StandDown(Reason)`。
3. 由于 Claim 内置附身压制（`bStoodDownByClaim`）与玩法侧 `StandDownReasons` 彼此隔离，`PlayerController` 上下车时只需调用 `Possess(NewPawn)`：
   - 离开的 Pawn 相机自动进入 Standby（但离场过渡混合期间仍持续供帧，绝不卡死）。
   - 新附身的 Pawn 主相机自动 Engage。
   - `AOCFManager` 自动匹配 `UOCFTransitionPolicyAsset` 中的 `Character → Vehicle` 或 `Vehicle → Character` 规则。
4. **输入清理仍由 Pawn 负责**：在 `NotifyControllerChanged()` 中移除 Enhanced Input 映射上下文并重置临时态（如被取消附身时调用 `StopAim()`）。

---

## 4. GameplayTag 与过渡策略组织规范

### Tag 命名规范

建议在项目统一前缀下划分三组 Tag：

- **Claim 身份**：`<Project>.Claim.<Name>`（如 `OCFDemo.Claim.Character`、`OCFDemo.Claim.Aim`）——专用于 `UOCFTransitionPolicyAsset` 的 `FromTag` / `ToTag` 规则匹配。
- **区域/槽位键**：`<Project>.Zone.<Name>`（如 `OCFDemo.Zone.1`）——供 `UOCFFixedCameraZoneClaim::Slots` 使用。
- **导演与模式**：`<Project>.Mode.<Name>`（填在 Claim 的 `RequiredDirectorModeTag` 与 Director 的 `ActiveShotModeTags`）与 `<Project>.Director.<Name>`（填在 `UOCFDirectorAsset::DirectorModeTag`）。

### 过渡规则集中管理

- 将全部跨 Claim 过渡规则收拢到一份 `UOCFTransitionPolicyAsset` 中，统一配置在 `AOCFManager` 上（通过 `PlayerController::BeginPlay` 或 `BP_OCFManager` 默认资产）。
- 每个 Claim 自身的 `BlendPolicy` 仅作为无规则命中时的兜底。
- 牢记：**多成员 Claim 内部切换**（如 `VehicleClaim` 的追尾 ↔ 自由观察、固定区域切房间）**不走** `UOCFTransitionPolicyAsset`，而是由 Claim 自身的局部策略（`ChaseFreeLookBlend`、`AngleSwitchPolicy`）控制。

---

## 5. 流式关卡、世界相机与导演模式

- **流式关卡（Level Streaming）**：`bStartStoodDown`（`StartStandDownReason`）在每次 `BeginPlay` 重新生效，`EndPlay` 自动注销。子关卡卸载会干净带走区域相机，重新加载时自动回到初始配置态。
- **世界触发区域**：进入区域时先绑定 `WatchedSubject`、更新 `ActiveZoneKey`，再调用 `Engage(Reason)`；离开区域时调用 `StandDown(Reason)`。
- **导演模式（`UOCFDirectorAsset`）**：给玩法相机统一标记 `RequiredDirectorModeTag = Mode.Gameplay`。切入转播、回放、观战等全局模式时，激活只允许该模式的 Director，玩法相机将整体进入待机不断开驻留；退出时 `SetActiveDirector(nullptr)` 自动恢复。

---

## 6. 与过场演出和美术管线协作

- **Sequencer**：开箱即用，无需额外接线。Camera Cut 自动触发被动让位（`BlendingOut → Yielded → BlendingIn`）；绑定 `AOCFManager::OnTakeoverBegan` / `OnTakeoverEnded` 即可在过场期间隐藏 HUD 或关闭玩法提示。
- **自研过场 / 回放工具**：`AcquireExternalTakeover(DeclarerIdentity)` 必须与 `ReleaseExternalTakeover(Handle)` 成对出现（包括 Actor `EndPlay` 或异常中止路径），防止句柄泄漏导致相机长期让位。
- **PostProcess 职责边界**：全局调色、LUT 与氛围留在美术的 `PostProcessVolume`；Claim 的 `PostProcessBlends` 仅用于镜头表达（景深、暗角、曝光微调、轻微色散/辉光）。如确需放宽白名单字段，在 `Project Settings → Plugins → Open Camera Framework` 统一登记。

---

## 7. 常见反模式与避坑表

| 反模式 | 为什么会出问题 | 正确做法 |
|---|---|---|
| 仅靠压低 `Claim->Priority` 期望让闲置相机停止求值 | 低优先级 Claim 仍处于 `Candidate` 状态：每帧继续求值（且要求目标数据有效）、无更高候选时仍会当选，且改 `Priority` 不会重盖平局 `ActivationOrder` | 活跃候选间的动态权重用 `Priority`；需要让相机退出竞争或进入 `Cold` 零开销待机时搭配 `StandDown(Reason)` / `Engage(Reason)` |
| 每次瞄准或切驾驶舱都反复 Register / Unregister | 不必要的驻留抖动；破坏待机策略语义 | 保持 `bAutoRegisterOnBeginPlay = true`，用 `StandDown` / `Engage` 切换 |
| 直接把裸 `UOCF*Shot` C++ 类填进 `MemberShotClass` | C++ Shot 基类 `PoseSolver` 为空，编辑器数据校验会拦截报错 | 指定 `BP_OCF*Shot` 预设或自定义已装配 `PoseSolver` 的子类 |
| 把几十辆停放载具或远处区域相机都设为 `Warm` | 白白浪费每帧 CPU 求值 | 默认保持 `Cold`，仅极少数需要热交接的主相机开启 `Warm` |
| 把同一份鼠标位移同时喂给 `ControlRotation` 和 `AddAimInput` | 锚定式 Shot 会对玩家视角输入做双重计数 | 环绕相机用 `ControlRotation`，`AddAimInput` 仅用于相对机位锚点的局部偏移 |
| 在 Shot 的 PostProcess 中强行写全局调色 / LUT | 会被 view-bound 白名单剥除，且与关卡美术光照冲突 | 全局观感留在 `PostProcessVolume`，Claim 只写镜头表达层后处理 |

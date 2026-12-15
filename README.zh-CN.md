<p align="center">
  <img src="Resources/Icon128.png" width="96" height="96" alt="OpenCameraFramework Logo" />
</p>

<h1 align="center">OpenCameraFramework (OCF) — Beta</h1>

<p align="center">
  <strong>状态：Beta（<code>v1.0-beta</code>）</strong> · <strong>开源协议：MIT</strong> · <strong>引擎版本：UE 5.5（已验证）</strong> · <strong>平台：Win64（已验证）</strong>
  <br />
  <strong>语言</strong>：<a href="README.md">English</a> | <strong>简体中文</strong>
</p>

**OpenCameraFramework（OCF）** 是一个面向 Unreal Engine 的开源运行时相机框架，让步行探索、越肩瞄准、载具驾驶、固定区域机位与 Sequencer 过场在同一套确定性裁决管线下干净协作，告别散落各处的 `SetViewTarget` 抢镜胶水代码。

### 三个核心概念，极简上手

1. **`AOCFManager`**（`APlayerCameraManager`）—— 在 `PlayerController` 上指定一次，每帧自动选出唯一获胜相机并执行过渡混合。
2. **`UOCFCameraClaim`**（`UActorComponent`）—— 挂在角色、载具或区域 Actor 上注册为相机候选；`AOCFManager` 每帧按实时 `Priority` 裁决获胜者，并可通过 **`Engage` / `StandDown`** 控制参与状态与待机开销（`Cold` / `Warm`）。
3. **`UOCFShot`**（`UObject` / `BP_OCF*Shot` 预设）—— 可复用的相机求解配置（**Pose → Noise → Finalize** 三段管线 + 防穿墙等 **Extensions**）。

```cpp
// 1. PlayerController 构造函数
PlayerCameraManagerClass = AOCFManager::StaticClass();

// 2. Character 构造函数 —— 默认随生命周期自动注册，并自动响应本地玩家附身
ThirdPersonClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("ThirdPersonClaim"));
ThirdPersonClaim->Priority = 100;
ThirdPersonClaim->MemberShotClass = UMyThirdPersonShot::StaticClass(); // 蓝图中直接选 BP_OCFThirdPersonShot

AimClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("AimClaim"));
AimClaim->Priority = 120;
AimClaim->bStartStoodDown = true;
AimClaim->StartStandDownReason = TEXT("NotAiming");
AimClaim->MemberShotClass = UMyAimShot::StaticClass();

// 3. 通过 Engage / StandDown 控制是否参与竞争（也可在运行时动态驱动 Priority —— 详见 Docs/zh-CN/03）
void AMyCharacter::StartAim() { AimClaim->Engage(TEXT("NotAiming")); }
void AMyCharacter::StopAim()  { AimClaim->StandDown(TEXT("NotAiming")); }
```

在 **Blueprint** 中流程完全一致：将 `PlayerController` 的 `Player Camera Manager Class` 设为 `BP_OCFManager`，在角色上添加 **OCF Third Person Claim** 组件，`Member Shot Class` 选择 `BP_OCFThirdPersonShot`，在按键事件中调用 **Engage** / **Stand Down** 即可。

---

## 设计定位：提供骨架与管线，而非束缚手脚的成品模板

**OCF 聚焦于底层的“裁决架构与求解管线”**，把相机系统中最容易腐化的基础设施（多系统抢镜裁决、生命周期与待机开销管理、通道隔离与状态回滚、跨机位混合与 Sequencer 过场让位）固化为可靠的底层契约：

- **内置节点 = 架构验证 + 参考基线**：随插件附带的 Claims、Shots、Solvers、Extensions 主要用于验证管线完备性，并提供一套开箱可跑的参考实现。
- **业务手感由你定义**：相机手感直接决定游戏气质。在正式项目中，**推荐基于 `UOCFSolver`、`UOCFExtension`、`UOCFShot` 与 `UOCFCameraClaim`（支持 C++ 与 Blueprint）自行设计契合项目玩法的专属节点**，而不必削足适履地迁就内置预设。

---

## 核心能力

- **C++ 与 Blueprint 双栈开箱即用**：内置 6 类可挂载 Claim 组件、9 套已装配好的 `BP_OCF*Shot` 蓝图预设，Shot / Solver / Extension 支持面板内 `EditInlineNew` 装配；无需修改引擎源码。
- **实时优先级裁决 + 具名原因待机控制**：
  - `AOCFManager` 每帧实时读取 `Priority` 裁决（同时支持固定优先级分层与运行时动态优先级评分，取舍详见 [03 — Claim 与生命周期](Docs/zh-CN/03-Claims-and-Lifecycle.md#2-优先级priority与平局决胜)）；Claim 默认随宿主生命周期自动注册（`bAutoRegisterOnBeginPlay = true`），Pawn 类 Claim 默认仅在被本地玩家附身时激活（`bStandDownUnlessLocallyPossessed = true`）。
  - 多个独立玩法系统通过**具名原因集合**（`StandDown("MenuOpen")`、`StandDown("NotAiming")`）协同控制待机而互不覆盖，并可按相机特性选择 **`Cold`**（零待机开销）或 **`Warm`**（后台持续热跟踪）。
- **集中式过渡表与导演模式**：
  - 所有跨相机混合时长与曲线收拢在 `UOCFTransitionPolicyAsset` 一处配置。
  - 通过 `UOCFDirectorAsset` 一键将普通玩法相机隔离进待机（如切入赛事转播、观战、拍照模式），退出后自动恢复。
- **Sequencer 与过场无缝让位**：Sequencer Camera Cut 或 `SetViewTargetWithBlend` 自动触发被动让位（`Active → BlendingOut → Yielded → BlendingIn`），也支持通过 `AcquireExternalTakeover` 句柄主动声明接管。
- **编辑器防呆与一眼排错**：
  - Solver 下拉自动按阶段与接口过滤；未装配的裸 C++ Shot 类默认对属性下拉隐藏（`HideDropdown`）；Claim 与 Shot 均提供 Details 面板内联提示与保存期 DataValidation。
  - `showdebug OCF` + `ocf.Debug.Candidates 1`（以及 `AOCFManager::DiagnoseClaim`）直接给出每个相机的未当选门槛和当次混合命中的具体规则。
- **生产级底层契约**：确定性平局裁决（回放/帧同步安全）、管线通道越权写保护、多机位无污染投机择优（`UOCFBestWatchClaim`）以及 46 字段镜头后处理边界（绝不误覆盖关卡 `PostProcessVolume` 调色/LUT），配套 **144 项自动化测试**（详见 [02 — 架构与设计理念](Docs/zh-CN/02-Architecture.md)）。

---

## 文档导航

| 文档 | 内容说明 | English |
|---|---|---|
| [01 — 快速开始](Docs/zh-CN/01-Getting-Started.md) | 安装方式、Manager 配置、5 分钟跑通首个相机（蓝图 & C++） | [Getting Started](Docs/01-Getting-Started.md) |
| [02 — 架构与设计理念](Docs/zh-CN/02-Architecture.md) | Claim 与 Shot 分层、三轴模型、管线通道矩阵、PostProcess 三分法 | [Architecture](Docs/02-Architecture.md) |
| [03 — Claim 与生命周期](Docs/zh-CN/03-Claims-and-Lifecycle.md) | 注册、`Priority` 与平局决胜、具名原因集合 `StandDown`/`Engage`、StandbyMode、6 个内置 Claim | [Claims & Lifecycle](Docs/03-Claims-and-Lifecycle.md) |
| [04 — Shot、Solver 与 Extension](Docs/zh-CN/04-Shots-Solvers-Extensions.md) | 内置 Shot/Solver/Extension 参考、Data Traits、编写自定义求解器 | [Shots, Solvers & Extensions](Docs/04-Shots-Solvers-Extensions.md) |
| [05 — 过渡、导演模式与外部接管](Docs/zh-CN/05-Transitions-Directors-Takeover.md) | TransitionPolicy 规则匹配、BlendHints、Director 隔离、Sequencer 与主动接管 | [Transitions, Directors & Takeover](Docs/05-Transitions-Directors-Takeover.md) |
| [06 — 编辑器、调试与测试](Docs/zh-CN/06-Editor-Debugging-Testing.md) | 编辑器校验、`showdebug OCF` 与 `DiagnoseClaim`、144 项测试、FAQ | [Editor, Debugging & Testing](Docs/06-Editor-Debugging-Testing.md) |
| [07 — 实际项目接入指南与开发规范](Docs/zh-CN/07-Integration-Guide.md) | 优先级分层与动态优先级取舍、Cold/Warm 性能预算、上下车交接与常见避坑 | [Integration Guide](Docs/07-Integration-Guide.md) |

---

## 可运行示例工程（`OCF_Showcase`）

如果你想直接上手体验包含 11 个交互演示站点（步行环绕、防穿墙走廊、越肩瞄准、上下车附身平滑交接、载具追尾/自由观察/驾驶舱、碰撞冲击反馈、固定机位走廊、多机位投机择优、Sequencer 过场让位、赛道转播导演模式）的完整 UE 5.5 演示工程：

- 前往 [**GitHub Releases**](https://github.com/0115tong/OpenCameraFramework/releases) 下载 **`OCF_Showcase_UE5.5_v1.0.0-beta.zip`**，解压后双击打开 `DEMO_OCF.uproject` 并点击 **Play** 即可体验。
- 将重体量演示关卡资源放在 GitHub Releases 分发，使本 Git 仓库本体保持极致轻量（**仅约 130 KB，完全无需安装 Git LFS**）。

---

## 安装方式

OCF 仅依赖 Unreal Engine 标准模块与内置的 **DataValidation** 插件。

### 方式一：Git Submodule（推荐）

直接将本仓库挂载到你工程的 `Plugins/` 目录（无需安装 Git LFS）：

```bash
git submodule add https://github.com/0115tong/OpenCameraFramework.git Plugins/OpenCameraFramework
```

重新生成工程文件并编译即可。

### 方式二：Download ZIP / 手动复制源码

下载本仓库源码并放入 `<YourProject>/Plugins/OpenCameraFramework`（确保 `OpenCameraFramework.uplugin` 位于该目录下），重新生成工程文件即可。

### 方式三：Fab 商城（计划中）

Beta 稳定后将上架 Fab 商城提供一键安装。

<details>
<summary><strong>打包与模块注意事项</strong></summary>

- **默认启用**：`OpenCameraFramework.uplugin` 设置了 `"EnabledByDefault": true`，放入 `<YourProject>/Plugins/` 后即自动生效。如需在某个工程中暂时关闭，可在 **Edit → Plugins** 中取消勾选。
- **Development 游戏构建中的测试模块**：`OCFRuntimeTests` 已在 `Test` 与 `Shipping` 配置中自动剔除；在 `Development` / `DebugGame` 下保留加载以便支持 `-game` 命令行运行测试。若希望所有独立游戏构建均不包含测试模块，可在 `OpenCameraFramework.uplugin` 的 `OCFRuntimeTests` 条目中添加 `"TargetDenyList": [ "Game", "Client", "Server" ]`。
</details>

---

## 内置内容一览

> 以下内置节点既是开箱即用的起点，也是对框架管线契约的参考实现；实际项目中可按需自由组合、继承或替换为自研节点（自定义指南见 [04 — Shot、Solver 与 Extension](Docs/zh-CN/04-Shots-Solvers-Extensions.md)）。

- **Claims（`UOCFCameraClaim`）**：`UOCFThirdPersonClaim`、`UOCFVehicleClaim`（追尾 + 自由观察多成员）、`UOCFCockpitClaim`、`UOCFMultiTargetClaim`、`UOCFFixedCameraZoneClaim`、`UOCFBestWatchClaim`。
- **已装配 Shot 预设（`Content/BP_OCF*Shot` 及 `UOCF*Shot` C++ 基类）**：Third Person、Vehicle Chase、Vehicle Free Look、Cockpit、Watch、Dolly Watch、Fixed View、Surveillance、Multi-Target。
- **Solvers（`UOCFSolver`）**：
  - **Pose（9 个）**：Orbit、Vehicle Chase、Vehicle Orbit、Cockpit、Fixed、Fixed Watch、Watch、Dolly Watch、Group Framing。
  - **Noise（1 个）**：Handheld Sway。
  - **Finalize（1 个）**：Pitch Limit。
- **Extensions（`UOCFExtension`）**：Deoccluder（球体扫描防穿墙：即时拉近、平滑恢复）、Impulse Listener（指数衰减相机冲击反馈）。

---

## 调试与测试

- **运行时调试浮层**：`showdebug OCF`（开启 `ocf.Debug.Candidates 1` 可直接查看每个 Claim 的未当选原因以及当前命中的过渡规则；`ocf.Debug.Pipeline` 与 `ocf.Debug.Verbose` 查看管线通道明细），亦可在蓝图/C++ 中调用 `AOCFManager::DiagnoseClaim`。
- **自动化测试**：共 **144 项**（`OCFRuntimeTests` 131 项 + `OCFEditorTests` 13 项），在 **Tools → Session Frontend → Automation** 中筛选 `OCF.` 即可运行。

---

## 版本状态与引擎兼容

- **Beta（`IsBetaVersion = true`）**：核心架构与契约已通过完整自动化测试验证；正式发布 `1.0` 前可能会根据社区反馈微调部分公开 API 细节、编辑器体验与打包配置。
- **引擎支持**：目前仅在 **Unreal Engine 5.5 / Win64** 上验证。其他 UE 5.x 版本与 Mac / Linux 实际编译测试通过后再列出。Unreal Engine 6.0 将移除 Blueprint，届时将在独立分支提供适配层。

---

## 开源协议

本项目基于 [MIT License](LICENSE) 开源。

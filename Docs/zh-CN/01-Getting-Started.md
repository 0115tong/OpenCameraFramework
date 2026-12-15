# 01 — 快速开始

> **语言**：[English](../01-Getting-Started.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

本指南帮助你在 5 分钟内将 OpenCameraFramework（OCF）接入 UE 5.5 工程，同时涵盖 **Blueprint** 与 **C++** 两种方式。

---

## 环境要求

- **Unreal Engine 5.5**（目前唯一经过验证的版本，其他 UE 5.x 版本尚未验证；UE 6.0 将在独立分支适配）。
- **支持平台**：Win64（已验证）。Mac / Linux 已在插件描述文件中启用，但尚未验证。
- **引擎插件依赖**：`DataValidation`（引擎自带，`OpenCameraFramework.uplugin` 已自动声明启用）。
- 无需修改任何 Unreal Engine 引擎源码。

---

## 第一步：安装插件

### 通过 Git Submodule（推荐）

```bash
git submodule add https://github.com/0115tong/OpenCameraFramework.git Plugins/OpenCameraFramework
```

插件仓库不使用 Git LFS，直接 submodule 或 clone 即可。

### 通过手动复制源码

将 `OpenCameraFramework` 目录复制到 `<YourProject>/Plugins/OpenCameraFramework`。

### 在工程中启用

1. 如果是 C++ 工程，重新生成 Visual Studio / Rider / Xcode 工程文件并编译。
2. 打开 Unreal Editor → **Edit → Plugins** → 确认 **OpenCameraFramework** 已启用。
3. 在需要引用 OCF 头文件的 C++ 模块 `*.Build.cs` 中添加 `"OCFRuntime"`（如在 C++ 中定义 Tag 亦需 `"GameplayTags"`）：

```csharp
PublicDependencyModuleNames.AddRange(new string[] {
    "Core", "CoreUObject", "Engine", "GameplayTags", "OCFRuntime"
});
```

---

## 第二步：将 `AOCFManager` 设为 PlayerCameraManager

OCF 通过 `APlayerCameraManager` 的子类 `AOCFManager` 运行。每个使用 OCF 的本地 `PlayerController` 都应将其设为相机管理器（或使用内置蓝图 `BP_OCFManager`）。

- **Blueprint**：打开你的 `PlayerController` 蓝图 → **Class Defaults** → 将 **Player Camera Manager Class** 设为 `OCFManager`（或 `BP_OCFManager`）。
- **C++**：

```cpp
AMyPlayerController::AMyPlayerController()
{
    PlayerCameraManagerClass = AOCFManager::StaticClass();
}
```

---

## 第三步：在 Pawn 上挂载 Camera Claim

### Blueprint 方式

1. 打开你的 Character 或 Pawn 蓝图。
2. 点击 **+ Add** → 添加 **OCF Third Person Claim** 组件（`UOCFThirdPersonClaim`）。
3. 在 Details 面板中配置（`Auto Register On Begin Play` 与 `Stand Down Unless Locally Possessed` **默认均已开启**）：
   - **Identity → Priority**：`100`
   - **Identity → Claim Identity Tag**：设置一个 GameplayTag（如 `Camera.Claim.Character`）
   - **Member → Member Shot Class**：选择 `BP_OCFThirdPersonShot`（位于 `Plugins/OpenCameraFramework/Content`，需在选择器设置中勾选 *Show Plugin Content*），或选择你自己装配的 Shot 蓝图。
4. `FollowTarget` 留空时，`UOCFThirdPersonClaim` 默认跟踪其所属 Actor。

> **提示**：未装配 `PoseSolver` 的裸 C++ `UOCF*Shot` 基类仅承载数据与 Trait，已标记 `HideDropdown` 隐藏于属性下拉框之外，避免误选。若在下拉框中未看到 `BP_OCF*Shot` 预设，请在选择器齿轮设置中勾选 *Show Plugin Content*。

### C++ 方式

```cpp
// MyThirdPersonShot.cpp
UMyThirdPersonShot::UMyThirdPersonShot()
{
    FollowOffset = FVector(0.f, 0.f, 60.f);
    DefaultFOV = 90.f;

    auto* Orbit = CreateDefaultSubobject<UOCFOrbitPoseSolver>(TEXT("Pose"));
    Orbit->ArmLength = 380.f;
    Orbit->PivotSmoothingTime = 0.05f;
    Orbit->RotationSmoothingTime = 0.04f;
    PoseSolver = Orbit;

    auto* PitchLimit = CreateDefaultSubobject<UOCFPitchLimitFinalizeSolver>(TEXT("Finalize"));
    PitchLimit->MinPitch = -65.f;
    PitchLimit->MaxPitch = 55.f;
    FinalizeSolver = PitchLimit;

    auto* Deoccluder = CreateDefaultSubobject<UOCFDeoccluderExtension>(TEXT("Deoccluder"));
    Deoccluder->CameraRadius = 18.f;
    Extensions.Add(Deoccluder);
}

// MyCharacter.cpp 构造函数（bAutoRegisterOnBeginPlay 与 bStandDownUnlessLocallyPossessed 默认均为 true）
ThirdPersonClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("ThirdPersonClaim"));
ThirdPersonClaim->Priority = 100;
ThirdPersonClaim->ClaimIdentityTag = TAG_Camera_Character;
ThirdPersonClaim->MemberShotClass = UMyThirdPersonShot::StaticClass();
```

---

## 第四步：添加第二个相机模式（以瞄准为例）

为角色添加按需开启的次级相机模式（如越肩瞄准）并保持待机零求值开销（`Cold` 待机）时，可挂载第二个 `Priority` 更高（`120 > 100`）的 Claim，并令其以具名原因初始处于 StandDown 状态（在多个活跃相机间按玩法权重竞争时，也可在运行时动态读写 `Priority` —— 详见 [03 — Claim 与生命周期](03-Claims-and-Lifecycle.md#2-优先级priority与平局决胜)）：

- **Priority**：`120`
- **Start Stood Down**：`true`
- **Start Stand Down Reason**：`NotAiming`
- **Claim Identity Tag**：`Camera.Claim.Aim`

当玩家按下 / 松开瞄准键时：

- **Blueprint**：按下时对 `AimClaim` 调用 **Engage**（`Reason = "NotAiming"`）；松开时调用 **Stand Down**（`Reason = "NotAiming"`）。
- **C++**：

```cpp
void AMyCharacter::StartAim() { AimClaim->Engage(TEXT("NotAiming")); }
void AMyCharacter::StopAim()  { AimClaim->StandDown(TEXT("NotAiming")); }
```

---

## 第五步：在 PIE 中验证

按下 **Play (PIE)**，打开控制台（`~`）输入：

```text
showdebug OCF
ocf.Debug.Candidates 1
```

屏幕会实时显示当前获胜的 Claim、求解得到的 `FOCFPipelineState`、正在进行的 `FOCFBlendSession`（含命中的具体过渡规则），以及所有驻留 Claim 的 `Candidate` / `Standby` 状态与未当选具体原因（`WINNER`、`StoodDown [NotAiming]`、`NotLocallyPossessed` 等）。

---

## 下一步

- 深入理解 Claim 与 Shot 分层、三轴模型与通道保护：[02 — 架构与设计理念](02-Architecture.md)
- 查看具名原因集合 `StandDown`/`Engage` 与 6 个内置 Claim：[03 — Claim 与生命周期](03-Claims-and-Lifecycle.md)

# 03 — Claim 与生命周期

> **语言**：[English](../03-Claims-and-Lifecycle.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

`UOCFCameraClaim` 是挂载在宿主 Actor 上的组件，代表一个独立的相机意图，并作为 `AOCFManager` 的裁决候选者。

---

## 1. 注册与驻留生命周期

| API / 属性 | 行为说明 |
|---|---|
| `bAutoRegisterOnBeginPlay`（默认 `true`） | 在 `BeginPlay` 自动调用 `RegisterWithManager()`，并在 `EndPlay` 自动注销。仅在需要手动管理注册时机时设为 `false`。 |
| `RegisterWithManager(AOCFManager* InManager = nullptr)` | 注册到指定 Manager。传空时通过 `ResolveManager()` 自动查找（宿主 `PlayerController` → 首个本地 `PlayerController`）。若 `BeginPlay` 过早尚无 Manager，会自动排队做有界重试，不会静默丢弃。 |
| `UnregisterFromManager()` | 从 Manager 候选集中移除（同时取消未完成的注册重试）。 |
| `SelfEvict()` | Claim 自身因永久性存在条件失效而主动退场。 |

**无缝切换关卡（Seamless Travel）**：宿主 Actor 随无缝切图进入新 `UWorld` 时不会重跑 `BeginPlay`；`UOCFCameraClaim::OnRegister()` 会检测到原 Manager 属于旧世界，并为开启 `bAutoRegisterOnBeginPlay` 的 Claim 自动重新挂接。

**与附身解耦（Possession Decoupling）**：Pawn 被附身或释放时，OCF **永不**自动驱逐或迁移 Claim，仅通过 `OnOwnerControllerChanged(APawn*, AController* Old, AController* New)` 发出通知。

---

## 2. 优先级（Priority）与平局决胜

`UOCFCameraClaim::Priority`（`int32`，`EditAnywhere, BlueprintReadWrite`）是所有参与竞争的 Claim 之间的首要裁决键：

- **每帧实时读取**：`AOCFManager::CollectProposals()` 每帧实时读取 `Claim->Priority`，`ElectWinner()` 按 **`Priority DESC → ActivationOrder DESC`** 选出当帧 Winner。
- **过渡与切换原因无关**：只要当帧 Winner 发生变化——无论是运行时修改了 `Priority`、调用了 `Engage` / `StandDown`、新注册/注销，还是切换了 Director——`AOCFManager` 都会走完全一致的 `UOCFTransitionPolicyAsset` 过渡混合管线。
- **框架不改写不变量**：OCF 框架自身（含内置附身响应、待机切换与 Director 隔离）从不改写 `Claim->Priority`。项目可自由采用固定优先级分层、运行时动态算分，或两者结合。

### 动态修改 `Priority` 与 `StandDown` / `Engage` 的两项真实取舍

运行时改 `Priority` 与 `StandDown` / `Engage` 都是经过自动化测试覆盖的合法用法，两者在底层行为上有两处明确差异：

1. **求值开销与参选资格（`Candidate` vs `Standby`）**：
   - 仅压低 `Priority` 的 Claim 仍处于 `EOCFCandidateStatus::Candidate` 状态：每帧继续执行 Shot 管线求值（要求目标数据有效），且当没有更高优先级的候选时仍会当选。
   - 调用 `StandDown(Reason)` 会将 Claim 置入 `EOCFCandidateStatus::Standby`：绝不当选，且在默认的 `Cold` 待机模式下（离场混合结束后）**每帧零求值开销**。
2. **同优先级平局决胜（`ActivationOrder`）**：
   - 修改 `Claim->Priority` **不会**重盖 `ActivationOrder`。`ActivationOrder` 仅在首次注册（`RegisterClaim`）以及从玩法待机重新恢复（`Engage`）时刷新。
   - 因此，若两个处于竞争态的 Claim 最终具有**相同**的 `Priority`，平局按“注册或上次 `Engage` 的先后”决胜，**而非**“谁最后抬高 `Priority` 谁赢”。

---

## 3. StandDown / Engage 参与轴

已注册的 Claim 在每帧处于以下两种状态之一：**参与竞争**（`EOCFCandidateStatus::Candidate`，会被求值并可当选 Winner）或 **待机**（`EOCFCandidateStatus::Standby`，绝不当选）。

### 推式控制：具名原因集合（`StandDown` / `Engage`）

```cpp
Claim->StandDown(TEXT("MenuOpen"));   // 具名原因（推荐）
Claim->Engage(TEXT("MenuOpen"));      // 仅释放 "MenuOpen"
bool bOut = Claim->IsStoodDown();
bool bHas = Claim->HasStandDownReason(TEXT("MenuOpen"));
TArray<FName> Held = Claim->GetStandDownReasons();
```

- **同名幂等的集合语义（非整数引用计数）**：内部使用 `AddUnique` / `Remove`。同一个 `Reason` 调两次 `StandDown`、再调一次 `Engage` 即会被清除；多个独立玩法系统通过各自持有不同的具名 `FName` 实现无覆盖协同。
- 只要仍有**任意**玩法原因未释放，**或** Claim 自身的内置响应（`bStoodDownByClaim`，可通过 `IsStoodDownByClaimResponse()` 查询）处于 StandDown 状态，该 Claim 就保持待机。
- **`bStartStoodDown`**（默认 `false`）+ **`StartStandDownReason`**（默认 `NAME_None`）：每次 `BeginPlay` 时压入 `StartStandDownReason`，保证流式卸载再加载的关卡总是从配置的初始状态启动。建议将 `StartStandDownReason` 设为具名标识（如 `"NotAiming"`、`"OutsideArea"`），这样其他系统的无参 `Engage()` 不会误释放初始待机，唤醒时调用 `Engage(StartStandDownReason)` 即可。

### 内置本地附身响应（`bStandDownUnlessLocallyPossessed`）

面向 Pawn 的内置 Claim（`UOCFThirdPersonClaim`、`UOCFVehicleClaim`、`UOCFCockpitClaim`）**默认开启（`true`）**：

- 启用后，仅当宿主 Pawn 被**本地 `APlayerController`** 附身时才参与竞争，否则自动 StandDown（在 `BeginPlay` 和每次 `OnOwnerControllerChanged` 时同步刷新）。若将此类 Claim 挂在非 Pawn Actor 上，请取消勾选（`OCFEditor` 会对非 Pawn 宿主发出校验告警）。
- 与玩法侧 `StandDownReasons` 彼此隔离：对未附身 Pawn 的辅助相机（如 `AimClaim`、`CockpitClaim`）调用 `Engage()` 不会让它误夺镜头；释放附身也不会覆盖玩法侧持有的 StandDown 原因。

### 拉式控制：`HasGameplayReason()`

一个无副作用的虚函数，在每帧求值前由 `AOCFManager` 询问：

- 具体 Claim 在必要数据缺失时返回 `false`（例如缺少 `FollowTarget`、`WatchedSubject`，或 `ActiveZoneKey` 未匹配任何槽位）。
- 返回 `false` 会无视 `StandbyMode` 强制进入 **Cold Standby**（避免在无效数据上求值）。
- `OnDirectorModeRestored` 默认也直接复用 `HasGameplayReason()`。

---

## 4. 待机模式：`Cold` vs `Warm`

通过 `EOCFStandbyMode StandbyMode` 在每个 Claim 上独立配置（默认 `Cold`）：

| 模式 | 待机开销 | 重新 Engage 时行为 | 适用场景 |
|---|---|---|---|
| **`Cold`**（默认） | **零开销**（退出混合源后不再求值） | 首次求值前重置成员 Solver/Extension 状态，从理想位姿干净起步 | 瞄准相机、停放中的载具、驾驶舱切换、固定机位区域、赛事转播 |
| **`Warm`** | 每帧 1 次求值（数据有效且未被 Director 隔离时） | 紧接实时追踪的活态状态平滑继续 | 玩家临时上车期间的步行探索主相机 |

> **交接保障**：即便是 `Cold` Claim，在作为 `BlendSource` 参与离场混合期间仍会持续求值，确保切出过渡画面始终鲜活、不会中途冻结。

可通过 `AOCFManager::GetParticipationStats()` 实时观测开销（`FOCFParticipationStats`：`Resident`、`Engaged`、`StandbyEvaluated`、`StandbyIdle`）。

---

## 5. 回调事件与输入转发

### BlueprintNativeEvent 回调

- `OnBecameWinner()` / `OnCeasedWinner()`：Claim 级当选 / 离任通知。
- `OnDirectorModeIsolation(const FGameplayTag& DirectorModeTag)`：被当前 Director 隔离时的通知（Manager 会将其置入 Standby，永不取消驻留）。
- `OnDirectorModeRestored(const FGameplayTag& DirectorModeTag)`：Director 解除隔离时询问是否恢复（默认返回 `HasGameplayReason()`）。
- `OnOwnerControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController)`：宿主 Pawn 控制器变更通知。

### 帧输入转发

- `AddAimInput(FVector2D Delta, bool bActive = true)`：提交当帧局部偏移输入（由 `UOCFVehicleClaim` 与 `UOCFCockpitClaim` 转发给选中成员）。
- `AddImpulse(FVector Impulse)`：提交一次性世界空间相机冲击（单位 cm，由 `UOCFThirdPersonClaim`、`UOCFVehicleClaim`、`UOCFCockpitClaim` 转发给成员的 `UOCFImpulseListenerExtension`）。

---

## 6. 内置 Claim 参考表

所有内置 Claim 均支持在蓝图中直接添加（分类 `OCF`）。

| Claim 类名 | 编辑器显示名 | 成员结构 | 关键属性 |
|---|---|---|---|
| `UOCFThirdPersonClaim` | OCF Third Person Claim | 单成员（`MemberShotClass` → `UOCFThirdPersonShot`） | `FollowTarget`（空则取 Owner）、`bStandDownUnlessLocallyPossessed` |
| `UOCFVehicleClaim` | OCF Vehicle Claim | 多成员（`ChaseShotClass` + `FreeLookShotClass`） | `Vehicle`（空则取 Owner）、`bFreeLookActive`、`ChaseFreeLookBlend`、`bStandDownUnlessLocallyPossessed` |
| `UOCFCockpitClaim` | OCF Cockpit Claim | 单成员（`MemberShotClass` → `UOCFCockpitShot`） | `MountHost`（空则取 Owner）、`CameraSocketName`、`bStandDownUnlessLocallyPossessed` |
| `UOCFMultiTargetClaim` | OCF Multi-Target Claim | 单成员（`MemberShotClass` → `UOCFMultiTargetShot`） | `FollowAnchor`（空则取 Owner）、`Targets`、`Weights` |
| `UOCFFixedCameraZoneClaim` | OCF Fixed Camera Zone Claim | 多成员（`Slots`: `TArray<FOCFZoneCameraSlot>`） | `Slots`（`ZoneKey`、`ShotClass`、`CameraAnchor`、`SplineActor`、`CameraTransform`）、`ActiveZoneKey`、`WatchedSubject` |
| `UOCFBestWatchClaim` | OCF Best Watch Claim | 多成员（每锚点实例化 `AngleShotClass` 投机打分） | `AngleAnchors`、`WatchedSubject`、`AngleShotClass`、`OcclusionPenalty`（`10.0`）、`PreferredDistance`（`600.0`）、`DistanceWeight`（`1.0`）、`IncumbentBonus`（`0.25`）、`AngleSwitchPolicy`（默认硬切） |

### 多成员 Claim 内部过渡

`UOCFMultiMemberCameraClaim` 在 Claim **内部**管理成员切换（如载具的追尾 ↔ 自由观察、固定区域切房间）：

- 内部切换走 `GetIntraTransitionPolicy(From, To)`，不查 `AOCFManager` 的 `UOCFTransitionPolicyAsset`。
- 默认策略为**硬切**（符合固定机位与导播切换语义）；`UOCFVehicleClaim` 覆写为 `ChaseFreeLookBlend` 实现追尾与自由观察间的平滑过渡。
- 内部过渡若被打断，会冻结中间态（`FrozenMidBlend`）并保持 `Continuous`，无跳变。

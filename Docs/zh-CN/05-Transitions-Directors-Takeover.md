# 05 — 过渡、导演模式与外部接管

> **语言**：[English](../05-Transitions-Directors-Takeover.md) | **简体中文** · [返回插件 README](../../README.zh-CN.md)

本文档介绍 `AOCFManager` 如何在获胜 Claim 之间过渡混合、如何用 Director 隔离相机模式，以及如何向 Sequencer 或自研过场工具让位。

---

## 1. 过渡策略（`UOCFTransitionPolicyAsset`）

当每帧获胜的 `UOCFCameraClaim` 发生变化时，`AOCFManager` 会根据离场与入场 Claim 的 `ClaimIdentityTag`，在 `TransitionPolicyAsset` 中检索匹配的 `FOCFTransitionRule`：

### 规则匹配优先级

`UOCFTransitionPolicyAsset::FindMatchingRule(FromTag, ToTag)` 严格按特异度从高到低匹配：

1. **精确匹配**：`Rule.FromTag == From` 且 `Rule.ToTag == To`
2. **单侧通配**：精确 `From` + 空 `ToTag`，或空 `FromTag` + 精确 `To`
3. **双侧通配**：`FromTag` 与 `ToTag` 均为空
4. **兜底策略**：若无规则匹配（或未设置 Policy 资产），则使用入场 Claim 自身的 `BlendPolicy`（`FOCFBlendPolicy`）。

> **首帧认领**：当 OCF 从 `EngineSeed`（首次产出有效视角）切入第一个 Winner 时，默认硬切，避免从世界原点滑入。

### 混合时长来自哪里？

所有相机过渡时长仅可能来自以下 3 个 OCF 配置点（外加被动外部接管时的引擎原生混合），且全部在 `showdebug OCF` 浮层中直接标明命中来源：

1. **跨 Claim 策略规则**：`UOCFTransitionPolicyAsset`（浮层 `Blend:` / `LastTransition:` 显示 `TransitionPolicy.Rules[i](Exact|SingleWildcard|GlobalWildcard: From -> To)`）。
2. **跨 Claim 兜底策略**：无规则命中时回退至目标 Claim 自身的 `BlendPolicy`（显示 `<Claim>.BlendPolicy(no-policy-match)`）。
3. **多成员 Claim 内部切换**：`UOCFMultiMemberCameraClaim::GetIntraTransitionPolicy`（如载具 `ChaseFreeLookBlend`，浮层显示在 `IntraBlend:`）。
4. *（仅外部接管期间）*：调用引擎 `SetViewTargetWithBlend` 传入的 `BlendTime`（`BlendingOut` / `BlendingIn` 期间显示在 `EngineViewTargetBlend:`）。

### 规则字段（`FOCFTransitionRule` / `FOCFBlendPolicy`）

| 字段 | 说明 |
|---|---|
| `FromTag` / `ToTag` | `ClaimIdentityTag` 配对（仅 `FOCFTransitionRule` 有；空 Tag 表示通配）。 |
| `BlendDuration` | 混合时长（秒；`bHardCut = true` 时忽略）。 |
| `BlendType` | `Linear`、`EaseIn`、`EaseOut`、`EaseInOut` 或 `Custom`。 |
| `CustomBlendCurve` | 当 `BlendType == Custom` 时采样的 `FRuntimeFloatCurve`（编辑器校验器会检查曲线端点）。 |
| `bHardCut` | 瞬间硬切，同时置位引擎 `bGameCameraCutThisFrame`。 |
| `bResetDestNodeStates` | 重置目标 Claim 活跃成员的 Solver/Extension 状态并在**同一帧立即重评**（不重捕帧输入），防止首帧携带陈旧阻尼历史。 |

### 混合提示（`EOCFBlendHint`）

可在 `UOCFShot::DefaultBlendHint` 配置，或在求解期写入 `FOCFPipelineState::BlendHint`（**仅控制混合期间的朝向插值方式**，不改变混合时长）：

- **`NoOrientationBlend`**：混合期间不插值朝向，全程使用 Destination 端朝向。
- **`PreserveLookAtFocus`**：当两端均有有效 `ReferenceLookAt` 时，对焦点做插值并令相机看向混合焦点（退化几何情况自动回退至四元数 Slerp）。

### 过渡打断与离场快照

- 混合中途如有新 Winner 抢占，OCF 会捕获当帧合成后的 `FOCFPipelineState` 作为 `FrozenSnapshot`（`InterruptedBlend`），从当前画面无缝开启新混合，绝不跳变。
- 若离场端 `BlendSource` 在混合中途停止产出（例如宿主销毁或注销），OCF 自动冻结其最后一帧有效输出（`ShotDeparture`）并走完剩余混合。

### 运行时切换策略

```cpp
if (AOCFManager* Manager = Cast<AOCFManager>(PlayerCameraManager))
{
    Manager->SetTransitionPolicyAsset(MyPolicyAsset);
}
```

---

## 2. 导演模式（`UOCFDirectorAsset`）

`UOCFDirectorAsset` 用于在全局层面按模式分组筛选可竞争的 Claim：

- `DirectorModeTag`：标识当前导演模式（如 `OCFDemo.Director.Broadcast`）。
- `ActiveShotModeTags`：`FGameplayTagContainer`，列出允许参与竞争的模式 Tag（如 `OCFDemo.Mode.Broadcast`）。

### 过滤规则

- **无激活 Director（`ActiveDirector == nullptr`）**：不做过滤，所有 Engage 中的 Claim 正常竞争。
- **设置了激活 Director**：
  - `RequiredDirectorModeTag` 为空的 Claim 不受影响。
  - `RequiredDirectorModeTag` **不在** `ActiveShotModeTags` 中的 Claim 会被**导演隔离**：
    - `AOCFManager` 将其置入 **Standby**（绝不移除驻留关系），并调用 `OnDirectorModeIsolation(DirectorModeTag)`。
  - 当 Director 被清除（`SetActiveDirector(nullptr)`）或切换到允许该 Tag 的新 Director 时，`AOCFManager` 会调用 `OnDirectorModeRestored(DirectorModeTag)`（默认复用 `HasGameplayReason()`）并恢复符合条件的 Claim。

```cpp
// 切入转播导演模式（隔离全部 Mode.Gameplay 的玩法 Claim）
Manager->SetActiveDirector(BroadcastDirector);

// 退出转播，恢复玩法相机
Manager->SetActiveDirector(nullptr);
```

---

## 3. 过场、Sequencer 与外部接管

OCF 通过双轨机制与引擎原生及第三方过场系统和平共存：

### 轨道一：被动引擎 ViewTarget 让位（Sequencer & `SetViewTargetWithBlend`）

无需任何额外接线。每当 Sequencer 的 Camera Cut Track 或业务逻辑调用 `SetViewTargetWithBlend` 将 `PlayerController` 指向外部相机（如 `CineCameraActor`）时：

1. `AOCFManager::ShouldOCFProduceForTarget(AActor* Target)` 检测到视图目标已不再归 OCF 主导。
2. `EOCFProduceStatus` 自动经历四态流转：
   - **`Active`** → OCF 100% 主导画面（`OCFInfluenceWeight = 1.0`）。
   - **`BlendingOut`** → 引擎正从 OCF 混合到外部目标（`OCFInfluenceWeight` 从 `1 → 0`）。
   - **`Yielded`** → 外部目标完全接管；OCF 跳过裁决且不覆写 POV，所有 Claim 状态完整保留不丢失。
   - **`BlendingIn`** → 引擎切回玩家 Pawn（`OCFInfluenceWeight` 从 `0 → 1`），OCF 无缝接回画面。

> **空 ViewTarget 语义**：当 ViewTarget 为 `nullptr` 时表示引擎不表达相机意见，`ShouldOCFProduceForTarget` 返回 `true` 以防出现死相机。可在 C++ 中覆写 `ShouldOCFProduceForTarget` 自定义收窄条件。

### 轨道二：主动外部接管声明（`AcquireExternalTakeover`）

适用于不切换引擎 ViewTarget、直接控制相机的自研过场、回放系统、拍照模式或第三方镜头工具：

```cpp
// 声明接管（支持多系统叠加，返回句柄）
FOCFExternalTakeoverHandle Handle = Manager->AcquireExternalTakeover(TEXT("PhotoMode"));

// 蓝图可通过 AOCFManager::IsTakeoverHandleValid(Handle) 判断句柄有效性
// 通过 Manager->IsExternalTakeoverActive() 查询是否处于接管状态

// 结束时释放——最后一个活跃句柄释放后 OCF 自动恢复
Manager->ReleaseExternalTakeover(Handle);
```

### 接管与产出事件委托

均可在 C++ 与 Blueprint 中绑定到 `AOCFManager`：

- `OnTakeoverBegan(const FOCFTakeoverInfo& Info)`：报告接管轨道（`PassiveEngineViewTarget` / `ActiveDeclaration`）、来源标识、外部目标 Actor 与当前活跃声明数。
- `OnTakeoverEnded(const FOCFTakeoverEndedInfo& Info)`：报告结束原因（`EngineViewTargetReturnedToOCF` / `ActiveDeclarationsReleased`）及恢复来源。
- `OnViewResultApplied(EOCFProduceStatus Status, float OCFInfluenceWeight, const FOCFPipelineState& FinalState)`：OCF 产出或混合期间每帧广播（`Yielded` 期间不广播）。

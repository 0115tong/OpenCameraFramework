# 01 — Getting Started

> **Language**: **English** | [简体中文](zh-CN/01-Getting-Started.md) · [Back to Plugin README](../README.md)

This guide gets OpenCameraFramework (OCF) running in a UE 5.5 project in under 5 minutes — both in **Blueprint** and in **C++**.

---

## Requirements

- **Unreal Engine 5.5** (the only verified version so far; other UE 5.x versions are not yet verified; UE 6.0 will be supported on a separate branch).
- **Platforms**: Win64 (verified). Mac / Linux are enabled in the plugin descriptor but not yet verified.
- **Engine plugin dependency**: `DataValidation` (ships with Unreal Engine; enabled automatically by `OpenCameraFramework.uplugin`).
- No engine source modifications are required.

---

## Step 1: Install the Plugin

### From Git (Submodule — recommended)

```bash
git submodule add https://github.com/0115tong/OpenCameraFramework.git Plugins/OpenCameraFramework
```

The plugin repository does not use Git LFS; a plain submodule or clone is enough.

### From Source Folder

Copy the `OpenCameraFramework` folder into `<YourProject>/Plugins/OpenCameraFramework`.

### Enable in Your Project

1. Regenerate Visual Studio / Rider / Xcode project files if you have a C++ project, then compile.
2. Open the Unreal Editor → **Edit → Plugins** → verify **OpenCameraFramework** is enabled.
3. For C++ modules that include OCF headers, add `"OCFRuntime"` (and `"GameplayTags"` if authoring tags in C++) to your `*.Build.cs`:

```csharp
PublicDependencyModuleNames.AddRange(new string[] {
    "Core", "CoreUObject", "Engine", "GameplayTags", "OCFRuntime"
});
```

---

## Step 2: Use `AOCFManager` as Your PlayerCameraManager

OCF runs as an `APlayerCameraManager` subclass (`AOCFManager`). Every local player controller using OCF should use `AOCFManager` (or the provided Blueprint `BP_OCFManager`).

- **Blueprint**: Open your `PlayerController` Blueprint → **Class Defaults** → set **Player Camera Manager Class** to `OCFManager` (or `BP_OCFManager`).
- **C++**:

```cpp
AMyPlayerController::AMyPlayerController()
{
    PlayerCameraManagerClass = AOCFManager::StaticClass();
}
```

---

## Step 3: Add a Camera Claim to Your Pawn

### Blueprint Workflow

1. Open your Character or Pawn Blueprint.
2. Click **+ Add** → add an **OCF Third Person Claim** component (`UOCFThirdPersonClaim`).
3. In the Details panel of the component (`Auto Register On Begin Play` and `Stand Down Unless Locally Possessed` are **enabled by default**):
   - **Identity → Priority**: `100`
   - **Identity → Claim Identity Tag**: choose a Gameplay Tag (e.g. `Camera.Claim.Character`)
   - **Member → Member Shot Class**: choose `BP_OCFThirdPersonShot` (from `Plugins/OpenCameraFramework/Content`, enable *Show Plugin Content* in the Content Browser picker) or your own assembled Shot Blueprint.
4. Note: `UOCFThirdPersonClaim` automatically uses its owning Actor as `FollowTarget` when `FollowTarget` is left unset.

> **Tip**: Bare C++ `UOCF*Shot` base classes carry data properties and traits only (`PoseSolver = nullptr`) and are marked `HideDropdown` so property pickers show assembled `BP_OCF*Shot` presets and your custom Shot subclasses. Enable *Show Plugin Content* in the class picker if you do not see `BP_OCF*Shot`.

### C++ Workflow

```cpp
// MyThirdPersonShot.h / .cpp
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

// MyCharacter.cpp constructor (bAutoRegisterOnBeginPlay and bStandDownUnlessLocallyPossessed default to true)
ThirdPersonClaim = CreateDefaultSubobject<UOCFThirdPersonClaim>(TEXT("ThirdPersonClaim"));
ThirdPersonClaim->Priority = 100;
ThirdPersonClaim->ClaimIdentityTag = TAG_Camera_Character;
ThirdPersonClaim->MemberShotClass = UMyThirdPersonShot::StaticClass();
```

---

## Step 4: Add a Second Camera Mode (e.g. Aim)

To add an on-demand mode like shoulder aim while keeping it at zero idle evaluation cost (`Cold` standby), add a second Claim with a higher `Priority` (`120 > 100`) that starts stood down under a named reason (you can also adjust `Priority` dynamically at runtime when scoring competing active cameras — see [03 — Claims & Lifecycle](03-Claims-and-Lifecycle.md#2-priority--tie-breaking)):

- **Priority**: `120`
- **Start Stood Down**: `true`
- **Start Stand Down Reason**: `NotAiming`
- **Claim Identity Tag**: `Camera.Claim.Aim`

When the player holds/releases the Aim button:

- **Blueprint**: Call **Engage** (`Reason = "NotAiming"`) on `AimClaim` when Aim starts; call **Stand Down** (`Reason = "NotAiming"`) when Aim stops.
- **C++**:

```cpp
void AMyCharacter::StartAim() { AimClaim->Engage(TEXT("NotAiming")); }
void AMyCharacter::StopAim()  { AimClaim->StandDown(TEXT("NotAiming")); }
```

---

## Step 5: Verify in PIE

Press **Play (PIE)** and open the console (`~`):

```text
showdebug OCF
ocf.Debug.Candidates 1
```

You will see the active winning Claim, its solved `FOCFPipelineState`, any running `FOCFBlendSession` (including the exact matched transition rule), and all resident Claims with their `Candidate` / `Standby` state and exact blocking reason (`WINNER`, `StoodDown [NotAiming]`, `NotLocallyPossessed`, etc.).

---

## Next Steps

- Understand the mental model behind Claims, Shots, channels, and standby modes: [02 — Architecture & Design](02-Architecture.md).
- Learn named-reason `StandDown`/`Engage` and all 6 built-in Claims: [03 — Claims & Lifecycle](03-Claims-and-Lifecycle.md).

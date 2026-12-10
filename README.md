<div align="center">

<img src="images/logo.png" alt="Dark Messiah VR logo" width="130" />

# Dark Messiah VR

**Full Virtual Reality mod for Dark Messiah of Might & Magic: 6DoF head and hand tracking, physical melee combat, bow drawing and immersive spellcasting.**

[![Status](https://img.shields.io/badge/Status-Work%20in%20progress-FF8C00?style=for-the-badge&labelColor=11151C)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![Progress](https://img.shields.io/badge/Progress%20to%201.0-60%25-C8102E?style=for-the-badge&labelColor=11151C)](#-progress-to-version-10)
[![Platform](https://img.shields.io/badge/Platform-Windows%20(x86)-29B6F6?style=for-the-badge&labelColor=11151C&logo=windows&logoColor=white)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![OpenXR](https://img.shields.io/badge/OpenXR-1.0-00FF38?style=for-the-badge&labelColor=11151C)](https://www.khronos.org/openxr/)
[![License](https://img.shields.io/github/license/Jessy-JNKZ/Dark-Messiah-VR?style=for-the-badge&color=A820FF&labelColor=11151C)](LICENSE)

🇬🇧 **English** • [🇫🇷 Français](README.fr.md)

</div>

---

> ⚠️ **Work in progress.** The mod is playable but not finished: expect rough edges, especially on the player's body and arms when a weapon is equipped. See the progress bar below.

---

## 📊 Progress to version 1.0

```
█████████████████░░░░░░░░░░░  ~60 %
```

| Area | State |
| :--- | :---: |
| Direct3D 9 → OpenXR bridge, stereo rendering, field of view | ✅ Done |
| 6DoF head tracking | ✅ Done |
| HUD and menus on a floating 3D plane | ✅ Done |
| Controllers: movement, aiming, interaction | ✅ Done |
| Bow (hand-drawn string) and sword gestures | 🟨 Working, being refined |
| Player body and arms (IK, height / arm-length calibration) | 🟨 In progress |
| Spellcasting with the hands | 🟨 In progress |
| In-VR settings menu | 🟨 In progress |
| Physical melee polish (kicks, blocking, hit feedback) | ⬜ Planned |
| Comfort options (turning, vignette, locomotion variants) | ⬜ Planned |
| Performance pass and wider headset testing | ⬜ Planned |
| Installer / packaged release | ⬜ Planned |

---

## ✨ Key Features

- **🥽 Real stereo 3D:** the game's Direct3D 9 frames are bridged to OpenXR (through a shared surface to Direct3D 11), with a proper field of view per eye.
- **🧭 6DoF tracking:** head position and orientation drive the camera in real time, with room-scale movement.
- **🖥️ HUD on your wrist and in space:** health and mana gauges, menus and the inventory are extracted from the 2D screen and placed on 3D planes.
- **🕹️ Motion controllers:** movement, aiming and interaction with Meta Quest and other OpenXR controllers.
- **⚔️ Physical melee:** swing the sword with your arm; sword rotation in the hand is adjustable.
- **🏹 Bow drawing:** the string follows your hand, with its own tension and hand-pose settings.
- **✋ Finger poses:** grip closes the hand, trigger drives the index finger.
- **🧍 Player body:** the player model is posed with 2-bone IK from your head and hands, with height and arm-length calibration.
- **🎚️ In-VR settings panel:** adjust the mod live and save the values to an `.ini`.
- **📝 Diagnostics:** every run writes `dark_messiah_vr.log` in the mod folder.

---

## 📋 Requirements

- Windows 10 / 11
- **Dark Messiah of Might and Magic – Single Player** (Steam)
- **[wiltOS Mod Launcher](https://www.moddb.com/)** and the **DarkMessiah-AdvancedSDK** mod, loaded first
- An OpenXR runtime (SteamVR, Meta/Oculus, Virtual Desktop…) and a headset. Developed and tested with a **Meta Quest 3**.

---

## 🚀 Installation

1. Build the mod (see below) or take a release when one is published.
2. Copy the result into `Dark Messiah Might and Magic Single Player\_mods\dark_messiah_vr`:
   - `bin\dark_messiah_vr.dll`
   - `info.json`
   - optionally `DarkMessiahVR.exe`, the one-click launcher
3. Start the game through the **wiltOS Mod Launcher** with the mod enabled, with your headset connected.

> The building step below does this copy for you.

---

## 🛠️ Build from Source

Requirements: **Visual Studio / Build Tools** with the C++ x86 toolset and CMake. The mod **must** be built as **Win32 (x86, 32-bit)**, because the game is a 32-bit executable.

```powershell
.\build.ps1 -GameDir "D:\SteamLibrary\steamapps\common\Dark Messiah Might and Magic Single Player"
```

The script configures CMake with Ninja under `vcvars32`, builds, then deploys into `<game>\_mods\dark_messiah_vr`. Close the game before building: the DLL is locked while `mm.exe` runs, and the deploy step warns you.

Dependencies are bundled in `deps/`: [MinHook](https://github.com/TsudaKageyu/minhook) and the [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK), each under its own license.

---

## 🗂️ Project layout

| Path | Content |
| :--- | :--- |
| `src/dllmain.cpp` | Direct3D 9 hooks and mod entry point |
| `src/bridge.cpp` | D3D9Ex → D3D11 bridge |
| `src/xr.cpp` | OpenXR session, swapchains, poses |
| `src/view.cpp` | Camera, body model, arm IK |
| `src/input.cpp` | Controllers, bow, sword, gestures |
| `src/ui.cpp` | In-VR settings panel |
| `src/launcher/` | One-click launcher |

---

## 👤 Author

Developed by **Jessy JONKISZ**  
- GitHub: [@Jessy-JNKZ](https://github.com/Jessy-JNKZ)  
- X (Twitter): [@JNKZJessy](https://x.com/JNKZJessy)

---

*Dark Messiah of Might and Magic is a property of Ubisoft / Arkane Studios. This is an unofficial fan modification and contains no game assets.*

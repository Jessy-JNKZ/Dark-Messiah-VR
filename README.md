<div align="center">

<img src="images/logo.png" alt="Dark Messiah VR logo" width="130" />

# Dark Messiah VR

**Full Virtual Reality mod for Dark Messiah of Might & Magic: 6DoF head and hand tracking, physical melee combat, bow drawing and immersive spellcasting.**

[![Status](https://img.shields.io/badge/Status-Work%20in%20progress-FF8C00?style=for-the-badge&labelColor=11151C)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![Progress](https://img.shields.io/badge/Progress%20to%201.0-90%25-C8102E?style=for-the-badge&labelColor=11151C)](#-progress-to-version-10)
[![Platform](https://img.shields.io/badge/Platform-Windows%20(x86)-29B6F6?style=for-the-badge&labelColor=11151C&logo=windows&logoColor=white)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![OpenXR](https://img.shields.io/badge/OpenXR-1.0-00FF38?style=for-the-badge&labelColor=11151C)](https://www.khronos.org/openxr/)
[![License](https://img.shields.io/github/license/Jessy-JNKZ/Dark-Messiah-VR?style=for-the-badge&color=A820FF&labelColor=11151C)](LICENSE)

🇬🇧 **English** • [🇫🇷 Français](README.fr.md)

</div>

---

> ⚠️ **Work in progress.** The mod is playable but not finished: expect rough edges, mostly fine-tuning of the player's body, arms and weapon placement. See the progress bar below.

---

## 📸 Screenshots

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/hud-inventory.jpg" alt="HUD, inventory and skills on floating 3D panels"><br><sub>HUD, inventory and skills on floating 3D panels</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/wrist-gauges.jpg" alt="Health and mana gauges on the back of the left hand"><br><sub>Health and mana gauges on the back of the left hand</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/belt-wheel.jpg" alt="Item belt selection wheel, chosen with the right hand"><br><sub>Item belt selection wheel, chosen with the right hand</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/sword.jpg" alt="Sword held in the right hand, left hand free and animated"><br><sub>Sword held in the right hand, left hand free and animated</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/bow.jpg" alt="Bow drawn: the arrow and string follow both hands"><br><sub>Bow drawn: the arrow and string follow both hands</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/interaction.jpg" alt="Interaction prompt on world objects (Grip to use)"><br><sub>Interaction prompt on world objects (Grip to use)</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/grab.jpg" alt="Grabbing and pointing at the world with animated fingers"><br><sub>Grabbing and pointing at the world with animated fingers</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/chain.jpg" alt="Hand holding a chain, in the dungeon"><br><sub>Hand holding a chain, in the dungeon</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/sword-gauge.jpg" alt="Charge and parry gauge on the back of the right hand"><br><sub>Charge / parry gauge on the back of the right hand</sub></td>
    <td align="center" width="50%"><img src="images/hud/on-screen-help.png" alt="On-screen help: the controls for the weapon in hand"><br><sub>On-screen help: the controls for the weapon in hand</sub></td>
  </tr>
</table>

### In motion

<table>
  <tr>
    <td align="center"><img src="images/clips/wheel-daggers.webp" width="400" alt="Picking the daggers from the wheel"><br><sub>Picking the daggers from the wheel</sub></td>
    <td align="center"><img src="images/clips/daggers.webp" width="400" alt="The daggers follow both hands"><br><sub>The daggers follow both hands</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="images/clips/sword-shield.webp" width="400" alt="Sword and shield"><br><sub>Sword and shield</sub></td>
    <td align="center"><img src="images/clips/hammer.webp" width="400" alt="The hammer in hand"><br><sub>The hammer in hand</sub></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/clips/two-hands.webp" width="400" alt="Switching weapons, playing with both hands"><br><sub>Switching weapons, playing with both hands</sub></td>
  </tr>
</table>

### Weapons

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/dual-swords.jpg" alt="Two swords, one in each hand, health and mana on the wrist"><br><sub>Two swords, one in each hand, health and mana on the wrist</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/greatsword-gauge.jpg" alt="Greatsword with its charge / parry gauge"><br><sub>Greatsword with its charge / parry gauge</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/shield-sword.jpg" alt="Sword and shield"><br><sub>Sword and shield</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/staff.jpg" alt="Staff held in the right hand"><br><sub>Staff held in the right hand</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/bow-draw.jpg" alt="Drawing the bow with both hands"><br><sub>Drawing the bow with both hands</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/bow-hold.jpg" alt="Bow held in the left hand"><br><sub>Bow held in the left hand</sub></td>
  </tr>
</table>

### Magic and interaction

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/fire-spell.jpg" alt="Fire spell in the right hand"><br><sub>Fire spell in the right hand</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/ice-spell.jpg" alt="Ice spell being cast"><br><sub>Ice spell being cast</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/frost-hands.jpg" alt="Frost magic on both hands"><br><sub>Frost magic on both hands</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/lightning-trap.jpg" alt="Lightning trap placed where the hand aims"><br><sub>Lightning trap placed where the hand aims</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/telekinesis.jpg" alt="Telekinesis aimed with the right hand"><br><sub>Telekinesis aimed with the right hand</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/object-label.jpg" alt="Object name and button icon to pick it up"><br><sub>Object name and button icon to pick it up</sub></td>
  </tr>
</table>

---

## 🧭 Mod interface

Elements drawn by the mod (rendered outside the game, with example values). The in-game text is in French.

### HUD

<table>
  <tr>
    <td align="center" width="50%"><img src="images/hud/bow-lens.png" alt="Bow aiming lens: graduated scope reticle, zoom with the right stick"><br><sub>Bow aiming lens: graduated scope reticle, zoom with the right stick</sub></td>
    <td align="center" width="50%"><img src="images/hud/health-mana-ring.png" alt="Health / mana ring"><br><sub>Health / mana ring</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td align="center" width="33%"><img src="images/hud/ring-charge.png" alt="Sword charge" width="240"><br><sub>Sword charge</sub></td>
    <td align="center" width="33%"><img src="images/hud/ring-charge-ready.png" alt="Charge ready" width="240"><br><sub>Charge ready</sub></td>
    <td align="center" width="33%"><img src="images/hud/ring-parry.png" alt="Parry" width="240"><br><sub>Parry</sub></td>
  </tr>
</table>

<p align="center"><img src="images/hud/stealth-gauge.png" alt="Stealth gauge (exposed, half hidden, well hidden) — shown while crouching, not yet tested in the headset" width="540"><br><sub>Stealth gauge (exposed, half hidden, well hidden) — shown while crouching, not yet tested in the headset</sub></p>

<p align="center"><img src="images/hud/stamina-adrenaline.png" alt="Stamina and adrenaline bars (&quot;Coup prêt&quot; = adrenaline full) — shown only when useful, not yet tested in the headset" width="360"><br><sub>Stamina and adrenaline bars ("Coup prêt" = adrenaline full) — shown only when useful, not yet tested in the headset</sub></p>

### On-screen controls and wheel

<table>
  <tr>
    <td align="center" colspan="2"><img src="images/hud/on-screen-help.png" alt="On-screen help: the controls for the weapon in hand"><br><sub>On-screen help at the bottom right (sword on the left, bow on the right), can be turned off in the VR panel</sub></td>
  </tr>
  <tr>
    <td align="center" width="40%"><img src="images/hud/belt-wheel.png" alt="Selection wheel with the original item images"><br><sub>Selection wheel with the original item images</sub></td>
    <td align="center" width="60%"><img src="images/hud/controller-icons.png" alt="Controller icons"><br><sub>Controller icons</sub></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/hud/inventory-grid.png" alt="Redrawn inventory and character sheet (mod rendering over a frame captured in game)"><br><sub>Redrawn inventory and character sheet (mod rendering over a frame captured in game)</sub></td>
  </tr>
</table>

### Body calibration

<table>
  <tr>
    <td align="center" width="33%"><img src="images/interface/calibration-loading.png" alt="Loading"><br><sub>Loading</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-posture.png" alt="Standing or seated"><br><sub>Standing or seated</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-pose.png" alt="Arms out"><br><sub>Arms out</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="images/interface/calibration-measure.png" alt="Measuring"><br><sub>Measuring</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-done.png" alt="Result"><br><sub>Result</sub></td>
  </tr>
</table>

### VR settings panel

Seven categories in a side menu, fine settings in sub-pages, a help line for the pointed setting, live frame rate and resolution, graphics presets, and a blue dot on changed values. Rendered outside the game with example values; not yet tested in the headset.

<table>
  <tr>
    <td align="center" width="33%"><img src="images/interface/menu-news.png" alt="News"><br><sub>News</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-graphics.png" alt="Graphics"><br><sub>Graphics</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-interface.png" alt="Interface"><br><sub>Interface</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="images/interface/menu-combat.png" alt="Combat"><br><sub>Combat</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-comfort.png" alt="Comfort"><br><sub>Comfort</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-character.png" alt="Character"><br><sub>Character</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="images/interface/menu-help.png" alt="Help"><br><sub>Help</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-weapons.png" alt="Held weapon"><br><sub>Held weapon</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-controls.png" alt="Controls"><br><sub>Controls</sub></td>
  </tr>
</table>

### Latest changes

- New VR settings panel: side menu with its own icons, game-like categories, sub-pages, help line, graphics presets (not yet tested in the headset)
- Parry with the left grip or left trigger, with the game's own parry animation; the right trigger still attacks when gestures are on (not yet tested in the headset)
- Cinematics shown on a flat screen; quest messages visible in VR
- Bow nocking uses the game's own animation: the hand follows the arrow from the quiver to the string, chained shots included (the tension gauge is gone)
- On-screen help at the bottom right: the controls for the weapon in hand, with controller icons (can be turned off)
- Stutter-free selection wheel, with the original item images read from your own game installation
- More readable inventory: cells redrawn with the original item images on a dark backing (can be turned off)
- Grip icons on objects you can pick up; redrawn calibration silhouette
- DXVK included and installed automatically for a better frame rate
- Much better frame rate outdoors: the game's uncached console-variable lookup is now cached (42 to 55-58 frame pairs/s at one test spot)
- "Simple water" option (no reflections), on by default, on the Graphics page
- Hold X to record an animated GIF of the headset view (saved in the mod's `clips` folder)
- Fixes: bow turning at full draw or after using the lens
- In-game performance measurement (Graphics page)
- Aiming lens by touching the left trigger with the bow drawn
- Walk: double-click the left stick (toggle)
- "Default" button next to "Reset to 0"
- The game's weapon and spell draw animations are kept
- Fixes: trembling weapons, hands stuck after the long sword, body too far forward with a spell

---

## 📊 Progress to version 1.0

```
█████████████████████████░░░  ~90 %
```

| Area | State |
| :--- | :---: |
| Direct3D 9 → OpenXR bridge, stereo rendering, field of view | ✅ Done |
| 6DoF head tracking | ✅ Done |
| HUD and menus on a floating 3D plane | ✅ Done |
| Controllers: movement, aiming, interaction | ✅ Done |
| Bow (hand-drawn string) | ✅ Done |
| Sword gestures (strikes, heavy attack, parry, wrist gauge) | ✅ Done |
| Shield (held in the left hand, raise it to parry) | ✅ Done |
| Dual daggers (both hands strike) | ✅ Done |
| Player body and arms (IK, height / arm-length calibration) | ✅ Done |
| Spellcasting with the hands (aim, traps, telekinesis) | ✅ Done |
| Heavy attack with the game's full animation | ✅ Done |
| Controller stabilisation and weapon weight | ✅ Done |
| In-VR settings menu | ✅ Done |
| Kicks | ✅ Kept as is |
| Comfort options: smooth / snap turning, vignette, camera head bobbing on/off | ✅ Done |
| Performance pass | ✅ Done (80 Hz almost held on Quest 3) |
| Polish and fine-tuning (body, arms, weapon placement) | 🟨 In progress |
| Remaining bugs (shoulders in some poses, crash when quitting the game) | 🟨 In progress |
| Installer / packaged release | ⬜ Planned |

---

## ✨ Key Features

- **🥽 Real stereo 3D:** the game's Direct3D 9 frames are bridged to OpenXR (asynchronous read-back into Direct3D 11, then FSR upscaling), with a proper field of view per eye. About 78 stereo pairs per second on a Quest 3 / RTX 4070 setup.
- **🧭 6DoF tracking:** head position and orientation drive the camera in real time, with room-scale movement.
- **🖥️ HUD on your wrists and in space:** health and mana gauges on the left hand, a charge / parry gauge on the right hand while a melee weapon is held, plus menus and the inventory on floating 3D planes.
- **🕹️ Motion controllers:** movement, aiming and interaction with Meta Quest and other OpenXR controllers.
- **⚔️ Physical melee:** hold the right grip and swing to strike (the direction follows the gesture, no false positives without the grip); grip + trigger charges a heavy attack; a blade held across the body parries. The buttons always work too: right trigger attacks, left grip or left trigger parries (and gestures can be turned off). Haptic feedback on charge and parry. A charged attack plays the game's own full animation (arms, hands and weapon).
- **🛡️ Shield and daggers:** the shield follows your left hand and raising it parries (health and mana gauges move in front of your fist); with dual daggers, each hand strikes.
- **🏹 Bow drawing:** the string follows your hand, with its own tension and hand-pose settings, the game's nocking animation, tension vibrations and a haptic click at full draw.
- **🔥 Spells:** spells leave from your right hand and go where you point it; telekinesis picks objects with the grip and the left trigger puts them down.
- **⚖️ Weight and steadiness:** controller jitter is filtered and each weapon type has its own adjustable inertia.
- **🌀 Comfort:** smooth or snap turning, vignette, and camera head bobbing off by default.
- **✋ Finger poses:** grip closes the hand, trigger drives the index finger.
- **🧍 Player body:** the player model is posed with 2-bone IK from your head and hands, with height and arm-length calibration.
- **🎚️ In-VR settings panel:** adjust the mod live and save the values to an `.ini`.
- **📝 Diagnostics:** every run writes `dark_messiah_vr.log` in the mod folder.

---

## 📋 Requirements

| Requirement | Details |
| :--- | :--- |
| **OS** | Windows 10 / 11 |
| **Game** | [Dark Messiah of Might and Magic – Single Player](https://store.steampowered.com/app/2100/) on Steam (the 32-bit `mm.exe` version) |
| **Headset** | Any OpenXR headset. Developed and tested with a **Meta Quest 3** (SteamVR / Virtual Desktop) |
| **OpenXR runtime** | **SteamVR** (set as the active OpenXR runtime), or the Meta / Oculus runtime |
| **Mod launcher** | [wiltOS Dark Messiah Mod Launcher](https://www.moddb.com/games/dark-messiah-of-might-magic/downloads) |
| **Mod framework** | [DarkMessiah-AdvancedSDK-Mod-Files](https://github.com/KingDavidW/DarkMessiah-AdvancedSDK-Mod-Files) (must be loaded first) |
| **HD textures** *(optional)* | [Dark Messiah Enhanced (DME)](https://www.nexusmods.com/darkmessiahofmightandmagic/mods/60) |

---

## 🚀 Installation (step by step)

> A packaged release is coming soon. Until then, build the mod yourself (see [Build from Source](#️-build-from-source)): the build deploys the files for you. The steps below describe the final layout.

### 1. Install the wiltOS Mod Launcher

1. Download the launcher from the [ModDB downloads page](https://www.moddb.com/games/dark-messiah-of-might-magic/downloads).
2. Open your game folder (Steam → right-click the game → *Manage* → *Browse local files*).
3. **Back up `mm.exe`**, then extract the launcher archive into the game folder and **overwrite** the files when asked.
4. Start the game from Steam once. If nothing happens, run `mm.exe` directly from the game folder and choose *Launch with Mods*: the game may close, which is normal (it applies the patch). Steam will work normally afterwards.

### 2. Install the Advanced SDK

1. Download [DarkMessiah-AdvancedSDK-Mod-Files](https://github.com/KingDavidW/DarkMessiah-AdvancedSDK-Mod-Files) (*Code → Download ZIP*).
2. In the game folder, create `_mods\advanced_sdk` and extract the archive content into it.

### 3. Install Dark Messiah VR

1. Create the folder `_mods\dark_messiah_vr` in the game folder.
2. Copy into it:
   - `info.json`
   - `bin\dark_messiah_vr.dll` (in a `bin` sub-folder)
   - `DarkMessiahVR.exe` *(optional one-click launcher)*
   - the `dxvk` folder (from `deps\dxvk`)

Expected layout:

```
Dark Messiah Might and Magic Single Player\
├── mm.exe
└── _mods\
    ├── advanced_sdk\            ← Advanced SDK (first in the mod list)
    └── dark_messiah_vr\
        ├── info.json
        ├── DarkMessiahVR.exe    ← optional launcher
        ├── dxvk\
        │   ├── d3d9.dll
        │   └── LICENSE
        └── bin\
            └── dark_messiah_vr.dll
```

### 4. Optional: HD textures (Dark Messiah Enhanced)

The HD texture pack is **not** included in this project and is **not required**. If you want it, download it from the [DME page on Nexus Mods](https://www.nexusmods.com/darkmessiahofmightandmagic/mods/60) and follow the instructions given there. The pack is made of several files; on the DME page, take them all:

- `DME - Part 1`
- `DME - Part 2`
- `Update to 2.0`
- `Spells and etc.`

> Make a backup of your game (or at least the `mm` folder) first. The pack weighs several gigabytes.

### DXVK (included, better frame rate)

[DXVK](https://github.com/doitsujin/dxvk) 3.2.1 (zlib license) translates the game's DirectX 9 calls to Vulkan. It comes with the mod and there is **nothing to do**: the mod copies it next to `mm.exe` on the first launch, and it is used from the next one. The game is limited by the processor, so it helps a lot: at one outdoor test spot it went from 59-62 to **72** frame pairs per second (RTX 4070, Ryzen 7 5800X3D; results will vary).

- If the game fails to show a picture with it, the mod turns it off by itself: just launch again.
- To turn it off yourself, set `DXVK=0` under `[Render]` in `dark_messiah_vr.ini` (takes effect on the second launch).
- Another `d3d9.dll` already in the game folder (another mod) is never overwritten.
- When uninstalling the mod, also delete `d3d9.dll` next to `mm.exe`.

### 5. Launch the game in VR

1. Start your VR runtime and put the headset on (SteamVR running, or Meta Link / Virtual Desktop connected).
2. Start the game with the wiltOS launcher (via Steam or `mm.exe`) and choose **Launch with Mods**.
3. In the mod list, make sure **Advanced SDK is first**, then **Dark Messiah VR** below it, both enabled.
4. Click **Launch with Mods**. The game appears in the headset.

With the optional `DarkMessiahVR.exe`, steps 2 to 4 are done in one click (it asks for administrator rights once, to create a scheduled task, then starts the game and presses *Launch with Mods* for you).

### 6. First start

- Stand up, face forward and follow the **arm calibration** shown in the headset (T-pose, both triggers). It sets your height and arm length.
- Open the **VR settings** panel with a click of the left stick. Settings are saved to `_mods\dark_messiah_vr\dark_messiah_vr.ini`.
- If something goes wrong, send `_mods\dark_messiah_vr\dark_messiah_vr.log` with your report.

### Troubleshooting

| Problem | What to try |
| :--- | :--- |
| The game does not start from Steam | Run `mm.exe` directly once and choose *Launch with Mods* (see step 1). |
| Nothing happens in the headset | Make sure the runtime is the active OpenXR runtime (SteamVR → Settings → OpenXR → *Set SteamVR as OpenXR runtime*) and that it was running **before** the game. |
| The mod does not load | Check the mod order: **Advanced SDK first**. Check that `bin\dark_messiah_vr.dll` exists. |
| Rebuilding fails to copy the DLL | `mm.exe` is still running and locks the DLL: close the game. |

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
| `src/bridge.cpp` | D3D9 → D3D11 bridge (read-back, FXAA) |
| `src/xr.cpp` | OpenXR session, swapchains, poses |
| `src/view.cpp` | Camera, body model, arm IK |
| `src/input.cpp` | Controllers, bow, melee gestures |
| src/ui.cpp | In-VR settings panel |
| src/texpack.cpp | Optional HD texture pack installer |
| `src/launcher/` | One-click launcher |

---

## ⏱️ Development time (approximate)

| Activity | Time |
| :--- | :---: |
| Vibecoding with AI (Claude Code): code, reverse engineering, builds | ~10 h |
| Headset testing, feedback and tuning | ~25 h |
| **Total** | **~35 h** |

*From 6 to 13 December 2026. Rough estimate based on the timestamps of the development sessions.*

---

## 👤 Author

Developed by **Jessy JONKISZ**  
- GitHub: [@Jessy-JNKZ](https://github.com/Jessy-JNKZ)  
- X (Twitter): [@JNKZJessy](https://x.com/JNKZJessy)

---

*Dark Messiah of Might and Magic is a property of Ubisoft / Arkane Studios. This is an unofficial fan modification and contains no game assets.*

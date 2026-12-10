<div align="center">

<img src="images/logo.png" alt="Logo Dark Messiah VR" width="130" />

# Dark Messiah VR

**Mod de réalité virtuelle complète pour Dark Messiah of Might & Magic : suivi 6DoF de la tête et des mains, combat physique au corps à corps, tir à l'arc et sorts immersifs.**

[![Statut](https://img.shields.io/badge/Statut-En%20d%C3%A9veloppement-FF8C00?style=for-the-badge&labelColor=11151C)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![Progression](https://img.shields.io/badge/Progression%20vers%201.0-60%25-C8102E?style=for-the-badge&labelColor=11151C)](#-progression-vers-la-version-10)
[![Plateforme](https://img.shields.io/badge/Plateforme-Windows%20(x86)-29B6F6?style=for-the-badge&labelColor=11151C&logo=windows&logoColor=white)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![OpenXR](https://img.shields.io/badge/OpenXR-1.0-00FF38?style=for-the-badge&labelColor=11151C)](https://www.khronos.org/openxr/)
[![Licence](https://img.shields.io/github/license/Jessy-JNKZ/Dark-Messiah-VR?style=for-the-badge&color=A820FF&labelColor=11151C&label=Licence)](LICENSE)

[🇬🇧 English](README.md) • 🇫🇷 **Français**

</div>

---

> ⚠️ **Projet en cours de développement.** Le mod est jouable mais pas terminé : il reste des défauts, surtout sur le corps et les bras du joueur quand une arme est équipée. Voir la barre de progression ci-dessous.

---

## 📊 Progression vers la version 1.0

```
█████████████████░░░░░░░░░░░  ~60 %
```

| Domaine | État |
| :--- | :---: |
| Pont Direct3D 9 → OpenXR, rendu stéréo, champ de vision | ✅ Terminé |
| Suivi de tête 6DoF | ✅ Terminé |
| HUD et menus sur un plan 3D flottant | ✅ Terminé |
| Manettes : déplacement, visée, interaction | ✅ Terminé |
| Arc (corde tirée à la main) et gestes d'épée | 🟨 Fonctionnel, en affinage |
| Corps et bras du joueur (IK, calibrage taille / longueur des bras) | 🟨 En cours |
| Sorts lancés avec les mains | 🟨 En cours |
| Menu de réglages en VR | 🟨 En cours |
| Combat physique : finitions (coups de pied, parade, retours de coups) | ⬜ Prévu |
| Options de confort (rotation, vignette, variantes de déplacement) | ⬜ Prévu |
| Optimisation et tests sur d'autres casques | ⬜ Prévu |
| Installeur / version packagée | ⬜ Prévu |

---

## ✨ Fonctionnalités principales

- **🥽 Vraie 3D stéréo :** les images Direct3D 9 du jeu sont transmises à OpenXR (via une surface partagée vers Direct3D 11), avec un champ de vision propre à chaque œil.
- **🧭 Suivi 6DoF :** la position et l'orientation de la tête pilotent la caméra en temps réel, avec déplacement à l'échelle de la pièce.
- **🖥️ HUD au poignet et dans l'espace :** jauges de vie et de mana, menus et inventaire sont extraits de l'écran 2D et posés sur des plans 3D.
- **🕹️ Manettes de mouvement :** déplacement, visée et interaction avec les manettes Meta Quest et autres manettes OpenXR.
- **⚔️ Corps à corps physique :** l'épée suit le mouvement de votre bras ; la rotation de l'arme dans la main est réglable.
- **🏹 Tir à l'arc :** la corde suit votre main, avec ses propres réglages de tension et de pose des mains.
- **✋ Poses des doigts :** la prise ferme la main, la gâchette commande l'index.
- **🧍 Corps du joueur :** le modèle du joueur est posé par IK à deux segments depuis la tête et les mains, avec calibrage de la taille et de la longueur des bras.
- **🎚️ Panneau de réglages en VR :** réglez le mod en direct, les valeurs sont enregistrées dans un `.ini`.
- **📝 Diagnostics :** chaque lancement écrit `dark_messiah_vr.log` dans le dossier du mod.

---

## 📋 Prérequis

- Windows 10 / 11
- **Dark Messiah of Might and Magic – Single Player** (Steam)
- **[wiltOS Mod Launcher](https://www.moddb.com/)** et le mod **DarkMessiah-AdvancedSDK**, chargé en premier
- Un runtime OpenXR (SteamVR, Meta/Oculus, Virtual Desktop…) et un casque. Développé et testé avec un **Meta Quest 3**.

---

## 🚀 Installation

1. Compilez le mod (voir ci-dessous) ou prenez une release quand elle sera publiée.
2. Copiez le résultat dans `Dark Messiah Might and Magic Single Player\_mods\dark_messiah_vr` :
   - `bin\dark_messiah_vr.dll`
   - `info.json`
   - éventuellement `DarkMessiahVR.exe`, le lanceur en un clic
3. Lancez le jeu avec le **wiltOS Mod Launcher**, mod activé, casque connecté.

> L'étape de compilation ci-dessous fait cette copie pour vous.

---

## 🛠️ Compiler depuis les sources

Prérequis : **Visual Studio / Build Tools** avec la chaîne C++ x86 et CMake. Le mod **doit** être compilé en **Win32 (x86, 32 bits)**, car le jeu est un exécutable 32 bits.

```powershell
.\build.ps1 -GameDir "D:\SteamLibrary\steamapps\common\Dark Messiah Might and Magic Single Player"
```

Le script configure CMake avec Ninja sous `vcvars32`, compile, puis déploie dans `<jeu>\_mods\dark_messiah_vr`. Fermez le jeu avant de compiler : la DLL est verrouillée tant que `mm.exe` tourne, et l'étape de déploiement vous prévient.

Les dépendances sont incluses dans `deps/` : [MinHook](https://github.com/TsudaKageyu/minhook) et le [SDK OpenXR](https://github.com/KhronosGroup/OpenXR-SDK), chacun sous sa propre licence.

---

## 🗂️ Structure du projet

| Chemin | Contenu |
| :--- | :--- |
| `src/dllmain.cpp` | Hooks Direct3D 9 et point d'entrée du mod |
| `src/bridge.cpp` | Pont D3D9Ex → D3D11 |
| `src/xr.cpp` | Session OpenXR, swapchains, poses |
| `src/view.cpp` | Caméra, modèle du corps, IK des bras |
| `src/input.cpp` | Manettes, arc, épée, gestes |
| `src/ui.cpp` | Panneau de réglages en VR |
| `src/launcher/` | Lanceur en un clic |

---

## 👤 Auteur

Développé par **Jessy JONKISZ**  
- GitHub : [@Jessy-JNKZ](https://github.com/Jessy-JNKZ)  
- X (Twitter) : [@JNKZJessy](https://x.com/JNKZJessy)

---

*Dark Messiah of Might and Magic est la propriété d'Ubisoft / Arkane Studios. Ceci est une modification non officielle réalisée par un fan et ne contient aucune ressource du jeu.*

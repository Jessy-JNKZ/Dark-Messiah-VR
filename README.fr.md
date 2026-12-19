<div align="center">

<img src="images/logo.png" alt="Logo Dark Messiah VR" width="130" />

# Dark Messiah VR

**Mod de réalité virtuelle complète pour Dark Messiah of Might & Magic : suivi 6DoF de la tête et des mains, combat physique au corps à corps, tir à l'arc et sorts immersifs.**

[![Statut](https://img.shields.io/badge/Statut-En%20d%C3%A9veloppement-FF8C00?style=for-the-badge&labelColor=11151C)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![Progression](https://img.shields.io/badge/Progression%20vers%201.0-90%25-C8102E?style=for-the-badge&labelColor=11151C)](#-progression-vers-la-version-10)
[![Plateforme](https://img.shields.io/badge/Plateforme-Windows%20(x86)-29B6F6?style=for-the-badge&labelColor=11151C&logo=windows&logoColor=white)](https://github.com/Jessy-JNKZ/Dark-Messiah-VR)
[![OpenXR](https://img.shields.io/badge/OpenXR-1.0-00FF38?style=for-the-badge&labelColor=11151C)](https://www.khronos.org/openxr/)
[![Licence](https://img.shields.io/github/license/Jessy-JNKZ/Dark-Messiah-VR?style=for-the-badge&color=A820FF&labelColor=11151C&label=Licence)](LICENSE)

[🇬🇧 English](README.md) • 🇫🇷 **Français**

</div>

---

> ⚠️ **Projet en cours de développement.** Le mod est jouable mais pas terminé : il reste des défauts, surtout du peaufinage sur le corps, les bras et le placement des armes. Voir la barre de progression ci-dessous.

---

## 📸 Aperçu

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/hud-inventory.jpg" alt="HUD, inventaire et compétences sur des panneaux 3D flottants"><br><sub>HUD, inventaire et compétences sur des panneaux 3D flottants</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/wrist-gauges.jpg" alt="Jauges de vie et de mana sur le dos de la main gauche"><br><sub>Jauges de vie et de mana sur le dos de la main gauche</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/belt-wheel.jpg" alt="Roue de sélection de la barre d'objets, choisie avec la main droite"><br><sub>Roue de sélection de la barre d'objets, choisie avec la main droite</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/sword.jpg" alt="Épée tenue dans la main droite, main gauche libre et animée"><br><sub>Épée tenue dans la main droite, main gauche libre et animée</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/bow.jpg" alt="Arc tendu : la flèche et la corde suivent les deux mains"><br><sub>Arc tendu : la flèche et la corde suivent les deux mains</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/interaction.jpg" alt="Indication d'interaction sur les objets du monde (Grip pour utiliser)"><br><sub>Indication d'interaction sur les objets du monde (Grip pour utiliser)</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/grab.jpg" alt="Saisir et pointer le monde avec des doigts animés"><br><sub>Saisir et pointer le monde avec des doigts animés</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/chain.jpg" alt="Main qui tient une chaîne, dans le donjon"><br><sub>Main qui tient une chaîne, dans le donjon</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/sword-gauge.jpg" alt="Jauge de charge et de parade sur le dos de la main droite"><br><sub>Jauge de charge / parade sur le dos de la main droite</sub></td>
    <td align="center" width="50%"><img src="images/hud/on-screen-help.png" alt="Aide à l'écran : les commandes de l'arme tenue"><br><sub>Aide à l'écran : les commandes de l'arme tenue</sub></td>
  </tr>
</table>

### En mouvement

<table>
  <tr>
    <td align="center"><img src="images/clips/wheel-daggers.webp" width="400" alt="Choisir les dagues à la roue"><br><sub>Choisir les dagues à la roue</sub></td>
    <td align="center"><img src="images/clips/daggers.webp" width="400" alt="Les dagues suivent les deux mains"><br><sub>Les dagues suivent les deux mains</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="images/clips/sword-shield.webp" width="400" alt="Épée et bouclier"><br><sub>Épée et bouclier</sub></td>
    <td align="center"><img src="images/clips/hammer.webp" width="400" alt="Le marteau en main"><br><sub>Le marteau en main</sub></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/clips/two-hands.webp" width="400" alt="Changement d'arme et jeu à deux mains"><br><sub>Changement d'arme et jeu à deux mains</sub></td>
  </tr>
</table>

### Armes

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/dual-swords.jpg" alt="Deux lames, une dans chaque main, vie et mana au poignet"><br><sub>Deux lames, une dans chaque main, vie et mana au poignet</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/greatsword-gauge.jpg" alt="Grande épée avec sa jauge de charge / parade"><br><sub>Grande épée avec sa jauge de charge / parade</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/shield-sword.jpg" alt="Épée et bouclier"><br><sub>Épée et bouclier</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/staff.jpg" alt="Bâton tenu dans la main droite"><br><sub>Bâton tenu dans la main droite</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/bow-draw.jpg" alt="Tirer à l'arc à deux mains"><br><sub>Tirer à l'arc à deux mains</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/bow-hold.jpg" alt="Arc tenu en main gauche"><br><sub>Arc tenu en main gauche</sub></td>
  </tr>
</table>

### Magie et interactions

<table>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/fire-spell.jpg" alt="Sort de feu dans la main droite"><br><sub>Sort de feu dans la main droite</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/ice-spell.jpg" alt="Sort de glace en cours de lancement"><br><sub>Sort de glace en cours de lancement</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/frost-hands.jpg" alt="Magie de givre sur les deux mains"><br><sub>Magie de givre sur les deux mains</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/lightning-trap.jpg" alt="Piège de foudre posé là où la main vise"><br><sub>Piège de foudre posé là où la main vise</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/screenshots/telekinesis.jpg" alt="Télékinésie visée avec la main droite"><br><sub>Télékinésie visée avec la main droite</sub></td>
    <td align="center" width="50%"><img src="images/screenshots/object-label.jpg" alt="Nom de l'objet et icône de la touche pour le ramasser"><br><sub>Nom de l'objet et icône de la touche pour le ramasser</sub></td>
  </tr>
</table>

---

## 🧭 Interface du mod

Éléments dessinés par le mod (rendus hors du jeu, avec des valeurs d'exemple).

### HUD

<table>
  <tr>
    <td align="center" width="50%"><img src="images/hud/bow-lens.png" alt="Loupe de visée de l'arc : réticule gradué, zoom au stick droit"><br><sub>Loupe de visée de l'arc : réticule gradué, zoom au stick droit</sub></td>
    <td align="center" width="50%"><img src="images/hud/health-mana-ring.png" alt="Anneau PV / mana"><br><sub>Anneau PV / mana</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td align="center" width="33%"><img src="images/hud/ring-charge.png" alt="Charge de l'épée" width="240"><br><sub>Charge de l'épée</sub></td>
    <td align="center" width="33%"><img src="images/hud/ring-charge-ready.png" alt="Charge prête" width="240"><br><sub>Charge prête</sub></td>
    <td align="center" width="33%"><img src="images/hud/ring-parry.png" alt="Parade" width="240"><br><sub>Parade</sub></td>
  </tr>
</table>

<p align="center"><img src="images/hud/stealth-gauge.png" alt="Jauge de furtivité (à découvert, à moitié caché, bien caché) — affichée accroupi, pas encore testée au casque" width="540"><br><sub>Jauge de furtivité (à découvert, à moitié caché, bien caché) — affichée accroupi, pas encore testée au casque</sub></p>

<p align="center"><img src="images/hud/stamina-adrenaline.png" alt="Barres d'endurance et d'adrénaline (« Coup prêt » : adrénaline pleine) — affichées seulement quand elles servent, pas encore testées au casque" width="360"><br><sub>Barres d'endurance et d'adrénaline (« Coup prêt » : adrénaline pleine) — affichées seulement quand elles servent, pas encore testées au casque</sub></p>

### Commandes à l'écran et roue

<table>
  <tr>
    <td align="center" colspan="2"><img src="images/hud/on-screen-help.png" alt="Aide à l'écran : les commandes de l'arme tenue"><br><sub>Aide à l'écran en bas à droite (épée à gauche, arc à droite), désactivable dans le panneau VR</sub></td>
  </tr>
  <tr>
    <td align="center" width="40%"><img src="images/hud/belt-wheel.png" alt="Roue de sélection avec les images d'origine des objets"><br><sub>Roue de sélection avec les images d'origine des objets</sub></td>
    <td align="center" width="60%"><img src="images/hud/controller-icons.png" alt="Icônes des commandes"><br><sub>Icônes des commandes</sub></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/hud/inventory-grid.png" alt="Inventaire et fiche du personnage redessinés (rendu du mod sur une image relevée en jeu)"><br><sub>Inventaire et fiche du personnage redessinés (rendu du mod sur une image relevée en jeu)</sub></td>
  </tr>
</table>

### Calibrage du corps

<table>
  <tr>
    <td align="center" width="33%"><img src="images/interface/calibration-loading.png" alt="Chargement"><br><sub>Chargement</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-posture.png" alt="Debout ou assis"><br><sub>Debout ou assis</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-pose.png" alt="Bras en croix"><br><sub>Bras en croix</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="images/interface/calibration-measure.png" alt="Mesure"><br><sub>Mesure</sub></td>
    <td align="center" width="33%"><img src="images/interface/calibration-done.png" alt="Résultat"><br><sub>Résultat</sub></td>
  </tr>
</table>

### Panneau de réglages VR

<table>
  <tr>
    <td align="center" width="33%"><img src="images/interface/menu-news.png" alt="Annonces"><br><sub>Annonces</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-display.png" alt="Affichage"><br><sub>Affichage</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-hands.png" alt="Mains"><br><sub>Mains</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="images/interface/menu-weapons.png" alt="Armes"><br><sub>Armes</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-spells.png" alt="Sorts"><br><sub>Sorts</sub></td>
    <td align="center" width="33%"><img src="images/interface/menu-controls.png" alt="Commandes"><br><sub>Commandes</sub></td>
  </tr>
</table>

### Dernières nouveautés

- Encochage à l'arc avec l'animation du jeu : la main suit la flèche du carquois à la corde, tirs en rafale compris (la jauge de tension est retirée)
- Aide à l'écran en bas à droite : les commandes de l'arme tenue, avec des icônes de manette (désactivable)
- Roue de sélection sans à-coups, avec les images d'origine des objets lues dans votre installation du jeu
- Inventaire plus lisible : cases redessinées avec les images d'origine des objets, sur fond sombre (désactivable)
- Icônes de grip sur les objets que l'on peut saisir ; silhouette du calibrage redessinée
- DXVK inclus et installé automatiquement pour plus d'images par seconde
- Bien plus d'images en extérieur : une recherche de commande répétée par le jeu est désormais mémorisée (de 42 à 55-58 paires d'images/s à un endroit testé)
- Option « Eau simple » (sans reflets), activée par défaut, onglet Affichage
- Maintenir X pour filmer un GIF animé de la vue du casque (dossier `clips` du mod)
- Corrections : arc qui pivote à tension maximale ou après la loupe
- Mesure des performances en jeu (onglet Sorts, réglages avancés)
- Loupe en touchant la gâchette gauche, arc bandé
- Marche : double clic sur le stick gauche (bascule)
- Bouton « Par défaut » à côté de « Remettre à 0 »
- Animations de sortie d'arme et de sort du jeu conservées
- Corrections : armes qui tremblent, mains figées après l'épée longue, corps trop en avant avec un sort

---

## 📊 Progression vers la version 1.0

```
█████████████████████████░░░  ~90 %
```

| Domaine | État |
| :--- | :---: |
| Pont Direct3D 9 → OpenXR, rendu stéréo, champ de vision | ✅ Terminé |
| Suivi de tête 6DoF | ✅ Terminé |
| HUD et menus sur un plan 3D flottant | ✅ Terminé |
| Manettes : déplacement, visée, interaction | ✅ Terminé |
| Arc (corde tirée à la main) | ✅ Terminé |
| Gestes d'épée (coups, attaque lourde, parade, jauge au poignet) | ✅ Terminé |
| Bouclier (tenu en main gauche, à lever pour parer) | ✅ Terminé |
| Dagues (les deux mains frappent) | ✅ Terminé |
| Corps et bras du joueur (IK, calibrage taille / longueur des bras) | ✅ Terminé |
| Sorts lancés avec les mains (visée, pièges, télékinésie) | ✅ Terminé |
| Attaque lourde avec l'animation complète du jeu | ✅ Terminé |
| Stabilisation des manettes et poids des armes | ✅ Terminé |
| Menu de réglages en VR | ✅ Terminé |
| Coups de pied | ✅ Conservés tels quels |
| Options de confort : rotation fluide / par crans, vignette, balancement de la caméra en marchant | ✅ Terminé |
| Optimisation | ✅ Terminé (80 Hz presque tenus sur Quest 3) |
| Peaufinage (corps, bras, placement des armes) | 🟨 En cours |
| Défauts restants (épaules dans certaines poses, plantage à la fermeture du jeu) | 🟨 En cours |
| Installeur / version packagée | ⬜ Prévu |

---

## ✨ Fonctionnalités principales

- **🥽 Vraie 3D stéréo :** les images Direct3D 9 du jeu sont transmises à OpenXR (relecture asynchrone vers Direct3D 11, puis mise à l'échelle FSR), avec un champ de vision propre à chaque œil. Environ 78 paires stéréo par seconde sur un Quest 3 / RTX 4070.
- **🧭 Suivi 6DoF :** la position et l'orientation de la tête pilotent la caméra en temps réel, avec déplacement à l'échelle de la pièce.
- **🖥️ HUD aux poignets et dans l'espace :** jauges de vie et de mana sur la main gauche, jauge de charge / parade sur la main droite quand une arme de mêlée est tenue, plus menus et inventaire sur des plans 3D flottants.
- **🕹️ Manettes de mouvement :** déplacement, visée et interaction avec les manettes Meta Quest et autres manettes OpenXR.
- **⚔️ Corps à corps physique :** gardez le grip droit enfoncé et balancez pour frapper (la direction suit le geste, aucun faux positif sans le grip) ; grip + gâchette charge une attaque lourde ; une lame tenue en travers pare. Retour haptique à la charge et à la parade. Une attaque chargée joue l'animation complète du jeu (bras, mains et arme).
- **🛡️ Bouclier et dagues :** le bouclier suit votre main gauche et se lève pour parer (les jauges de vie et de mana passent devant le poing) ; avec les deux dagues, chaque main frappe.
- **🏹 Tir à l'arc :** la corde suit votre main, avec ses propres réglages de tension et de pose des mains, l'animation d'encochage du jeu, des vibrations de tension et un déclic haptique à pleine tension.
- **🔥 Sorts :** les sorts partent de la main droite et vont là où vous la pointez ; la télékinésie saisit les objets avec le grip et la gâchette gauche les pose.
- **⚖️ Poids et stabilité :** le tremblement des manettes est filtré et chaque type d'arme a sa propre inertie, réglable.
- **🌀 Confort :** rotation fluide ou par crans, vignette, et balancement de la caméra en marchant coupé par défaut.
- **✋ Poses des doigts :** la prise ferme la main, la gâchette commande l'index.
- **🧍 Corps du joueur :** le modèle du joueur est posé par IK à deux segments depuis la tête et les mains, avec calibrage de la taille et de la longueur des bras.
- **🎚️ Panneau de réglages en VR :** réglez le mod en direct, les valeurs sont enregistrées dans un `.ini`.
- **📝 Diagnostics :** chaque lancement écrit `dark_messiah_vr.log` dans le dossier du mod.

---

## 📋 Prérequis

| Prérequis | Détails |
| :--- | :--- |
| **Système** | Windows 10 / 11 |
| **Jeu** | [Dark Messiah of Might and Magic – Single Player](https://store.steampowered.com/app/2100/) sur Steam (version 32 bits, `mm.exe`) |
| **Casque** | Tout casque OpenXR. Développé et testé avec un **Meta Quest 3** (SteamVR / Virtual Desktop) |
| **Runtime OpenXR** | **SteamVR** (défini comme runtime OpenXR actif), ou le runtime Meta / Oculus |
| **Lanceur de mods** | [wiltOS Dark Messiah Mod Launcher](https://www.moddb.com/games/dark-messiah-of-might-magic/downloads) |
| **Socle de mods** | [DarkMessiah-AdvancedSDK-Mod-Files](https://github.com/KingDavidW/DarkMessiah-AdvancedSDK-Mod-Files) (à charger en premier) |
| **Textures HD** *(optionnel)* | [Dark Messiah Enhanced (DME)](https://www.nexusmods.com/darkmessiahofmightandmagic/mods/60) |

---

## 🚀 Installation (pas à pas)

> Une version packagée arrive bientôt. D'ici là, compilez le mod vous-même (voir [Compiler depuis les sources](#️-compiler-depuis-les-sources)) : la compilation déploie les fichiers pour vous. Les étapes ci-dessous décrivent l'arborescence finale.

### 1. Installer le wiltOS Mod Launcher

1. Téléchargez le lanceur sur la [page de téléchargements ModDB](https://www.moddb.com/games/dark-messiah-of-might-magic/downloads).
2. Ouvrez le dossier du jeu (Steam → clic droit sur le jeu → *Gérer* → *Parcourir les fichiers locaux*).
3. **Sauvegardez `mm.exe`**, puis extrayez l'archive du lanceur dans le dossier du jeu et **écrasez** les fichiers quand c'est demandé.
4. Lancez le jeu depuis Steam une fois. Si rien ne se passe, lancez `mm.exe` directement depuis le dossier du jeu et choisissez *Launch with Mods* : le jeu peut se fermer, c'est normal (il applique le correctif). Steam fonctionnera ensuite normalement.

### 2. Installer l'Advanced SDK

1. Téléchargez [DarkMessiah-AdvancedSDK-Mod-Files](https://github.com/KingDavidW/DarkMessiah-AdvancedSDK-Mod-Files) (*Code → Download ZIP*).
2. Dans le dossier du jeu, créez `_mods\advanced_sdk` et extrayez-y le contenu de l'archive.

### 3. Installer Dark Messiah VR

1. Créez le dossier `_mods\dark_messiah_vr` dans le dossier du jeu.
2. Copiez-y :
   - `info.json`
   - `bin\dark_messiah_vr.dll` (dans un sous-dossier `bin`)
   - `DarkMessiahVR.exe` *(lanceur en un clic, optionnel)*
   - le dossier `dxvk` (depuis `deps\dxvk`)

Arborescence attendue :

```
Dark Messiah Might and Magic Single Player\
├── mm.exe
└── _mods\
    ├── advanced_sdk\            ← Advanced SDK (premier dans la liste des mods)
    └── dark_messiah_vr\
        ├── info.json
        ├── DarkMessiahVR.exe    ← lanceur optionnel
        ├── dxvk\
        │   ├── d3d9.dll
        │   └── LICENSE
        └── bin\
            └── dark_messiah_vr.dll
```

### 4. Optionnel : textures HD (Dark Messiah Enhanced)

Le pack de textures HD **n'est pas** inclus dans ce projet et **n'est pas nécessaire**. Si vous le souhaitez, téléchargez-le sur la [page DME de Nexus Mods](https://www.nexusmods.com/darkmessiahofmightandmagic/mods/60) et suivez les instructions qui y sont données. Le pack est composé de plusieurs fichiers ; sur la page DME, prenez-les tous :

- `DME - Part 1`
- `DME - Part 2`
- `Update to 2.0`
- `Spells and etc.`

> Faites d'abord une sauvegarde de votre jeu (au moins du dossier `mm`). Le pack pèse plusieurs gigaoctets.

### DXVK (inclus, plus d'images par seconde)

[DXVK](https://github.com/doitsujin/dxvk) 3.2.1 (licence zlib) traduit les appels DirectX 9 du jeu en Vulkan. Il est livré avec le mod et il n'y a **rien à faire** : le mod le copie à côté de `mm.exe` au premier lancement, et il sert à partir du suivant. Le jeu est limité par le processeur, donc le gain est net : à un endroit testé en extérieur, on est passé de 59-62 à **72** paires d'images par seconde (RTX 4070, Ryzen 7 5800X3D ; le résultat dépend de la machine).

- Si le jeu n'arrive pas à afficher d'image avec, le mod le désactive tout seul : relancez simplement.
- Pour le désactiver vous-même, mettez `DXVK=0` dans la section `[Render]` de `dark_messiah_vr.ini` (effet au deuxième lancement).
- Un autre `d3d9.dll` déjà présent dans le dossier du jeu (autre mod) n'est jamais écrasé.
- Si vous désinstallez le mod, supprimez aussi `d3d9.dll` à côté de `mm.exe`.

### 5. Lancer le jeu en VR

1. Démarrez votre runtime VR et mettez le casque (SteamVR lancé, ou Meta Link / Virtual Desktop connecté).
2. Lancez le jeu avec le lanceur wiltOS (via Steam ou `mm.exe`) et choisissez **Launch with Mods**.
3. Dans la liste des mods, vérifiez que **Advanced SDK est en premier**, puis **Dark Messiah VR** en dessous, les deux activés.
4. Cliquez sur **Launch with Mods**. Le jeu apparaît dans le casque.

Avec le `DarkMessiahVR.exe` optionnel, les étapes 2 à 4 se font en un clic (il demande une fois les droits administrateur pour créer une tâche planifiée, puis lance le jeu et appuie sur *Launch with Mods* à votre place).

### 6. Premier lancement

- Tenez-vous debout, face devant, et suivez le **calibrage des bras** affiché dans le casque (bras en croix, les deux gâchettes). Il règle votre taille et la longueur de vos bras.
- Ouvrez le panneau de **réglages VR** par un clic du stick gauche. Les réglages sont enregistrés dans `_mods\dark_messiah_vr\dark_messiah_vr.ini`.
- En cas de problème, joignez `_mods\dark_messiah_vr\dark_messiah_vr.log` à votre signalement.

### Dépannage

| Problème | À essayer |
| :--- | :--- |
| Le jeu ne démarre pas depuis Steam | Lancez `mm.exe` directement une fois et choisissez *Launch with Mods* (voir étape 1). |
| Rien ne s'affiche dans le casque | Vérifiez que le runtime est bien le runtime OpenXR actif (SteamVR → Paramètres → OpenXR → *Définir SteamVR comme runtime OpenXR*) et qu'il était lancé **avant** le jeu. |
| Le mod ne se charge pas | Vérifiez l'ordre des mods : **Advanced SDK en premier**. Vérifiez que `bin\dark_messiah_vr.dll` existe. |
| La recompilation n'arrive pas à copier la DLL | `mm.exe` tourne encore et verrouille la DLL : fermez le jeu. |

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
| `src/bridge.cpp` | Pont D3D9 → D3D11 (relecture, FXAA) |
| `src/xr.cpp` | Session OpenXR, swapchains, poses |
| `src/view.cpp` | Caméra, modèle du corps, IK des bras |
| `src/input.cpp` | Manettes, arc, gestes de mêlée |
| src/ui.cpp | Panneau de réglages en VR |
| src/texpack.cpp | Installeur optionnel du pack de textures HD |
| `src/launcher/` | Lanceur en un clic |

---

## ⏱️ Temps de développement (approximatif)

| Activité | Temps |
| :--- | :---: |
| Vibecoding avec une IA (Claude Code) : code, rétro-ingénierie, compilations | ~10 h |
| Tests au casque, retours et réglages | ~25 h |
| **Total** | **~35 h** |

*Du 6 au 13 décembre 2026. Estimation approximative d'après l'horodatage des sessions de développement.*

---

## 👤 Auteur

Développé par **Jessy JONKISZ**  
- GitHub : [@Jessy-JNKZ](https://github.com/Jessy-JNKZ)  
- X (Twitter) : [@JNKZJessy](https://x.com/JNKZJessy)

---

*Dark Messiah of Might and Magic est la propriété d'Ubisoft / Arkane Studios. Ceci est une modification non officielle réalisée par un fan et ne contient aucune ressource du jeu.*

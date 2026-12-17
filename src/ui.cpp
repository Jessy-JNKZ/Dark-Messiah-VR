// Panneau de reglages VR : lignes [-] valeur [+] / bascules, dessine avec GDI, applique en direct et ecrit le .ini.
#include "ui.h"
#include "log.h"
#include "view.h"
#include "bridge.h"
#include "xr.h"
#include "input.h"
#include "theme.h"
#include "texpack.h"
#include "logo.h"
#include <vector>
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace dmvr {
enum Id { HFOV, FXAA, FXSTR, FXTHR, FXSHARP, HUDDIST, HUDW, CURVED, PSCALE, HUDFIX, HUDBRI, HUDOPA, HUDGAME, HUDAIM, MENUDIST, MENUW, MENUFIX, SNAP, ROOM, ROOMDZ,
          HAND0, BOW0 = HAND0 + 12, NOCK = BOW0 + 6, HANDGAP, BOWPOS, WRIST0 = BOWPOS + 3, SWING0 = WRIST0 + 7, BOWFX0 = SWING0 + 7, FEEL0 = BOWFX0 + 3, FSR0 = FEEL0 + 4, DHAND0 = FSR0 + 5, FING0 = DHAND0 + 12, SWORD0 = FING0 + 3, SWORDP = SWORD0 + 3, ARM0 = SWORDP + 3, ADAPT = ARM0 + 1, SHOULD = ADAPT + 1, EYEOFF = SHOULD + 1, WBACK = EYEOFF + 1, SPELLB, HIDEARMS, COMF0, FILT0 = COMF0 + 5, FPS0 = FILT0 + 2, ARR0, GAU0 = ARR0 + 4, BLD0 = GAU0 + 7, WPN0 = BLD0 + 10, ADV = WPN0 + 24, SHPAR, SPL0, WGT0 = SPL0 + 6, HEADBOB = WGT0 + 6, FASTWATER, N_ROWS };   // HAND0 : 4 groupes (nues G, nues D, armees G, armees D) x roulis/tangage/lacet
struct Row { const char* label; bool toggle; float mn, mx, step; const wchar_t* sec; const wchar_t* key; float val; const char* fmt; };
static Row g_rows[N_ROWS] = {
  { "Champ de vision (deg)",     false,  90, 150, 5,   L"Stereo", L"HFov",         130, "%.0f" },
  { "Anticrenelage FXAA",        true,    0,   1, 1,   L"Render", L"FXAA",           0, "" },
  { "FXAA : force",              false,   0,   1, 0.1f,L"Render", L"FXAAStrength", 1.0f, "%.1f" },
  { "FXAA : seuil des bords",    false, 0.05f, 0.5f, 0.05f, L"Render", L"FXAAThreshold", 0.05f, "%.2f" },
  { "Nettete",                   false,   0,   1, 0.1f,L"Render", L"FXAASharpen",  1.0f, "%.1f" },
  { "HUD : distance (m)",        false, 0.8f,  3, 0.1f,L"Hud",    L"Distance",     1.4f, "%.1f" },
  { "HUD : largeur (m)",         false, 0.8f,  4, 0.1f,L"Hud",    L"Width",        1.3f, "%.1f" },
  { "HUD : incurve",             true,    0,   1, 1,   L"Hud",    L"Curved",         1, "" },
  { "HUD : zoom en pointage",    false, 0.8f,  3, 0.1f,L"Hud",    L"PointScale",   1.5f, "%.1f" },
  { "HUD : correction",          true,    0,   1, 1,   L"Hud",    L"ColorFix",       0, "" },
  { "HUD : luminosite",          false, 0.5f,  3, 0.1f,L"Hud",    L"Brightness",   0.7f, "%.1f" },
  { "HUD : opacite",             false, 0.5f,  3, 0.1f,L"Hud",    L"Opacity",      1.0f, "%.1f" },
  { "HUD du jeu (hors inventaire/menus)", true,   0,   1, 1,   L"Hud",    L"GameBars",       0, "" },
  { "HUD du jeu : reticule et cadre des objets", true, 0, 1, 1, L"Hud", L"GameAim",      0, "" },
  { "Menus : distance (m)",      false, 0.8f,  6, 0.1f,L"Menu",   L"Distance",     3, "%.1f" },
  { "Menus : largeur (m)",       false,   1,  10, 0.2f,L"Menu",   L"Width",        3, "%.1f" },
  { "Menu de demarrage et calibrage : direction Meta", true, 0, 1, 1, L"Menu", L"FixedDir", 1, "" },
  { "Rotation : cran (deg)",     false,  15,  90, 15,  L"Input",  L"SnapDeg",       45, "%.0f" },
  { "Le corps suit la tete (deplacement reel)", true, 0, 1, 1, L"Input", L"RoomScale",   1, "" },
  { "Suivi du corps : marge (cm)",   false,   5,  40, 1,   L"Input",  L"RoomDeadzone",  12, "%.0f" },
  { "Nue gauche : rotation X",       false,-180, 180, 5,   L"Hand",   L"BareRollL",     -70, "%.0f" },
  { "Nue gauche : rotation Y",      false,-180, 180, 5,   L"Hand",   L"BarePitchL",    -5, "%.0f" },
  { "Nue gauche : rotation Z",        false,-180, 180, 5,   L"Hand",   L"BareYawL",       20, "%.0f" },
  { "Nue droite : rotation X",       false,-180, 180, 5,   L"Hand",   L"BareRollR",    120, "%.0f" },
  { "Nue droite : rotation Y",      false,-180, 180, 5,   L"Hand",   L"BarePitchR",    170, "%.0f" },
  { "Nue droite : rotation Z",        false,-180, 180, 5,   L"Hand",   L"BareYawR",       -20, "%.0f" },
  { "Armee gauche : rotation X",     false,-180, 180, 5,   L"Hand",   L"ArmedRollL",     -55, "%.0f" },
  { "Armee gauche : rotation Y",    false,-180, 180, 5,   L"Hand",   L"ArmedPitchL",    -5, "%.0f" },
  { "Armee gauche : rotation Z",      false,-180, 180, 5,   L"Hand",   L"ArmedYawL",      20, "%.0f" },
  { "Armee droite : rotation X",     false,-180, 180, 5,   L"Hand",   L"ArmedRollR",     -75, "%.0f" },
  { "Armee droite : rotation Y",    false,-180, 180, 5,   L"Hand",   L"ArmedPitchR",    20, "%.0f" },
  { "Armee droite : rotation Z",      false,-180, 180, 5,   L"Hand",   L"ArmedYawR",      145, "%.0f" },
  { "Rotation X",                    false,-180, 180, 5,   L"Bow",    L"HoldRotX",       0, "%.0f" },
  { "Rotation Y",                    false,-180, 180, 5,   L"Bow",    L"HoldRotY",       30, "%.0f" },
  { "Rotation Z",                    false,-180, 180, 5,   L"Bow",    L"HoldRotZ",       0, "%.0f" },
  { "Arc tire : rotation X",         false,-180, 180, 5,   L"Bow",    L"DrawRotX",       0, "%.0f" },
  { "Arc tire : rotation Y",         false,-180, 180, 5,   L"Bow",    L"DrawRotY",       35, "%.0f" },
  { "Arc tire : rotation Z",         false,-180, 180, 5,   L"Bow",    L"DrawRotZ",       0, "%.0f" },
  { "Corde : recul sur la fleche (cm)", false, -40, 40, 1, L"Bow",   L"NockBack",       -4, "%.0f" },
  { "Corde : main droite -> fleche (cm)", false, -20, 20, 0.5f, L"Bow", L"HandGap",      10, "%.1f" },
  { "Position X (cm)",         false, -20, 20, 0.5f, L"Bow",    L"PosX",           -0.5, "%.1f" },
  { "Position Y (cm)",         false, -20, 20, 0.5f, L"Bow",    L"PosY",           -0.5, "%.1f" },
  { "Position Z (cm)",         false, -20, 20, 0.5f, L"Bow",    L"PosZ",           1.5, "%.1f" },
  { "Jauges : position X (cm)",      false, -20, 20, 0.5f, L"Wrist", L"PosX",        -3.5f, "%.1f" },
  { "Jauges : position Y (cm)",      false, -20, 20, 0.5f, L"Wrist", L"PosY",          -6, "%.1f" },
  { "Jauges : position Z (cm)",      false, -20, 20, 0.5f, L"Wrist", L"PosZ",          -8, "%.1f" },
  { "Jauges : diametre (cm)",         false,   4, 20, 0.5f, L"Wrist", L"Width",          8, "%.1f" },
  { "Jauges : rotation X",           false,-180, 180, 5,   L"Wrist", L"RotX",         -15, "%.0f" },
  { "Jauges : rotation Y",           false,-180, 180, 5,   L"Wrist", L"RotY",          100, "%.0f" },
  { "Jauges : rotation Z",           false,-180, 180, 5,   L"Wrist", L"RotZ",           180, "%.0f" },
  { "Coups d'epee par geste",        true,    0,   1, 1,   L"Sword", L"Gestures",       1, "" },
  { "Vitesse du coup (m/s)",         false,   1,   5, 0.1f, L"Sword", L"SwingSpeed",    2, "%.1f" },
  { "Attaque lourde (grip + gachette)", true, 0, 1, 1,  L"Sword", L"HeavyGesture",   1, "" },
  { "Parade (epee en travers)",      true,    0,   1, 1,   L"Sword", L"ParryGesture",   1, "" },
  { "Attaque lourde : charge (s)",   false, 0.3f,  2, 0.1f, L"Sword", L"HeavyTime",     0.8f, "%.1f" },
  { "Attaque lourde : vibrations",   true,    0,   1, 1,   L"Sword", L"HeavyHaptics",   1, "" },
  { "Barre HUD (remplacee par la lame)",  true,    0,   1, 1,   L"Sword", L"HeavyBar",       0, "" },
  { "Arc : halo et vibrations",      true,    0,   1, 1,   L"Bow",   L"DrawFeedback",   1, "" },
  { "Arc : temps de tension (s)",    false, 0.3f,  6, 0.1f, L"Bow",   L"DrawTime",       2.2f, "%.1f" },
  { "Arc : jauge de charge (HUD)",   true,    0,   1, 1,   L"Bow",   L"DrawGauge",      1, "" },
  { "Vibrations : intensite",        false,   0,   2, 0.1f, L"Feel",  L"HapticGain",     1.0f, "%.1f" },
  { "Alertes PV / mana",             true,    0,   1, 1,   L"Feel",  L"Alerts",         1, "" },
  { "Alerte PV bas (%)",             false,   5,  60, 5,   L"Feel",  L"LowHpPct",      25, "%.0f" },
  { "Alerte mana basse (%)",         false,   5,  60, 5,   L"Feel",  L"LowManaPct",    20, "%.0f" },
  { "Upscaling FSR",                 true,    0,   1, 1,   L"Render", L"FSR",           1, "" },
  { "FSR : agrandissement (x)",      false,   1, 2.5f, 0.1f, L"Render", L"FSRScale",    1.5f, "%.1f" },
  { "FSR : nettete",                 false,   0,   1, 0.1f, L"Render", L"FSRSharpness", 1, "%.1f" },
  { "Rendu adapte au casque",        true,    0,   1, 1,   L"Render", L"FitHmd",        1, "" },
  { "Rendu adapte : hauteur (px)",   false, 720, 2880, 40, L"Render", L"FitHeight",  1400, "%.0f" },
  { "Main gauche arc tendu : position X (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosXL", 0, "%.1f" },
  { "Main gauche arc tendu : position Y (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosYL", 0, "%.1f" },
  { "Main gauche arc tendu : position Z (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosZL", 0, "%.1f" },
  { "Main gauche arc tendu : rotation X", false,-180, 180, 5, L"DrawHand", L"RotXL", 0, "%.0f" },
  { "Main gauche arc tendu : rotation Y", false,-180, 180, 5, L"DrawHand", L"RotYL", 0, "%.0f" },
  { "Main gauche arc tendu : rotation Z", false,-180, 180, 5, L"DrawHand", L"RotZL", 0, "%.0f" },
  { "Main droite arc tendu : position X (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosXR", 7, "%.1f" },
  { "Main droite arc tendu : position Y (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosYR", -5, "%.1f" },
  { "Main droite arc tendu : position Z (cm)", false, -20, 20, 0.5f, L"DrawHand", L"PosZR", -5, "%.1f" },
  { "Main droite arc tendu : rotation X", false,-180, 180, 5, L"DrawHand", L"RotXR", 0, "%.0f" },
  { "Main droite arc tendu : rotation Y", false,-180, 180, 5, L"DrawHand", L"RotYR", 0, "%.0f" },
  { "Main droite arc tendu : rotation Z", false,-180, 180, 5, L"DrawHand", L"RotZR", -20, "%.0f" },
  { "Doigts : animation (grip / gachette)", true, 0, 1, 1, L"Fingers", L"Enabled", 1, "" },
  { "Doigts : inverser le sens de flexion", true, 0, 1, 1, L"Fingers", L"Invert", 0, "" },
  { "Doigts : amplitude (%)",        false,  40, 120, 10,  L"Fingers", L"Amplitude", 100, "%.0f" },
  { "Rotation X",                    false,-180, 180, 5,   L"Sword",  L"RotX",          15, "%.0f" },
  { "Rotation Y",                    false,-180, 180, 5,   L"Sword",  L"RotY",          0, "%.0f" },
  { "Rotation Z",                    false,-180, 180, 5,   L"Sword",  L"RotZ",          0, "%.0f" },
  { "Position X (cm)",               false, -15, 15, 0.5f, L"Sword",  L"PosX",          1, "%.1f" },
  { "Position Y (cm)",               false, -15, 15, 0.5f, L"Sword",  L"PosY",          0, "%.1f" },
  { "Position Z (cm)",               false, -15, 15, 0.5f, L"Sword",  L"PosZ",          0, "%.1f" },
  { "Bras : ajustement (%)",         false,  70, 140, 2,   L"Calib",  L"Adjust",      100, "%.0f" },
  { "Adapter la taille du personnage", true,  0,   1, 1,   L"Calib",  L"AdaptHeight",   1, "" },
  { "Epaules : sous les yeux (cm)",  false,   0,  35, 1,   L"Calib",  L"ShoulderDrop", 15, "%.0f" },
  { "Modele 3D : taille (%)",        false,  50, 130, 1,   L"Calib",  L"ModelScale",  100, "%.0f" },
  { "Epaules : recul avec arme (cm)", false, -10, 30, 1,   L"Calib",  L"ShoulderBackWpn", 0, "%.0f" },
  { "Sort a l'arret : recul du corps (cm)", false, -10, 40, 2, L"Calib",  L"SpellBodyBack",   12, "%.0f" },
  { "Masquer les bras du viewmodel (arme)", true, 0, 1, 1, L"Calib", L"HideWeaponArms", 0, "" },
  { "Rotation fluide (au lieu des crans)", true, 0, 1, 1, L"Input", L"SmoothTurn",   0, "" },
  { "Rotation fluide : vitesse (deg/s)", false, 30, 270, 15, L"Input", L"TurnSpeed",   120, "%.0f" },
  { "Vignette de confort",           true,    0,   1, 1,   L"Comfort", L"Vignette",      0, "" },
  { "Vignette : force",              false, 0.2f,  1, 0.1f, L"Comfort", L"VignetteStrength", 0.8f, "%.1f" },
  { "Vignette : fermeture",          false, 0.2f,  1, 0.1f, L"Comfort", L"VignetteClose", 0.6f, "%.1f" },
  { "Filtrage anisotrope des textures (x)", false, 1, 16, 1, L"Render", L"Aniso", 16, "%.0f" },
  { "Textures lointaines : nettete (biais)", false, -1.5f, 0, 0.1f, L"Render", L"MipBias", -0.5f, "%.1f" },
  { "Afficher les FPS (haut a droite)", true, 0, 1, 1, L"Render", L"ShowFps", 1, "" },
  { "Fleche : decalage lateral (cm)",   false, -30, 30, 1, L"Bow", L"ArrowOffX", 0, "%.0f" },
  { "Fleche : decalage avant/arriere (cm)", false, -30, 30, 1, L"Bow", L"ArrowOffY", 0, "%.0f" },
  { "Fleche : hauteur de depart (cm)",  false, -30, 30, 1, L"Bow", L"ArrowOffZ", 0, "%.0f" },
  { "Fleche : inclinaison du tir (deg, + = vers le haut)", false, -15, 15, 0.5f, L"Bow", L"ArrowPitch", 3, "%.1f" },
  { "Jauge : decalage lateral (cm)", false, -15, 15, 0.5f, L"Bow", L"GaugeX", -1, "%.1f" },
  { "Jauge : hauteur du bas (cm)", false, -10, 40, 1, L"Bow", L"GaugeY", 8, "%.0f" },
  { "Jauge : longueur (cm)", false, 10, 50, 1, L"Bow", L"GaugeLen", 16, "%.0f" },
  { "Jauge : profondeur (cm, + = vers vous)", false, -20, 20, 0.5f, L"Bow", L"GaugeZ", 5, "%.1f" },
  { "Jauge : rotation X (deg)", false, -180, 180, 1, L"Bow", L"GaugeRX", 0, "%.0f" },
  { "Jauge : rotation Y (deg)", false, -180, 180, 1, L"Bow", L"GaugeRY", 0, "%.0f" },
  { "Jauge : rotation Z (deg)", false, -180, 180, 1, L"Bow", L"GaugeRZ", 0, "%.0f" },
  { "Lame : barre de charge et parade", true, 0, 1, 1, L"Sword", L"BladeBar", 1, "" },
  { "Coups : direction selon le geste", true, 0, 1, 1, L"Sword", L"DirKeys", 0, "" },
  { "Jauge epee : position X (cm)", false, -15, 15, 0.5f, L"Sword", L"GaugeX", 2.5f, "%.1f" },
  { "Jauge epee : position Y (cm)", false, -15, 15, 0.5f, L"Sword", L"GaugeY", -6, "%.1f" },
  { "Jauge epee : position Z (cm)", false, -20, 15, 0.5f, L"Sword", L"GaugeZ", -8, "%.1f" },
  { "Jauge epee : rotation X (deg)", false, -180, 180, 1, L"Sword", L"GaugeRX", 160, "%.0f" },
  { "Jauge epee : rotation Y (deg)", false, -180, 180, 1, L"Sword", L"GaugeRY", -90, "%.0f" },
  { "Jauge epee : rotation Z (deg)", false, -180, 180, 1, L"Sword", L"GaugeRZ", 0, "%.0f" },
  { "Jauge epee : taille (cm)", false, 3, 20, 0.5f, L"Sword", L"GaugeSize", 8, "%.1f" },
  { "Attaque lourde : animation complete du jeu", true, 0, 1, 1, L"Sword", L"HeavyAnim", 1, "" },
#define DMVR_WPN_ROWS(sec, px, py, pz, rx, ry, rz) \
  { "Position X (cm)", false, -25, 25, 0.5f, sec, L"PosX", px, "%.1f" }, \
  { "Position Y (cm)", false, -25, 25, 0.5f, sec, L"PosY", py, "%.1f" }, \
  { "Position Z (cm)", false, -25, 25, 0.5f, sec, L"PosZ", pz, "%.1f" }, \
  { "Rotation X",      false,-180, 180, 5,   sec, L"RotX", rx, "%.0f" }, \
  { "Rotation Y",      false,-180, 180, 5,   sec, L"RotY", ry, "%.0f" }, \
  { "Rotation Z",      false,-180, 180, 5,   sec, L"RotZ", rz, "%.0f" },
  DMVR_WPN_ROWS(L"Dagger", 0.5, 0, 0.5, 10, 5, 0)
  DMVR_WPN_ROWS(L"Staff", 0, -3.5, 0, 0, 0, 0)
  DMVR_WPN_ROWS(L"Shield", 0, 0, 0, 0, 0, 0)
  DMVR_WPN_ROWS(L"DaggerL", -1, 0, -0.5, 15, 0, 0)
  { "Reglages avances",              true,    0,   1, 1,   L"Menu",   L"Advanced",       1, "" },
  { "Parade : jusqu'a (cm sous les yeux)", false, 15, 70, 5, L"Shield", L"ParryBelow", 40, "%.0f" },
  { "Depart depuis la main droite", true, 0, 1, 1, L"Spell", L"FromHand", 1, "" },
  { "Avant (cm)",       false, -30, 60, 2, L"Spell", L"Forward", 0, "%.0f" },
  { "Droite (cm)",      false, -30, 30, 1, L"Spell", L"Right", 0, "%.0f" },
  { "Haut (cm)",        false, -30, 30, 1, L"Spell", L"Up", 0, "%.0f" },
  { "Inclinaison vers le haut (deg)", false, -30, 30, 1, L"Spell", L"Pitch", 0, "%.0f" },
  { "Deviation vers la droite (deg)", false, -30, 30, 1, L"Spell", L"Yaw", 0, "%.0f" },
  { "Stabilisation des mains (%)", false, 0, 100, 5, L"Feel", L"Stabilize", 50, "%.0f" },
  { "Poids : epee, hache, masse (%)", false, 0, 100, 5, L"Feel", L"WeightSword", 40, "%.0f" },
  { "Poids : dagues (%)", false, 0, 100, 5, L"Feel", L"WeightDagger", 15, "%.0f" },
  { "Poids : baton (%)", false, 0, 100, 5, L"Feel", L"WeightStaff", 35, "%.0f" },
  { "Poids : bouclier (%)", false, 0, 100, 5, L"Feel", L"WeightShield", 30, "%.0f" },
  { "Curseur fige au clic (menus)", true, 0, 1, 1, L"Feel", L"ClickLock", 1, "" },
  { "Balancement de la tête en marchant", true, 0, 1, 1, L"Comfort", L"HeadBob", 0, "" },
  { "Eau simple, sans reflets (plus fluide)", true, 0, 1, 1, L"Render", L"FastWater", 1, "" },
};
// Reglages montres sans « Reglages avances » : ce qu'un joueur peut vouloir changer. Les reglages de placement des armes restent visibles.
static bool Basic(int r) {
  if ((r >= SWORD0 && r < SWORDP + 3) || (r >= WPN0 && r < WPN0 + 24) || (r >= SPL0 && r < SPL0 + 4) || (r >= WGT0 && r < WGT0 + 6) || (r >= BOW0 && r < BOW0 + 3) || (r >= BOWPOS && r < BOWPOS + 3)) return true;
  static const int k[] = { FXAA, FXSHARP, HUDDIST, HUDW, HUDAIM, HUDGAME, MENUDIST, MENUW, SNAP, ROOM, COMF0, COMF0 + 1, COMF0 + 2, COMF0 + 3, COMF0 + 4,
                           FSR0, FSR0 + 1, FPS0, FEEL0, FEEL0 + 1, FING0, ADAPT, SWING0, SWING0 + 1, SWING0 + 2, SWING0 + 3, SWING0 + 5, BOWFX0, BOWFX0 + 2, BLD0, ADV, SHPAR, HEADBOB, SPELLB, FASTWATER };
  for (int v : k) if (v == r) return true;
  return false;
}
static bool Shown(int r) { return g_rows[ADV].val > 0.5f || Basic(r); }
static float g_def[N_ROWS];   // valeurs livrees avec le mod (bouton « Defaut »)
static_assert(sizeof(g_rows) / sizeof(g_rows[0]) == N_ROWS, "table des reglages != enum");
static std::wstring g_ini;
static bool g_calReq = false, g_calDirty = true; static int g_calTrig = 0; static float g_calAspect = 0.5625f; static int g_calState = 0, g_calHint = 0, g_calPct = 0; static float g_calCm = 0.f, g_reach = 0.f, g_height = 0.f; static bool g_standing = true;
static bool g_open = false, g_dirty = true, g_allowed = true, g_force = false;
static const int kBtnW = 340, kBtnH = 84;

// Onglets et sections repliables (accordeon : une seule section ouverte par onglet).
static const char* kTabs[] = { "Annonces", "Affichage", "Mains", "Armes", "Sorts", "Commandes" };
static const int N_TABS = 6;
static const int GRP_TEX = 6;   // section des textures HD (cible du lien des annonces)
struct GSeg { const char* sub; int first, count; bool rst; };   // partie d'une section : sous-titre, lignes contigues, bouton de remise a 0
struct Group { const char* title; int tab, nseg; GSeg seg[3]; bool strip, tex; };
static const Group g_groups[] = {
  { "Image",                      1, 1, { { nullptr, HFOV, 5, false } }, false, false },
  { "Nettete et fluidite (FSR, rendu)", 1, 3, { { nullptr, FSR0, 5, false }, { "Textures", FILT0, 2, false }, { "Mesure", FPS0, 1, false } }, true, false },
  { "HUD",                        1, 1, { { nullptr, HUDDIST, 9, false } }, true, false },
  { "Menus",                      1, 1, { { nullptr, MENUDIST, 3, false } }, true, false },
  { "Confort", 1, 3, { { nullptr, SNAP, 3, false }, { "Rotation fluide", COMF0, 2, false }, { "Vignette de confort", COMF0 + 2, 3, false } }, false, false },
  { "Caméra en marchant", 1, 1, { { nullptr, HEADBOB, 1, false } }, false, false },
  { "Ressenti (vibrations, alertes)", 1, 1, { { nullptr, FEEL0, 4, false } }, true, false },
  { "Textures HD (pack optionnel)", 1, 0, {}, false, true },
  { "Main gauche (sans arme)",    2, 1, { { "Rotation", HAND0,     3, true } }, true, false },
  { "Main droite (sans arme)",    2, 1, { { "Rotation", HAND0 + 3, 3, true } }, true, false },
  { "Main gauche (avec arme)",    2, 1, { { "Rotation", HAND0 + 6, 3, true } }, true, false },
  { "Main droite (avec arme)",    2, 1, { { "Rotation", HAND0 + 9, 3, true } }, true, false },
  { "Doigts (grip = fermer, gachette = index)", 2, 1, { { nullptr, FING0, 3, false } }, false, false },

  { "Jauges PV / mana",           2, 2, { { "Position et taille", WRIST0, 4, false }, { "Rotation", WRIST0 + 4, 3, true } }, true, false },

  { "Taille et bras : ajustements", 2, 1, { { nullptr, ARM0, 7, false } }, false, false },
  { "Epee, hache, masse",         3, 2, { { "Position dans la main", SWORDP, 3, true }, { "Rotation dans la main", SWORD0, 3, true } }, true, false },
  { "Dague droite",               3, 2, { { "Position dans la main", WPN0, 3, true }, { "Rotation dans la main", WPN0 + 3, 3, true } }, true, false },
  { "Dague gauche",               3, 2, { { "Position dans la main", WPN0 + 18, 3, true }, { "Rotation dans la main", WPN0 + 21, 3, true } }, true, false },
  { "Baton",                      3, 2, { { "Position dans la main", WPN0 + 6, 3, true }, { "Rotation dans la main", WPN0 + 9, 3, true } }, true, false },
  { "Bouclier",                   3, 3, { { "Position dans la main", WPN0 + 12, 3, true }, { "Rotation dans la main", WPN0 + 15, 3, true }, { "Parade", SHPAR, 1, false } }, true, false },
  { "Arc",                        3, 3, { { "Position dans la main", BOWPOS, 3, true }, { "Rotation dans la main", BOW0, 3, true }, { "Tension", BOWFX0, 3, false } }, true, false },
  { "Melee : gestes et attaques", 3, 3, { { nullptr, SWING0, 7, false }, { "Barre sur la lame", BLD0, 2, false }, { "Animation", BLD0 + 9, 1, false } }, true, false },
  { "Melee : jauge de charge",    3, 1, { { nullptr, BLD0 + 2, 7, false } }, false, false },
  { "Arc : corde, fleche et jauge", 3, 2, { { nullptr, NOCK, 2, false }, { "Depart, direction et jauge", ARR0, 11, false } }, true, false },
  { "Arc tendu : arc",            3, 1, { { "Rotation", BOW0 + 3, 3, true } }, true, false },
  { "Arc tendu : main gauche",    3, 2, { { "Position", DHAND0, 3, true }, { "Rotation", DHAND0 + 3, 3, true } }, true, false },
  { "Arc tendu : main droite",    3, 2, { { "Position", DHAND0 + 6, 3, true }, { "Rotation", DHAND0 + 9, 3, true } }, true, false },
  { "Stabilisation et poids des armes", 3, 1, { { nullptr, WGT0, 6, false } }, false, false },
  { "Depart du sort (tous les sorts)", 4, 2, { { "Position par rapport a la main", SPL0, 4, false }, { "Direction", SPL0 + 4, 2, true } }, true, false },
  { "Performances en exterieur", 1, 1, { { nullptr, FASTWATER, 1, false } }, false, false },
};
static const int N_GROUPS = sizeof g_groups / sizeof g_groups[0];
static int g_tab = 0, g_openGrp[N_TABS] = { -1, 0, 13, 14, N_GROUPS - 1, -1 };

// geometrie (pixels du panneau)
static const int kTabY0 = 176, kTabY1 = 230, kTop = 242, kBot = UI_H - 80, kRowH = 58, kSlideH = 90, kSubH = 48, kRstH = 70, kToggleH = 58;
static const int kIR = UI_W - 40, kRx = UI_W - 54;   // bord droit des cartes / des controles (la barre de defilement est a droite)
static RECT CloseRect() { return RECT{ 24, UI_H - 70, UI_W - 24, UI_H - 14 }; }
static RECT TabRect(int t) { int w = (UI_W - 48) / N_TABS; return RECT{ 24 + t * w + 3, kTabY0, 24 + (t + 1) * w - 3, kTabY1 }; }

// Liste affichee de l'onglet courant : en-tete de section, ligne de reglage, note (sections XYZ).
enum { IT_HDR, IT_ROW, IT_NOTE, IT_TEX, IT_NEWS, IT_CTL, IT_CTLH, IT_CALIB, IT_SUB, IT_CHEAT };
struct Item { int type, idx; };
static Item g_items[64]; static int g_nItems = 0, g_scroll = 0;
static int g_y[64]; static int g_nShown = 0;   // positions des elements affiches (depuis g_scroll)
static const int kTexH = 196;
static const int kCtlH = 84, kCtlHdrH = 56, kCalH = 150;
static int ItemH(const Item& it) {
  switch (it.type) {
  case IT_NEWS: return kBot - kTop; case IT_CTL: return kCtlH; case IT_CALIB: case IT_CHEAT: return kCalH; case IT_CTLH: return kCtlHdrH;
  case IT_NOTE: return kRstH; case IT_TEX: return kTexH; case IT_SUB: return kSubH;
  case IT_ROW: return g_rows[it.idx].toggle ? kRowH : kSlideH;
  default: return kRowH;
  }
}
// Onglet « Commandes » : rappel des commandes VR (cle = nullptr : titre de section).
struct Ctl { const wchar_t* key; const wchar_t* txt; };
static const Ctl kCtl[] = {
  { nullptr, L"Déplacement" },
  { L"Stick gauche", L"Se déplacer. Clic : courir (s'arrête quand on relâche le stick)." },
  { L"Stick droit G/D", L"Tourner par crans (réglable dans Confort)." },
  { L"Stick droit haut", L"Sauter, ou se relever quand on est accroupi." },
  { L"Stick droit bas", L"S'accroupir (reste actif jusqu'à un appui haut)." },
  { nullptr, L"Actions" },
  { L"Gâchette droite", L"Attaquer ; avec l'arc : encocher et tendre la corde, relâcher pour tirer. Sans arme ni sort : sert à fermer l'index." },
  { L"Gâchette gauche", L"Parer, ou tir secondaire d'un sort." },
  { L"Sorts", L"La gâchette droite lance le sort, qui part de la main droite. Télékinésie : visez avec la main droite, grip droit pour prendre ; gâchette gauche pour poser." },
  { L"Grip (main libre)", L"Utiliser, ramasser ou parler : le « Grip » indique la main libre à utiliser (les deux, gauche, droite). Les deux mains prises : rangez une arme." },
  { L"Grip droit armé", L"Avec une arme de mêlée, il autorise les coups : grip + geste = attaque, grip + gâchette = attaque lourde." },
  { L"Bouton A", L"Mains vides : tirer avec la baliste (clic gauche du jeu)." },
  { L"Bouton B", L"Coup de pied." },
  { L"Bouton X", L"Appui bref : inventaire. Maintenu : filmer un GIF." },
  { L"Bouton Y", L"Journal." },
  { L"Bouton Menu", L"Pause / menu du jeu." },
  { L"Clic stick droit", L"Appui bref : change la main de visée. Appui long : roue d'objets, la main droite choisit la case, on relâche pour valider." },
  { nullptr, L"Épée (si les gestes sont activés)" },
  { L"Coup", L"Maintenir le grip droit, puis geste rapide de la main droite (la direction du geste choisit le type de coup)."},
  { L"Parade", L"Épée en travers devant soi." },
  { L"Attaque lourde", L"Maintenir le grip droit et la gâchette droite : la barre se remplit sur la lame. Frapper d'un geste (ou relâcher) pour lancer le coup." },
  { nullptr, L"Arc" },
  { L"Tenir l'arc", L"Arc dans la main gauche ; la main droite va chercher la flèche." },
  { L"Visée", L"La ligne suit la flèche : l'arc tend dans l'axe des deux mains." },
  { nullptr, L"Interface" },
  { L"Jauges PV / mana", L"Sur le dos de la main gauche (anneau gauche = PV, droit = mana)." },
  { L"Menus de pause", L"Le rayon de la manette pointe ; la gâchette clique ; clic du stick gauche = ouvrir / fermer ces réglages." },
};
static const int N_CTL = sizeof kCtl / sizeof kCtl[0];
static void BuildItems() {
  g_nItems = 0;
  if (g_tab == 0) { g_items[g_nItems++] = { IT_NEWS, 0 }; return; }
  if (g_tab == 5) { for (int i = 0; i < N_CTL && g_nItems < 63; ++i) g_items[g_nItems++] = { kCtl[i].key ? IT_CTL : IT_CTLH, i }; return; }
  g_items[g_nItems++] = { IT_ROW, ADV };
  if (g_tab == 2) g_items[g_nItems++] = { IT_CALIB, 0 };
  if (g_tab == 4 && g_rows[ADV].val > 0.5f) { g_items[g_nItems++] = { IT_CHEAT, 1 }; g_items[g_nItems++] = { IT_CHEAT, 0 }; }
  auto visible = [](const GSeg& S) { for (int i = 0; i < S.count; ++i) if (Shown(S.first + i)) return true; return false; };
  for (int g = 0; g < N_GROUPS; ++g) {
    if (g_groups[g].tab != g_tab) continue;
    bool any = g_groups[g].tex; for (int q = 0; q < g_groups[g].nseg; ++q) any = any || visible(g_groups[g].seg[q]);
    if (!any || g_nItems >= 63) continue;
    g_items[g_nItems++] = { IT_HDR, g };
    if (g_openGrp[g_tab] != g) continue;
    for (int q = 0; q < g_groups[g].nseg; ++q) {
      const GSeg& S = g_groups[g].seg[q];
      if (!visible(S)) continue;
      if (S.sub && g_nItems < 62) g_items[g_nItems++] = { IT_SUB, g * 4 + q };
      for (int i = 0; i < S.count && g_nItems < 62; ++i) if (Shown(S.first + i)) g_items[g_nItems++] = { IT_ROW, S.first + i };
      if (S.rst && g_nItems < 62) g_items[g_nItems++] = { IT_NOTE, g * 4 + q };
    }
    if (g_groups[g].tex) g_items[g_nItems++] = { IT_TEX, g };
  }
}
static int MaxScroll() {
  int h = 0, k = g_nItems;
  while (k > 0 && h + ItemH(g_items[k - 1]) <= kBot - kTop) { h += ItemH(g_items[k - 1]); --k; }
  return k;
}
static void Layout() {
  BuildItems();
  int mx = MaxScroll(); if (g_scroll > mx) g_scroll = mx; if (g_scroll < 0) g_scroll = 0;
  g_nShown = 0; int y = kTop;
  for (int k = g_scroll; k < g_nItems; ++k) { int h = ItemH(g_items[k]); if (y + h > kBot) break; g_y[g_nShown++] = y; y += h; }
}
static int CumBefore(int k) { int h = 0; for (int i = 0; i < k && i < g_nItems; ++i) h += ItemH(g_items[i]); return h; }
static RECT SbRect() { return RECT{ UI_W - 32, kTop, UI_W - 20, kBot }; }
// poignee de la barre de defilement : retourne faux si tout tient a l'ecran
static bool SbGeom(int* ty, int* th) {
  int mx = MaxScroll(); if (mx <= 0) return false;
  int maxOff = CumBefore(mx), vis = kBot - kTop, trackH = kBot - kTop;
  int t = trackH * vis / (maxOff + vis); if (t < 56) t = 56;
  *th = t; *ty = kTop + (trackH - t) * CumBefore(g_scroll) / maxOff; return true;
}
static int g_dragRow = -1; static bool g_sbDrag = false, g_pTrig = false;
static RECT MinusRect(int y) { return RECT{ 44, y + 44, 100, y + kSlideH - 6 }; }
static RECT PlusRect(int y) { return RECT{ kRx - 56, y + 44, kRx, y + kSlideH - 6 }; }
static RECT TrackRect(int y) { return RECT{ 118, y + 60, kRx - 74, y + 70 }; }
static RECT SliderHit(int y) { return RECT{ 108, y + 42, kRx - 64, y + kSlideH - 4 }; }
static RECT ToggleRect(int y) { return RECT{ kRx - 136, y + 10, kRx, y + kRowH - 10 }; }
static RECT ResetRect(int y) { return RECT{ kRx - 230, y + 12, kRx, y + kRstH - 8 }; }
static RECT DefRect(int y) { return RECT{ kRx - 412, y + 12, kRx - 242, y + kRstH - 8 }; }
static RECT TexInstRect(int y) { return RECT{ 40, y + kTexH - 74, 440, y + kTexH - 12 }; }
static RECT NewsGoRect(int y) { return RECT{ 40, y + 250, UI_W - 40, y + 312 }; }
static RECT NewsWebRect(int y) { return RECT{ 40, y + 322, UI_W - 40, y + 384 }; }
static RECT CalBtnRect(int y) { return RECT{ 40, y + 80, UI_W - 40, y + 140 }; }
static RECT NewsDevRect(int y) { return RECT{ 40, y + 584, UI_W - 40, y + 646 }; }
static const wchar_t* kDevUrl = L"https://github.com/Jessy-JNKZ/Jessy-JNKZ";
static const wchar_t* kNexusUrl = L"https://www.nexusmods.com/darkmessiahofmightandmagic/mods/60?tab=description";
static RECT TexOnRect(int y) { return RECT{ 460, y + kTexH - 74, UI_W - 40, y + kTexH - 12 }; }
static bool In(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// Cible pointee : genre + parametres
enum { K_NONE, K_OPENBTN, K_CLOSE, K_TAB, K_HDR, K_ROW, K_RESET, K_TEXINST, K_TEXON, K_NEWSGO, K_NEWSWEB, K_NEWSDEV, K_CALIB, K_SB, K_CHEAT, K_DEFAULT };
struct Hit { int k = K_NONE, a = -1, b = -1; bool operator==(const Hit& o) const { return k == o.k && a == o.a && b == o.b; } };
static Hit g_hover;

static float Clamp(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static void Save(int i) {
  wchar_t b[32]; swprintf_s(b, L"%g", g_rows[i].val);
  WritePrivateProfileStringW(g_rows[i].sec, g_rows[i].key, b, g_ini.c_str());
}
static void Apply() {
  View_SetHFov(g_rows[HFOV].val);
  Bridge_SetFxaa(g_rows[FXAA].val > 0.5f, g_rows[FXSTR].val, g_rows[FXTHR].val, g_rows[FXSHARP].val);
  Bridge_SetFsr(g_rows[FSR0].val > 0.5f, g_rows[FSR0 + 1].val, g_rows[FSR0 + 2].val);
  View_SetFitHmd(g_rows[FSR0 + 3].val > 0.5f);
  Input_SetFitHmd(g_rows[FSR0 + 3].val > 0.5f, (int)g_rows[FSR0 + 4].val);
  Bridge_SetHudLayout(g_rows[HUDDIST].val, g_rows[HUDW].val);
  Bridge_SetHudLook(g_rows[HUDBRI].val, g_rows[HUDOPA].val, g_rows[HUDFIX].val > 0.5f);
  Bridge_SetGameBars(g_rows[HUDGAME].val > 0.5f);
  View_SetHideAim(g_rows[HUDAIM].val < 0.5f);
  Xr_SetPointScale(g_rows[PSCALE].val);
  Xr_SetHudCurved(g_rows[CURVED].val > 0.5f);
  Xr_SetMenuLayout(g_rows[MENUDIST].val, g_rows[MENUW].val, false);   // menus et inventaire : toujours plats
  Xr_SetWindowsFixedDir(g_rows[MENUFIX].val > 0.5f);
  Input_SetSnapDeg(g_rows[SNAP].val);
  Input_SetTurn(g_rows[COMF0].val > 0.5f, g_rows[COMF0 + 1].val);
  Bridge_SetFilter((int)(g_rows[FILT0].val + 0.5f), g_rows[FILT0 + 1].val);
  Xr_SetShowFps(g_rows[FPS0].val > 0.5f);
  Xr_SetVignette(g_rows[COMF0 + 2].val > 0.5f, g_rows[COMF0 + 3].val, g_rows[COMF0 + 4].val);
  View_SetRoomScale(g_rows[ROOM].val > 0.5f, g_rows[ROOMDZ].val * 0.01f);
  Input_SetSwing(g_rows[SWING0].val > 0.5f, g_rows[SWING0 + 1].val, g_rows[SWING0 + 2].val > 0.5f, g_rows[SWING0 + 3].val > 0.5f, g_rows[SWING0 + 4].val);
  Input_SetHeavyHaptics(g_rows[SWING0 + 5].val > 0.5f);
  Bridge_SetHeavyBar(false);   // plus de barre plein ecran : la charge s affiche sur la lame
  Input_SetBowFx(g_rows[BOWFX0].val > 0.5f, g_rows[BOWFX0 + 1].val);
  Xr_SetBowGaugeOn(g_rows[BOWFX0 + 2].val > 0.5f);
  Xr_SetHapticGain(g_rows[FEEL0].val);
  Input_SetAlerts(g_rows[FEEL0 + 1].val > 0.5f, g_rows[FEEL0 + 2].val, g_rows[FEEL0 + 3].val);
  for (int g = 0; g < 4; ++g) { const Row* r = &g_rows[HAND0 + g * 3]; View_SetHandRot(g >> 1, g & 1, r[0].val, r[1].val, r[2].val); }
  for (int g = 0; g < 2; ++g) { const Row* r = &g_rows[BOW0 + g * 3]; View_SetBowRot(g, r[0].val, r[1].val, r[2].val); }
  View_SetBowNock(g_rows[NOCK].val);
  View_SetArrowOffset(g_rows[ARR0].val, g_rows[ARR0 + 1].val, g_rows[ARR0 + 2].val);
  Input_SetArrowPitch(g_rows[ARR0 + 3].val);
  Xr_SetBladeOn(g_rows[BLD0].val > 0.5f); Input_SetSwingDir(g_rows[BLD0 + 1].val > 0.5f);
  Input_SetHeavyAnim(g_rows[BLD0 + 9].val > 0.5f);
  Input_SetShieldParry(g_rows[SHPAR].val * 0.01f);
  Input_SetHeadBob(g_rows[HEADBOB].val > 0.5f);
  Input_SetFastWater(g_rows[FASTWATER].val > 0.5f);
  Xr_SetStabilize(g_rows[WGT0].val * 0.01f);
  Input_SetWeights(g_rows[WGT0 + 1].val * 0.01f, g_rows[WGT0 + 2].val * 0.01f, g_rows[WGT0 + 3].val * 0.01f, g_rows[WGT0 + 4].val * 0.01f, g_rows[WGT0 + 5].val > 0.5f);
  View_SetSpellOrigin(g_rows[SPL0].val > 0.5f, g_rows[SPL0 + 1].val, g_rows[SPL0 + 2].val, g_rows[SPL0 + 3].val, g_rows[SPL0 + 4].val, g_rows[SPL0 + 5].val);
  Xr_SetBladePos(g_rows[BLD0 + 2].val, g_rows[BLD0 + 3].val, g_rows[BLD0 + 4].val, g_rows[BLD0 + 5].val, g_rows[BLD0 + 6].val, g_rows[BLD0 + 7].val, g_rows[BLD0 + 8].val);
  Xr_SetBowGaugePos(g_rows[GAU0].val, g_rows[GAU0 + 1].val, g_rows[GAU0 + 2].val, g_rows[GAU0 + 3].val, g_rows[GAU0 + 4].val, g_rows[GAU0 + 5].val, g_rows[GAU0 + 6].val);
  View_SetBowHandGap(g_rows[HANDGAP].val);
  for (int g = 0; g < 2; ++g) { const Row* r = &g_rows[DHAND0 + g * 6]; View_SetDrawHand(g, r[0].val, r[1].val, r[2].val, r[3].val, r[4].val, r[5].val); }
  View_SetFingers(g_rows[FING0].val > 0.5f, g_rows[FING0 + 1].val > 0.5f, g_rows[FING0 + 2].val * 0.01f);
  View_SetArmAdjust(g_rows[ARM0].val * 0.01f);
  View_SetShoulderDrop(g_rows[SHOULD].val);
  View_SetModelScale(g_rows[EYEOFF].val * 0.01f);
  View_SetShoulderBackWeapon(g_rows[WBACK].val);
  View_SetSpellBodyBack(g_rows[SPELLB].val);
  View_SetHideWeaponArms(g_rows[HIDEARMS].val > 0.5f);
  View_SetUserReach(g_reach);
  View_SetUserEye(g_rows[ADAPT].val > 0.5f && g_standing && g_height > 0.5f ? g_height - 0.11f : 0.f);
  View_SetWeaponAdj(0, g_rows[SWORD0].val, g_rows[SWORD0 + 1].val, g_rows[SWORD0 + 2].val, g_rows[SWORDP].val, g_rows[SWORDP + 1].val, g_rows[SWORDP + 2].val);
  for (int k = 1; k < 5; ++k) { const Row* r = &g_rows[WPN0 + (k - 1) * 6]; View_SetWeaponAdj(k, r[3].val, r[4].val, r[5].val, r[0].val, r[1].val, r[2].val); }
  View_SetBowPos(g_rows[BOWPOS].val, g_rows[BOWPOS + 1].val, g_rows[BOWPOS + 2].val);
  { const Row* r = &g_rows[WRIST0]; Xr_SetWristLayout(r[0].val, r[1].val, r[2].val, r[3].val, r[4].val, r[5].val, r[6].val); }
}

void Ui_Init(const wchar_t* iniPath) {
  g_ini = iniPath;
  Tex_Init(iniPath);
  { wchar_t b[32] = {}; GetPrivateProfileStringW(L"Calib", L"Reach", L"", b, 32, iniPath); if (b[0]) g_reach = (float)_wtof(b); GetPrivateProfileStringW(L"Calib", L"Height", L"", b, 32, iniPath); g_height = b[0] ? (float)_wtof(b) : 0.f; g_standing = GetPrivateProfileIntW(L"Calib", L"Standing", 1, iniPath) != 0; }
  for (int i = 0; i < N_ROWS; ++i) g_def[i] = g_rows[i].val;   // avant la lecture du .ini
  for (int i = 0; i < N_ROWS; ++i) {
    wchar_t b[32] = {}; GetPrivateProfileStringW(g_rows[i].sec, g_rows[i].key, L"", b, 32, g_ini.c_str());
    if (b[0]) g_rows[i].val = (float)_wtof(b);
    else Save(i);
  }
  Apply();
}
void Ui_SetCalib(int state, float progress, int hint, float cm, int trig) {
  int pct = (int)(progress * 50.f);
  if (state != g_calState || hint != g_calHint || pct != g_calPct || (int)cm != (int)g_calCm || trig != g_calTrig) { g_dirty = true; g_calDirty = true; }
  g_calState = state; g_calHint = hint; g_calPct = pct; g_calCm = cm; g_calTrig = trig; if (state == 0) g_dirty = true;
}
bool Ui_CalibWanted() { bool r = g_calReq; g_calReq = false; return r; }
bool Ui_Calibrated() { return g_reach > 0.f; }
void Ui_SaveReach(float m, bool standing, float heightM) {
  g_reach = m; g_standing = standing; g_height = standing ? heightM : 0.f; wchar_t b[32]; swprintf_s(b, L"%.3f", m);
  WritePrivateProfileStringW(L"Calib", L"Reach", b, g_ini.c_str());
  WritePrivateProfileStringW(L"Calib", L"Standing", standing ? L"1" : L"0", g_ini.c_str());
  swprintf_s(b, L"%.3f", g_height); WritePrivateProfileStringW(L"Calib", L"Height", b, g_ini.c_str());
  View_SetUserReach(g_reach); Apply(); g_dirty = true;
}
static bool g_supp = false;   // cinematique / chargement : le panneau n est jamais affiche
void Ui_SetSuppressed(bool on) { if (on != g_supp) { g_supp = on; g_force = false; g_open = false; g_dirty = true; } }
bool Ui_Suppressed() { return g_supp; }
void Ui_Close() { g_force = false; g_open = false; g_dirty = true; }
bool Ui_Visible() { return !g_supp && (g_allowed || g_force); }
bool Ui_IsOpen() { return g_supp ? false : (g_allowed ? true : g_force); }   // hors menus (inventaire) : le panneau n'apparait que sur demande, directement ouvert
void Ui_ViewSize(int* w, int* h) { if (Ui_IsOpen()) { *w = UI_W; *h = UI_H; } else { *w = kBtnW; *h = kBtnH; } }
void Ui_Toggle() { if (g_supp) return; if (g_allowed) g_open = !g_open; else g_force = !g_force; g_dirty = true; }
void Ui_SetAllowed(bool on) { if (on != g_allowed) { g_allowed = on; g_force = false; g_open = false; g_dirty = true; } }

static Hit HitTest(float u, float v) {
  Hit h;
  if (v < 0.f) return h;
  if (!Ui_IsOpen()) { if (u >= 0.f && u < 1.f && v < 1.f) h.k = K_OPENBTN; return h; }   // bouton replie
  int x = (int)(u * UI_W), y = (int)(v * UI_H);
  if (!g_allowed && In(CloseRect(), x, y)) { h.k = K_CLOSE; return h; }
  for (int t = 0; t < N_TABS; ++t) if (In(TabRect(t), x, y)) { h.k = K_TAB; h.a = t; return h; }
  Layout();
  { int ty, th; RECT sb = SbRect(); sb.left -= 10; sb.right += 6; if (SbGeom(&ty, &th) && In(sb, x, y)) { h.k = K_SB; return h; } }
  for (int s = 0; s < g_nShown; ++s) {
    const Item& it = g_items[g_scroll + s]; int yy = g_y[s];
    if (it.type == IT_NEWS) { if (In(NewsGoRect(yy), x, y)) { h.k = K_NEWSGO; return h; } if (In(NewsWebRect(yy), x, y)) { h.k = K_NEWSWEB; return h; } if (In(NewsDevRect(yy), x, y)) { h.k = K_NEWSDEV; return h; } }
    else if (it.type == IT_CALIB) { if (In(CalBtnRect(yy), x, y)) { h.k = K_CALIB; return h; } }
    else if (it.type == IT_CHEAT) { if (In(CalBtnRect(yy), x, y)) { h.k = K_CHEAT; h.a = it.idx; return h; } }
    else if (it.type == IT_HDR) { if (In(RECT{ 16, yy + 3, kIR, yy + kRowH - 3 }, x, y)) { h.k = K_HDR; h.a = it.idx; return h; } }
    else if (it.type == IT_NOTE) { if (In(ResetRect(yy), x, y)) { h.k = K_RESET; h.a = it.idx; return h; } if (In(DefRect(yy), x, y)) { h.k = K_DEFAULT; h.a = it.idx; return h; } }
    else if (it.type == IT_TEX) {
      if (In(TexInstRect(yy), x, y)) { h.k = K_TEXINST; return h; }
      if (In(TexOnRect(yy), x, y)) { h.k = K_TEXON; return h; }
    }
    else if (it.type == IT_ROW) {
      if (g_rows[it.idx].toggle) { RECT r{ 44, yy, kRx, yy + kToggleH }; if (In(r, x, y)) { h.k = K_ROW; h.a = it.idx; h.b = 2; return h; } }
      else {
        if (In(MinusRect(yy), x, y)) { h.k = K_ROW; h.a = it.idx; h.b = 0; return h; }
        if (In(PlusRect(yy), x, y)) { h.k = K_ROW; h.a = it.idx; h.b = 1; return h; }
        if (In(SliderHit(yy), x, y)) { h.k = K_ROW; h.a = it.idx; h.b = 3; return h; }
      }
    }
  }
  return h;
}
void Ui_Scroll(int d) {
  Layout();
  int mx = MaxScroll();
  int s = g_scroll + d; s = s < 0 ? 0 : (s > mx ? mx : s);
  if (s != g_scroll) { g_scroll = s; g_dirty = true; }
}
void Ui_Hover(float u, float v) {
  Hit h = HitTest(u, v);
  if (!(h == g_hover)) { g_hover = h; g_dirty = true; }
}
void Ui_Click(float u, float v) {
  Hit h = HitTest(u, v);
  switch (h.k) {
  case K_OPENBTN: g_open = true; g_dirty = true; return;
  case K_CLOSE: if (g_allowed) g_open = false; else g_force = false; g_dirty = true; return;
  case K_TAB: if (g_tab != h.a) { g_tab = h.a; g_scroll = 0; g_dirty = true; } return;
  case K_HDR: g_openGrp[g_tab] = g_openGrp[g_tab] == h.a ? -1 : h.a; g_dirty = true;
    { Layout(); for (int k = 0; k < g_nItems; ++k) if (g_items[k].type == IT_HDR && g_items[k].idx == h.a) { if (k < g_scroll) g_scroll = k; break; } }
    return;
  case K_NEWSGO: g_tab = 1; g_openGrp[1] = GRP_TEX; g_scroll = 0; g_dirty = true;
    { Layout(); for (int k = 0; k < g_nItems; ++k) if (g_items[k].type == IT_HDR && g_items[k].idx == GRP_TEX) { g_scroll = k; break; } }
    return;
  case K_CHEAT: if (h.a == 1) Input_StartBench(); else Input_CheatSkillPoints(10); g_dirty = true; return;
  case K_CALIB: g_calReq = true; Log("UI: calibrage des bras demande"); return;
  case K_NEWSDEV: Log("UI: ouverture de la page GitHub du developpeur"); ShellExecuteW(nullptr, L"open", kDevUrl, nullptr, nullptr, SW_SHOWNORMAL); return;
  case K_NEWSWEB: Log("UI: ouverture de la page Nexus Mods des textures"); ShellExecuteW(nullptr, L"open", kNexusUrl, nullptr, nullptr, SW_SHOWNORMAL); return;
  case K_TEXINST: {
    int st = Tex_State();
    if (st == TEX_READY || st == TEX_ERROR || st == TEX_INSTALLED) { Log("UI: textures HD -> installation"); Tex_Install(); }
    g_dirty = true; return; }
  case K_TEXON:
    if (Tex_State() == TEX_INSTALLED) { Tex_SetEnabled(!Tex_Enabled()); Log("UI: textures HD = %d", Tex_Enabled() ? 1 : 0); }
    g_dirty = true; return;
  case K_RESET: {
    const Group& G = g_groups[h.a >> 2]; const GSeg& S = G.seg[h.a & 3];
    for (int i = 0; i < S.count; ++i) { g_rows[S.first + i].val = 0.f; Save(S.first + i); }
    Apply(); g_dirty = true; Log("UI: %s (%s) : axes remis a 0", G.title, S.sub ? S.sub : ""); return; }
  case K_DEFAULT: {
    const Group& G = g_groups[h.a >> 2]; const GSeg& S = G.seg[h.a & 3];
    for (int i = 0; i < S.count; ++i) { g_rows[S.first + i].val = g_def[S.first + i]; Save(S.first + i); }
    Apply(); g_dirty = true; Log("UI: %s (%s) : valeurs par defaut", G.title, S.sub ? S.sub : ""); return; }
  case K_ROW: {
    Row& R = g_rows[h.a];
    if (R.toggle) R.val = R.val > 0.5f ? 0.f : 1.f;
    else if (h.b == 0 || h.b == 1) R.val = Clamp(roundf((R.val + (h.b == 1 ? R.step : -R.step)) / R.step) * R.step, R.mn, R.mx);   // arrondi au pas
    else return;
    Save(h.a); Apply(); g_dirty = true;
    Log("UI: %s = %g", R.label, R.val); return; }
  default: return;
  }
}

// Curseur : glisser le long de la piste ; barre de defilement : glisser la poignee. Appele a chaque image avec l'etat de la gachette.
static void SetFromU(int row, float u) {
  Row& R = g_rows[row]; RECT tr = TrackRect(0);
  float t = (u * UI_W - tr.left) / (float)(tr.right - tr.left); t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
  float v = Clamp(roundf((R.mn + t * (R.mx - R.mn)) / R.step) * R.step, R.mn, R.mx);
  if (fabsf(v) < 1e-4f) v = 0.f;
  if (v != R.val) { R.val = v; Apply(); g_dirty = true; }
}
static void SbSet(float v) {
  Layout(); int ty, th; if (!SbGeom(&ty, &th)) return;
  int trackH = kBot - kTop; float t = (v * UI_H - kTop - th * 0.5f) / (float)(trackH - th); t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
  int mxK = MaxScroll(), maxOff = CumBefore(mxK), target = (int)(t * maxOff), k = 0;
  while (k < mxK && CumBefore(k + 1) <= target) ++k;
  if (k != g_scroll) { g_scroll = k; g_dirty = true; }
}
bool Ui_Dragging() { return g_dragRow >= 0 || g_sbDrag; }
void Ui_Pointer(float u, float v, bool trig) {
  Ui_Hover(u, v);
  bool press = trig && !g_pTrig; g_pTrig = trig;
  if (!trig) { if (g_dragRow >= 0) { Save(g_dragRow); g_dirty = true; } if (g_dragRow >= 0 || g_sbDrag) g_dirty = true; g_dragRow = -1; g_sbDrag = false; return; }
  if (press && v >= 0.f) {
    Hit h = HitTest(u, v);
    if (h.k == K_ROW && h.b == 3) { g_dragRow = h.a; SetFromU(h.a, u); g_dirty = true; }
    else if (h.k == K_SB) { g_sbDrag = true; SbSet(v); g_dirty = true; }
    else Ui_Click(u, v);
  } else if (g_dragRow >= 0 && v >= 0.f) SetFromU(g_dragRow, u);
  else if (g_sbDrag && v >= 0.f) SbSet(v);
}

static void Txt(HDC dc, const char* s, RECT r, UINT fmt, COLORREF col) {
  SetTextColor(dc, col); DrawTextA(dc, s, -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}
// texte grave : ombre portee sombre puis lettres (style des titres de l'inventaire)
static void TxtW(HDC dc, const wchar_t* s, RECT r, UINT fmt, COLORREF col, int sh = 2) {
  RECT rs = r; OffsetRect(&rs, sh, sh);
  SetTextColor(dc, RGB(6, 6, 7)); DrawTextW(dc, s, -1, &rs, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  SetTextColor(dc, col); DrawTextW(dc, s, -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}
static void Box(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
static void Frame(HDC dc, RECT r, COLORREF c, int th = 2) {
  Box(dc, RECT{r.left, r.top, r.right, r.top + th}, c); Box(dc, RECT{r.left, r.bottom - th, r.right, r.bottom}, c);
  Box(dc, RECT{r.left, r.top, r.left + th, r.bottom}, c); Box(dc, RECT{r.right - th, r.top, r.right, r.bottom}, c);
}
// cadre metal de l'inventaire : filet argent, ombre interieure sombre, reflet clair en haut a gauche
static void Metal(HDC dc, RECT r, bool hi, int th = 2) {
  Frame(dc, r, theme::Ref(hi ? theme::SILVER_HI : theme::SILVER), th);
  RECT in{ r.left + th, r.top + th, r.right - th, r.bottom - th };
  Frame(dc, in, theme::Ref(theme::SILVER_LO), 1);
}
// bouton : fond + cadre metal ; etat choisi = taupe de l'inventaire
static void Button(HDC dc, RECT r, bool hover, bool selected = false, const BYTE* fill = nullptr) {
  using namespace theme;
  const BYTE* f = fill ? fill : (selected ? (hover ? SELECT_HI : SELECT) : (hover ? CELL_USED : PANEL_ROW));
  Box(dc, r, Ref(f)); Metal(dc, r, hover || selected, selected ? 3 : 2);
}

// degrade vertical de c0 (haut) a c1 (bas)
static void VGrad(HDC dc, RECT r, const BYTE* c0, const BYTE* c1) {
  int h = r.bottom - r.top; if (h <= 0) return;
  for (int i = 0; i < h; ++i) { BYTE c[3]; for (int k = 0; k < 3; ++k) c[k] = (BYTE)(c0[k] + (c1[k] - c0[k]) * i / h); Box(dc, RECT{ r.left, r.top + i, r.right, r.top + i + 1 }, RGB(c[0], c[1], c[2])); }
}
static void RRect(HDC dc, RECT r, int rad, COLORREF fill, COLORREF edge, int pw) {
  HBRUSH b = CreateSolidBrush(fill); HPEN p = CreatePen(PS_SOLID, pw, edge);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p); RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
}
static void Circle(HDC dc, int cx, int cy, int r, COLORREF fill, COLORREF edge, int pw = 2) {
  HBRUSH b = CreateSolidBrush(fill); HPEN p = CreatePen(PS_SOLID, pw, edge);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p); Ellipse(dc, cx - r, cy - r, cx + r, cy + r); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
}
bool Ui_Render(UINT32* px) {
  using namespace theme;
  { static unsigned texSeq = 0; unsigned s = Tex_Seq(); if (s != texSeq) { texSeq = s; g_dirty = true; } }   // etat du pack de textures
  if (!g_dirty) return false;
  g_dirty = false;
  static HDC dc = nullptr; static HBITMAP bmp = nullptr; static void* bits = nullptr; static HFONT fL = nullptr, fT = nullptr, fH = nullptr, fS = nullptr, fM = nullptr;
  if (!dc) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = UI_W; bi.bmiHeader.biHeight = -UI_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr); bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); SelectObject(dc, bmp);
    fL = MakeFont(30, false); fM = MakeFont(25, false); fT = MakeFont(42, true); fH = MakeFont(31, true); fS = MakeFont(25, false, true);
    SetBkMode(dc, TRANSPARENT);
    Log("UI: police \"%s\"", Font());
  }
  const COLORREF cText = Ref(TEXT), cHi = Ref(SILVER_HI), cVal = Ref(CYAN_HI);
  if (!Ui_IsOpen()) {   // bouton replie
    RECT r{0, 0, kBtnW, kBtnH};
    bool h = g_hover.k == K_OPENBTN;
    Box(dc, r, Ref(h ? CELL_USED : PANEL)); Metal(dc, r, h, 3);
    DiamondGdi(dc, 10, 10, 5); DiamondGdi(dc, kBtnW - 11, 10, 5); DiamondGdi(dc, 10, kBtnH - 11, 5); DiamondGdi(dc, kBtnW - 11, kBtnH - 11, 5);
    Logo_Draw(dc, 12, 10, 64);
    SelectObject(dc, fL); TxtW(dc, L"Réglages VR", RECT{80, 0, kBtnW - 10, kBtnH}, DT_CENTER, h ? cHi : cText);
  } else {
  { static const BYTE g0[3] = { 56, 58, 63 }, g1[3] = { 36, 38, 41 }; VGrad(dc, RECT{ 0, 0, UI_W, UI_H }, g0, g1); }
  Metal(dc, RECT{0, 0, UI_W, UI_H}, true, 3);
  Frame(dc, RECT{8, 8, UI_W - 8, UI_H - 8}, Ref(SILVER_LO), 1);
  DiamondGdi(dc, 8, 8, 7); DiamondGdi(dc, UI_W - 9, 8, 7); DiamondGdi(dc, 8, UI_H - 9, 7); DiamondGdi(dc, UI_W - 9, UI_H - 9, 7);
  BraidGdi(dc, 24, 154, UI_W - 24, 170);   // bande tressee sous le titre
  SelectObject(dc, fT); Logo_Draw(dc, UI_W / 2 - 48, 8, 96);   // emblem du mod en entete
  TxtW(dc, L"RÉGLAGES VR", RECT{28, 104, UI_W - 24, 150}, DT_CENTER, cHi, 3);
  SelectObject(dc, fL);
  for (int t = 0; t < N_TABS; ++t) {   // onglets
    RECT r = TabRect(t); bool sel = t == g_tab, h = g_hover.k == K_TAB && g_hover.a == t;
    Button(dc, r, h, sel); if (sel) Box(dc, RECT{ r.left + 8, r.bottom - 7, r.right - 8, r.bottom - 4 }, Ref(CYAN_HI));
    SelectObject(dc, fM); Txt(dc, kTabs[t], r, DT_CENTER, sel ? cHi : cText); SelectObject(dc, fL);
  }
  Layout();
  { int ty, th; if (SbGeom(&ty, &th)) {   // barre de defilement : piste + poignee
      RECT sb = SbRect(); RRect(dc, sb, 12, Ref(CELL), Ref(SILVER_LO), 1);
      bool hv = g_hover.k == K_SB || g_sbDrag; RECT tb{ sb.left + 2, ty + 1, sb.right - 2, ty + th - 1 };
      RRect(dc, tb, 10, Ref(hv ? CYAN_HI : CYAN), Ref(hv ? SILVER_HI : SILVER), 1);
      int cy = (tb.top + tb.bottom) / 2; for (int g = -1; g <= 1; ++g) Box(dc, RECT{ tb.left + 3, cy + g * 6, tb.right - 3, cy + g * 6 + 2 }, RGB(20, 70, 86));
  } }
  for (int s = 0; s < g_nShown; ++s) {
    const Item& it = g_items[g_scroll + s]; int y = g_y[s];
    if (it.type == IT_NEWS) {   // annonces du mod
      RECT r{ 16, y + 6, kIR, y + 62 };
      Box(dc, r, Ref(PANEL_ROW)); Metal(dc, r, false, 2);
      SelectObject(dc, fH); Txt(dc, "Textures HD disponibles", RECT{ 36, y + 6, UI_W - 30, y + 62 }, DT_LEFT, cHi);
      RECT nr{ 40, y + 76, UI_W - 40, y + 240 };
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT));
      DrawTextW(dc, L"Le pack optionnel « Dark Messiah Enhanced » (textures HD) peut être installé. Déposez ses 4 zips, sans les décompresser, dans _mods\\dark_messiah_vr\\textures_hd, puis lancez l'installation depuis la section « Textures HD » de l'onglet Affichage. Vous pourrez l'activer ou le désactiver à tout moment.", -1, &nr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
      RECT rb = NewsGoRect(y); bool h = g_hover.k == K_NEWSGO;
      Button(dc, rb, h); SelectObject(dc, fL);
      TxtW(dc, L"Ouvrir les réglages des textures", rb, DT_CENTER, h ? cHi : cText, 1);
      RECT rw = NewsWebRect(y); bool hw = g_hover.k == K_NEWSWEB;
      Button(dc, rw, hw);
      TxtW(dc, L"Page Nexus Mods du pack (navigateur)", rw, DT_CENTER, hw ? cHi : cText, 1);
      RECT ur{ 40, y + 394, UI_W - 40, y + 480 };
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT_DIM));
      DrawTextW(dc, kNexusUrl, -1, &ur, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
      RECT dr{ 16, y + 496, kIR, y + 552 };   // developpeur
      Box(dc, dr, Ref(PANEL_ROW)); Metal(dc, dr, false, 2);
      SelectObject(dc, fH); TxtW(dc, L"Développeur : Jessy-JNKZ", RECT{ 36, y + 496, UI_W - 30, y + 552 }, DT_LEFT, cHi, 3);
      RECT rd = NewsDevRect(y); bool hd = g_hover.k == K_NEWSDEV;
      Button(dc, rd, hd); SelectObject(dc, fL);
      TxtW(dc, L"Page GitHub du développeur (navigateur)", rd, DT_CENTER, hd ? cHi : cText, 1);
      RECT dur{ 40, y + 656, UI_W - 40, y + 700 };
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT_DIM));
      DrawTextW(dc, kDevUrl, -1, &dur, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
      SelectObject(dc, fL);
    } else if (it.type == IT_CALIB) {   // calibrage de la longueur des bras
      RECT r{ 16, y + 6, kIR, y + kCalH - 6 };
      Box(dc, r, Ref(PANEL_ROW)); Metal(dc, r, false, 2);
      SelectObject(dc, fH); Txt(dc, "Longueur des bras", RECT{ 36, y + 10, UI_W - 30, y + 52 }, DT_LEFT, cHi);
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT_DIM));
      char st[128]; if (g_reach > 0.f && g_standing && g_height > 0.f) snprintf(st, sizeof st, "Calibre : debout, taille %.0f cm, portee %.0f cm", g_height * 100.f, g_reach * 100.f); else if (g_reach > 0.f) snprintf(st, sizeof st, "Calibre : %s, portee %.0f cm", g_standing ? "debout" : "assis", g_reach * 100.f); else snprintf(st, sizeof st, "Non calibre : les bras du personnage gardent leur taille d'origine");
      DrawTextA(dc, st, -1, &(RECT{ 40, y + 50, UI_W - 40, y + 78 }), DT_LEFT | DT_NOPREFIX);
      RECT rb = CalBtnRect(y); bool h = g_hover.k == K_CALIB;
      Button(dc, rb, h); SelectObject(dc, fL);
      TxtW(dc, g_reach > 0.f ? L"Refaire le calibrage" : L"Lancer le calibrage", rb, DT_CENTER, h ? cHi : cText, 1);
    } else if (it.type == IT_CHEAT) {   // triche : points de competence pour essayer les sorts
      RECT r{ 16, y + 6, kIR, y + kCalH - 6 };
      Box(dc, r, Ref(PANEL_ROW)); Metal(dc, r, false, 2);
      SelectObject(dc, fH); Txt(dc, it.idx == 1 ? "Performances" : "Triche : competences", RECT{ 36, y + 10, UI_W - 30, y + 52 }, DT_LEFT, cHi);
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT_DIM));
      DrawTextA(dc, it.idx == 1 ? "Fermez le menu et restez immobile : 30 s, forte vibration a la fin." : "A utiliser en jeu, puis depensez-les dans la fiche de personnage.", -1, &(RECT{ 40, y + 50, UI_W - 40, y + 78 }), DT_LEFT | DT_NOPREFIX);
      RECT rb = CalBtnRect(y); bool h = g_hover.k == K_CHEAT && g_hover.a == it.idx;
      Button(dc, rb, h); SelectObject(dc, fL);
      TxtW(dc, it.idx == 1 ? L"Mesurer les performances" : L"Ajouter 10 points de compétence", rb, DT_CENTER, h ? cHi : cText, 1);
    } else if (it.type == IT_CTLH) {   // titre de section des commandes
      RECT r{ 16, y + 6, kIR, y + kCtlHdrH - 4 };
      Box(dc, r, Ref(PANEL_ROW)); Metal(dc, r, false, 2);
      SelectObject(dc, fH); TxtW(dc, kCtl[it.idx].txt, RECT{ 36, y + 6, UI_W - 30, y + kCtlHdrH - 4 }, DT_LEFT, cHi, 2); SelectObject(dc, fL);
    } else if (it.type == IT_CTL) {   // une commande : nom a gauche, explication a droite
      RECT r{ 16, y + 3, kIR, y + kCtlH - 3 };
      Box(dc, r, Ref(CELL)); Metal(dc, r, false, 1);
      SelectObject(dc, fM); TxtW(dc, kCtl[it.idx].key, RECT{ 30, y + 3, 270, y + kCtlH - 3 }, DT_LEFT | DT_VCENTER | DT_SINGLELINE, cVal, 2);
      RECT tr{ 280, y + 6, UI_W - 28, y + kCtlH - 6 };
      SelectObject(dc, fS); SetTextColor(dc, Ref(TEXT)); SetBkMode(dc, TRANSPARENT);
      RECT mr = tr; DrawTextW(dc, kCtl[it.idx].txt, -1, &mr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
      int off = (tr.bottom - tr.top - (mr.bottom - mr.top)) / 2; if (off < 0) off = 0; tr.top += off;
      DrawTextW(dc, kCtl[it.idx].txt, -1, &tr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
      SelectObject(dc, fL);
    } else if (it.type == IT_HDR) {   // en-tete de section repliable
      const Group& G = g_groups[it.idx]; bool op = g_openGrp[g_tab] == it.idx, h = g_hover.k == K_HDR && g_hover.a == it.idx;
      RECT r{ 16, y + 3, kIR, y + kRowH - 3 };
      static const BYTE c1[3] = { 62, 66, 72 }, c2[3] = { 40, 42, 46 }, c3[3] = { 52, 55, 60 }, c4[3] = { 34, 36, 39 };
      VGrad(dc, r, op || h ? c1 : c3, op || h ? c2 : c4); Metal(dc, r, h || op, 2);
      if (op) Box(dc, RECT{ r.left + 2, r.top + 2, r.left + 8, r.bottom - 2 }, Ref(CYAN));   // liseré d'accent de la section ouverte
      int cy = (r.top + r.bottom) / 2; POINT tri[3];
      if (op) { tri[0] = { 34, cy - 5 }; tri[1] = { 50, cy - 5 }; tri[2] = { 42, cy + 7 }; } else { tri[0] = { 37, cy - 9 }; tri[1] = { 37, cy + 9 }; tri[2] = { 49, cy }; }
      { HBRUSH b = CreateSolidBrush(Ref(op ? CYAN_HI : SILVER)); HPEN pn = CreatePen(PS_SOLID, 1, Ref(op ? CYAN_HI : SILVER)); HGDIOBJ ob = SelectObject(dc, b), opn = SelectObject(dc, pn); Polygon(dc, tri, 3); SelectObject(dc, ob); SelectObject(dc, opn); DeleteObject(b); DeleteObject(pn); }
      SelectObject(dc, fH);
      Txt(dc, G.title, RECT{ 66, y, kIR - 14, y + kRowH }, DT_LEFT, op || h ? cHi : cText);
      SelectObject(dc, fL);
    } else if (it.type == IT_SUB) {   // sous-titre d'une partie de section (Position, Rotation...)
      const Group& G = g_groups[it.idx >> 2]; const char* sub = G.seg[it.idx & 3].sub;
      SelectObject(dc, fS); SIZE sz{}; GetTextExtentPoint32A(dc, sub, (int)strlen(sub), &sz);
      Txt(dc, sub, RECT{ 44, y + 8, kRx, y + kSubH - 4 }, DT_LEFT, Ref(SILVER));
      Box(dc, RECT{ 44 + sz.cx + 14, y + kSubH / 2 + 2, kRx, y + kSubH / 2 + 3 }, Ref(SILVER_LO));
      SelectObject(dc, fL);
    } else if (it.type == IT_NOTE) {   // remise a 0 des axes d'une partie
      RECT rb = ResetRect(y), db = DefRect(y); bool h = g_hover.k == K_RESET && g_hover.a == it.idx, hd = g_hover.k == K_DEFAULT && g_hover.a == it.idx;
      SelectObject(dc, fS);
      Txt(dc, "Reinitialiser :", RECT{ 44, y, db.left - 10, y + kRstH }, DT_LEFT, Ref(TEXT_DIM));
      RRect(dc, db, 12, Ref(hd ? CELL_USED : PANEL_ROW), Ref(hd ? CYAN_HI : SILVER_LO), 2);
      Txt(dc, "Par defaut", db, DT_CENTER, hd ? cHi : cText);
      RRect(dc, rb, 12, Ref(h ? CELL_USED : PANEL_ROW), Ref(h ? CYAN_HI : SILVER_LO), 2);
      Txt(dc, "Remettre a 0", rb, DT_CENTER, h ? cHi : cText);
      SelectObject(dc, fL);
    } else if (it.type == IT_TEX) {   // pack de textures HD : etat, installation, activation
      const int st = Tex_State();
      wchar_t msg[400]; Tex_Status(msg, 400);
      RECT nr{ 40, y + 6, UI_W - 40, y + kTexH - 82 };
      SelectObject(dc, fS); SetTextColor(dc, st == TEX_ERROR ? RGB(230, 120, 110) : Ref(TEXT_DIM));
      DrawTextW(dc, msg, -1, &nr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
      SelectObject(dc, fL);
      // bouton d'installation (barre de progression pendant l'installation)
      RECT rb = TexInstRect(y); bool hi = g_hover.k == K_TEXINST;
      bool can = st == TEX_READY || st == TEX_ERROR || st == TEX_INSTALLED;
      Button(dc, rb, hi && can, false, can ? nullptr : CELL);
      const wchar_t* lb = L"Zips manquants"; wchar_t pb[48];
      if (st == TEX_INSTALLING) {
        int p = Tex_Progress(); RECT fr{ rb.left + 3, rb.top + 3, rb.left + 3 + (rb.right - rb.left - 6) * p / 100, rb.bottom - 3 };
        static const BYTE kBar[3] = { 22, 104, 128 }; Box(dc, fr, Ref(kBar));
        swprintf_s(pb, L"Installation… %d %%", p); lb = pb;
      } else if (st == TEX_READY) lb = L"Installer le pack";
      else if (st == TEX_INSTALLED) lb = L"Réinstaller";
      else if (st == TEX_ERROR) lb = L"Réessayer";
      TxtW(dc, lb, rb, DT_CENTER, can || st == TEX_INSTALLING ? (hi ? cHi : cText) : Ref(TEXT_DIM), 1);
      // interrupteur
      RECT ro = TexOnRect(y); bool ho = g_hover.k == K_TEXON, inst = st == TEX_INSTALLED, on = Tex_Enabled() && inst;
      static const BYTE kOn[3] = { 22, 104, 128 }, kOnHi[3] = { 34, 132, 160 };
      Button(dc, ro, ho && inst, false, on ? (ho ? kOnHi : kOn) : (ho && inst ? CELL_USED : CELL));
      TxtW(dc, on ? L"Activées : OUI" : L"Activées : NON", ro, DT_CENTER, on ? cHi : Ref(TEXT_DIM), 1);
    } else {   // ligne de reglage : bascule (pilule) ou curseur [-] ---o--- [+]
      int i = it.idx; Row& R = g_rows[i];
      const Group* G = nullptr; for (int g = 0; g < N_GROUPS; ++g) for (int q = 0; q < g_groups[g].nseg; ++q) if (i >= g_groups[g].seg[q].first && i < g_groups[g].seg[q].first + g_groups[g].seg[q].count) G = &g_groups[g];
      char lb[64]; const char* src = R.label; const char* c = strstr(src, " : ");
      if (G && G->strip && c) src = c + 3;
      snprintf(lb, sizeof lb, "%s", src); if (lb[0] >= 'a' && lb[0] <= 'z') lb[0] -= 32;
      const bool hov = (g_hover.k == K_ROW && g_hover.a == i) || g_dragRow == i;
      const int rh = ItemH(it);
      Box(dc, RECT{ 44, y + rh - 1, kRx, y + rh }, RGB(30, 32, 35));   // filet de separation
      SelectObject(dc, fM);
      if (R.toggle) {
        bool on = R.val > 0.5f; RECT p = ToggleRect(y);
        Txt(dc, lb, RECT{ 44, y, p.left - 16, y + rh }, DT_LEFT, hov ? cHi : cText);
        RRect(dc, p, p.bottom - p.top, on ? Ref(CYAN) : Ref(CELL), on ? Ref(CYAN_HI) : Ref(hov ? SILVER : SILVER_LO), 2);
        int r2 = (p.bottom - p.top) / 2 - 5; int kx = on ? p.right - r2 - 7 : p.left + r2 + 7, ky = (p.top + p.bottom) / 2;
        Circle(dc, kx, ky, r2, Ref(on ? SILVER_HI : SILVER), Ref(SILVER_LO));
        SelectObject(dc, fS); Txt(dc, on ? "OUI" : "NON", RECT{ on ? p.left + 8 : p.left + 2 * r2 + 12, p.top, on ? p.right - 2 * r2 - 12 : p.right - 8, p.bottom }, DT_CENTER, on ? cHi : Ref(TEXT_DIM));
      } else {
        char v[32]; snprintf(v, sizeof v, R.fmt, R.val);
        Txt(dc, lb, RECT{ 44, y + 4, kRx - 190, y + 38 }, DT_LEFT, hov ? cHi : cText);
        SelectObject(dc, fH); Txt(dc, v, RECT{ kRx - 190, y + 4, kRx, y + 38 }, DT_RIGHT, cVal);
        for (int b = 0; b < 2; ++b) {
          bool h = g_hover.k == K_ROW && g_hover.a == i && g_hover.b == b; RECT rr = b ? PlusRect(y) : MinusRect(y);
          RRect(dc, rr, 12, Ref(h ? CELL_USED : PANEL_ROW), Ref(h ? CYAN_HI : SILVER_LO), 2);
          SelectObject(dc, fH); Txt(dc, b ? "+" : "-", rr, DT_CENTER, h ? cHi : cText);
        }
        RECT tr = TrackRect(y); float t = (R.val - R.mn) / (R.mx - R.mn); t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        RRect(dc, tr, tr.bottom - tr.top, Ref(CELL), Ref(SILVER_LO), 1);
        int fw = (int)((tr.right - tr.left - 4) * t);
        if (fw > 6) { RECT f{ tr.left + 2, tr.top + 2, tr.left + 2 + fw, tr.bottom - 2 }; RRect(dc, f, f.bottom - f.top, Ref(CYAN), Ref(CYAN), 1); }
        if (R.mn < 0.f && R.mx > 0.f) { int zx = tr.left + (int)((tr.right - tr.left) * (-R.mn / (R.mx - R.mn))); Box(dc, RECT{ zx - 1, tr.top - 5, zx + 1, tr.bottom + 5 }, Ref(SILVER)); }   // repere du zero
        int tx = tr.left + (int)((tr.right - tr.left) * t), ty = (tr.top + tr.bottom) / 2;
        if (hov) Circle(dc, tx, ty, 21, RGB(24, 70, 84), RGB(24, 70, 84));   // halo
        Circle(dc, tx, ty, 15, Ref(hov ? SILVER_HI : SILVER), Ref(hov ? CYAN_HI : SILVER_LO), 3);
        Circle(dc, tx, ty, 5, Ref(CYAN), Ref(CYAN), 1);
      }
      SelectObject(dc, fL);
    }
  }
  if (!g_allowed) { bool hc = g_hover.k == K_CLOSE; RECT cb = CloseRect();
  Button(dc, cb, hc, hc);
  Txt(dc, "Fermer", cb, DT_CENTER, hc ? cHi : cText); }
  }
  GdiFlush();
  // alpha pre-multiplie : panneau legerement translucide (comme l'inventaire), assez opaque pour rester lisible
  const UINT32 A = 236;
  const UINT32* s = (const UINT32*)bits;
  for (int i = 0; i < UI_W * UI_H; ++i) {
    UINT32 v = s[i];
    px[i] = (A << 24) | ((((v >> 16) & 255) * A / 255) << 16) | ((((v >> 8) & 255) * A / 255) << 8) | ((v & 255) * A / 255);
  }
  return true;
}

// ---- Calibrage : page pleine (CAL_W x CAL_H), affichee devant la vue avant le debut du jeu ----
static void Poly(HDC dc, const POINT* p, int n, COLORREF fill, COLORREF edge, int pw = 3) {
  HBRUSH b = CreateSolidBrush(fill); HPEN pen = CreatePen(PS_SOLID, pw, edge);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen); Polygon(dc, p, n); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(pen);
}
static void Disc(HDC dc, int cx, int cy, int r, COLORREF fill, COLORREF edge, int pw = 3) {
  HBRUSH b = CreateSolidBrush(fill); HPEN pen = CreatePen(PS_SOLID, pw, edge);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen); Ellipse(dc, cx - r, cy - r, cx + r, cy + r); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(pen);
}
static void Arrow(HDC dc, int x0, int y0, int x1, int y1, COLORREF c, int pw, bool dashed) {
  HPEN pen = CreatePen(dashed ? PS_DASH : PS_SOLID, pw, c); HGDIOBJ op = SelectObject(dc, pen);
  MoveToEx(dc, x0, y0, nullptr); LineTo(dc, x1, y1);
  float dx = (float)(x1 - x0), dy = (float)(y1 - y0), l = sqrtf(dx*dx + dy*dy); if (l < 1.f) { SelectObject(dc, op); DeleteObject(pen); return; }
  dx /= l; dy /= l;
  for (int e = 0; e < 2; ++e) {   // pointes aux deux bouts
    int px = e ? x1 : x0, py = e ? y1 : y0; float sg = e ? -1.f : 1.f;
    for (int k = -1; k <= 1; k += 2) { float ax = sg * (dx * 0.8f - k * dy * 0.5f) * 18.f, ay = sg * (dy * 0.8f + k * dx * 0.5f) * 18.f; MoveToEx(dc, px, py, nullptr); LineTo(dc, px + (int)ax, py + (int)ay); }
  }
  SelectObject(dc, op); DeleteObject(pen);
}
// Silhouette de face, pictogramme en segments arrondis. seated : assis (chaise) ; tpose : bras en croix.
struct Seg { float x0, y0, x1, y1, w; };
static void DrawSegs(HDC dc, int cx, int top, int H, const Seg* s, int n, COLORREF fill, COLORREF edge, int o) {
  for (int pass = 0; pass < 2; ++pass) {
    LOGBRUSH lb{ BS_SOLID, pass ? fill : edge, 0 };
    for (int i = 0; i < n; ++i) {
      int w = (int)(s[i].w * H) + (pass ? 0 : 2 * o);
      HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, w, &lb, 0, nullptr);
      HGDIOBJ op = SelectObject(dc, pen);
      MoveToEx(dc, cx + (int)(s[i].x0 * H), top + (int)(s[i].y0 * H), nullptr);
      LineTo(dc, cx + (int)(s[i].x1 * H) + 1, top + (int)(s[i].y1 * H));
      SelectObject(dc, op); DeleteObject(pen);
    }
  }
}
static void Figure(HDC dc, int cx, int top, int H, bool seated, bool tpose, COLORREF body, COLORREF edge, COLORREF armCol) {
  using theme::Ref;
  const int o = 3;
  if (seated) {   // chaise derriere la silhouette
    const Seg ch[] = { {-0.17f, 0.56f, 0.17f, 0.56f, 0.022f}, {-0.16f, 0.56f, -0.16f, 0.99f, 0.016f}, {0.16f, 0.56f, 0.16f, 0.99f, 0.016f}, {-0.17f, 0.28f, -0.17f, 0.56f, 0.016f}, {0.17f, 0.28f, 0.17f, 0.56f, 0.016f} };
    DrawSegs(dc, cx, top, H, ch, 5, Ref(theme::SILVER_LO), Ref(theme::SILVER_LO), 0);
  }
  std::vector<Seg> b;
  b.push_back({ 0.f, 0.078f, 0.f, 0.078f, 0.135f });                 // tete
  b.push_back({ 0.f, 0.13f, 0.f, 0.19f, 0.05f });                    // cou
  b.push_back({ 0.f, 0.25f, 0.f, 0.46f, 0.17f });                   // torse
  b.push_back({ -0.095f, 0.21f, 0.095f, 0.21f, 0.075f });            // epaules
  if (!seated) {
    b.push_back({ -0.048f, 0.5f, -0.055f, 0.96f, 0.08f }); b.push_back({ 0.048f, 0.5f, 0.055f, 0.96f, 0.08f });
    b.push_back({ -0.06f, 0.985f, -0.105f, 0.985f, 0.034f }); b.push_back({ 0.06f, 0.985f, 0.105f, 0.985f, 0.034f });
  } else {
    b.push_back({ -0.05f, 0.52f, -0.07f, 0.62f, 0.08f }); b.push_back({ 0.05f, 0.52f, 0.07f, 0.62f, 0.08f });
    b.push_back({ -0.07f, 0.64f, -0.07f, 0.955f, 0.07f }); b.push_back({ 0.07f, 0.64f, 0.07f, 0.955f, 0.07f });
    b.push_back({ -0.075f, 0.985f, -0.12f, 0.985f, 0.034f }); b.push_back({ 0.075f, 0.985f, 0.12f, 0.985f, 0.034f });
  }
  DrawSegs(dc, cx, top, H, b.data(), (int)b.size(), body, edge, o);
  std::vector<Seg> a;
  for (int sd = -1; sd <= 1; sd += 2) {
    if (tpose) a.push_back({ sd * 0.105f, 0.21f, sd * 0.5f, 0.21f, 0.044f });
    else a.push_back({ sd * 0.125f, 0.225f, sd * 0.155f, 0.5f, 0.044f });
  }
  DrawSegs(dc, cx, top, H, a.data(), (int)a.size(), armCol, edge, o);
}
static const RECT kPostZone[2] = { { 230, 430, 730, 1040 }, { 870, 430, 1370, 1040 } };
static int g_calHover = -1; static float g_calCurU = -1.f, g_calCurV = -1.f;
// echelle du contenu : la texture est etiree sur la surface (aspect hauteur/largeur variable) ; si elle doit etre elargie, on ecrase en hauteur
static void CalScale(float* sx, float* sy) {
  float a = g_calAspect * (float)CAL_W / (float)CAL_H; *sx = a; *sy = 1.f;
  if (a > 1.f) { *sx = 1.f; *sy = 1.f / a; }
}
static void DesignXY(float u, float v, float* x, float* y) {
  float sx, sy; CalScale(&sx, &sy);
  *x = CAL_W * 0.5f + (u * CAL_W - CAL_W * 0.5f) / sx; *y = CAL_H * 0.5f + (v * CAL_H - CAL_H * 0.5f) / sy;
}
int Ui_CalibPick(float u, float v) {
  float x, y; DesignXY(u, v, &x, &y);
  for (int k = 0; k < 2; ++k) if (x >= kPostZone[k].left && x < kPostZone[k].right && y >= kPostZone[k].top && y < kPostZone[k].bottom) return k;
  return -1;
}
void Ui_SetCalibCursor(float u, float v) {
  int hv = u >= 0.f ? Ui_CalibPick(u, v) : -1;
  int qu = (int)(u * 150.f), qv = (int)(v * 150.f), pu = (int)(g_calCurU * 150.f), pv = (int)(g_calCurV * 150.f);
  if (hv != g_calHover || qu != pu || qv != pv) g_calDirty = true;
  g_calHover = hv; g_calCurU = u; g_calCurV = v;
}
static void BtnGlyph(HDC dc, int cx, int cy, int r, const wchar_t* c, HFONT f) {
  using theme::Ref;
  Disc(dc, cx, cy, r, Ref(theme::CELL_USED), Ref(theme::SILVER_HI), 4);
  HGDIOBJ of = SelectObject(dc, f); SetTextColor(dc, Ref(theme::SILVER_HI)); RECT rr{ cx - r, cy - r, cx + r, cy + r }; DrawTextW(dc, c, -1, &rr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); SelectObject(dc, of);
}
// emblem en proportions justes : AlphaBlend ne suit pas fiablement la transformation, on applique l echelle horizontale a la main
static void CalLogo(HDC dc, int x, int y, int size) {
  float sx, sy; CalScale(&sx, &sy);
  XFORM keep{}; GetWorldTransform(dc, &keep); ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
  Logo_DrawW(dc, (int)(CAL_W * 0.5f * (1.f - sx) + x * sx + 0.5f), (int)(CAL_H * 0.5f * (1.f - sy) + y * sy + 0.5f), (int)(size * sx + 0.5f), (int)(size * sy + 0.5f));
  SetWorldTransform(dc, &keep);
}
bool Ui_CalibActive() { return g_calState != 0; }
bool Ui_RenderCalib(UINT32* px, float aspect) {
  using namespace theme;
  if (fabsf(aspect - g_calAspect) > 0.005f) { g_calAspect = aspect; g_calDirty = true; }
  if (!g_calDirty) return false;
  g_calDirty = false;
  static HDC dc = nullptr; static HBITMAP bmp = nullptr; static void* bits = nullptr; static HFONT fT = nullptr, fB = nullptr, fN = nullptr, fS = nullptr, fG = nullptr;
  if (!dc) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = CAL_W; bi.bmiHeader.biHeight = -CAL_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr); bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); SelectObject(dc, bmp);
    fT = MakeFont(72, true); fB = MakeFont(54, true); fN = MakeFont(44, false); fS = MakeFont(32, false, true); fG = MakeFont(40, true);
    SetBkMode(dc, TRANSPARENT);
  }
  const COLORREF cText = Ref(TEXT), cHi = Ref(SILVER_HI), cVal = Ref(CYAN_HI), cDim = Ref(TEXT_DIM);
  // fond + cadre
  SetGraphicsMode(dc, GM_ADVANCED); ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
  Box(dc, RECT{ 0, 0, CAL_W, CAL_H }, RGB(0, 0, 0));
  Metal(dc, RECT{ 0, 0, CAL_W, CAL_H }, true, 5);
  Frame(dc, RECT{ 22, 22, CAL_W - 22, CAL_H - 22 }, Ref(SILVER_LO), 2);
  DiamondGdi(dc, 22, 22, 11); DiamondGdi(dc, CAL_W - 23, 22, 11); DiamondGdi(dc, 22, CAL_H - 23, 11); DiamondGdi(dc, CAL_W - 23, CAL_H - 23, 11);
  {   // contenu en proportions justes : la texture est etiree sur la surface du menu (aspect variable)
    float sx, sy; CalScale(&sx, &sy);
    XFORM xf{ sx, 0.f, 0.f, sy, CAL_W * 0.5f * (1.f - sx), CAL_H * 0.5f * (1.f - sy) }; SetWorldTransform(dc, &xf);
  }
  if (g_calState == 5) {   // chargement
    CalLogo(dc, CAL_W / 2 - 150, 250, 300);
    SelectObject(dc, fT); TxtW(dc, L"DARK MESSIAH VR", RECT{ 0, 580, CAL_W, 680 }, DT_CENTER, cHi, 4);
    BraidGdi(dc, 330, 700, CAL_W - 330, 720);
    SelectObject(dc, fN); TxtW(dc, L"Chargement…", RECT{ 0, 770, CAL_W, 840 }, DT_CENTER, cText, 2);
    RECT bar{ 400, 880, CAL_W - 400, 930 };
    Box(dc, bar, Ref(CELL)); Frame(dc, bar, Ref(SILVER_LO), 2);
    int w = (int)((bar.right - bar.left - 8) * (g_calPct / 50.f)); if (w > 0) Box(dc, RECT{ bar.left + 4, bar.top + 4, bar.left + 4 + w, bar.bottom - 4 }, Ref(CYAN_HI));
    ModifyWorldTransform(dc, nullptr, MWT_IDENTITY); GdiFlush();
    const UINT32* s5 = (const UINT32*)bits; for (int i = 0; i < CAL_W * CAL_H; ++i) px[i] = 0xFF000000u | (s5[i] & 0x00FFFFFFu);
    return true;
  }
  CalLogo(dc, CAL_W / 2 - 56, 40, 112);
  SelectObject(dc, fT); TxtW(dc, L"CALIBRAGE", RECT{ 0, 156, CAL_W, 236 }, DT_CENTER, cHi, 4);
  BraidGdi(dc, 330, 246, CAL_W - 330, 266);
  const int cx = CAL_W / 2;
  RECT tr{ 250, 290, CAL_W - 250, 400 };
  if (g_calState == 4) {   // posture
    SelectObject(dc, fN); SetTextColor(dc, cText);
    DrawTextW(dc, L"Êtes-vous debout ou assis ?", -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    const int H = 430, top = 470;
    for (int k = 0; k < 2; ++k) {   // deux cases a viser avec la manette
      RECT z = kPostZone[k]; bool hv = g_calHover == k;
      Box(dc, z, hv ? Ref(CELL_USED) : Ref(CELL)); Frame(dc, z, hv ? Ref(CYAN_HI) : Ref(SILVER_LO), hv ? 5 : 2);
      Figure(dc, (z.left + z.right) / 2, top, H, k == 1, false, Ref(CELL), hv ? Ref(CYAN_HI) : Ref(SILVER), Ref(CELL));
      SelectObject(dc, fB); TxtW(dc, k ? L"Assis" : L"Debout", RECT{ z.left, z.bottom - 100, z.right, z.bottom - 20 }, DT_CENTER, hv ? cVal : cHi, 3);
    }
    SelectObject(dc, fS); SetTextColor(dc, cDim);
    RECT fr{ 250, 1120, CAL_W - 250, 1170 }; DrawTextW(dc, L"B : passer le calibrage", -1, &fr, DT_CENTER | DT_NOPREFIX);
    if (g_calCurU >= 0.f) { float cx2, cy2; DesignXY(g_calCurU, g_calCurV, &cx2, &cy2); Disc(dc, (int)cx2, (int)cy2, 16, RGB(0, 0, 0), Ref(CYAN_HI), 4); Disc(dc, (int)cx2, (int)cy2, 5, Ref(CYAN_HI), Ref(CYAN_HI), 1); }   // curseur (la page recouvre le rayon du menu)
  } else if (g_calState == 3) {   // termine
    SelectObject(dc, fB); TxtW(dc, L"Calibrage terminé", RECT{ 0, 290, CAL_W, 380 }, DT_CENTER, cVal, 3);
    Figure(dc, cx, 420, 480, !g_standing, true, Ref(CELL), Ref(CYAN_HI), Ref(CYAN));
    wchar_t t[200]; SelectObject(dc, fN); SetTextColor(dc, cText);
    if (g_standing && g_height > 0.f) swprintf_s(t, L"Taille : %.0f cm      Portée des bras : %.0f cm", g_height * 100.f, g_calCm); else swprintf_s(t, L"Portée des bras : %.0f cm", g_calCm);
    RECT rr{ 150, 950, CAL_W - 150, 1030 }; DrawTextW(dc, t, -1, &rr, DT_CENTER | DT_NOPREFIX);
  } else {   // 1 = attente, 2 = mesure
    SelectObject(dc, fN); SetTextColor(dc, cText);
    DrawTextW(dc, L"Bras en croix, pressez les deux gâchettes", -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    const bool meas = g_calState == 2;
    const int H = 500, top = 420;
    Figure(dc, cx, top, H, !g_standing, true, Ref(CELL), Ref(meas ? CYAN_HI : SILVER), Ref(meas ? CYAN : CELL));
    // gachettes sous les mains
    for (int sd = -1; sd <= 1; sd += 2) {
      const bool tl = (g_calTrig >> (sd < 0 ? 0 : 1)) & 1;
      int hx = cx + sd * (int)(0.495f * H), hy = top + (int)(0.2f * H);
      Disc(dc, hx, hy + 56, 20, Ref(tl ? CYAN_HI : CELL), Ref(SILVER), 3);
    }
    RECT hr{ 150, 950, CAL_W - 150, 1010 };
    const wchar_t* hint = meas ? L"Ne bougez plus…" : (g_calHint == 1 ? L"Pressez les deux gâchettes" : (g_calHint == 3 ? L"Tenez-vous bien droit, debout" : (g_calHint == 2 ? L"Levez les bras à hauteur des épaules, bien écartés" : L"Prêt")));
    SelectObject(dc, fG); SetTextColor(dc, cVal); DrawTextW(dc, hint, -1, &hr, DT_CENTER | DT_NOPREFIX);
    RECT bar{ 400, 1040, CAL_W - 400, 1090 };
    Box(dc, bar, Ref(CELL)); Frame(dc, bar, Ref(SILVER_LO), 2);
    int w = (int)((bar.right - bar.left - 8) * (g_calPct / 50.f)); if (w > 0) Box(dc, RECT{ bar.left + 4, bar.top + 4, bar.left + 4 + w, bar.bottom - 4 }, Ref(CYAN_HI));
    SelectObject(dc, fS); SetTextColor(dc, cDim); RECT fr{ 250, 1120, CAL_W - 250, 1170 }; DrawTextW(dc, L"B : passer le calibrage", -1, &fr, DT_CENTER | DT_NOPREFIX);
  }
  ModifyWorldTransform(dc, nullptr, MWT_IDENTITY); GdiFlush();
  const UINT32* s = (const UINT32*)bits;
  for (int i = 0; i < CAL_W * CAL_H; ++i) px[i] = 0xFF000000u | (s[i] & 0x00FFFFFFu);
  return true;
}
}

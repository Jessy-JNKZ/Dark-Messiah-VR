#pragma once
#include <windows.h>
#include <d3d11.h>

namespace dmvr {
// Demi-angles (radians) + pose d'un oeil utilisee pour le rendu (espace LOCAL, metres, quaternion x y z w).
struct StereoEye {
  float pos[3];
  float quat[4];
  float hh, hv;   // demi-FOV horizontal / vertical rendu
};

// Etat des manettes Touch (index 0 = gauche, 1 = droite). Poses "aim" dans l'espace LOCAL (m, quaternion x y z w).
struct VrInput {
  bool valid = false;
  float stick[2][2] = {}; float trigger[2] = {}, squeeze[2] = {};
  bool primary[2] = {}, secondary[2] = {}, thumbClick[2] = {}, menu = false;   // primary = X/A, secondary = Y/B
  bool poseValid[2] = {}; float pos[2][3] = {}, quat[2][4] = {};
  float gripPos[2][3] = {};
  bool gripValid[2] = {}; float gripQuat[2][4] = {};   // orientation de la prise (grip) : -Z = axe d'un objet tenu dans le poing (lame)
  bool bodyValid[2] = {}; float shoulder[2][3] = {}, elbow[2][3] = {};   // suivi du corps (XR_FB_body_tracking) : epaule et coude de chaque bras, espace LOCAL (m)
};
bool Xr_GetInput(VrInput* out);
void Xr_SetStabilize(float s);              // 0..1 : suppression du tremblement des manettes
void Xr_SetHandWeight(int hand, float w);   // 0..1 : inertie de la main (poids de l'arme tenue)
void Xr_SetGripState(int s);   // libelle Grip : 0 deux mains libres, 1 gauche seule, 2 droite seule, 3 aucune
void Xr_SetWristShield(bool on);   // bouclier en main : les jauges passent du dos de la main au devant du poing, face au joueur
// Vibration de la manette (0 = gauche, 1 = droite) : amplitude 0..1, duree en ms. Appelable depuis n'importe quel thread.
void Xr_Haptic(int hand, float amplitude, int ms);
// Intensite globale des vibrations (0 = coupees, 1 = normal, jusqu'a 2).
void Xr_SetHapticGain(float g);
void Xr_SetVignette(bool on, float strength, float closing);   // vignette de confort
// Aide a l'ecran (bas a droite) : commandes de ce qu'on tient. A rappeler a chaque image, sinon elle disparait.
enum { WH_NONE, WH_MELEE, WH_SHIELD, WH_DAGGER, WH_BOW, WH_SPELL, WH_TK, WH_CARRY };
void Xr_SetWeaponHelp(int kind, bool gestures, bool heavy, bool parry);
void Xr_SetWeaponHelpOn(bool on);
void Xr_SetShowFps(bool on);                                   // compteur de FPS en haut a droite
void Xr_GetFps(int* fps, int* w, int* h);                   // images/s mesurees et taille rendue par le jeu
void Xr_SetBowGaugeOn(bool on);                                // jauge de charge de l arc (option)
void Xr_SetBowGaugeFast(bool fast);                           // tir enchaine (Archerie 3) : jauge doree
void Xr_SetBowGauge(float frac);                               // progression 0..1+ ; < 0 = masquee
void Xr_SetBladeOn(bool on);                                   // barre de charge / lueur de parade sur la lame
void Xr_SetStealth(float v);      // jauge de furtivite au centre (0..1) ; < 0 = masquee
void Xr_SetVitals(float stam, float adr, bool ready);   // endurance et adrenaline (0..1 ; < 0 = masquee)
void Xr_SetBladeBar(float frac);                               // charge de l attaque lourde (>= 1 : prete) ; < 0 = masquee
void Xr_SetBladeParry(bool on);                                // lueur de parade

void Xr_SetBladeFrame(const float pos[3], const float quat[4], const float cpos[3], const float cquat[4]);   // repere de la lame (local manette) + pose de la manette
void Xr_SetBladePos(float x, float y, float z, float rx, float ry, float rz, float widthCm);   // jauge d epee sur la main droite (repere de la manette) : cm et degres
void Xr_SetBowFrame(const float pos[3], const float quat[4], const float cpos[3], const float cquat[4]);   // repere de l arc (local a la manette gauche) + pose de la manette a cet instant
void Xr_SetBowGaugePos(float xcm, float ycm, float lencm, float zcm, float rx, float ry, float rz);   // position (cm) et rotation (deg) de la jauge, repere de la manette de l arc
void Xr_SetComfortActivity(float a);   // 0..1 : deplacement / rotation en cours
// true si la derniere image soumise etait la vue 3D stereo (sinon menu).
bool Xr_StereoActive();
// Point vise par la manette sur le plan du menu (u,v dans 0..1, origine en haut a gauche). false si pas de menu/pose.
bool Xr_MenuPointer(int hand, float* u, float* v);
// Point vise sur le panneau de reglages VR (u,v 0..1) ; false si le rayon ne le touche pas.
bool Xr_UiPointer(int hand, float* u, float* v);
// Affiche le rayon de visee de la main droite (en jeu).
void Xr_SetAiming(bool on, int hand = 1, bool line = false);
// Axe de l'arc (main droite -> main gauche) : origine, direction (repere OpenXR) et quaternion (x,y,z,w) dont l'avant (-Z) suit cet axe.
bool Xr_BowAim(float o[3], float d[3], float q[4]);
bool Xr_LensRay(float o[3], float d[3]);   // axe vise par la loupe : la fleche corde tendue, sinon la main qui tient l'arc
// Active le mode pointage (rayon visible, HUD fixe dans la piece) pour la main donnee.
void Xr_SetPointing(bool on, int hand, bool menuKind);
// Menus (demarrage, pause) : distance, largeur (a plat) et incurvation, independantes du HUD.
void Xr_SetMenuLayout(float distance, float width, bool curved);
void Xr_SetWindowsFixedDir(bool fixed);   // true : menu de demarrage / calibrage dans la direction du recentrage Meta ; false : dans la direction du regard. Pause et inventaire : toujours face au joueur, droits
void Xr_SetEverInGame(bool on);   // une partie a ete lancee : les menus suivants sont des menus de pause (face au joueur)

bool Xr_QueryAdapter(LUID* luid);
bool Xr_CreateSession(ID3D11Device* dev);

// Mode "menu" : une texture BGRA affichee sur un quad devant le visage.
void Xr_FrameQuad(ID3D11DeviceContext* ctx, ID3D11Texture2D* src, UINT w, UINT h);
// Mode "monde" : deux textures (gauche/droite) soumises en couche de projection avec la pose de rendu.
// hud (optionnel) : texture BGRA avec alpha, affichee sur un quad devant le visage au-dessus de la scene.
bool Xr_FrameStereo(ID3D11DeviceContext* ctx, ID3D11Texture2D* const tex[2], const StereoEye eyes[2], ID3D11Texture2D* hud, UINT w, UINT h, UINT ew, UINT eh);   // w/h : HUD, ew/eh : yeux
void Xr_SetHudLayout(float distance, float width);
// Agrandissement du HUD en mode pointage (inventaire, menus).
void Xr_SetPointScale(float k);
// HUD en jeu : cylindre incurve autour de la tete (si l'extension est disponible) ou plan plat.
void Xr_SetHudCurved(bool on);
// Jauges PV/mana affichees sur le dos de la main gauche (en jeu uniquement).
void Xr_SetWristStats(bool show, float hp, float maxHp, float mana, float maxMana);
// Alertes sur l'anneau : lueur rouge des PV restants (0..1, pulsee par l'appelant), lueur bleue du mana restant (0..1).
void Xr_SetWristAlert(float hpGlow, float manaGlow);
// Placement des jauges dans le repere de la manette gauche : position (cm), largeur (cm), rotation X/Y/Z (deg).
// Roue de selection de la barre (9 cases) : ouverture/fermeture et contenu (items : 9 cases, ou nullptr pour garder).
struct BeltSlot;
void Xr_SetWheel(bool open, const BeltSlot* items);
// Case visee dans la roue (0..8), -1 si aucune (main au centre).
int Xr_WheelSel();
void Xr_SetWristLayout(float x, float y, float z, float width, float rx, float ry, float rz);

// Pose de la tete (espace LOCAL) pour la prochaine image. false si invalide.
bool Xr_GetHead(float pos[3], float quat[4]);
bool Xr_CalibPointer(int hand, float* u, float* v);   // le rayon de la manette sur la page de calibrage (u,v dans 0..1)
bool Xr_MenuPlaced();   // le menu du jeu est affiche et place dans la piece
bool Xr_EyeHeight(float* h);   // hauteur des yeux au-dessus du sol (m), faux si le sol n'est pas defini / valeur invraisemblable
bool Xr_GetHmdFov(float* halfH, float* halfV);   // demi-angles (rad) du champ de vision reel du casque (symetrique)
void Xr_TakeWaitStats(float* avgMs, int* n, float* periodMs);   // mesures : attente moyenne dans xrWaitFrame, nombre, periode du casque
// Pose d'un oeil (0=gauche, 1=droite) pour l'image en cours de rendu + FOV horizontal total (rad) propose par le casque.
bool Xr_GetEyePose(int eye, float pos[3], float quat[4], float* hfovTotal);
void Xr_Shutdown();
}

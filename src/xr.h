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
  bool gripValid[2] = {}; float gripQuat[2][4] = {};   // orientation de la prise (grip) : -Z = axe d'un objet tenu dans le poing (lame)
  bool bodyValid[2] = {}; float shoulder[2][3] = {}, elbow[2][3] = {};   // suivi du corps (XR_FB_body_tracking) : epaule et coude de chaque bras, espace LOCAL (m)
};
bool Xr_GetInput(VrInput* out);
// Vibration de la manette (0 = gauche, 1 = droite) : amplitude 0..1, duree en ms. Appelable depuis n'importe quel thread.
void Xr_Haptic(int hand, float amplitude, int ms);
// Intensite globale des vibrations (0 = coupees, 1 = normal, jusqu'a 2).
void Xr_SetHapticGain(float g);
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
// Active le mode pointage (rayon visible, HUD fixe dans la piece) pour la main donnee.
void Xr_SetPointing(bool on, int hand, bool menuKind);
// Menus (demarrage, pause) : distance, largeur (a plat) et incurvation, independantes du HUD.
void Xr_SetMenuLayout(float distance, float width, bool curved);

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

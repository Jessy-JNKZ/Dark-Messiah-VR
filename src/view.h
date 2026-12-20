#pragma once
#include <windows.h>
#include "xr.h"

namespace dmvr {
// Tente d'installer le hook de ClientModeShared::OverrideView (client.dll). A appeler a chaque frame tant que pas installe.
void View_Poll(int frameNo);
void View_SetEnabled(bool on);
// stereo : rendu alterne oeil gauche/droit ; hfovDeg : 0 = auto (FOV du casque) ; fovModel : 0 = fov horizontal direct, 1 = fov 4:3 puis Hor+
void View_Configure(bool stereo, float hfovDeg, int fovModel, float unitsPerMeter);
// hideViewmodel : masque bras/arme du joueur ; extraCmds : commandes console supplementaires (separees par ;)
void View_SetFitHmd(bool on);
void View_SetRoomScale(bool on, float deadzoneM);   // le corps du personnage suit les deplacements reels de la tete
bool View_AddBodyYaw(float deg);   // rotation du corps demandee par le joueur ; false si la vue ne tient pas encore l'orientation
void View_SetBodyYaw(float deg);   // impose l'orientation du corps (restauration apres un menu)
void View_SetModelScale(float s);      // echelle du modele 3D du personnage (1 = normal ; < 1 : la camera est plus haute par rapport au buste)
void View_SetSpellBodyBack(float cm);    // avec un sort et a l'arret : recul du corps
void View_SetShoulderDrop(float cm);   // epaules du joueur sous les yeux (cm)
void View_CountDip();                          // diagnostic : compte les appels DrawIndexedPrimitive
bool View_InDrawVM();                        // vrai pendant le dessin du modele de vue (bras + arme)
bool View_VmDrawSkip(unsigned nv, unsigned pc);   // diagnostic : faut-il sauter ce dessin ? (note aussi sa forme)
void View_SetShoulderBackWeapon(float cm);   // recul supplementaire des epaules quand une arme est tenue (cm)
void View_SetHideWeaponArms(bool on);   // cache les bras du modele de vue (arme) : seuls les bras du corps restent visibles
void View_SetUserEye(float m);     // hauteur des yeux du joueur debout (m) ; 0 = echelle par defaut
void View_SetUserReach(float m);   // portee mesuree du joueur (m, epaule -> manette) ; 0 = bras du modele inchanges
void View_SetArmAdjust(float k);   // ajustement fin de la portee (1 = aucun)
void View_SetWeaponAdj(int kind, float rx, float ry, float rz, float px, float py, float pz);   // 0 epee, 1 dague droite, 2 baton, 3 bouclier, 4 dague gauche
bool View_BowAxisXr(float o[3], float d[3]);   // axe de la fleche et point d'encoche (repere OpenXR), faux hors tir
bool View_AimTargetRect(float* cx, float* cy, float* w, float* h);   // cadre d'objet dessine par le jeu (centre/taille, 0..1 de l'ecran)
int  View_UseTarget(wchar_t* name, int n);   // cible "action possible" du joueur : 0 aucune, 1 objet, 2 PNJ ; nom affiche (peut etre vide)
bool View_AimTarget();           // vrai si le jeu designe un objet utilisable (HudActionIcon visible)
void View_SetHideAim(bool on);   // masque le reticule et le cadre des objets vises du HUD du jeu (panneaux VGUI)   // champ de vision = celui du casque (rendu adapte)
void View_ConfigureConsole(bool hideViewmodel, const char* extraCmds);
// true si la vue 3D du monde est active (sinon menus)
bool View_InWorld();
void View_SetParryAnim(bool on);    // parade aux touches : animation d'origine du jeu
bool View_Cinematic();             // cinematique du jeu en cours, a montrer sur ecran plat
void View_SetCineFlat(bool on);
int View_HintRects(int (*out)[4], int max);    // messages du jeu (quetes, conseils) affiches en ce moment
int View_SheetFills(int (*out)[4], int max);   // fonds que la fiche du personnage dessine en ce moment (infobulles)
bool View_EntityModel(void* ent, char* out, int n);   // chemin du modele d'une entite cliente
bool View_ShieldHeld();   // un bouclier est accroche a la main gauche du joueur
int  View_GameUIVisible();   // 1 = menu du jeu affiche (demarrage, pause), 0 = non (jeu, cinematique), -1 = inconnu
// hand = true : c'est le lacet de la main droite (visee) qui est reporte, sinon celui de la tete.
// Le lacet de la tete est reporte dans les angles du joueur (deplacement/attaque dans la direction du regard).
void View_SetFollowHead(bool on, int hand);
void View_SetBowHideMask(unsigned m);
// Inclinaison de l'arc tendu autour de la ligne de visee (degres, 0 = branches verticales).
void View_SetBowCant(float deg);
// Correction d'orientation de l'arc (degres, repere de l'arc) : drawn 0 = arc en main, 1 = corde tiree.
void View_SetBowRot(int drawn, float x, float y, float z);
// Recul (cm) du point ou la corde est accrochee, le long de la fleche (positif = vers l'arriere).
void View_SetBowNock(float cm);
void View_SetArrowOffset(float x, float y, float z);   // decalage du point de depart de la fleche (cm, axes du monde)
void View_SetArrowMove(int mode);
void View_SetSrvDiag(bool on);
// Ecart (cm) entre la main droite et la fleche/corde, le long de la fleche (positif = vers l'arc, la corde passe dans les doigts).
void View_SetBowHandGap(float cm);
bool View_Carrying();    // un objet est tenu a la main (sans telekinesie)
void View_StartThrow();  // il va etre lance : garder l'animation d'origine
void View_StartDraw();    // sortie d'arme ou de sort : animation d'origine du jeu
bool View_TkHolding();   // la telekinesie tient un objet
void View_TkDrop();      // demande de le poser (sans le lancer)
bool View_TkDropped();   // l'objet vient d'etre pose
void View_SetSpellOrigin(bool fromHand, float fwdCm, float rightCm, float upCm, float pitchDeg, float yawDeg);   // depart des sorts depuis la main droite
void View_SetBowPos(float x, float y, float z);
void View_ConfigureBow(bool flip, float reachCm, float gain, int strBone, int hide);
// Champ de vision horizontal rendu (degres, 0 = auto).
void View_SetHFov(float deg);
// Derniere origine de vue du jeu (avant modification par le mod).
bool View_GetBaseOrigin(float o[3]);
// Bras/arme du joueur places sur la manette. offsets en cm dans le repere de l'arme (devant, gauche, haut), pitch en degres.
void View_ConfigureHand(bool on, float offF, float offL, float offU, float pitchDeg);
// Point de la main place sur la manette : 0 = poignet, 0..1 = de l'os de la main vers la base du majeur (paume).
void View_SetPalm(float k);
// Correction d'orientation d'une main (degres, repere de la manette) : armed 0 = mains nues, 1 = avec arme ; hand 0 = gauche, 1 = droite.
void View_SetDrawHand(int hand, float px, float py, float pz, float rx, float ry, float rz);
void View_SetFingers(bool on, bool invert, float amp);
void View_SetHandRot(int armed, int hand, float roll, float pitch, float yaw);
void View_SetBackbuffer(UINT w, UINT h);
// A appeler a chaque Present : indique si l'image qui vient d'etre rendue etait une vue 3D stereo (et pour quel oeil).
bool View_ConsumeFrame(StereoEye* out, int* eye);
long View_DipTotal();   // appels de dessin D3D9 depuis le lancement
void View_SetNockAnim(bool on);   // encochage : animation d'origine du jeu (la main va chercher la fleche)
bool View_BowDraw(float* frac, bool* fast);   // tension reelle de la corde lue dans le jeu ; fast = tir enchaine
}

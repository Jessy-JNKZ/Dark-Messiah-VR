#pragma once
#include <windows.h>
#include <d3d9.h>

namespace dmvr {
void Bridge_SetDevice(IDirect3DDevice9* dev);
void Bridge_SetFilter(int aniso, float bias);   // filtrage anisotrope (1 = jeu) et biais de mip (negatif = plus net)
bool Desk_CursorScale(HWND w, float* sx, float* sy, POINT* o);   // bureau annonce plus grand : facteurs d etirement du curseur
int Desk_RealMetric(int n);
IDirect3DDevice9* Bridge_Device();
// Appele a chaque Present (avant l'original).
void Bridge_OnFrame(IDirect3DDevice9* dev, bool deviceIsEx);
bool Bridge_InStereo();
bool Bridge_GetSize(UINT* w, UINT* h);   // taille de l'image du jeu (back buffer)   // derniere image capturee = rendu stereo (en jeu)
// Appele par le hook de CEngineVGui::Paint au debut du dessin 2D d'une frame stereo :
// copie la scene 3D seule puis efface le backbuffer pour que le HUD/menus soient dessines sur fond transparent.
bool Bridge_SplitScene();
// A appeler AVANT Reset : les ressources D3DPOOL_DEFAULT doivent etre liberees.
void Bridge_ReleaseD3D9();
// Anticrenelage FXAA sur la scene 3D (strength 0..1).
void Bridge_SetFxaa(bool on, float strength, float threshold, float sharpen);
void Bridge_SetFsr(bool on, float scale, float sharpness);   // upscaling FSR 1 : facteur de sortie, nettete 0..1
void Bridge_SetHudLayout(float distance, float width);
// Rendu du HUD dans le casque : luminosite (gain des couleurs) et opacite (gain de l'alpha), 1 = comme dans le jeu.
// Icone de la case k (0..8) de la barre d'objets, decoupee dans le HUD : BELT_ICON_W x BELT_ICON_H pixels BGR (fond noir).
const int BELT_ICON_W = 80, BELT_ICON_H = 76;
bool Bridge_GetBeltIcon(int k, UINT32* out);
// Autorise le decoupage des icones (en jeu, hors menus/inventaire).
void Bridge_SetBeltGrab(bool on);
// Affiche (true) ou masque (false, defaut) les jauges PV/mana et la barre d'objets du jeu dans le HUD du casque (en jeu seulement).
void Bridge_SetGameBars(bool show);
void Bridge_SetInventoryBack(bool open);   // inventaire ouvert : fond sombre derriere ses panneaux
struct InvCell;
void Bridge_SetInventoryCells(const InvCell* cells);   // 48 cases de l'inventaire a redessiner
void Bridge_SetInventoryBackOn(bool on);  // reglage du panneau
// Indicateur d'attaque lourde dans le HUD : charge (0..1, < 0 = masque) puis, une fois prete, temps restant avant le depart
// automatique (1..0).
void Bridge_SetHeavy(float charge, float remain);
// Barre de progression de l'attaque lourde dans le HUD (en plus du halo) : desactivee par defaut.
void Bridge_SetHeavyBar(bool on);
void Bridge_SetBowGauge(bool on);        // jauge de charge de l arc
void Bridge_SetHeavyMode(bool bow);      // l indicateur de charge sert a l arc (true) ou a l attaque lourde (false)
// Parade en cours (geste ou gachette) : halo bleu sur le pourtour de la vision.
void Bridge_SetParry(bool on);
// Alertes : halo rouge (PV bas, intensite deja pulsee par l'appelant) et bleu (mana basse), 0 = aucun.
void Bridge_SetAlerts(float lowHp, float lowMana);
// DIAG : enregistre la prochaine image du HUD (hud_capture_N.bmp dans le dossier du mod).
void Bridge_RequestHudDump();
void Bridge_SetHudLook(float brightness, float opacity, bool fix);
}

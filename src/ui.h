#pragma once
#include <windows.h>
namespace dmvr {
const int UI_W = 960, UI_H = 1120;
const int CAL_W = 1600, CAL_H = 1200;   // page de calibrage (pleine vue)
// Panneau de reglages VR (dessine par le mod, affiche a cote du menu en mode pointage). iniPath : fichier de configuration.
void Ui_Init(const wchar_t* iniPath);
void Ui_SetSuppressed(bool on);   // cache le panneau (cinematiques, chargements)
bool Ui_Suppressed();
bool Ui_Visible();
void Ui_Close();   // referme le panneau (y compris appele a la demande en jeu)
// Taille (pixels) de la partie de la texture actuellement utilisee : bouton replie ou panneau complet.
void Ui_ViewSize(int* w, int* h);
bool Ui_IsOpen();
// Contexte ou le panneau s'affiche par defaut (menus) ; ailleurs (inventaire) il reste masque sauf demande explicite (clic stick gauche).
void Ui_SetAllowed(bool on);
// Arme en main (page « arme tenue ») : 0 epee, 1 dagues, 2 baton, 3 epee et bouclier, 5 arc, -1 rien.
void Ui_SetHeldWeapon(int kind);
void Ui_Toggle();
// Fait defiler le panneau ouvert de d lignes (negatif = vers le haut).
void Ui_Scroll(int d);
// Redessine si necessaire dans px (UI_W x UI_H, BGRA). Retourne true si le contenu a change (ou premier appel).
bool Ui_Render(UINT32* px);
// u,v dans 0..1 (v < 0 : rien de pointe)
void Ui_Hover(float u, float v);
void Ui_Click(float u, float v);
// Pointeur complet (survol + clic + glisser des curseurs et de la barre de defilement) ; trig = gachette enfoncee.
void Ui_Pointer(float u, float v, bool trig);
bool Ui_Dragging();
// Calibrage des bras. state : 0 aucun, 1 attente des gestes, 2 mesure, 3 termine ; progress 0..1 ; hint : 0 ok, 1 gachettes, 2 bras ; cm : portee affichee.
void Ui_SetCalib(int state, float progress, int hint, float cm, int trig = 0);   // state 5 : chargement ; trig : bit0 gachette gauche, bit1 droite pressees
int  Ui_CalibPick(float u, float v);     // case visee dans la page de posture : 0 debout, 1 assis, -1 aucune
void Ui_SetCalibPosture(bool standing);   // posture choisie sur la page : silhouette des pages suivantes
void Ui_SetCalibCursor(float u, float v);   // curseur de la manette sur la page (u < 0 : aucun)
bool Ui_CalibActive();                 // la page de calibrage est affichee
bool Ui_RenderCalib(UINT32* px, float aspect);       // dessine la page (CAL_W x CAL_H, opaque) ; vrai si le contenu a change
bool Ui_CalibWanted();     // le bouton du panneau a ete presse (consomme la demande)
bool Ui_Calibrated();      // une portee est enregistree
void Ui_SaveReach(float m, bool standing, float heightM);
}

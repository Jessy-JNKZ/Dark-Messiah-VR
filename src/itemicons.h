// Images d'origine des objets, lues dans les fichiers du jeu installe (rien n'est copie ni redistribue) : la liste
// scripts/hud_1600x1200/hud_items_1600x1200.txt donne, par nom de modele, la place de chaque objet dans hud/gui_1600_1200.vtf.
#pragma once
#include <windows.h>

namespace dmvr {
// model : chemin ou nom du modele ("Items\Weapons\Bow_Long\Bow_Long.mdl" ou "bow_long"). Rend des pixels BGRA pre-multiplies,
// valables tant que le jeu tourne. false : pas d'image pour ce modele. A n'appeler que d'un seul fil (le premier appel charge).
bool ItemIcon_Get(const char* model, const UINT32** px, int* w, int* h);
// Parcours de toutes les images (k = 0, 1...) ; false au-dela de la derniere.
bool ItemIcon_At(int k, const char** name, const UINT32** px, int* w, int* h);
void ItemIcon_SetRoot(const wchar_t* gameDir);   // essais hors jeu ; par defaut le dossier de l'executable
}

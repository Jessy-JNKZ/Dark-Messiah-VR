#pragma once
#include <windows.h>

// Pack de textures HD optionnel (Dark Messiah Enhanced) : le joueur depose les zips dans <mod>\textures_hd,
// le menu VR les decompresse dans <mod>\textures_hd\files et ajoute ce dossier aux chemins de recherche du jeu
// (mm\gameinfo.txt, juste apres "Game mm" : sauvegardes et reglages restent dans mm). Effet au lancement suivant.
namespace dmvr {
enum TexState { TEX_MISSING, TEX_READY, TEX_INSTALLING, TEX_INSTALLED, TEX_ERROR };
void Tex_Init(const wchar_t* iniPath);
unsigned Tex_Seq();                    // change a chaque evolution de l'etat (rafraichissement du menu) ; rescanne le dossier
int  Tex_State();
void Tex_Status(wchar_t* buf, size_t n);   // texte d'etat pour le menu
int  Tex_Progress();                   // 0..100 pendant l'installation
bool Tex_Enabled();
void Tex_SetEnabled(bool on);
void Tex_Install();                    // lance l'installation en arriere-plan
}

#pragma once
#include <windows.h>
namespace dmvr {
constexpr int LOGO_S = 256;
// Emblem du mod (256x256, BGRA pre-multiplie), embarque dans la DLL (res/logo_256.bgra). nullptr si absent.
const UINT32* Logo_Pixels();
// Copie l'emblem avec une opacite globale 0..1 (pre-multiplie).
void Logo_Faded(float a, UINT32* out);
// Dessine l'emblem dans un DC GDI (zone carree x,y,size) avec AlphaBlend.
void Logo_Draw(HDC dc, int x, int y, int size);
void Icon_Draw(HDC dc, int index, int x, int y, int size);   // icones du menu (res/menu_icons.bgra, 7 x 96x96)
void Logo_DrawW(HDC dc, int x, int y, int w, int h);   // idem avec largeur et hauteur distinctes
}

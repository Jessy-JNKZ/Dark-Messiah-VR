// Icones des commandes (assets/icons, deployees dans <mod>/icons) : chargees par WIC, pre-multipliees, posees sur une texture.
#pragma once
#include <windows.h>

// Pose l'icone <nom>.png, mise a l'echelle size x size, en (x, y) sur une image BGRA pre-multipliee. false si illisible.
bool Icons_Blend(UINT32* dst, int dstW, int dstH, int x, int y, int size, const wchar_t* name);

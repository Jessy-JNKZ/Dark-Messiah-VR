// Cases de l'inventaire redessinees par-dessus celles du jeu : fond net, cadre argent et image d'origine de l'objet. Le jeu garde
// toute la main (glisser, equiper, utiliser) : son image est reposee par-dessus (le plus clair l'emporte), ce qui conserve le
// survol, les teintes "inutilisable", les quantites, l'objet traine et les infobulles. Positions : scripts/hud_1600x1200/
// mm_charsheet_positions.txt, verifiees sur une image relevee en 1850x1920.
#pragma once
#include <cstring>
#include "itemicons.h"

namespace dmvr {
static const int INV_CELLS = 48;   // 0-38 : sac (13 x 3), 39-47 : barre ; meme numero que la case de l'objet dans le jeu
struct InvCell { bool used; char model[96]; };

inline void InvCellRef(int i, int& x, int& y) {
  static const int X[13] = { 54, 147, 244, 340, 434, 529, 626, 722, 817, 912, 1008, 1104, 1200 };
  if (i < 39) { x = X[i % 13]; y = i < 13 ? 180 : i < 26 ? 263 : 345; }
  else { x = X[i - 39]; y = 57; }
}

// L'inventaire est-il a l'ecran ? On cherche ses deux frises (au-dessus de la barre, sous le sac) aux positions attendues.
inline bool InvVisible(const unsigned char* src, int pitch, int w, int h) {
  const int ox = w / 2 - 668, oy = h - 467;
  if (ox < 0 || oy < 0) return false;
  auto band = [&](int x0, int x1, int y0, int y1) {
    int hit = 0, all = 0;
    for (int x = ox + x0; x < ox + x1 && x < w; x += 4) {
      ++all;
      for (int y = oy + y0; y < oy + y1 && y < h; ++y) {
        const unsigned char* p = src + (size_t)y * pitch + x * 4;
        if (p[0] > 30 && p[1] > 30) { ++hit; break; }
      }
    }
    return all && hit * 100 >= all * 70;
  };
  return band(80, 880, 9, 35) && band(80, 1200, 440, 464);
}

static const int INV_W = 88, INV_H = 76;

// Notre case (fond, cadre, image de l'objet), calculee seulement quand son contenu change.
inline void InvCellArt(const InvCell& cell, UINT32* out) {
  const UINT32* ic = nullptr; int iw = 0, ih = 0;
  if (cell.used && cell.model[0] && !ItemIcon_Get(cell.model, &ic, &iw, &ih)) ic = nullptr;
  float s = 1.f; if (ic) { const float a = (float)INV_W / iw, b = (float)INV_H / ih; s = a < b ? a : b; }
  const float ix = (INV_W - iw * s) * 0.5f, iy = (INV_H - ih * s) * 0.5f;
  for (int j = 0; j < INV_H; ++j) for (int i = 0; i < INV_W; ++i) {
    const bool edge = i < 3 || j < 3 || i >= INV_W - 3 || j >= INV_H - 3;
    unsigned r, g, b;
    if (edge) { r = 86; g = 88; b = 92; }
    else if (cell.used) { r = 54; g = 56; b = 60; }
    else { r = 20; g = 20; b = 22; }
    if (ic && !edge) {   // image de l'objet, lissee
      const float u = (i + 0.5f - ix) / s - 0.5f, v = (j + 0.5f - iy) / s - 0.5f;
      if (u > -1.f && v > -1.f && u < iw && v < ih) {
        const int u0 = (int)(u + 1.f) - 1, v0 = (int)(v + 1.f) - 1; const float fu = u - u0, fv = v - v0;
        float acc[4] = {};
        for (int k = 0; k < 4; ++k) {
          const int U = u0 + (k & 1), V = v0 + (k >> 1); if (U < 0 || V < 0 || U >= iw || V >= ih) continue;
          const float wt = ((k & 1) ? fu : 1.f - fu) * ((k >> 1) ? fv : 1.f - fv); const UINT32 q = ic[(size_t)V * iw + U];
          for (int n = 0; n < 4; ++n) acc[n] += wt * ((q >> (n * 8)) & 255);
        }
        const float inv = 1.f - acc[3] / 255.f;
        const float nb = acc[0] * 1.2f + b * inv, ng = acc[1] * 1.2f + g * inv, nr = acc[2] * 1.2f + r * inv;
        b = nb > 255.f ? 255u : (unsigned)nb; g = ng > 255.f ? 255u : (unsigned)ng; r = nr > 255.f ? 255u : (unsigned)nr;
      }
    }
    out[j * INV_W + i] = b | (g << 8) | (r << 16);
  }
}

// src : image du jeu (BGRA, fond noir) ; dst : interface composee (pre-multipliee) ; tone : luminosite reglee, par valeur.
inline void InvDraw(const unsigned char* src, int pitch, unsigned* dst, int w, int h, const InvCell* cells, const unsigned char tone[256]) {
  if (!InvVisible(src, pitch, w, h)) return;
  static UINT32 art[INV_CELLS][INV_W * INV_H]; static InvCell shown[INV_CELLS]; static bool made[INV_CELLS];
  const int ox = w / 2 - 668, oy = h - 467;
  for (int c = 0; c < INV_CELLS; ++c) {
    if (!made[c] || shown[c].used != cells[c].used || strncmp(shown[c].model, cells[c].model, sizeof shown[c].model)) {
      shown[c] = cells[c]; made[c] = true; InvCellArt(cells[c], art[c]);
    }
    int rx, ry; InvCellRef(c, rx, ry);
    for (int j = 1; j < INV_H - 1; ++j) {
      const int Y = oy + ry + j; if (Y < 0 || Y >= h) continue;
      const unsigned char* sp = src + (size_t)Y * pitch;
      for (int i = 1; i < INV_W - 1; ++i) {
        const int X = ox + rx + i; if (X < 0 || X >= w) continue;
        const UINT32 q = art[c][j * INV_W + i];
        unsigned b = q & 255, g = (q >> 8) & 255, r = (q >> 16) & 255;
        const unsigned char* p = sp + X * 4;
        const unsigned gb = tone[p[0]], gg = tone[p[1]], gr = tone[p[2]];
        if (gb > b) b = gb; if (gg > g) g = gg; if (gr > r) r = gr;
        if (gr > gg + 10 && gr > gb + 10) { r += gr - gg; if (r > 255) r = 255; }   // teinte rouge du jeu : objet inutilisable
        dst[(size_t)Y * w + X] = b | (g << 8) | (r << 16) | (242u << 24);
      }
    }
  }
}
}

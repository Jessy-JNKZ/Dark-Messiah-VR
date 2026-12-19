// Cases de l'inventaire redessinees par-dessus celles du jeu : fond net, cadre argent et image d'origine de l'objet. Le jeu garde
// toute la main (glisser, equiper, utiliser) : son image est reposee par-dessus (le plus clair l'emporte), ce qui conserve le
// survol, les teintes "inutilisable", les quantites, l'objet traine et les infobulles. Positions : scripts/hud_1600x1200/
// mm_charsheet_positions.txt, verifiees sur une image relevee en 1850x1920.
#pragma once
#include <cmath>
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

// Fiche du personnage (a droite, au-dessus du sac). Le jeu dessine les objets equipes en 88x76, 3 px a gauche et 6 px sous le coin
// de leur case : on les reconnait en comparant cette zone aux images d'origine, puis on les redessine comme ceux du sac.
static const int EQ_DX = -3, EQ_DY = 6;

// Nom de l'image d'origine qui correspond a la zone (chaine vide si aucune : case vide ou image inconnue).
inline const char* EquipMatch(const unsigned char* src, int pitch, int x0, int y0) {
  float zone[38 * 44]; int n = 0; float sz = 0;
  for (int j = 8; j < INV_H - 6; j += 2) for (int i = 6; i < INV_W - 4; i += 2) {   // sans le cadre de la case, clair
    const unsigned char* p = src + (size_t)(y0 + j) * pitch + (x0 + i) * 4;
    zone[n] = (p[0] + 2 * p[1] + p[2]) * 0.25f; sz += zone[n++];
  }
  float zz = 0; for (int k = 0; k < n; ++k) { zone[k] -= sz / n; zz += zone[k] * zone[k]; }
  const char* best = ""; float score = 0.85f;   // en dessous : pas assez ressemblant
  const char* name; const UINT32* px; int iw, ih;
  for (int k = 0; zz > 1.f && ItemIcon_At(k, &name, &px, &iw, &ih); ++k) {
    if (iw != INV_W || ih != INV_H) continue;
    float sa = 0, saa = 0, sab = 0; int m = 0;
    for (int j = 8; j < INV_H - 6; j += 2) for (int i = 6; i < INV_W - 4; i += 2) {   // sans le cadre de la case, clair
      const UINT32 q = px[j * INV_W + i];
      const float a = ((q & 255) + 2 * ((q >> 8) & 255) + ((q >> 16) & 255)) * 0.25f;
      sa += a; saa += a * a; sab += a * zone[m++];
    }
    const float d = (saa - sa * sa / m) * zz; if (d <= 0.f) continue;
    if (sab > 0.f && sab * sab > score * score * d) { score = sab / sqrtf(d); best = name; }
  }
  return best;
}

// Une case de la fiche : fond net, cadre, image d'origine si connue, puis l'image du jeu (le plus clair l'emporte).
inline void SheetCell(const unsigned char* src, int pitch, unsigned* dst, int w, int h, int x0, int y0, int cw, int ch,
                      const unsigned char tone[256], const char* model, const UINT32* art) {
  for (int j = 1; j < ch - 1; ++j) {
    const int Y = y0 + j; if (Y < 0 || Y >= h) continue;
    const unsigned char* sp = src + (size_t)Y * pitch;
    for (int i = 1; i < cw - 1; ++i) {
      const int X = x0 + i; if (X < 0 || X >= w) continue;
      const bool edge = i < 3 || j < 3 || i >= cw - 3 || j >= ch - 3;
      unsigned b = edge ? 92u : model[0] ? 60u : 22u, g = edge ? 88u : model[0] ? 56u : 20u, r = edge ? 86u : model[0] ? 54u : 20u;
      const int u = i - EQ_DX, v = j - EQ_DY;
      if (!edge && model[0] && u >= 3 && v >= 3 && u < INV_W - 3 && v < INV_H - 3) { const UINT32 q = art[v * INV_W + u]; b = q & 255; g = (q >> 8) & 255; r = (q >> 16) & 255; }
      const unsigned char* p = sp + X * 4;
      const unsigned k = model[0] ? 4 : 5;   // sans image d'origine, celle du jeu est un peu eclaircie
      unsigned gb = tone[p[0]] * k / 4, gg = tone[p[1]] * k / 4, gr = tone[p[2]] * k / 4;
      if (gb > 255) gb = 255; if (gg > 255) gg = 255; if (gr > 255) gr = 255;
      if (gb > b) b = gb; if (gg > g) g = gg; if (gr > r) r = gr;
      dst[(size_t)Y * w + X] = b | (g << 8) | (r << 16) | (242u << 24);
    }
  }
}
inline void SheetDraw(const unsigned char* src, int pitch, unsigned* dst, int w, int h, const unsigned char tone[256]) {
  const int ex = w / 2 + 237, ey = h - 905;   // origine "Equipment" du fichier de positions
  const int sx = w / 2 + 235, sy = h - 793;   // origine "Skills" (statistiques et competences)
  static const int EQ[4] = { 40, 128, 218, 308 }, ST[4] = { 38, 124, 213, 302 };
  if (ex < 2 || ex + EQ[3] + 88 >= w || ey < 0 || ey + 22 + EQ_DY + INV_H >= h) return;
  static unsigned sig[4]; static char model[4][96]; static UINT32 art[4][INV_W * INV_H];
  for (int k = 0; k < 4; ++k) {
    const int x = ex + EQ[k], y = ey + 22 + (k == 3);   // l'anneau : 1 px plus bas dans le fichier de positions
    unsigned s = 2166136261u;   // la comparaison n'est refaite que si la zone change
    for (int j = 0; j < INV_H; j += 3) for (int i = 0; i < INV_W; i += 3) s = (s ^ *(const unsigned*)(src + (size_t)(y + EQ_DY + j) * pitch + (x + EQ_DX + i) * 4)) * 16777619u;
    if (s != sig[k]) { sig[k] = s; strncpy_s(model[k], EquipMatch(src, pitch, x + EQ_DX, y + EQ_DY), _TRUNCATE);
      if (model[k][0]) { InvCell c{}; c.used = true; strncpy_s(c.model, model[k], _TRUNCATE); InvCellArt(c, art[k]); } }
    SheetCell(src, pitch, dst, w, h, x, y, 88, 89, tone, model[k], art[k]);
  }
  for (int k = 0; k < 4; ++k) SheetCell(src, pitch, dst, w, h, sx + ST[k], sy - 196, 86, 92, tone, "", nullptr);
  for (int Y = sy + 2; Y < sy + 372; ++Y) {   // sous les cases d'equipement : titre, onglets et arbre des competences
    if (Y < 0 || Y >= h) continue;
    for (int X = sx + 42; X < sx + 398 && X < w; ++X) {
      unsigned& d = dst[(size_t)Y * w + X]; const unsigned a = d >> 24;
      unsigned o = a << 24;
      for (int sh = 0; sh < 24; sh += 8) { unsigned v = ((d >> sh) & 255) * 5 / 4; if (v > a) v = a; o |= v << sh; }
      d = o;
    }
  }
}

// Infobulle : fenetre opaque sur le fond que le jeu dessine, pour que rien ne transparaisse sous le texte.
inline void TipDraw(const unsigned char* src, int pitch, unsigned* dst, int w, int h, const int r[4]) {
  const int x0 = r[0] - 14 > 0 ? r[0] - 14 : 0, y0 = r[1] - 10 > 0 ? r[1] - 10 : 0, x1 = r[2] + 14 < w ? r[2] + 14 : w, y1 = r[3] + 10 < h ? r[3] + 10 : h;
  for (int Y = y0; Y < y1; ++Y) {
    const unsigned char* sp = src + (size_t)Y * pitch;
    for (int X = x0; X < x1; ++X) {
      const bool edge = X - x0 < 3 || Y - y0 < 3 || x1 - X <= 3 || y1 - Y <= 3;
      unsigned v[3] = { 16, 16, 17 };
      if (edge) { v[0] = 177; v[1] = 174; v[2] = 172; }
      else {   // texte du jeu : clair, on efface les restes sombres des dessins situes dessous
        const unsigned char* p = sp + X * 4; unsigned m = p[0] > p[1] ? p[0] : p[1]; if (p[2] > m) m = p[2];
        if (m > 70) { const unsigned t = (m - 70) * 255 / 110, k = t > 255 ? 255 : t;
          for (int c = 0; c < 3; ++c) { const unsigned tx = p[c] * 255u / m; v[c] = (tx * k + v[c] * (255 - k)) / 255; } }
      }
      dst[(size_t)Y * w + X] = v[0] | (v[1] << 8) | (v[2] << 16) | (250u << 24);
    }
  }
}

// src : image du jeu (BGRA, fond noir) ; dst : interface composee (pre-multipliee) ; tone : luminosite reglee, par valeur.
inline void InvDraw(const unsigned char* src, int pitch, unsigned* dst, int w, int h, const InvCell* cells, const unsigned char tone[256]) {
  if (!InvVisible(src, pitch, w, h)) return;
  static UINT32 art[INV_CELLS][INV_W * INV_H]; static InvCell shown[INV_CELLS]; static bool made[INV_CELLS];
  const int ox = w / 2 - 668 - 2, oy = h - 467 - 2;   // le jeu dessine ses images 2 px plus haut et a gauche que la case du fichier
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
  SheetDraw(src, pitch, dst, w, h, tone);
}
}

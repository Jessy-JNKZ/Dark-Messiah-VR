// Direction artistique commune (plaque de la main gauche, roue de selection, menu VR) : reprise de l'inventaire du jeu.
// Couleurs relevees sur l'inventaire : metal argent neutre, fonds gris fumee translucides, accent cyan, case choisie taupe.
#pragma once
#include <windows.h>
#include <cmath>
#include <cwchar>

namespace theme {
// metal (cadres, liseres)
const BYTE SILVER[3]    = { 172, 174, 177 };
const BYTE SILVER_HI[3] = { 232, 233, 235 };
const BYTE SILVER_LO[3] = {  86,  88,  92 };
// fonds
const BYTE PANEL[3]     = {  46,  48,  51 };   // panneau gris fumee
const BYTE PANEL_ROW[3] = {  38,  40,  43 };   // ligne alternee
const BYTE CELL[3]      = {  16,  16,  17 };   // case vide (presque noire, translucide)
const BYTE CELL_USED[3] = {  58,  60,  63 };   // case occupee
const BYTE SELECT[3]    = {  98,  82,  74 };   // case choisie (taupe chaud de l'inventaire)
const BYTE SELECT_HI[3] = { 128, 108,  96 };
// accents
const BYTE CYAN[3]      = {  28, 150, 182 };   // valeurs, objet actif
const BYTE CYAN_HI[3]   = { 110, 205, 232 };
const BYTE HP[3]        = { 168,  26,  28 };
const BYTE HP_DARK[3]   = {  48,  12,  12 };
const BYTE MANA[3]      = {  30, 150, 196 };
const BYTE MANA_DARK[3] = {  10,  40,  56 };
// texte
const BYTE TEXT[3]      = { 206, 208, 211 };
const BYTE TEXT_DIM[3]  = { 150, 152, 156 };

inline COLORREF Ref(const BYTE c[3]) { return RGB(c[0], c[1], c[2]); }

// Police de l'inventaire ("DM", fichiers du jeu mm\resource\DM*.ttf), chargee en prive pour le processus.
inline const char* Font() {
  static const char* name = nullptr;
  if (!name) {
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* sl = wcsrchr(exe, L'\\'); if (sl) *sl = 0;
    int ok = 0;
    const wchar_t* files[] = { L"DM.ttf", L"DMb.ttf", L"DMi.ttf" };
    for (const wchar_t* f : files) {
      wchar_t p[MAX_PATH]; swprintf_s(p, L"%s\\mm\\resource\\%s", exe, f);
      ok += AddFontResourceExW(p, FR_PRIVATE, nullptr) > 0;
    }
    name = ok ? "DM" : "Palatino Linotype";
  }
  return name;
}
inline HFONT MakeFont(int px, bool bold, bool italic = false, int esc = 0) {
  return CreateFontA(-px, 0, esc, esc, bold ? FW_BOLD : FW_NORMAL, italic, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, Font());
}

// Tresse (entrelacs simplifie) dans une bande horizontale [x0,x1] x [y0,y1] : deux filets + deux sinusoides croisees.
inline void BraidGdi(HDC dc, int x0, int y0, int x1, int y1) {
  HPEN pHi = CreatePen(PS_SOLID, 2, Ref(SILVER)), pLo = CreatePen(PS_SOLID, 1, Ref(SILVER_LO));
  HGDIOBJ o = SelectObject(dc, pHi);
  MoveToEx(dc, x0, y0, nullptr); LineTo(dc, x1, y0);
  MoveToEx(dc, x0, y1, nullptr); LineTo(dc, x1, y1);
  const float mid = (y0 + y1) * 0.5f, amp = (y1 - y0) * 0.5f - 3.f, per = (float)(y1 - y0) * 2.2f;
  for (int w = 0; w < 2; ++w) {
    SelectObject(dc, w ? pLo : pHi);
    for (int x = x0 + 2; x < x1 - 2; ++x) {
      float t = (x - x0) / per * 6.2831853f;
      int ya = (int)(mid + amp * sinf(t + (w ? 3.14159265f : 0.f))), yb = (int)(mid + amp * sinf(t + 0.08f + (w ? 3.14159265f : 0.f)));
      MoveToEx(dc, x, ya, nullptr); LineTo(dc, x + 1, yb);
    }
  }
  SelectObject(dc, o); DeleteObject(pHi); DeleteObject(pLo);
}
// Petit losange decoratif (coins des cadres).
inline void DiamondGdi(HDC dc, int cx, int cy, int r) {
  POINT pt[4] = { {cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy} };
  HBRUSH b = CreateSolidBrush(Ref(SILVER_HI)); HPEN p = CreatePen(PS_SOLID, 1, Ref(SILVER_LO));
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
  Polygon(dc, pt, 4);
  SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
}
}  // namespace theme

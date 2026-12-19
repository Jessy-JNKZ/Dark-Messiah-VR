// Endurance et adrenaline : deux barres fines sous le regard, affichees seulement quand elles servent.
// Meme direction artistique que les anneaux du HUD (theme.h). Image BGRA premultipliee.
#pragma once
#include <windows.h>
#include <cstring>
#include <cwchar>
#include "theme.h"

namespace vitals {
constexpr int W = 360, H = 104, ROW = 52;   // barres centrees, nom ecrit dedans
// stam, adr : 0..1, < 0 = ligne masquee ; ready : coup d'adrenaline disponible ; glow : 0..1 (pulsation)
inline void Draw(unsigned* px, float stam, float adr, bool ready, float glow) {
  memset(px, 0, (size_t)W * H * 4);
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp || !bits) { DeleteDC(dc); return; }
  HGDIOBJ ob = SelectObject(dc, bmp); HFONT f = theme::MakeFont(26, true); HGDIOBJ of = SelectObject(dc, f);
  SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_CENTER | TA_BASELINE);
  const float v[2] = { stam, adr };
  const wchar_t* name[2] = { L"Endurance", ready ? L"Coup prêt" : L"Adrénaline" };
  GLYPHMETRICS gm{}; const MAT2 id = { {0,1}, {0,0}, {0,0}, {0,1} };   // hauteur reelle d'une majuscule, pour centrer dans la barre
  GetGlyphOutlineW(dc, L'H', GGO_METRICS, &gm, 0, nullptr, &id); const int cap = gm.gmBlackBoxY ? (int)gm.gmBlackBoxY : 18;
  auto put = [&](int x, int y, int r, int g, int b, float a) {   // pose une couleur par-dessus (premultiplie)
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0.f) return; if (a > 1.f) a = 1.f;
    unsigned char* p = (unsigned char*)&px[y * W + x];
    p[0] = (unsigned char)(b * a + p[0] * (1.f - a)); p[1] = (unsigned char)(g * a + p[1] * (1.f - a));
    p[2] = (unsigned char)(r * a + p[2] * (1.f - a)); p[3] = (unsigned char)(255.f * a + p[3] * (1.f - a)); };
  for (int i = 0; i < 2; ++i) {
    if (v[i] < 0.f) continue;
    const int y0 = i * ROW + 8, y1 = y0 + 36, x0 = 8, x1 = W - 8;
    const float fill = v[i] > 1.f ? 1.f : v[i]; const int xf = x0 + 3 + (int)(fill * (x1 - x0 - 6) + 0.5f);
    for (int y = y0 - 5; y < y1 + 5; ++y) for (int x = x0 - 5; x < x1 + 5; ++x) {
      if (i == 1 && ready && (x < x0 || x >= x1 || y < y0 || y >= y1)) put(x, y, 255, 190, 70, 0.25f + 0.45f * glow);   // halo : pret
      if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
      const bool edge = x < x0 + 2 || x >= x1 - 2 || y < y0 + 2 || y >= y1 - 2;
      if (edge) put(x, y, theme::SILVER[0], theme::SILVER[1], theme::SILVER[2], 0.95f);
      else if (x < xf && x >= x0 + 3 && y >= y0 + 3 && y < y1 - 3) { if (i == 0) put(x, y, 66, 128, 62, 1.f); else put(x, y, 178, 112, 24, 1.f); }
      else put(x, y, 14, 14, 15, 0.8f);
    }
    // nom : contour noir puis lettres argent
    memset(bits, 0, (size_t)W * H * 4);
    const int len = (int)wcslen(name[i]), tx = W / 2, ty = (y0 + y1 + cap + 1) / 2;
    SetTextColor(dc, RGB(255, 0, 0)); for (int oy = -2; oy <= 2; ++oy) for (int ox = -2; ox <= 2; ++ox) TextOutW(dc, tx + ox, ty + oy, name[i], len);
    SetTextColor(dc, RGB(0, 255, 0)); TextOutW(dc, tx, ty, name[i], len);
    GdiFlush();
    const unsigned* m = (const unsigned*)bits;
    for (int y = i * ROW; y < i * ROW + ROW; ++y) for (int x = 0; x < W; ++x) {
      const float o = ((m[y * W + x] >> 16) & 255) / 255.f, l = ((m[y * W + x] >> 8) & 255) / 255.f;
      if (o > 0.f) put(x, y, 0, 0, 0, o);
      if (l > 0.f) put(x, y, 232, 233, 235, l);
    }
  }
  SelectObject(dc, of); DeleteObject(f); SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
}
}

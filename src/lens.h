// Habillage de la loupe de l'arc : meme direction artistique que les anneaux du HUD (theme.h) - monture argent tressee sur fond
// sombre, quatre losanges, filet interieur, reticule fin a centre cyan. Image BGRA premultipliee, a poser sur l'image grossie.
#pragma once
#include "theme.h"
#include <cstdio>
#include <cwchar>
#include <vector>

namespace lens {
// glass = rayon du verre (image grossie) ; la monture deborde jusqu'a 1,2 x glass. Renvoie le cote de l'image carree.
// turn : rotation de la monture (radians), elle suit le zoom. Les parties fixes (ombre, filet, fond, reticule) sont dessinees une seule
// fois par taille ; un changement de rotation ne recalcule que la tresse et les losanges (tout redessiner prenait 28 ms : 15 images/s).
inline int Frame(float glass, std::vector<unsigned char>& px, float turn = 0.f) {
  const float Ro = glass * 1.2f, mid = (glass + Ro) * 0.5f, band = Ro - glass, h = band * 0.72f;
  const int S = (int)ceilf(Ro) * 2 + 4; const float C = S * 0.5f;
  auto sat = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
  auto over = [&](unsigned char* p, const BYTE* c, float a) {   // pose une couche par-dessus (image premultipliee ; theme.h : RVB)
    a = sat(a); if (a <= 0.f) return;
    for (int i = 0; i < 3; ++i) p[2-i] = (unsigned char)(c[i] * a + p[2-i] * (1.f - a) + 0.5f);
    p[3] = (unsigned char)(255.f * a + p[3] * (1.f - a) + 0.5f); };
  static const BYTE BLACK[3] = { 0, 0, 0 };
  struct Ring { int i; float dx, dy, r, ang, cov; };
  static std::vector<unsigned char> base; static std::vector<Ring> ring; static float baseGlass = -1.f;
  if (glass != baseGlass) {
    baseGlass = glass; base.assign((size_t)S * S * 4, 0); ring.clear();
    for (int y = 0; y < S; ++y) for (int x = 0; x < S; ++x) {
      const float dx = x + 0.5f - C, dy = y + 0.5f - C, r = sqrtf(dx*dx + dy*dy);
      unsigned char* p = &base[((size_t)y * S + x) * 4];
      if (r < glass) {   // ombre au bord du verre et filet argent interieur
        over(p, BLACK, 0.55f * sat((r - glass * 0.82f) / (glass * 0.18f)));
        over(p, theme::SILVER, 0.75f * sat(1.4f - fabsf(r - glass * 0.90f)));
      }
      const float cov = sat(r - glass + 1.f) * sat(Ro - r + 0.5f);
      over(p, theme::CELL, 0.92f * cov);   // monture : fond sombre
      if (r >= mid - h - 2.f && r <= mid + h + 2.f) ring.push_back({ (y * S + x) * 4, dx, dy, r, atan2f(dx, -dy), cov });
      {   // reticule de lunette : trait vertical gradue, deux traits horizontaux, losange cyan au centre
        const float ax = fabsf(dx), ay = fabsf(dy), in = glass * 0.10f, out = glass * 0.34f, top = glass * 0.80f, step = glass * 0.10f;
        // distance a un rectangle aligne sur les axes (demi-epaisseur nulle : un trait)
        auto box = [](float u, float u0, float u1, float v, float half) { return fmaxf(fmaxf(u0 - u, u - u1), v - half); };
        float line = fminf(box(ay, in, top, ax, 0.f), box(ax, in, out, ay, 0.f));
        const int k = (int)floorf(ay / step + 0.5f);   // graduation la plus proche : une longue sur deux
        if (k >= 1 && k * step <= top + 0.5f) line = fminf(line, box(ax, 0.f, glass * ((k & 1) ? 0.045f : 0.095f), fabsf(ay - k * step), 0.f));
        over(p, BLACK, 0.7f * sat(2.4f - line));
        over(p, theme::SILVER_HI, sat(1.1f - line));
        const float d = ax + ay;
        over(p, BLACK, 0.8f * sat(6.f - d));
        over(p, theme::CYAN_HI, sat(4.f - d));
      }
    }
  }
  px = base;
  const float ct = cosf(turn), st = sinf(turn), amp = band * 0.5f - 3.f;
  for (const Ring& q : ring) {
    unsigned char* p = &px[q.i];
    if (q.cov > 0.f) {   // deux filets croises (tresse), liseres clairs
      const float wave = amp * sinf((q.ang - turn) * 22.f);
      over(p, theme::SILVER_LO, sat(1.7f - fabsf(q.r - (mid - wave))) * q.cov);
      over(p, theme::SILVER,    sat(1.7f - fabsf(q.r - (mid + wave))) * q.cov);
      over(p, theme::SILVER_HI, fmaxf(sat(2.0f - fabsf(q.r - glass - 0.5f)), sat(2.0f - fabsf(q.r - Ro + 1.5f))) * q.cov);
    }
    // quatre losanges : le point est ramene dans leur repere (rotation inverse), l'axe le plus proche donne le losange
    const float u = fabsf(q.dx * ct + q.dy * st), v = fabsf(q.dy * ct - q.dx * st);
    const float d = fabsf((u > v ? u : v) - mid) + (u > v ? v : u) * 1.5f;
    if (d < h + 1.f) {
      over(p, theme::SILVER_LO, sat(h - d + 1.f));
      over(p, theme::SILVER, sat(h - 1.8f - d + 1.f));
      over(p, theme::SILVER_HI, sat(h * 0.4f - d + 1.f));
    }
  }
  return S;
}

// Barre de zoom a droite de la loupe : rail argent, curseur cyan qui monte avec le grossissement, valeur dessous.
// t = position du curseur (0 en bas, 1 en haut). Image BGRA premultipliee, hauteur alignee sur le verre.
inline void ZoomBar(float glass, float t, float power, std::vector<unsigned char>& px, int& W, int& H) {
  const int fh = (int)(glass * 0.24f + 0.5f) > 14 ? (int)(glass * 0.24f + 0.5f) : 14;
  const float len = glass * 1.3f;
  W = fh * 3 + 6; H = (int)len + 2 * fh + 14;
  px.assign((size_t)W * H * 4, 0);
  auto sat = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
  t = sat(t);
  const float cx = W * 0.5f, top = fh * 0.5f + 2.f, bot = top + len, cy = bot - t * len, half = glass * 0.035f + 1.5f;
  auto put = [&](int x, int y, const BYTE* c, float a) {   // pose une couleur par-dessus (premultiplie)
    a = sat(a); if (a <= 0.f) return; unsigned char* p = &px[((size_t)y * W + x) * 4];
    for (int i = 0; i < 3; ++i) p[2-i] = (unsigned char)(c[i] * a + p[2-i] * (1.f - a) + 0.5f);   // theme.h : RVB, image : BVR
    p[3] = (unsigned char)(255.f * a + p[3] * (1.f - a) + 0.5f); };
  static const BYTE BLACK[3] = { 0, 0, 0 };
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
    const float dx = x + 0.5f - cx, fy = y + 0.5f;
    const float out = fmaxf(fabsf(dx) - half, fmaxf(top - fy, fy - bot));   // distance au rail
    put(x, y, BLACK, 0.7f * sat(2.5f - out));
    put(x, y, theme::CELL, sat(0.5f - out));
    if (fy > cy) put(x, y, theme::MANA, sat(0.5f - out - 1.5f));             // partie remplie sous le curseur
    put(x, y, theme::SILVER, sat(1.5f - fabsf(out)));
    for (int k = 0; k <= 4; ++k) {   // graduations a gauche et a droite
      const float tick = fmaxf(fabsf(fabsf(dx) - half - 5.f) - 3.f, fabsf(fy - (top + len * k / 4.f)));
      put(x, y, BLACK, 0.7f * sat(2.4f - tick)); put(x, y, theme::SILVER_HI, sat(1.1f - tick));
    }
    const float d = fabsf(dx) * 0.55f + fabsf(fy - cy), r = half + 3.f;       // curseur en losange
    put(x, y, BLACK, 0.85f * sat(r + 2.5f - d)); put(x, y, theme::SILVER_HI, sat(r + 0.8f - d)); put(x, y, theme::CYAN_HI, sat(r - 1.2f - d));
  }
  // valeur "x1.75" sous le rail : contour noir puis lettres claires
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp || !bits) { DeleteDC(dc); return; }
  HGDIOBJ ob = SelectObject(dc, bmp); HFONT f = theme::MakeFont(fh, true); HGDIOBJ of = SelectObject(dc, f);
  SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_CENTER | TA_TOP);
  wchar_t txt[16]; const int n = swprintf(txt, 16, L"x%.2f", power);
  const int tx = W / 2, ty = (int)bot + fh / 2;
  SetTextColor(dc, RGB(255, 0, 0)); for (int oy = -2; oy <= 2; ++oy) for (int ox = -2; ox <= 2; ++ox) TextOutW(dc, tx + ox, ty + oy, txt, n);
  SetTextColor(dc, RGB(0, 255, 0)); TextOutW(dc, tx, ty, txt, n);
  GdiFlush();
  const unsigned* m = (const unsigned*)bits;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
    const unsigned v = m[(size_t)y * W + x];
    put(x, y, BLACK, ((v >> 16) & 255) / 255.f); put(x, y, theme::SILVER_HI, ((v >> 8) & 255) / 255.f);
  }
  SelectObject(dc, of); DeleteObject(f); SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
}
}

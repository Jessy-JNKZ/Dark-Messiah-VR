// Jauge de furtivite (au centre, sous le regard) : anneau qui se remplit autour d'un oeil. Plein = tres difficile a detecter.
// Meme direction artistique que les anneaux du HUD (theme.h). Image BGRA premultipliee.
#pragma once
#include <windows.h>
#include <cmath>
#include "theme.h"

namespace stealth {
constexpr int S = 256;
inline void Draw(unsigned* px, float v) {
  v = v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
  auto sat = [](float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); };
  const float C = S * 0.5f, Ro = C - 6.f, Ri = Ro - 22.f;
  const BYTE black[3] = { 0, 0, 0 };
  for (int y = 0; y < S; ++y) for (int x = 0; x < S; ++x) {
    const float dx = x + 0.5f - C, dy = y + 0.5f - C, r = sqrtf(dx*dx + dy*dy);
    float R = 0, G = 0, B = 0, A = 0;
    auto over = [&](const BYTE* c, float a) {
      a = sat(a); if (a <= 0.f) return; const float na = a + A * (1.f - a);
      R = (c[0]*a + R*A*(1.f-a)) / na; G = (c[1]*a + G*A*(1.f-a)) / na; B = (c[2]*a + B*A*(1.f-a)) / na; A = na; };
    over(black, 0.45f * sat(Ro - r + 0.5f));                                   // fond discret
    const float band = sat(r - Ri + 0.5f) * sat(Ro - r + 0.5f);
    if (band > 0.f) {   // anneau : partie remplie cyan, depuis le haut dans le sens horaire
      float t = atan2f(dx, -dy) / 6.2831853f; if (t < 0.f) t += 1.f;
      over(theme::CELL, band);
      if (t <= v) over(v >= 0.95f ? theme::CYAN_HI : theme::MANA, band);
    }
    over(theme::SILVER, sat(2.0f - fabsf(r - Ro)));
    over(theme::SILVER_LO, sat(1.8f - fabsf(r - Ri)));
    // oeil : amande (deux arcs) et pupille ; il se ferme a mesure qu'on est cache
    const float hw = 58.f, hh = 34.f * (1.f - 0.82f * v);
    const float u = dx / hw;
    if (fabsf(u) < 1.15f) {
      const float lid = hh * fmaxf(0.f, 1.f - u*u);
      const float d = fabsf(fabsf(dy) - lid) / sqrtf(1.f + (2.f*hh*u/hw) * (2.f*hh*u/hw));
      const float in = sat(hw - fabsf(dx) + 1.f);
      over(black, 0.8f * sat(6.f - d) * in);
      over(theme::SILVER_HI, sat(3.f - d) * in);
      if (fabsf(dy) < lid - 2.f) { const float p = sat(15.f - r); over(theme::CYAN_HI, p); over(black, sat(6.f - r)); }
    }
    unsigned char* o = (unsigned char*)&px[(size_t)y * S + x];
    o[0] = (unsigned char)(B*A + 0.5f); o[1] = (unsigned char)(G*A + 0.5f); o[2] = (unsigned char)(R*A + 0.5f); o[3] = (unsigned char)(A*255.f + 0.5f);
  }
}
}

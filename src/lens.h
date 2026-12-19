// Habillage de la loupe de l'arc : meme direction artistique que les anneaux du HUD (theme.h) - monture argent tressee sur fond
// sombre, quatre losanges, filet interieur, reticule fin a centre cyan. Image BGRA premultipliee, a poser sur l'image grossie.
#pragma once
#include "theme.h"
#include <vector>

namespace lens {
// glass = rayon du verre (image grossie) ; la monture deborde jusqu'a 1,2 x glass. Renvoie le cote de l'image carree.
inline int Frame(float glass, std::vector<unsigned char>& px) {
  const float Ro = glass * 1.2f, mid = (glass + Ro) * 0.5f, band = Ro - glass;
  const int S = (int)ceilf(Ro) * 2 + 4; const float C = S * 0.5f;
  px.assign((size_t)S * S * 4, 0);
  auto sat = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
  for (int y = 0; y < S; ++y) for (int x = 0; x < S; ++x) {
    const float dx = x + 0.5f - C, dy = y + 0.5f - C, r = sqrtf(dx*dx + dy*dy), ang = atan2f(dx, -dy);
    float R = 0, G = 0, B = 0, A = 0;   // couleur 0..255, alpha 0..1 (non premultiplies)
    auto over = [&](const BYTE* c, float a) {   // pose une couche par-dessus
      a = sat(a); if (a <= 0.f) return; const float na = a + A * (1.f - a);
      R = (c[0]*a + R*A*(1.f-a)) / na; G = (c[1]*a + G*A*(1.f-a)) / na; B = (c[2]*a + B*A*(1.f-a)) / na; A = na; };
    static const BYTE BLACK[3] = { 0, 0, 0 };
    if (r < glass) {   // ombre au bord du verre et filet argent interieur
      over(BLACK, 0.55f * sat((r - glass * 0.82f) / (glass * 0.18f)));
      over(theme::SILVER, 0.75f * sat(1.4f - fabsf(r - glass * 0.90f)));
    }
    const float cov = sat(r - glass + 1.f) * sat(Ro - r + 0.5f);
    if (cov > 0.f) {   // monture : fond sombre, deux filets croises (tresse), liseres clairs
      over(theme::CELL, 0.92f * cov);
      const float amp = band * 0.5f - 3.f, ph = ang * 22.f;
      over(theme::SILVER_LO, sat(1.7f - fabsf(r - (mid - amp * sinf(ph)))) * cov);
      over(theme::SILVER,    sat(1.7f - fabsf(r - (mid + amp * sinf(ph)))) * cov);
      over(theme::SILVER_HI, fmaxf(sat(2.0f - fabsf(r - glass - 0.5f)), sat(2.0f - fabsf(r - Ro + 1.5f))) * cov);
    }
    for (int k = 0; k < 4; ++k) {   // losanges aux quatre points cardinaux
      const float a0 = k * 1.5707963f, ux = sinf(a0), uy = -cosf(a0);
      const float rad = fabsf(dx*ux + dy*uy - mid), tan = fabsf(dx*(-uy) + dy*ux);
      const float h = band * 0.72f, d = rad + tan * 1.5f;
      over(theme::SILVER_LO, sat(h - d + 1.f));
      over(theme::SILVER, sat(h - 1.8f - d + 1.f));
      over(theme::SILVER_HI, sat(h * 0.4f - d + 1.f));
    }
    {   // reticule de lunette : trait vertical gradue, deux traits horizontaux, losange cyan au centre
      const float ax = fabsf(dx), ay = fabsf(dy), in = glass * 0.10f, out = glass * 0.34f, top = glass * 0.80f, step = glass * 0.10f;
      // distance a un rectangle aligne sur les axes (demi-epaisseur nulle : un trait)
      auto box = [](float u, float u0, float u1, float v, float half) { return fmaxf(fmaxf(u0 - u, u - u1), v - half); };
      float line = fminf(box(ay, in, top, ax, 0.f), box(ax, in, out, ay, 0.f));
      const int k = (int)floorf(ay / step + 0.5f);   // graduation la plus proche : une longue sur deux
      if (k >= 1 && k * step <= top + 0.5f) line = fminf(line, box(ax, 0.f, glass * ((k & 1) ? 0.045f : 0.095f), fabsf(ay - k * step), 0.f));
      over(BLACK, 0.7f * sat(2.4f - line));
      over(theme::SILVER_HI, sat(1.1f - line));
      const float d = ax + ay;
      over(BLACK, 0.8f * sat(6.f - d));
      over(theme::CYAN_HI, sat(4.f - d));
    }
    unsigned char* p = &px[((size_t)y * S + x) * 4];
    p[0] = (unsigned char)(B * A + 0.5f); p[1] = (unsigned char)(G * A + 0.5f); p[2] = (unsigned char)(R * A + 0.5f); p[3] = (unsigned char)(A * 255.f + 0.5f);
  }
  return S;
}
}

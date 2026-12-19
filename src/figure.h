// Silhouette humaine de face pour l'ecran de calibrage (GDI) : membres fuseles, torse en courbes. x et y en fractions de la
// hauteur H, x = 0 au milieu. seated : assis sur une chaise ; tpose : bras en croix (envergure = hauteur).
#pragma once
#include <windows.h>
#include <cmath>

namespace figure {
struct J { float x, y, r; };   // articulation : position et demi-epaisseur

struct Pen2 {   // un passage : contour (trait epais) ou remplissage
  HDC dc; int cx, top, H;
  POINT P(float x, float y) const { return POINT{ cx + (int)lroundf(x * H), top + (int)lroundf(y * H) }; }
  void Ell(float x, float y, float rx, float ry) const { const POINT a = P(x - rx, y - ry), b = P(x + rx, y + ry); Ellipse(dc, a.x, a.y, b.x + 1, b.y + 1); }
  // membre : disques aux articulations relies par leurs tangentes
  void Limb(const J* j, int n, float side) const {
    for (int i = 0; i < n; ++i) Ell(side * j[i].x, j[i].y, j[i].r, j[i].r);
    for (int i = 0; i + 1 < n; ++i) {
      const float x0 = side * j[i].x, y0 = j[i].y, x1 = side * j[i + 1].x, y1 = j[i + 1].y;
      float dx = x1 - x0, dy = y1 - y0; const float l = sqrtf(dx * dx + dy * dy); if (l < 1e-4f) continue;
      const float nx = -dy / l, ny = dx / l, a = j[i].r, b = j[i + 1].r;
      const POINT q[4] = { P(x0 + nx * a, y0 + ny * a), P(x1 + nx * b, y1 + ny * b), P(x1 - nx * b, y1 - ny * b), P(x0 - nx * a, y0 - ny * a) };
      Polygon(dc, q, 4);
    }
  }
  // moitie droite decrite par des courbes (depart, puis triplets), refermee par son miroir
  void Mirror(const float (*c)[2], int n) const {
    BeginPath(dc);
    POINT p = P(c[0][0], c[0][1]); MoveToEx(dc, p.x, p.y, nullptr);
    for (int i = 1; i + 2 < n; i += 3) { const POINT b[3] = { P(c[i][0], c[i][1]), P(c[i + 1][0], c[i + 1][1]), P(c[i + 2][0], c[i + 2][1]) }; PolyBezierTo(dc, b, 3); }
    p = P(-c[n - 1][0], c[n - 1][1]); LineTo(dc, p.x, p.y);
    for (int i = n - 1; i - 3 >= 0; i -= 3) { const POINT b[3] = { P(-c[i - 1][0], c[i - 1][1]), P(-c[i - 2][0], c[i - 2][1]), P(-c[i - 3][0], c[i - 3][1]) }; PolyBezierTo(dc, b, 3); }
    CloseFigure(dc); EndPath(dc); StrokeAndFillPath(dc);
  }
};

template <class F> static void TwoPass(HDC dc, COLORREF fill, COLORREF edge, int o, F shapes) {
  for (int pass = 0; pass < 2; ++pass) {   // contour d'abord, puis le remplissage qui fond les parties entre elles
    HBRUSH b = CreateSolidBrush(pass ? fill : edge);
    HPEN pen = pass ? (HPEN)GetStockObject(NULL_PEN) : CreatePen(PS_SOLID, 2 * o, edge);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
    const int fm = SetPolyFillMode(dc, WINDING);
    shapes();
    SetPolyFillMode(dc, fm); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); if (!pass) DeleteObject(pen);
  }
}

static void Draw(HDC dc, int cx, int top, int H, bool seated, bool tpose, COLORREF body, COLORREF edge, COLORREF armCol, COLORREF chair) {
  const Pen2 g{ dc, cx, top, H };
  const int o = 3;
  const float d = seated ? 0.12f : 0.f;   // assis : le haut du corps descend
  const Pen2 u{ dc, cx, top + (int)(d * H), H };   // haut du corps
  if (seated) TwoPass(dc, chair, chair, 1, [&] {   // chaise derriere la silhouette
    const J back[] = { {0.175f, 0.36f, 0.012f}, {0.175f, 0.66f, 0.012f} }, leg[] = { {0.170f, 0.67f, 0.012f}, {0.175f, 0.99f, 0.010f} };
    const J seat[] = { {-0.185f, 0.665f, 0.017f}, {0.185f, 0.665f, 0.017f} };
    g.Limb(back, 2, 1.f); g.Limb(back, 2, -1.f); g.Limb(leg, 2, 1.f); g.Limb(leg, 2, -1.f); g.Limb(seat, 2, 1.f);
  });
  auto arms = [&] {
    for (int sd = -1; sd <= 1; sd += 2) {
      if (tpose) {   // epaule, biceps, coude, avant-bras, poignet, main et pouce
        const J arm[] = { {0.108f, 0.212f, 0.033f}, {0.180f, 0.212f, 0.028f}, {0.262f, 0.214f, 0.019f}, {0.300f, 0.213f, 0.023f}, {0.415f, 0.214f, 0.012f} };
        const J hand[] = { {0.425f, 0.214f, 0.013f}, {0.452f, 0.214f, 0.021f}, {0.492f, 0.214f, 0.010f} }, thumb[] = { {0.438f, 0.205f, 0.009f}, {0.462f, 0.181f, 0.007f} };
        u.Limb(arm, 5, (float)sd); u.Limb(hand, 3, (float)sd); u.Limb(thumb, 2, (float)sd);
      } else if (seated) {   // mains posees sur les genoux
        const J arm[] = { {0.116f, 0.214f, 0.031f}, {0.148f, 0.285f, 0.027f}, {0.168f, 0.362f, 0.020f}, {0.148f, 0.420f, 0.021f}, {0.112f, 0.505f, 0.012f} };
        const J hand[] = { {0.108f, 0.515f, 0.013f}, {0.102f, 0.540f, 0.022f}, {0.096f, 0.572f, 0.012f} };
        u.Limb(arm, 5, (float)sd); u.Limb(hand, 3, (float)sd);
      } else {
        const J arm[] = { {0.116f, 0.214f, 0.031f}, {0.140f, 0.285f, 0.027f}, {0.153f, 0.362f, 0.019f}, {0.162f, 0.405f, 0.021f}, {0.172f, 0.500f, 0.012f} };
        const J hand[] = { {0.173f, 0.512f, 0.013f}, {0.176f, 0.540f, 0.020f}, {0.177f, 0.580f, 0.010f} }, thumb[] = { {0.166f, 0.524f, 0.009f}, {0.153f, 0.552f, 0.007f} };
        u.Limb(arm, 5, (float)sd); u.Limb(hand, 3, (float)sd); u.Limb(thumb, 2, (float)sd);
      }
    }
  };
  TwoPass(dc, body, edge, o, [&] {
    u.Ell(0.f, 0.078f, 0.052f, 0.066f);   // tete
    // cou, trapezes, epaules, poitrine, taille, hanches
    static const float torso[][2] = { {0.027f, 0.118f}, {0.029f, 0.140f}, {0.028f, 0.158f}, {0.036f, 0.168f},
      {0.058f, 0.182f}, {0.098f, 0.178f}, {0.122f, 0.204f}, {0.134f, 0.222f}, {0.114f, 0.262f}, {0.103f, 0.292f},
      {0.092f, 0.330f}, {0.074f, 0.368f}, {0.074f, 0.406f}, {0.074f, 0.444f}, {0.100f, 0.480f}, {0.101f, 0.525f},
      {0.101f, 0.545f}, {0.050f, 0.550f}, {0.012f, 0.548f} };
    u.Mirror(torso, (int)(sizeof torso / sizeof torso[0]));
    for (int sd = -1; sd <= 1; sd += 2) {
      if (!seated) {   // jambes : cuisse, genou, mollet, cheville, pied
        const J leg[] = { {0.054f, 0.515f, 0.047f}, {0.056f, 0.620f, 0.040f}, {0.058f, 0.725f, 0.028f}, {0.062f, 0.790f, 0.033f}, {0.064f, 0.945f, 0.018f} };
        const J foot[] = { {0.064f, 0.962f, 0.022f}, {0.094f, 0.980f, 0.017f} };
        g.Limb(leg, 5, (float)sd); g.Limb(foot, 2, (float)sd);
      } else {         // assis de face : cuisses vers l'avant (en raccourci), genoux ronds et ecartes, tibias verticaux
        const J thigh[] = { {0.058f, 0.645f, 0.050f}, {0.100f, 0.690f, 0.047f} };
        const J shin[] = { {0.100f, 0.700f, 0.038f}, {0.096f, 0.770f, 0.035f}, {0.086f, 0.945f, 0.018f} };
        const J foot[] = { {0.086f, 0.962f, 0.024f}, {0.118f, 0.980f, 0.018f} };
        g.Limb(thigh, 2, (float)sd); g.Limb(shin, 3, (float)sd); g.Limb(foot, 2, (float)sd);
      }
    }
    if (armCol == body) arms();   // meme couleur : les bras font corps avec la silhouette
  });
  if (armCol != body) TwoPass(dc, armCol, edge, o, arms);
  if (seated && !tpose) TwoPass(dc, armCol, edge, o, [&] {   // mains redessinees : leur contour reste visible sur les cuisses
    for (int sd = -1; sd <= 1; sd += 2) { const J hand[] = { {0.108f, 0.515f, 0.013f}, {0.102f, 0.540f, 0.022f}, {0.096f, 0.572f, 0.012f} }; u.Limb(hand, 3, (float)sd); }
  });
}
}

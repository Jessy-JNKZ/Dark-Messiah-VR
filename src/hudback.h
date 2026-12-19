// Fond sombre derriere les panneaux de l'inventaire. Le jeu ne fournit pas la transparence de son interface : le mod la deduit
// de la luminosite, les fonds sombres disparaissaient et l'inventaire paraissait pale sur le decor. On retrouve les surfaces
// entourees par les cadres (tout ce que le bord de l'ecran ne peut pas atteindre sans traverser un dessin) et on y remet un
// fond, sur lequel l'image du jeu est posee telle quelle.
#pragma once
#include <cstring>
#include <vector>

namespace dmvr {
static const int HB_CELL = 8;   // grille grossiere (pixels)

// wall : 1 par case contenant un dessin. Rend dans "in" les cases a couvrir ; les petits amas (curseur) sont ignores.
inline void HudBackCells(const std::vector<unsigned char>& wall, int cw, int ch, std::vector<unsigned char>& in) {
  const int R = 2, MIN_CELLS = 80;
  const int n = cw * ch;
  std::vector<unsigned char> thick(n, 0), out(n, 0);
  for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) if (wall[y * cw + x])   // murs epaissis : bouche les jours des cadres tresses
    for (int j = -R; j <= R; ++j) for (int i = -R; i <= R; ++i) { const int X = x + i, Y = y + j; if (X >= 0 && Y >= 0 && X < cw && Y < ch) thick[Y * cw + X] = 1; }
  std::vector<int> st;
  auto reach = [&](int x, int y) { if (x < 0 || y < 0 || x >= cw || y >= ch) return; const int k = y * cw + x; if (!out[k] && !thick[k]) { out[k] = 1; st.push_back(k); } };
  for (int x = 0; x < cw; ++x) { reach(x, 0); reach(x, ch - 1); }
  for (int y = 0; y < ch; ++y) { reach(0, y); reach(cw - 1, y); }
  while (!st.empty()) { const int k = st.back(); st.pop_back(); const int x = k % cw, y = k / cw; reach(x + 1, y); reach(x - 1, y); reach(x, y + 1); reach(x, y - 1); }
  in.assign(n, 0);
  for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) {   // on retire l'epaisseur ajoutee
    bool all = true;
    for (int j = -R; all && j <= R; ++j) for (int i = -R; all && i <= R; ++i) { const int X = x + i, Y = y + j; if (X >= 0 && Y >= 0 && X < cw && Y < ch && out[Y * cw + X]) all = false; }
    in[y * cw + x] = all ? 1 : 0;
  }
  std::vector<unsigned char> seen(n, 0); std::vector<int> part;
  for (int k0 = 0; k0 < n; ++k0) if (in[k0] && !seen[k0]) {
    part.clear(); st.push_back(k0); seen[k0] = 1;
    while (!st.empty()) {
      const int k = st.back(); st.pop_back(); part.push_back(k);
      const int x = k % cw, y = k / cw;
      const int nb[4] = { x + 1 < cw ? k + 1 : -1, x > 0 ? k - 1 : -1, y + 1 < ch ? k + cw : -1, y > 0 ? k - cw : -1 };
      for (int q : nb) if (q >= 0 && in[q] && !seen[q]) { seen[q] = 1; st.push_back(q); }
    }
    if ((int)part.size() < MIN_CELLS) for (int k : part) in[k] = 0;
  }
}

// src : image du jeu (BGRA, fond noir) ; dst : interface deja composee (pre-multipliee) ; tone : luminosite reglee, par valeur.
inline void HudBackApply(const unsigned char* src, int pitch, unsigned* dst, int w, int h,
                         const std::vector<unsigned char>& in, int cw, const unsigned char tone[256]) {
  const unsigned A = 235, bg[3] = { 17, 16, 16 };   // B, V, R : gris fume des cases de la roue
  unsigned char mixed[3][256];
  for (int c = 0; c < 3; ++c) for (int v = 0; v < 256; ++v) mixed[c][v] = (unsigned char)(bg[c] * A / 255 + tone[v] * (255 - bg[c]) / 255);
  for (int y = 0; y < h; ++y) {
    const unsigned* s = (const unsigned*)(src + (size_t)y * pitch); unsigned* d = dst + (size_t)y * w;
    const unsigned char* row = &in[(size_t)(y / HB_CELL) * cw];
    for (int x0 = 0; x0 < w; x0 += HB_CELL) {
      if (!row[x0 / HB_CELL]) continue;
      const int x1 = x0 + HB_CELL < w ? x0 + HB_CELL : w;
      for (int x = x0; x < x1; ++x) {
        const unsigned v = s[x], b = v & 255, g = (v >> 8) & 255, r = (v >> 16) & 255;
        unsigned m = r > g ? r : g; if (b > m) m = b;
        d[x] = mixed[0][b] | (mixed[1][g] << 8) | (mixed[2][r] << 16) | ((m > A ? m : A) << 24);
      }
    }
  }
}
}

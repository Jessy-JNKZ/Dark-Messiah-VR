#include "itemicons.h"
#include "log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace dmvr {
namespace {
typedef std::vector<BYTE> Bytes;
std::wstring g_root;

std::string Lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }

std::wstring Root() {
  if (!g_root.empty()) return g_root;
  wchar_t p[MAX_PATH] = L""; GetModuleFileNameW(nullptr, p, MAX_PATH);
  std::wstring s = p; const size_t k = s.find_last_of(L"\\/");
  return k == std::wstring::npos ? L"." : s.substr(0, k);
}

bool ReadAt(const std::wstring& path, unsigned long long off, size_t len, Bytes& out) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{}; GetFileSizeEx(f, &size);
  if (!len && (unsigned long long)size.QuadPart > off) len = (size_t)(size.QuadPart - off);   // 0 : jusqu'a la fin
  bool ok = off + len <= (unsigned long long)size.QuadPart && len < 64u * 1024 * 1024;
  if (ok) {
    LARGE_INTEGER p{}; p.QuadPart = (LONGLONG)off; SetFilePointerEx(f, p, nullptr, FILE_BEGIN);
    const size_t at = out.size(); out.resize(at + len); DWORD got = 0;
    ok = !len || (ReadFile(f, out.data() + at, (DWORD)len, &got, nullptr) && got == len);
  }
  CloseHandle(f);
  return ok;
}

// Fichier du jeu : d'abord en clair sous mm\ (remplacements), sinon dans les paquets VPK.
bool GameFile(const std::string& path, Bytes& out) {
  out.clear();
  std::wstring loose = Root() + L"\\mm\\";
  for (char c : path) loose += c == '/' ? L'\\' : (wchar_t)c;
  if (ReadAt(loose, 0, 0, out) && !out.empty()) return true;
  const std::wstring dir = Root() + L"\\vpks\\";
  WIN32_FIND_DATAW fd{}; HANDLE h = FindFirstFileW((dir + L"*_dir.vpk").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool found = false;
  do {
    const std::wstring vpk = dir + fd.cFileName;
    Bytes head; if (!ReadAt(vpk, 0, 12, head)) continue;
    UINT32 magic, ver, tree; memcpy(&magic, &head[0], 4); memcpy(&ver, &head[4], 4); memcpy(&tree, &head[8], 4);
    if (magic != 0x55aa1234) continue;
    const size_t start = ver == 2 ? 28 : 12;
    Bytes t; if (!ReadAt(vpk, start, tree, t)) continue;
    size_t p = 0;
    auto str = [&]() { const size_t a = p; while (p < t.size() && t[p]) ++p; std::string s((const char*)t.data() + a, p - a); if (p < t.size()) ++p; return s; };
    for (std::string ext = str(); !found && !ext.empty(); ext = str())
      for (std::string d = str(); !found && !d.empty(); d = str())
        for (std::string name = str(); !name.empty(); name = str()) {
          if (p + 18 > t.size()) break;
          UINT16 pre, arch; UINT32 off, len;
          memcpy(&pre, &t[p + 4], 2); memcpy(&arch, &t[p + 6], 2); memcpy(&off, &t[p + 8], 4); memcpy(&len, &t[p + 12], 4);
          p += 18; const size_t preAt = p; p += pre;
          if (p > t.size() || Lower(d + "/" + name + "." + ext) != "mm/" + path) continue;
          out.assign(t.begin() + preAt, t.begin() + p);
          if (!len) found = true;
          else if (arch == 0x7fff) found = ReadAt(vpk, (unsigned long long)start + tree + off, len, out);
          else {
            wchar_t suffix[16]; swprintf_s(suffix, L"_%03u.vpk", (unsigned)arch);
            found = ReadAt(vpk.substr(0, vpk.size() - 8) + suffix, off, len, out);   // 8 = longueur de "_dir.vpk"
          }
          break;
        }
  } while (!found && FindNextFileW(h, &fd));
  FindClose(h);
  return found;
}

// Image principale d'un VTF (la plus grande, rangee en fin de fichier) en BGRA droit.
bool DecodeVtf(const Bytes& b, std::vector<UINT32>& out, int& w, int& h) {
  if (b.size() < 80 || memcmp(b.data(), "VTF\0", 4)) return false;
  UINT16 W, H; UINT32 fmt; memcpy(&W, &b[16], 2); memcpy(&H, &b[18], 2); memcpy(&fmt, &b[52], 4);
  const int block = fmt == 13 || fmt == 20 ? 8 : (fmt == 14 || fmt == 15 ? 16 : 0);   // DXT1 ; DXT3, DXT5
  if (!W || !H || W > 4096 || H > 4096 || (!block && fmt != 12)) return false;        // 12 : BGRA 8 bits
  const size_t size = block ? (size_t)((W + 3) / 4) * ((H + 3) / 4) * block : (size_t)W * H * 4;
  if (b.size() < size) return false;
  const BYTE* d = b.data() + b.size() - size;
  w = W; h = H; out.assign((size_t)W * H, 0);
  if (!block) { memcpy(out.data(), d, size); return true; }
  for (int by = 0; by < (H + 3) / 4; ++by) for (int bx = 0; bx < (W + 3) / 4; ++bx) {
    BYTE al[16]; memset(al, 255, sizeof al);
    if (fmt == 15) {
      BYTE t[8] = { d[0], d[1] };
      if (t[0] > t[1]) { for (int i = 1; i < 7; ++i) t[1 + i] = (BYTE)(((7 - i) * t[0] + i * t[1]) / 7); }
      else { for (int i = 1; i < 5; ++i) t[1 + i] = (BYTE)(((5 - i) * t[0] + i * t[1]) / 5); t[6] = 0; t[7] = 255; }
      unsigned long long bits = 0; for (int i = 0; i < 6; ++i) bits |= (unsigned long long)d[2 + i] << (8 * i);
      for (int i = 0; i < 16; ++i) al[i] = t[(bits >> (3 * i)) & 7];
      d += 8;
    } else if (fmt == 14) {
      for (int i = 0; i < 16; ++i) al[i] = (BYTE)(((d[i >> 1] >> ((i & 1) * 4)) & 15) * 17);
      d += 8;
    }
    UINT16 c0, c1; UINT32 idx; memcpy(&c0, d, 2); memcpy(&c1, d + 2, 2); memcpy(&idx, d + 4, 4); d += 8;
    int pal[4][4];   // R V B A
    auto rgb = [](UINT16 c, int* o) { o[0] = (c >> 11) * 255 / 31; o[1] = ((c >> 5) & 63) * 255 / 63; o[2] = (c & 31) * 255 / 31; o[3] = 255; };
    rgb(c0, pal[0]); rgb(c1, pal[1]);
    const bool four = c0 > c1 || block == 16;
    for (int k = 0; k < 4; ++k) {
      pal[2][k] = four ? (2 * pal[0][k] + pal[1][k]) / 3 : (pal[0][k] + pal[1][k]) / 2;
      pal[3][k] = four ? (pal[0][k] + 2 * pal[1][k]) / 3 : 0;
    }
    for (int i = 0; i < 16; ++i) {
      const int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2); if (x >= W || y >= H) continue;
      const int* c = pal[(idx >> (2 * i)) & 3];
      const UINT32 a = block == 16 ? al[i] : (UINT32)c[3];
      out[(size_t)y * W + x] = (a << 24) | (c[0] << 16) | (c[1] << 8) | c[2];
    }
  }
  return true;
}

struct Icon { std::vector<UINT32> px; int w = 0, h = 0; };
std::map<std::string, Icon> g_icons;
std::mutex g_iconLock;   // roue (fil de dessin) et inventaire (fil du rendu)
bool g_iconsLoaded = false;

void Load() {
  Bytes script, vtf; std::vector<UINT32> atlas; int aw = 0, ah = 0;
  if (!GameFile("scripts/hud_1600x1200/hud_items_1600x1200.txt", script) || !GameFile("materials/hud/gui_1600_1200.vtf", vtf) ||
      !DecodeVtf(vtf, atlas, aw, ah)) { Log("Images du jeu : liste ou planche illisible, la roue garde les images de la barre"); return; }
  // blocs « nom { "x" "..." "y" "..." "width" "..." "height" "..." } », commentaires // ignores
  std::vector<std::string> tok;
  for (size_t i = 0; i < script.size();) {
    const char c = (char)script[i];
    if (c == '/' && i + 1 < script.size() && script[i + 1] == '/') { while (i < script.size() && script[i] != '\n') ++i; }
    else if (c == '"') { size_t j = ++i; while (j < script.size() && script[j] != '"') ++j; tok.emplace_back((const char*)script.data() + i, j - i); i = j + 1; }
    else if (c == '{' || c == '}') { tok.emplace_back(1, c); ++i; }
    else if ((BYTE)c <= ' ') ++i;
    else { size_t j = i; while (j < script.size() && script[j] > ' ' && script[j] != '{' && script[j] != '}' && script[j] != '"') ++j;
           tok.emplace_back((const char*)script.data() + i, j - i); i = j; }
  }
  std::string name; int r[4] = { -1, -1, -1, -1 };
  for (size_t i = 0; i < tok.size(); ++i) {
    if (tok[i] == "{") { name = i ? Lower(tok[i - 1]) : ""; r[0] = r[1] = r[2] = r[3] = -1; }
    else if (tok[i] == "}") {
      if (r[0] >= 0 && r[1] >= 0 && r[2] > 0 && r[3] > 0 && r[2] <= 512 && r[3] <= 512 && r[0] + r[2] <= aw && r[1] + r[3] <= ah) {
        Icon& ic = g_icons[name]; ic.w = r[2]; ic.h = r[3]; ic.px.resize((size_t)r[2] * r[3]);
        for (int y = 0; y < r[3]; ++y) for (int x = 0; x < r[2]; ++x) {
          const UINT32 v = atlas[(size_t)(r[1] + y) * aw + r[0] + x], a = v >> 24;
          ic.px[(size_t)y * r[2] + x] = (a << 24) | ((((v >> 16) & 255) * a / 255) << 16) | ((((v >> 8) & 255) * a / 255) << 8) | ((v & 255) * a / 255);
        }
      }
      r[0] = r[1] = r[2] = r[3] = -1;
    } else if (i + 1 < tok.size()) {
      static const char* kKeys[4] = { "x", "y", "width", "height" };
      for (int k = 0; k < 4; ++k) if (Lower(tok[i]) == kKeys[k]) { r[k] = atoi(tok[i + 1].c_str()); ++i; break; }
    }
  }
  Log("Images du jeu : %u objets (planche %d x %d)", (unsigned)g_icons.size(), aw, ah);
}
}   // namespace

void ItemIcon_SetRoot(const wchar_t* gameDir) { g_root = gameDir; }

bool ItemIcon_At(int k, const char** name, const UINT32** px, int* w, int* h) {
  std::lock_guard<std::mutex> lock(g_iconLock);
  if (!g_iconsLoaded) { g_iconsLoaded = true; Load(); }
  if (k < 0 || k >= (int)g_icons.size()) return false;
  auto it = g_icons.begin(); std::advance(it, k);
  *name = it->first.c_str(); *px = it->second.px.data(); *w = it->second.w; *h = it->second.h;
  return true;
}

bool ItemIcon_Get(const char* model, const UINT32** px, int* w, int* h) {
  std::lock_guard<std::mutex> lock(g_iconLock);
  if (!model || !model[0]) return false;
  if (!g_iconsLoaded) { g_iconsLoaded = true; Load(); }
  std::string n = model;
  const size_t s = n.find_last_of("\\/"); if (s != std::string::npos) n.erase(0, s + 1);
  const size_t dot = n.rfind('.'); if (dot != std::string::npos) n.erase(dot);
  n = Lower(n);
  const auto it = g_icons.find(n);
  static std::vector<std::string> seen;
  if (std::find(seen.begin(), seen.end(), n) == seen.end()) { seen.push_back(n); Log("Images du jeu : modele « %s » -> %s", n.c_str(), it != g_icons.end() ? "trouve" : "pas d'image"); }
  if (it == g_icons.end()) return false;
  *px = it->second.px.data(); *w = it->second.w; *h = it->second.h;
  return true;
}
}   // namespace dmvr

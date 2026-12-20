#include "logo.h"
#include "log.h"
#include <cstring>
#pragma comment(lib, "msimg32.lib")
namespace dmvr {
const UINT32* Logo_Pixels() {
  static const UINT32* px = nullptr; static bool tried = false;
  if (tried) return px;
  tried = true;
  HMODULE m = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&Logo_Pixels, &m);
  HRSRC r = m ? FindResourceW(m, MAKEINTRESOURCEW(101), RT_RCDATA) : nullptr;
  HGLOBAL g = r ? LoadResource(m, r) : nullptr;
  if (g && SizeofResource(m, r) == (DWORD)(LOGO_S * LOGO_S * 4)) px = (const UINT32*)LockResource(g);
  else Log("Logo: ressource emblem absente");
  return px;
}
void Logo_Faded(float a, UINT32* out) {
  const UINT32* p = Logo_Pixels(); if (!p) { memset(out, 0, LOGO_S * LOGO_S * 4); return; }
  const unsigned k = (unsigned)(a < 0.f ? 0.f : a > 1.f ? 255.f : a * 255.f);
  for (int i = 0; i < LOGO_S * LOGO_S; ++i) {
    UINT32 v = p[i];
    out[i] = ((((v >> 24) & 255) * k / 255) << 24) | ((((v >> 16) & 255) * k / 255) << 16) | ((((v >> 8) & 255) * k / 255) << 8) | ((v & 255) * k / 255);
  }
}
static void LogoBlit(HDC dc, int x, int y, int w, int h);
void Icon_Draw(HDC dc, int index, int x, int y, int size) {
  const int S = 96, N = 7;
  static HDC mem = nullptr; static bool tried = false;
  if (!tried) {
    tried = true;
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&Logo_Pixels, &m);
    HRSRC r = m ? FindResourceW(m, MAKEINTRESOURCEW(102), RT_RCDATA) : nullptr;
    HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    if (!g || SizeofResource(m, r) != (DWORD)(S * S * N * 4)) { Log("Logo: ressource icones absente"); return; }
    const UINT32* p = (const UINT32*)LockResource(g);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = S; bi.bmiHeader.biHeight = -S * N;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HDC dcm = CreateCompatibleDC(nullptr); HBITMAP bm = CreateDIBSection(dcm, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bm) { DeleteDC(dcm); return; }
    UINT32* o = (UINT32*)bits;   // AlphaBlend veut des couleurs pre-multipliees
    for (int i = 0; i < S * S * N; ++i) { UINT32 v = p[i]; const UINT32 a = v >> 24; o[i] = (a << 24) | ((((v >> 16) & 255) * a / 255) << 16) | ((((v >> 8) & 255) * a / 255) << 8) | ((v & 255) * a / 255); }
    SelectObject(dcm, bm); mem = dcm;
  }
  if (!mem || index < 0 || index >= N) return;
  BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
  SetStretchBltMode(dc, HALFTONE);
  AlphaBlend(dc, x, y, size, size, mem, 0, index * S, S, S, bf);
}
void Logo_Draw(HDC dc, int x, int y, int size) { LogoBlit(dc, x, y, size, size); }
void Logo_DrawW(HDC dc, int x, int y, int w, int h) { LogoBlit(dc, x, y, w, h); }
static void LogoBlit(HDC dc, int x, int y, int w, int h) {
  static HDC mem = nullptr; static HBITMAP bmp = nullptr;
  if (!mem) {
    const UINT32* p = Logo_Pixels(); if (!p) return;
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = LOGO_S; bi.bmiHeader.biHeight = -LOGO_S;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; mem = CreateCompatibleDC(nullptr); bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) { DeleteDC(mem); mem = nullptr; return; }
    memcpy(bits, p, LOGO_S * LOGO_S * 4); SelectObject(mem, bmp);
  }
  BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
  SetStretchBltMode(dc, HALFTONE);
  AlphaBlend(dc, x, y, w, h, mem, 0, 0, LOGO_S, LOGO_S, bf);
}
}

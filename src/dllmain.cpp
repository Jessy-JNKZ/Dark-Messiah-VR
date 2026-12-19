// Jalon 2 (etape 2) : hooks Direct3DCreate9(Ex) -> CreateDevice -> Reset/Present/EndScene + diagnostics.
#include <windows.h>
#include <d3d9.h>
#include <MinHook.h>
#include "log.h"
#include "bridge.h"
#include "view.h"
#include "input.h"
#include "ui.h"
#include "xr.h"
#include "trace.h"
#include "rec.h"
#include <cmath>
#include <regex>
#include <vector>
#include <string>

using namespace dmvr;

typedef IDirect3D9* (WINAPI* PFN_Direct3DCreate9)(UINT);
typedef HRESULT     (WINAPI* PFN_Direct3DCreate9Ex)(UINT, IDirect3D9Ex**);
typedef HRESULT (WINAPI* PFN_CreateDevice)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
typedef HRESULT (WINAPI* PFN_CreateDeviceEx)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**);
typedef HRESULT (WINAPI* PFN_Reset)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT (WINAPI* PFN_Present)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (WINAPI* PFN_EndScene)(IDirect3DDevice9*);

static PFN_Direct3DCreate9   g_origCreate9   = nullptr;
static PFN_Direct3DCreate9Ex g_origCreate9Ex = nullptr;
static PFN_CreateDevice      g_origCreateDevice   = nullptr;
static PFN_CreateDeviceEx    g_origCreateDeviceEx = nullptr;
static PFN_Reset    g_origReset    = nullptr;
static PFN_Present  g_origPresent  = nullptr;
static PFN_EndScene g_origEndScene = nullptr;
typedef HRESULT (WINAPI* PFN_DIP)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
static PFN_DIP g_origDIP = nullptr;
static HRESULT WINAPI Hook_DIP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT base, UINT minV, UINT nv, UINT start, UINT pc) {
  View_CountDip();
  if (View_InDrawVM() && View_VmDrawSkip(nv, pc)) return D3D_OK;
  return g_origDIP(d, t, base, minV, nv, start, pc);
}
// Filtrage des textures : anisotrope + biais de mip (textures lointaines et obliques plus nettes)
typedef HRESULT (WINAPI* PFN_SSS)(IDirect3DDevice9*, DWORD, D3DSAMPLERSTATETYPE, DWORD);
static PFN_SSS g_origSSS = nullptr;
static volatile LONG g_aniso = 16; static volatile DWORD g_biasBits = 0;
static HRESULT WINAPI Hook_SSS(IDirect3DDevice9* d, DWORD s, D3DSAMPLERSTATETYPE t, DWORD v) {
  const LONG an = g_aniso;
  if (an > 1 && s < 16 && t == D3DSAMP_MINFILTER && v == D3DTEXF_LINEAR) {
    HRESULT r = g_origSSS(d, s, t, D3DTEXF_ANISOTROPIC);
    g_origSSS(d, s, D3DSAMP_MAXANISOTROPY, (DWORD)an);
    if (g_biasBits) g_origSSS(d, s, D3DSAMP_MIPMAPLODBIAS, g_biasBits);
    return r;
  }
  return g_origSSS(d, s, t, v);
}
namespace dmvr {
void Bridge_SetFilter(int aniso, float bias) {
  if (aniso < 1) aniso = 1; if (aniso > 16) aniso = 16;
  DWORD b; memcpy(&b, &bias, 4); if (bias == 0.f) b = 0;
  g_aniso = aniso; g_biasBits = b;
}
}
// ---- PROTOTYPE : back buffer agrandi (BackbufferScale) ----
// Le jeu croit rendre en WxH (limite de la fenetre) ; on lui donne un back buffer plus grand et on met a l'echelle viewport/scissor.
static float g_bbScale = 1.f;                      // facteur demande (ini [Render] BackbufferScale)
static float g_bbSx = 1.f, g_bbSy = 1.f;           // facteurs reels apres arrondi
static IDirect3DSurface9* g_bbSurf = nullptr;      // pointeur (sans reference) du back buffer
static IDirect3DSurface9* g_rt0 = nullptr;
static bool g_bbActive = false;
static bool g_bbVp = false;   // ini BackbufferViewport=1 : met aussi viewport/scissor a l echelle (inutile si le moteur lit la taille du back buffer)
static void BbScalePP(D3DPRESENT_PARAMETERS* p, UINT* ow, UINT* oh) {
  if (ow) *ow = p->BackBufferWidth; if (oh) *oh = p->BackBufferHeight;
  if (g_bbScale <= 1.01f || !p->BackBufferWidth || !p->BackBufferHeight) { g_bbActive = false; g_bbSx = g_bbSy = 1.f; return; }
  UINT w = (UINT)(p->BackBufferWidth * g_bbScale + 0.5f) & ~1u, h = (UINT)(p->BackBufferHeight * g_bbScale + 0.5f) & ~1u;
  g_bbSx = (float)w / p->BackBufferWidth; g_bbSy = (float)h / p->BackBufferHeight;
  p->BackBufferWidth = w; p->BackBufferHeight = h; g_bbActive = true;
  Log("BackbufferScale: back buffer %ux%u -> %ux%u (x%.2f)", ow ? *ow : 0, oh ? *oh : 0, w, h, g_bbScale);
}
typedef HRESULT (WINAPI* PFN_SVP)(IDirect3DDevice9*, const D3DVIEWPORT9*);
typedef HRESULT (WINAPI* PFN_SSR)(IDirect3DDevice9*, const RECT*);
typedef HRESULT (WINAPI* PFN_SRT)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
static PFN_SVP g_origSVP = nullptr; static PFN_SSR g_origSSR = nullptr; static PFN_SRT g_origSRT = nullptr;
static bool RtIsBack() { return g_bbActive && (g_rt0 == nullptr || g_rt0 == g_bbSurf); }
static HRESULT WINAPI Hook_SRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
  if (i == 0) g_rt0 = s;
  return g_origSRT(d, i, s);
}
static HRESULT WINAPI Hook_SVP(IDirect3DDevice9* d, const D3DVIEWPORT9* v) {
  if (v && RtIsBack()) { D3DVIEWPORT9 n = *v; n.X = (DWORD)(v->X * g_bbSx); n.Y = (DWORD)(v->Y * g_bbSy); n.Width = (DWORD)(v->Width * g_bbSx + 0.5f); n.Height = (DWORD)(v->Height * g_bbSy + 0.5f); return g_origSVP(d, &n); }
  return g_origSVP(d, v);
}
static HRESULT WINAPI Hook_SSR(IDirect3DDevice9* d, const RECT* r) {
  if (r && RtIsBack()) { RECT n = { (LONG)(r->left * g_bbSx), (LONG)(r->top * g_bbSy), (LONG)(r->right * g_bbSx + 0.5f), (LONG)(r->bottom * g_bbSy + 0.5f) }; return g_origSSR(d, &n); }
  return g_origSSR(d, r);
}
static void BbCaptureSurf(IDirect3DDevice9* d) {
  IDirect3DSurface9* b = nullptr;
  if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b)) && b) { g_bbSurf = b; b->Release(); }
  g_rt0 = nullptr;
}
static volatile LONG g_hooked = 0, g_stop = 0;
static volatile LONG g_frames = 0, g_scenes = 0;
static bool g_cfgHead = true;
static bool g_cfgEx = false, g_cfgWindowed = true;   // dark_messiah_vr.ini
static int g_mirrorEvery = 4;
static bool g_deviceIsEx = false;
static bool g_hookedCD = false, g_hookedCDEx = false, g_hookedDev = false;

static bool HookPtr(void* target, void* detour, void** orig, const char* name) {
  MH_STATUS s = MH_CreateHook(target, detour, orig);
  if (s == MH_OK) s = MH_EnableHook(target);
  if (s != MH_OK) { Log("Hook %s a echoue: %s", name, MH_StatusToString(s)); return false; }
  Log("Hook %s installe (cible %p)", name, target);
  return true;
}

static void LogPP(const char* tag, const D3DPRESENT_PARAMETERS* p) {
  if (!p) return;
  Log("%s: %ux%u fmt=%d bbCount=%u msaa=%d swap=%d windowed=%d autoDS=%d dsFmt=%d interval=0x%X hwnd=%p",
      tag, p->BackBufferWidth, p->BackBufferHeight, (int)p->BackBufferFormat, p->BackBufferCount,
      (int)p->MultiSampleType, (int)p->SwapEffect, p->Windowed, p->EnableAutoDepthStencil,
      (int)p->AutoDepthStencilFormat, p->PresentationInterval, (void*)p->hDeviceWindow);
}

// ---- Fenetre du jeu : continuer a tourner sans le focus, sans bloquer le bureau ----
// Le moteur Source se met en pause (et capte la souris) selon WM_ACTIVATEAPP. On lui cache la perte de focus pour que
// le rendu VR continue, et on neutralise alors ses deplacements/lectures de curseur pour que le bureau reste utilisable.
static bool g_cfgKeepRunning = true;
static HWND g_gameWnd = nullptr;
static WNDPROC g_origWndProc = nullptr;
static bool g_wndUnicode = false;
typedef BOOL (WINAPI* PFN_SetCursorPos)(int, int);
typedef BOOL (WINAPI* PFN_GetCursorPos)(LPPOINT);
typedef BOOL (WINAPI* PFN_ClipCursor)(const RECT*);
static PFN_SetCursorPos g_origSetCursorPos = nullptr;
static PFN_GetCursorPos g_origGetCursorPos = nullptr;
static PFN_ClipCursor   g_origClipCursor = nullptr;
static POINT g_lastGameCursor = { -1, -1 };

static bool GameForeground() {
  HWND fg = GetForegroundWindow(); DWORD pid = 0;
  if (fg) GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}
static BOOL WINAPI Hook_SetCursorPos(int x, int y) {
  g_lastGameCursor = { x, y };
  if (!GameForeground()) return TRUE;   // le jeu recentre la souris : ignore si on travaille sur une autre fenetre
  return g_origSetCursorPos(x, y);
}
static BOOL WINAPI Hook_GetCursorPos(LPPOINT p) {
  if (p && !GameForeground() && g_lastGameCursor.x >= 0) { *p = g_lastGameCursor; return TRUE; }   // aucun mouvement vu par le jeu
  BOOL r = g_origGetCursorPos(p);
  if (r && p) { HWND w = GetForegroundWindow(); DWORD pid = 0; if (w) GetWindowThreadProcessId(w, &pid); float sx, sy; POINT o; if (pid == GetCurrentProcessId() && dmvr::Desk_CursorScale(w, &sx, &sy, &o)) { p->x = o.x + (LONG)((p->x - o.x) * sx); p->y = o.y + (LONG)((p->y - o.y) * sy); } }
  return r;
}
static BOOL WINAPI Hook_ClipCursor(const RECT* r) {
  if (r && !GameForeground()) return TRUE;
  return g_origClipCursor(r);
}
static LRESULT CALLBACK GameWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (g_cfgKeepRunning) {
    if (msg == WM_ACTIVATEAPP && !wp) {
      static int n = 0; if (n++ < 3) Log("Fenetre: perte du focus masquee au jeu (le rendu VR continue)");
      g_origClipCursor(nullptr);
      SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      return 0;
    }
    if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) return 0;
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_MINIMIZE && !GameForeground()) return 0;
  }
  return g_wndUnicode ? CallWindowProcW(g_origWndProc, h, msg, wp, lp) : CallWindowProcA(g_origWndProc, h, msg, wp, lp);
}
static void InstallWindowHooks(HWND w) {
  if (!w || g_gameWnd) return;
  g_gameWnd = w;
  HookPtr((void*)&SetCursorPos, (void*)&Hook_SetCursorPos, (void**)&g_origSetCursorPos, "SetCursorPos");
  HookPtr((void*)&GetCursorPos, (void*)&Hook_GetCursorPos, (void**)&g_origGetCursorPos, "GetCursorPos");
  HookPtr((void*)&ClipCursor,   (void*)&Hook_ClipCursor,   (void**)&g_origClipCursor,   "ClipCursor");
  if (!g_origClipCursor) g_origClipCursor = &ClipCursor;
  if (!g_cfgKeepRunning) return;
  g_wndUnicode = IsWindowUnicode(w) != 0;
  g_origWndProc = (WNDPROC)(g_wndUnicode ? SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)&GameWndProc)
                                         : SetWindowLongPtrA(w, GWLP_WNDPROC, (LONG_PTR)&GameWndProc));
  Log("Fenetre: procedure du jeu %s (hwnd=%p, %s)", g_origWndProc ? "interceptee" : "NON interceptee", (void*)w, g_wndUnicode ? "unicode" : "ansi");
}
// Hooks clavier bas niveau (WH_KEYBOARD_LL) poses par le moteur / le lanceur : ils avalent Alt+Tab et la touche Windows.
// On les enveloppe : ces combinaisons systeme passent toujours, le reste est transmis a leur procedure.
typedef HHOOK (WINAPI* PFN_SetHookA)(int, HOOKPROC, HINSTANCE, DWORD);
typedef HHOOK (WINAPI* PFN_SetHookW)(int, HOOKPROC, HINSTANCE, DWORD);
static PFN_SetHookA g_origSetHookA = nullptr;
static PFN_SetHookW g_origSetHookW = nullptr;
static HOOKPROC g_llProcs[8] = {};
static bool SystemCombo(LPARAM lp) {
  const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)lp;
  bool alt = (k->flags & LLKHF_ALTDOWN) != 0;
  return k->vkCode == VK_LWIN || k->vkCode == VK_RWIN || (alt && (k->vkCode == VK_TAB || k->vkCode == VK_ESCAPE || k->vkCode == VK_F4)) ||
         ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && k->vkCode == VK_ESCAPE);
}
template <int I> static LRESULT CALLBACK LLWrap(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION && SystemCombo(lp)) return CallNextHookEx(nullptr, code, wp, lp);
  return g_llProcs[I](code, wp, lp);
}
static HOOKPROC const g_llWraps[8] = { LLWrap<0>, LLWrap<1>, LLWrap<2>, LLWrap<3>, LLWrap<4>, LLWrap<5>, LLWrap<6>, LLWrap<7> };
static HOOKPROC WrapLL(int id, HOOKPROC p) {
  if (id != WH_KEYBOARD_LL || !p) return p;
  for (int i = 0; i < 8; ++i) if (!g_llProcs[i] || g_llProcs[i] == p) { g_llProcs[i] = p; Log("Clavier: hook bas niveau du jeu enveloppe (Alt+Tab / Windows laisses au systeme)"); return g_llWraps[i]; }
  return p;
}
static HHOOK WINAPI Hook_SetHookA(int id, HOOKPROC p, HINSTANCE h, DWORD t) { return g_origSetHookA(id, WrapLL(id, p), h, t); }
static HHOOK WINAPI Hook_SetHookW(int id, HOOKPROC p, HINSTANCE h, DWORD t) { return g_origSetHookW(id, WrapLL(id, p), h, t); }

static void ApplyWindowed(D3DPRESENT_PARAMETERS* p) {
  if (!g_cfgWindowed || !p || p->Windowed) return;
  p->Windowed = TRUE; p->FullScreen_RefreshRateInHz = 0;
  if (p->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE && p->PresentationInterval != D3DPRESENT_INTERVAL_ONE)
    p->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
}

// ---- Device ----
static HRESULT WINAPI Hook_Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
  Bridge_ReleaseD3D9();                       // obligatoire avant Reset (ressources DEFAULT)
  if (g_deviceIsEx && g_cfgWindowed && p) { p->Windowed = TRUE; p->FullScreen_RefreshRateInHz = 0; }
  else if (g_hookedDev) ApplyWindowed(p);
  UINT rOW = 0, rOH = 0; if (p) BbScalePP(p, &rOW, &rOH);
  LogPP("Reset (avant)", p);
  HRESULT hr = g_origReset(d, p);
  Log("Reset -> hr=0x%08lX", (unsigned long)hr);
  if (p && g_bbActive) { p->BackBufferWidth = rOW; p->BackBufferHeight = rOH; if (SUCCEEDED(hr)) BbCaptureSurf(d); }
  return hr;
}

static std::wstring DxvkFlag();
static HRESULT WINAPI Hook_Present(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
  LONG n = InterlockedIncrement(&g_frames);
  if (n == 2) Trace_InstallCrashFilter();
  if (n == 120) DeleteFileW(DxvkFlag().c_str());   // le jeu affiche des images : DXVK (s'il est la) fonctionne
  if (n == 1 || n % 600 == 0) {
    Log("Present #%ld (EndScene=%ld)", n, g_scenes);
    if (n == 1) {
      IDirect3DSurface9* bb = nullptr;
      if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC sd{}; bb->GetDesc(&sd);
        Log("BackBuffer: %ux%u fmt=%d pool=%d usage=0x%lX", sd.Width, sd.Height, (int)sd.Format, (int)sd.Pool, sd.Usage);
        bb->Release();
      }
    }
  }
  // mesures de cadence : intervalle entre deux Present (= une image du jeu, un oeil), et temps de chaque etape
  static LARGE_INTEGER qf = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
  static LONGLONG last = 0; static double sFrame = 0, sMax = 0, sView = 0, sBridge = 0, sInput = 0, sPres = 0; static int cnt = 0;
  auto now = [] { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; };
  auto ms = [&](LONGLONG a0, LONGLONG a1) { return 1000.0 * (double)(a1 - a0) / (double)qf.QuadPart; };
  LONGLONG t0 = now();
  if (last) { double f = ms(last, t0); sFrame += f; if (f > sMax) sMax = f; ++cnt; }
  last = t0;
  View_Poll((int)n);
  LONGLONG t1 = now();
  Bridge_OnFrame(d, g_deviceIsEx);
  LONGLONG t2 = now();
  Input_Tick();
  LONGLONG t3 = now();
  // Le miroir sur l'ecran du PC coute ~7 ms par image (Present bloque) : on ne l'affiche qu'une image sur N.
  // Hors jeu stereo (menus, chargement), toutes les images sont affichees.
  static unsigned mirrorN = 0;
  HRESULT hr = D3D_OK;
  if (g_mirrorEvery <= 1 || !Bridge_InStereo() || (++mirrorN % (unsigned)g_mirrorEvery) == 0) hr = g_origPresent(d, a, b, w, r);
  LONGLONG t4 = now();
  { static double prevMod = 0.0; static LONGLONG prev = 0; const double total = prev ? ms(prev, t0) : 0.0;   // temps du jeu seul = intervalle - part du mod de l'image precedente
    if (prev) Input_BenchFrame(total - prevMod, total); prev = t0; prevMod = ms(t0, t4); }
  sView += ms(t0, t1); sBridge += ms(t1, t2); sInput += ms(t2, t3); sPres += ms(t3, t4);
  if (Trace_On()) {   // une ligne par image (= un oeil) : intervalle total et part du mod
    static LONGLONG prevT0 = 0; const double total = prevT0 ? ms(prevT0, t0) : 0.0; prevT0 = t0;
    Trace("IMG %ld total %.2f | vue %.2f pont %.2f entrees %.2f present %.2f%s", n, total, ms(t0, t1), ms(t1, t2), ms(t2, t3), ms(t3, t4), total > 25.0 ? "  <== PIC" : "");
  }
  if (cnt >= 600) {
    float wAvg = 0.f, period = 0.f; int wN = 0; Xr_TakeWaitStats(&wAvg, &wN, &period);
    double fr = sFrame / cnt;
    Log("Perf: image jeu %.2f ms (%.0f img/s, %.0f paires/s, pire %.1f ms) | vue %.2f, pont %.2f, entrees %.2f, Present %.2f ms | jeu seul %.2f ms | attente casque %.2f ms x%d (casque %.1f Hz)",
        fr, 1000.0 / fr, 500.0 / fr, sMax, sView / cnt, sBridge / cnt, sInput / cnt, sPres / cnt,
        fr - (sView + sBridge + sInput + sPres) / cnt, wAvg, wN, period > 0.f ? 1000.f / period : 0.f);
    sFrame = sMax = sView = sBridge = sInput = sPres = 0; cnt = 0;
  }
  return hr;
}

static HRESULT WINAPI Hook_EndScene(IDirect3DDevice9* d) {
  InterlockedIncrement(&g_scenes);
  return g_origEndScene(d);
}

static void HookDevice(IDirect3DDevice9* dev) {
  if (!dev || g_hookedDev) return;
  void** vt = *reinterpret_cast<void***>(dev);
  g_hookedDev = true;
  HookPtr(vt[16], (void*)&Hook_Reset,    (void**)&g_origReset,    "IDirect3DDevice9::Reset");
  HookPtr(vt[17], (void*)&Hook_Present,  (void**)&g_origPresent,  "IDirect3DDevice9::Present");
  HookPtr(vt[42], (void*)&Hook_EndScene, (void**)&g_origEndScene, "IDirect3DDevice9::EndScene");
  HookPtr(vt[82], (void*)&Hook_DIP,      (void**)&g_origDIP,      "IDirect3DDevice9::DrawIndexedPrimitive");
  HookPtr(vt[69], (void*)&Hook_SSS,     (void**)&g_origSSS,     "IDirect3DDevice9::SetSamplerState");
  if (g_bbScale > 1.01f && g_bbVp) {
    HookPtr(vt[37], (void*)&Hook_SRT, (void**)&g_origSRT, "IDirect3DDevice9::SetRenderTarget");
    HookPtr(vt[47], (void*)&Hook_SVP, (void**)&g_origSVP, "IDirect3DDevice9::SetViewport");
    HookPtr(vt[75], (void*)&Hook_SSR, (void**)&g_origSSR, "IDirect3DDevice9::SetScissorRect");
    BbCaptureSurf(dev);
  }
}

// ---- IDirect3D9 ----
static HRESULT WINAPI Hook_CreateDevice(IDirect3D9* d3d, UINT ad, D3DDEVTYPE t, HWND w, DWORD flags,
                                        D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
  Log("CreateDevice(adapter=%u type=%d hwnd=%p flags=0x%lX)", ad, (int)t, (void*)w, flags);
  LogPP("  PresentParameters", pp);
  HRESULT hr = E_FAIL;
  UINT bbOW = 0, bbOH = 0; if (pp) BbScalePP(pp, &bbOW, &bbOH);
  if (g_cfgEx && g_cfgWindowed && g_origCreate9Ex && pp) {
    // Remplace le device par un IDirect3DDevice9Ex fenetre (superset de IDirect3DDevice9).
    D3DPRESENT_PARAMETERS ex = *pp;
    ex.Windowed = TRUE; ex.FullScreen_RefreshRateInHz = 0;
    IDirect3D9Ex* d3dEx = nullptr;
    HRESULT h1 = g_origCreate9Ex(D3D_SDK_VERSION, &d3dEx);
    Log("  [Ex] Direct3DCreate9Ex -> hr=0x%08lX", (unsigned long)h1);
    if (SUCCEEDED(h1) && d3dEx) {
      IDirect3DDevice9Ex* devEx = nullptr;
      hr = d3dEx->CreateDeviceEx(ad, t, w, flags, &ex, nullptr, &devEx);
      Log("  [Ex] CreateDeviceEx(windowed) -> hr=0x%08lX dev=%p", (unsigned long)hr, (void*)devEx);
      d3dEx->Release();
      if (SUCCEEDED(hr) && devEx) {
        *pp = ex;                               // l'appelant voit les parametres reellement utilises
        *out = devEx; g_deviceIsEx = true;
      } else hr = E_FAIL;
    }
    if (FAILED(hr)) Log("  [Ex] echec -> repli sur le device standard");
  }
  if (FAILED(hr) && g_cfgWindowed && pp && !pp->Windowed) {   // plein ecran exclusif -> fenetre plein ecran (Alt+Tab, fenetres par-dessus)
    D3DPRESENT_PARAMETERS wp = *pp; ApplyWindowed(&wp);
    hr = g_origCreateDevice(d3d, ad, t, w, flags, &wp, out);
    Log("  CreateDevice(fenetre plein ecran) -> hr=0x%08lX", (unsigned long)hr);
    if (SUCCEEDED(hr)) *pp = wp;
  }
  if (FAILED(hr)) hr = g_origCreateDevice(d3d, ad, t, w, flags, pp, out);
  Log("CreateDevice -> hr=0x%08lX dev=%p isEx=%d windowed=%d", (unsigned long)hr, out ? (void*)*out : nullptr, (int)g_deviceIsEx, pp ? (int)pp->Windowed : -1);
  if (pp && g_bbActive) { pp->BackBufferWidth = bbOW; pp->BackBufferHeight = bbOH; }   // le jeu garde sa taille d origine
  if (SUCCEEDED(hr) && out) { HookDevice(*out); InstallWindowHooks(pp && pp->hDeviceWindow ? pp->hDeviceWindow : w); }
  return hr;
}

static HRESULT WINAPI Hook_CreateDeviceEx(IDirect3D9Ex* d3d, UINT ad, D3DDEVTYPE t, HWND w, DWORD flags,
                                          D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m, IDirect3DDevice9Ex** out) {
  Log("CreateDeviceEx(adapter=%u type=%d hwnd=%p flags=0x%lX)", ad, (int)t, (void*)w, flags);
  LogPP("  PresentParameters", pp);
  HRESULT hr = g_origCreateDeviceEx(d3d, ad, t, w, flags, pp, m, out);
  Log("CreateDeviceEx -> hr=0x%08lX dev=%p", (unsigned long)hr, out ? (void*)*out : nullptr);
  if (SUCCEEDED(hr) && out) { g_deviceIsEx = true; HookDevice(*out); }
  return hr;
}

// ---- PROTOTYPE : faux bureau plus grand (AllowOversize=1) ----
// Le jeu refuse une fenetre plus grande que le bureau : on lui annonce un bureau plus grand que l'ecran reel.
static std::wstring g_iniPath;
static bool g_fakeDesk = false; static int g_fkW = 0, g_fkH = 0;
typedef int (WINAPI* PFN_GSM)(int);
typedef BOOL (WINAPI* PFN_SPIW)(UINT, UINT, PVOID, UINT);
typedef BOOL (WINAPI* PFN_GMIW)(HMONITOR, LPMONITORINFO);
typedef HRESULT (WINAPI* PFN_GADM)(IDirect3D9*, UINT, D3DDISPLAYMODE*);
static PFN_GSM g_origGSM = nullptr; static PFN_SPIW g_origSPIW = nullptr, g_origSPIA = nullptr;
static PFN_GMIW g_origGMIW = nullptr, g_origGMIA = nullptr; static PFN_GADM g_origGADM = nullptr;
static int WINAPI Hook_GSM(int n) {
  int v = g_origGSM(n);
  if (!g_fakeDesk) return v;
  switch (n) {
    case SM_CXSCREEN: case SM_CXFULLSCREEN: case SM_CXMAXIMIZED: case SM_CXVIRTUALSCREEN: return v > g_fkW ? v : g_fkW;
    case SM_CYSCREEN: case SM_CYFULLSCREEN: case SM_CYMAXIMIZED: case SM_CYVIRTUALSCREEN: return v > g_fkH ? v : g_fkH;
  }
  return v;
}
static BOOL WINAPI Hook_SPIW(UINT a, UINT b, PVOID c, UINT d) {
  BOOL r = g_origSPIW(a, b, c, d);
  if (r && g_fakeDesk && a == SPI_GETWORKAREA && c) { RECT* w = (RECT*)c; w->left = 0; w->top = 0; w->right = g_fkW; w->bottom = g_fkH; }
  return r;
}
static BOOL WINAPI Hook_SPIA(UINT a, UINT b, PVOID c, UINT d) {
  BOOL r = g_origSPIA(a, b, c, d);
  if (r && g_fakeDesk && a == SPI_GETWORKAREA && c) { RECT* w = (RECT*)c; w->left = 0; w->top = 0; w->right = g_fkW; w->bottom = g_fkH; }
  return r;
}
static BOOL WINAPI Hook_GMIW(HMONITOR m, LPMONITORINFO mi) {
  BOOL r = g_origGMIW(m, mi);
  if (r && g_fakeDesk && mi) { mi->rcMonitor = { 0, 0, g_fkW, g_fkH }; mi->rcWork = mi->rcMonitor; }
  return r;
}
static BOOL WINAPI Hook_GMIA(HMONITOR m, LPMONITORINFO mi) {
  BOOL r = g_origGMIA(m, mi);
  if (r && g_fakeDesk && mi) { mi->rcMonitor = { 0, 0, g_fkW, g_fkH }; mi->rcWork = mi->rcMonitor; }
  return r;
}
static HRESULT WINAPI Hook_GADM(IDirect3D9* d, UINT ad, D3DDISPLAYMODE* m) {
  HRESULT r = g_origGADM(d, ad, m);
  if (SUCCEEDED(r) && g_fakeDesk && m) { if ((int)m->Width < g_fkW) m->Width = g_fkW; if ((int)m->Height < g_fkH) m->Height = g_fkH; }
  return r;
}
// Curseur : le bureau annonce est plus grand que l'ecran -> on etire les coordonnees du curseur autour de l'origine du client du jeu
typedef BOOL (WINAPI* PFN_GCP)(LPPOINT);
static PFN_GCP g_origGCP = nullptr;
namespace dmvr {
bool Desk_CursorScale(HWND w, float* sx, float* sy, POINT* o) {
  *sx = *sy = 1.f; if (!g_fakeDesk || !w) return false;
  // Menus seulement (curseur visible). En jeu, le moteur replace la souris au centre et lit l'ecart : l'etirer faisait
  // descendre le regard en permanence jusqu'a 89 deg (armes hors champ, tirs et coups a cote).
  { CURSORINFO ci{}; ci.cbSize = sizeof ci; if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return false; }
  RECT rc; POINT org{ 0, 0 };
  if (!GetClientRect(w, &rc) || !ClientToScreen(w, &org)) return false;
  const int rw = g_origGSM ? g_origGSM(SM_CXSCREEN) : GetSystemMetrics(SM_CXSCREEN), rh = g_origGSM ? g_origGSM(SM_CYSCREEN) : GetSystemMetrics(SM_CYSCREEN);
  const int availW = rw - org.x, availH = rh - org.y;
  if (availW > 100 && rc.right > availW) *sx = (float)rc.right / (float)availW;
  if (availH > 100 && rc.bottom > availH) *sy = (float)rc.bottom / (float)availH;
  *o = org; return *sx > 1.001f || *sy > 1.001f;
}
}
static BOOL WINAPI Hook_GCP(LPPOINT p) {
  BOOL r = g_origGCP(p);
  if (r && g_fakeDesk && p) {
    HWND w = GetForegroundWindow(); DWORD pid = 0; if (w) GetWindowThreadProcessId(w, &pid);
    float sx, sy; POINT o;
    if (pid == GetCurrentProcessId() && dmvr::Desk_CursorScale(w, &sx, &sy, &o)) { p->x = o.x + (LONG)((p->x - o.x) * sx); p->y = o.y + (LONG)((p->y - o.y) * sy); }
  }
  return r;
}
typedef LRESULT (WINAPI* PFN_DMW)(const MSG*);
static PFN_DMW g_origDMW = nullptr, g_origDMA = nullptr;
static void ScaleMouseMsg(MSG& m) {
  if (!g_fakeDesk || m.message < WM_MOUSEMOVE || m.message > WM_MBUTTONDBLCLK || m.message == 0x20A) return;
  float sx, sy; POINT o; if (!dmvr::Desk_CursorScale(m.hwnd, &sx, &sy, &o)) return;
  int x = (short)LOWORD(m.lParam), y = (short)HIWORD(m.lParam);
  x = (int)(x * sx); y = (int)(y * sy);
  m.lParam = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
}
static LRESULT WINAPI Hook_DMW(const MSG* m) { MSG c = *m; ScaleMouseMsg(c); return g_origDMW(&c); }
static LRESULT WINAPI Hook_DMA(const MSG* m) { MSG c = *m; ScaleMouseMsg(c); return g_origDMA(&c); }
namespace dmvr { int Desk_RealMetric(int n) { return g_origGSM ? g_origGSM(n) : GetSystemMetrics(n); } }
static void InstallFakeDesktop() {
  { const int fh = GetPrivateProfileIntW(L"Render", L"FitHeight", 1400, g_iniPath.c_str()); g_fkW = GetSystemMetrics(SM_CXSCREEN); g_fkH = fh + 80; { wchar_t a[32] = {}, b[32] = {}; GetPrivateProfileStringW(L"Render", L"HmdHalfH", L"0.9425", a, 32, g_iniPath.c_str()); GetPrivateProfileStringW(L"Render", L"HmdHalfV", L"0.9599", b, 32, g_iniPath.c_str()); const float hh = (float)_wtof(a), hv = (float)_wtof(b); const int fw = (hh > 0.3f && hv > 0.3f) ? (int)(fh * tanf(hh) / tanf(hv)) + 80 : 0; if (g_fkW < fw) g_fkW = fw; } const int rh = GetSystemMetrics(SM_CYSCREEN); if (g_fkH < rh) g_fkH = rh; }   // meme largeur que l ecran : la fenetre reste centree horizontalement et collee en haut
  g_fakeDesk = true;
  HookPtr((void*)&GetSystemMetrics, (void*)&Hook_GSM, (void**)&g_origGSM, "GetSystemMetrics");
  HookPtr((void*)&SystemParametersInfoW, (void*)&Hook_SPIW, (void**)&g_origSPIW, "SystemParametersInfoW");
  HookPtr((void*)&SystemParametersInfoA, (void*)&Hook_SPIA, (void**)&g_origSPIA, "SystemParametersInfoA");
  HookPtr((void*)&GetMonitorInfoW, (void*)&Hook_GMIW, (void**)&g_origGMIW, "GetMonitorInfoW");
  HookPtr((void*)&GetMonitorInfoA, (void*)&Hook_GMIA, (void**)&g_origGMIA, "GetMonitorInfoA");
  HookPtr((void*)&DispatchMessageW, (void*)&Hook_DMW, (void**)&g_origDMW, "DispatchMessageW");
  HookPtr((void*)&DispatchMessageA, (void*)&Hook_DMA, (void**)&g_origDMA, "DispatchMessageA");
}
static void HookD3D9Object(IDirect3D9* d3d) {
  if (!d3d || g_hookedCD) return;
  void** vt = *reinterpret_cast<void***>(d3d);
  g_hookedCD = HookPtr(vt[16], (void*)&Hook_CreateDevice, (void**)&g_origCreateDevice, "IDirect3D9::CreateDevice");
  if (g_fakeDesk) HookPtr(vt[8], (void*)&Hook_GADM, (void**)&g_origGADM, "IDirect3D9::GetAdapterDisplayMode");
}

static IDirect3D9* WINAPI Hook_Direct3DCreate9(UINT sdk) {
  IDirect3D9* d3d = g_origCreate9(sdk);
  Log("Direct3DCreate9(SDKVersion=%u) -> %p", sdk, (void*)d3d);
  HookD3D9Object(d3d);
  return d3d;
}

static HRESULT WINAPI Hook_Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex** out) {
  HRESULT hr = g_origCreate9Ex(sdk, out);
  Log("Direct3DCreate9Ex(SDKVersion=%u) -> hr=0x%08lX, obj=%p", sdk, (unsigned long)hr, out ? (void*)*out : nullptr);
  if (SUCCEEDED(hr) && out && *out) {
    HookD3D9Object(*out);
    if (!g_hookedCDEx) {
      void** vt = *reinterpret_cast<void***>(*out);
      g_hookedCDEx = HookPtr(vt[20], (void*)&Hook_CreateDeviceEx, (void**)&g_origCreateDeviceEx, "IDirect3D9Ex::CreateDeviceEx");
    }
  }
  return hr;
}

static bool HookExport(HMODULE mod, const char* name, void* detour, void** orig) {
  void* target = (void*)GetProcAddress(mod, name);
  if (!target) { Log("Export %s introuvable", name); return false; }
  return HookPtr(target, detour, orig, name);
}

static bool TryInstall() {
  HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
  if (!d3d9) return false;
  Log("d3d9.dll charge a %p", (void*)d3d9);
  HookExport(d3d9, "Direct3DCreate9",   (void*)&Hook_Direct3DCreate9,   (void**)&g_origCreate9);
  HookExport(d3d9, "Direct3DCreate9Ex", (void*)&Hook_Direct3DCreate9Ex, (void**)&g_origCreate9Ex);
  InterlockedExchange(&g_hooked, 1);
  return true;
}

static DWORD WINAPI WaitThread(LPVOID) {
  for (int i = 0; i < 60000 && !g_stop; ++i) {
    if (TryInstall()) return 0;
    Sleep(1);
  }
  if (!g_hooked) Log("d3d9.dll jamais charge : abandon de l'attente");
  return 0;
}

static int g_fitW = 0, g_fitH2 = 0;   // resolution adaptee au casque a reecrire en quittant
// Le lanceur wiltOS impose la resolution au jeu (ligne de commande) depuis _mods\core\user_settings.json :
// c'est la vraie source, le registre est ecrase par elle.
static void SetLauncherRes(int w, int h, int windowed) {
  std::wstring path = ModDir(); size_t sl = path.find_last_of(L"\\/");
  if (sl == std::wstring::npos) return;
  path = path.substr(0, sl) + L"\\core\\user_settings.json";
  std::string txt;
  { HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n = GetFileSize(f, nullptr), rd = 0;
    if (n > 0 && n < (1u << 20)) { txt.resize(n); ReadFile(f, &txt[0], n, &rd, nullptr); txt.resize(rd); }
    CloseHandle(f); }
  if (txt.empty()) return;
  static const std::regex rw(R"("screen_width"\s*:\s*(\d+))"), rh(R"("screen_height"\s*:\s*(\d+))"),
                          rwin(R"("use_windowed"\s*:\s*(true|false))");
  std::smatch m; int cw = -1, ch = -1, cwin = -1;
  if (std::regex_search(txt, m, rw)) cw = std::stoi(m[1].str());
  if (std::regex_search(txt, m, rh)) ch = std::stoi(m[1].str());
  if (std::regex_search(txt, m, rwin)) cwin = m[1].str() == "true" ? 1 : 0;
  if (cw < 0 || ch < 0 || cwin < 0) { Log("Config: user_settings.json du lanceur illisible"); return; }
  if (cw == w && ch == h && cwin == windowed) return;
  if (GetPrivateProfileIntW(L"Render", L"OrigWidth", 0, g_iniPath.c_str()) == 0 && windowed == 1) {   // resolution d'origine du lanceur
    wchar_t b[16]; swprintf_s(b, L"%d", cw); WritePrivateProfileStringW(L"Render", L"OrigWidth", b, g_iniPath.c_str());
    swprintf_s(b, L"%d", ch); WritePrivateProfileStringW(L"Render", L"OrigHeight", b, g_iniPath.c_str());
    swprintf_s(b, L"%d", cwin); WritePrivateProfileStringW(L"Render", L"OrigWindowed", b, g_iniPath.c_str());
  }
  txt = std::regex_replace(txt, rw, "\"screen_width\": " + std::to_string(w));
  txt = std::regex_replace(txt, rh, "\"screen_height\": " + std::to_string(h));
  txt = std::regex_replace(txt, rwin, std::string("\"use_windowed\": ") + (windowed ? "true" : "false"));
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) { Log("Config: ecriture de user_settings.json impossible"); return; }
  DWORD wr = 0; WriteFile(f, txt.data(), (DWORD)txt.size(), &wr, nullptr); CloseHandle(f);
  Log("Config: lanceur %dx%d (fenetre %d) -> %dx%d (fenetre %d) : applique au prochain lancement", cw, ch, cwin, w, h, windowed);
}
// Resolution du jeu (registre HKCU\Software\Valve\Source\mm\Settings, lue par le moteur au demarrage).
static void SetGameRes(int w, int h, int windowed) {
  SetLauncherRes(w, h, windowed);
  HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Source\\mm\\Settings", 0, KEY_READ | KEY_WRITE, &k) != ERROR_SUCCESS) return;
  DWORD cw = 0, ch = 0, cwin = 0, sz = 4;
  RegQueryValueExW(k, L"ScreenWidth", nullptr, nullptr, (BYTE*)&cw, &sz); sz = 4;
  RegQueryValueExW(k, L"ScreenHeight", nullptr, nullptr, (BYTE*)&ch, &sz); sz = 4;
  RegQueryValueExW(k, L"ScreenWindowed", nullptr, nullptr, (BYTE*)&cwin, &sz);
  if ((int)cw != w || (int)ch != h || (int)cwin != windowed) {
    if (GetPrivateProfileIntW(L"Render", L"OrigWidth", 0, g_iniPath.c_str()) == 0 && windowed == 1) {   // sauvegarde de la resolution d'origine
      wchar_t b[16]; swprintf_s(b, L"%lu", cw); WritePrivateProfileStringW(L"Render", L"OrigWidth", b, g_iniPath.c_str());
      swprintf_s(b, L"%lu", ch); WritePrivateProfileStringW(L"Render", L"OrigHeight", b, g_iniPath.c_str());
      swprintf_s(b, L"%lu", cwin); WritePrivateProfileStringW(L"Render", L"OrigWindowed", b, g_iniPath.c_str());
    }
    DWORD v = (DWORD)w; RegSetValueExW(k, L"ScreenWidth", 0, REG_DWORD, (BYTE*)&v, 4);
    v = (DWORD)h; RegSetValueExW(k, L"ScreenHeight", 0, REG_DWORD, (BYTE*)&v, 4);
    v = (DWORD)windowed; RegSetValueExW(k, L"ScreenWindowed", 0, REG_DWORD, (BYTE*)&v, 4);
    Log("Config: resolution du jeu %lux%lu -> %dx%d (fenetre %d) : appliquee au prochain lancement", cw, ch, w, h, windowed);
  }
  RegCloseKey(k);
}
namespace dmvr {
void Cfg_FitGameRes(bool on, int height, float hh, float hv) {
  if (g_iniPath.empty()) return;
  wchar_t b[32];
  swprintf_s(b, L"%.4f", hh); WritePrivateProfileStringW(L"Render", L"HmdHalfH", b, g_iniPath.c_str());
  swprintf_s(b, L"%.4f", hv); WritePrivateProfileStringW(L"Render", L"HmdHalfV", b, g_iniPath.c_str());
  if (on) {
    // Source refuse une fenetre plus grande que la zone de travail du bureau (il retombe alors en plein ecran natif)
    RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    {   // le jeu peut avoir change le mode de l'ecran (plein ecran) : on part du mode natif du bureau
      DEVMODEW dm{}; dm.dmSize = sizeof dm;
      if (EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &dm) && dm.dmPelsWidth >= 640 && dm.dmPelsHeight >= 480) {
        const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int tbH = sh - (wa.bottom - wa.top), tbW = sw - (wa.right - wa.left);
        if (sw != (int)dm.dmPelsWidth || sh != (int)dm.dmPelsHeight || tbH < 0 || tbH > 200) { tbH = 48; tbW = 0; }
        wa.left = 0; wa.top = 0; wa.right = (LONG)dm.dmPelsWidth - tbW; wa.bottom = (LONG)dm.dmPelsHeight - tbH;
      }
    }
    const int frameY = GetSystemMetrics(SM_CYCAPTION) + 2 * GetSystemMetrics(SM_CYFIXEDFRAME) + 8;
    const int frameX = 2 * GetSystemMetrics(SM_CXFIXEDFRAME) + 8;
    const float asp = tanf(hh) / tanf(hv);
    int maxH = (wa.bottom - wa.top) - frameY, maxW = (wa.right - wa.left) - frameX;
    if (maxW > 0 && maxH > 0 && maxH * asp > maxW) maxH = (int)(maxW / asp);
    const bool oversize = GetPrivateProfileIntW(L"Render", L"AllowOversize", 1, g_iniPath.c_str()) != 0;   // essai : ne pas limiter la fenetre au bureau
    if (oversize && height > maxH) Log("Config: AllowOversize=1, hauteur %d conservee (bureau : %d)", height, maxH);
    else if (maxH > 480 && height > maxH) { Log("Config: hauteur adaptee %d -> %d (la fenetre doit tenir dans le bureau)", height, maxH); height = maxH; }
    int H = height & ~1, W = (int)(height * asp + 0.5f) & ~1; g_fitW = W; g_fitH2 = H; SetGameRes(W, H, 1);
  }
  else {
    g_fitW = g_fitH2 = 0;
    int ow = GetPrivateProfileIntW(L"Render", L"OrigWidth", 0, g_iniPath.c_str()), oh = GetPrivateProfileIntW(L"Render", L"OrigHeight", 0, g_iniPath.c_str());
    if (ow > 0 && oh > 0) {
      SetGameRes(ow, oh, GetPrivateProfileIntW(L"Render", L"OrigWindowed", 0, g_iniPath.c_str()));
      WritePrivateProfileStringW(L"Render", L"OrigWidth", nullptr, g_iniPath.c_str());
      WritePrivateProfileStringW(L"Render", L"OrigHeight", nullptr, g_iniPath.c_str());
      WritePrivateProfileStringW(L"Render", L"OrigWindowed", nullptr, g_iniPath.c_str());
    }
  }
}
}
static void LoadConfig() {
  g_iniPath = ModDir() + L"\\dark_messiah_vr.ini";
  {   // champ de vision memorise au lancement precedent -> resolution ecrite avant que le moteur la lise
    wchar_t b[32] = {};
    GetPrivateProfileStringW(L"Render", L"HmdHalfH", L"0", b, 32, g_iniPath.c_str()); float hh = (float)_wtof(b);
    GetPrivateProfileStringW(L"Render", L"HmdHalfV", L"0", b, 32, g_iniPath.c_str()); float hv = (float)_wtof(b);
    if (hh > 0.3f && hv > 0.3f) Cfg_FitGameRes(GetPrivateProfileIntW(L"Render", L"FitHmd", 1, g_iniPath.c_str()) != 0,
                                               GetPrivateProfileIntW(L"Render", L"FitHeight", 1400, g_iniPath.c_str()), hh, hv);
  }
  std::wstring ini = ModDir() + L"\\dark_messiah_vr.ini";
  if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
    WritePrivateProfileStringW(L"General", L"UseD3D9Ex",    L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"ForceWindowed", L"1", ini.c_str());
    Log("ini absent : cree avec les valeurs par defaut");
  }
  g_cfgEx       = GetPrivateProfileIntW(L"General", L"UseD3D9Ex",    0, ini.c_str()) != 0;
  g_cfgWindowed = GetPrivateProfileIntW(L"General", L"ForceWindowed", 1, ini.c_str()) != 0;
  if (GetPrivateProfileIntW(L"General", L"KeepRunningUnfocused", -1, ini.c_str()) == -1)
    WritePrivateProfileStringW(L"General", L"KeepRunningUnfocused", L"1", ini.c_str());   // le jeu continue quand une autre fenetre a le focus
  g_cfgKeepRunning = GetPrivateProfileIntW(L"General", L"KeepRunningUnfocused", 1, ini.c_str()) != 0;
  if (GetPrivateProfileIntW(L"Render", L"MirrorEvery", -1, ini.c_str()) == -1)
    WritePrivateProfileStringW(L"Render", L"MirrorEvery", L"8", ini.c_str());   // fenetre PC : 1 image sur N (1 = toutes)
  g_mirrorEvery = GetPrivateProfileIntW(L"Render", L"MirrorEvery", 8, ini.c_str());
  if (g_mirrorEvery < 1) g_mirrorEvery = 1;
  Log("Config: miroir PC 1 image sur %d", g_mirrorEvery);
  if (GetPrivateProfileIntW(L"General", L"HeadTracking", -1, ini.c_str()) == -1)
    WritePrivateProfileStringW(L"General", L"HeadTracking", L"1", ini.c_str());
  g_cfgHead = GetPrivateProfileIntW(L"General", L"HeadTracking", 1, ini.c_str()) != 0;
  View_SetEnabled(g_cfgHead);
  auto getF = [&](const wchar_t* key, const wchar_t* def, const wchar_t* sec) {
    wchar_t buf[32] = {}; GetPrivateProfileStringW(sec, key, def, buf, 32, ini.c_str()); return (float)_wtof(buf); };
  if (GetPrivateProfileIntW(L"Stereo", L"Enabled", -1, ini.c_str()) == -1) {
    WritePrivateProfileStringW(L"Stereo", L"Enabled", L"1", ini.c_str());
    WritePrivateProfileStringW(L"Stereo", L"HFov", L"130", ini.c_str());            // 0 = auto (FOV du casque, 110 max); 125 remplit le champ vertical
    WritePrivateProfileStringW(L"Stereo", L"FovModel", L"1", ini.c_str());        // 0 = fov horizontal direct ; 1 = 4:3 puis Hor+ (F10 pour basculer)
    WritePrivateProfileStringW(L"Stereo", L"UnitsPerMeter", L"39.37", ini.c_str());
  }
  bool st = GetPrivateProfileIntW(L"Stereo", L"Enabled", 1, ini.c_str()) != 0;
  float hf = getF(L"HFov", L"130", L"Stereo"), upm = getF(L"UnitsPerMeter", L"39.37", L"Stereo");
  int fm = GetPrivateProfileIntW(L"Stereo", L"FovModel", 1, ini.c_str());
  wchar_t hudProbe[8] = {}; GetPrivateProfileStringW(L"Hud", L"Distance", L"", hudProbe, 8, ini.c_str());
  if (!hudProbe[0]) {
    WritePrivateProfileStringW(L"Hud", L"Distance", L"1.4", ini.c_str());   // metres devant le visage
    WritePrivateProfileStringW(L"Hud", L"Width", L"1.3", ini.c_str());      // largeur du plan HUD en metres
  }
  if (GetPrivateProfileIntW(L"Hud", L"PointScale", -1, ini.c_str()) == -1 && getF(L"PointScale", L"0", L"Hud") == 0.f)
    WritePrivateProfileStringW(L"Hud", L"PointScale", L"1.5", ini.c_str());   // agrandissement du HUD en mode pointage (inventaire)
  if (GetPrivateProfileIntW(L"Render", L"FXAA", -1, ini.c_str()) == -1) {
    WritePrivateProfileStringW(L"Render", L"FXAA", L"0", ini.c_str());            // anticrenelage FXAA sur la scene 3D
    WritePrivateProfileStringW(L"Render", L"FXAAStrength", L"1", ini.c_str());  // 0..1
  }
  if (getF(L"FXAAThreshold", L"-1", L"Render") < 0.f) WritePrivateProfileStringW(L"Render", L"FXAAThreshold", L"0.05", ini.c_str());   // contraste mini d'un bord (plus haut = moins de flou)
  if (getF(L"FXAASharpen", L"-1", L"Render") < 0.f) WritePrivateProfileStringW(L"Render", L"FXAASharpen", L"1", ini.c_str());     // nettete (masque flou) 0..1
  Bridge_SetFxaa(GetPrivateProfileIntW(L"Render", L"FXAA", 0, ini.c_str()) != 0, getF(L"FXAAStrength", L"1", L"Render"), getF(L"FXAAThreshold", L"0.05", L"Render"), getF(L"FXAASharpen", L"1", L"Render"));
  Xr_SetPointScale(getF(L"PointScale", L"1.5", L"Hud"));
  Bridge_SetHudLayout(getF(L"Distance", L"1.4", L"Hud"), getF(L"Width", L"1.3", L"Hud"));
  if (GetPrivateProfileIntW(L"Render", L"HideViewmodel", -1, ini.c_str()) == -1) {
    WritePrivateProfileStringW(L"Render", L"HideViewmodel", L"0", ini.c_str());   // masque les bras/l'arme colles a la camera (hook client.dll)
    WritePrivateProfileStringW(L"Render", L"ExtraCmds", L"", ini.c_str());          // commandes console supplementaires, separees par ;
  }
  wchar_t extraW[256] = {}; GetPrivateProfileStringW(L"Render", L"ExtraCmds", L"", extraW, 256, ini.c_str());
  char extra[256] = {}; WideCharToMultiByte(CP_ACP, 0, extraW, -1, extra, sizeof(extra) - 1, nullptr, nullptr);
  View_ConfigureConsole(GetPrivateProfileIntW(L"Render", L"HideViewmodel", 0, ini.c_str()) != 0, extra);
  Input_SetExtraCmds(extra);
  Rec_Init(ModDir());
  if (GetPrivateProfileIntW(L"Diag", L"Trace", 0, ini.c_str()) != 0) Trace_Init(ModDir());
  { wchar_t sb[32] = {}; GetPrivateProfileStringW(L"Render", L"BackbufferScale", L"1.0", sb, 32, ini.c_str()); g_bbScale = (float)_wtof(sb); g_bbVp = GetPrivateProfileIntW(L"Render", L"BackbufferViewport", 0, ini.c_str()) != 0; }
  Input_SetInvertPitch(GetPrivateProfileIntW(L"Input", L"InvertClimb", 0, ini.c_str()) != 0);
  { auto g = [&](const wchar_t* k) { wchar_t b[32] = {}; GetPrivateProfileStringW(L"Bow", k, L"0", b, 32, ini.c_str()); return (float)_wtof(b); }; View_SetArrowOffset(g(L"ArrowOffX"), g(L"ArrowOffY"), g(L"ArrowOffZ")); }
  View_SetArrowMove(GetPrivateProfileIntW(L"Bow", L"ArrowMove", 2, ini.c_str()));
  View_SetSrvDiag(GetPrivateProfileIntW(L"Bow", L"SrvDiag", 0, ini.c_str()) != 0);
  if (GetPrivateProfileIntW(L"Input", L"Enabled", -1, ini.c_str()) == -1) {
    WritePrivateProfileStringW(L"Input", L"Enabled", L"1", ini.c_str());      // manettes Touch -> clavier/souris
    WritePrivateProfileStringW(L"Input", L"TurnSpeed", L"120", ini.c_str());  // pixels souris/s a pleine deflexion du stick droit
  }
  if (GetPrivateProfileIntW(L"Input", L"BarIdleMs", -1, ini.c_str()) == -1) WritePrivateProfileStringW(L"Input", L"BarIdleMs", L"3300", ini.c_str());   // veille de la barre d'objets (ms sans molette)
  Input_SetBarIdle(GetPrivateProfileIntW(L"Input", L"BarIdleMs", 3300, ini.c_str()));
  if (getF(L"OffF", L"-999", L"Hand") < -900.f) {   // bras/arme sur la manette : decalage de l'arme (cm) et inclinaison
    WritePrivateProfileStringW(L"Hand", L"Enabled", L"1", ini.c_str());
    WritePrivateProfileStringW(L"Hand", L"OffF", L"0", ini.c_str());     // devant (negatif = recule l'arme vers soi)
    WritePrivateProfileStringW(L"Hand", L"OffL", L"0", ini.c_str());     // vers le centre (miroir main gauche)
    WritePrivateProfileStringW(L"Hand", L"OffU", L"0", ini.c_str());      // haut
    WritePrivateProfileStringW(L"Hand", L"Pitch", L"0", ini.c_str());     // degres vers le bas
  }
  if (GetPrivateProfileIntW(L"Bow", L"HideString", -99, ini.c_str()) == -99)
    WritePrivateProfileStringW(L"Bow", L"HideString", L"0", ini.c_str());   // 1 = masque la corde d'origine (test)
  if (GetPrivateProfileIntW(L"Bow", L"StringBone", -99, ini.c_str()) == -99)
    WritePrivateProfileStringW(L"Bow", L"StringBone", L"-1", ini.c_str());   // os qui porte le milieu de la corde (0 = SK_Bow, 1 = SK_Bow_01, -1 = aucun)
  if (getF(L"Reach", L"-999", L"Bow") < -900.f) {   // arc : tirage de la corde pilote par l'ecartement des mains
    WritePrivateProfileStringW(L"Bow", L"Flip", L"0", ini.c_str());      // 0/1 : inverse le sens de flexion des branches
    WritePrivateProfileStringW(L"Bow", L"Reach", L"30", ini.c_str());    // cm d'ecartement pour une corde tendue a fond
    WritePrivateProfileStringW(L"Bow", L"Gain", L"1", ini.c_str());    // amplitude de flexion (1 = ~50 deg)
  }
  { wchar_t hm[32] = L"0"; GetPrivateProfileStringW(L"Bow", L"HideMask", L"0", hm, 32, ini.c_str()); View_SetBowHideMask((unsigned)wcstoul(hm, nullptr, 0)); }   // diag : masque binaire des os de l'arc a ecraser (ex. 0x1 = os 0)
  View_ConfigureBow(GetPrivateProfileIntW(L"Bow", L"Flip", 0, ini.c_str()) != 0, getF(L"Reach", L"30", L"Bow"), getF(L"Gain", L"1", L"Bow"), GetPrivateProfileIntW(L"Bow", L"StringBone", -1, ini.c_str()), GetPrivateProfileIntW(L"Bow", L"HideString", 0, ini.c_str()));
  if (getF(L"Cant", L"-999", L"Bow") < -900.f) WritePrivateProfileStringW(L"Bow", L"Cant", L"0", ini.c_str());   // inclinaison de l'arc tendu (degres, 0 = vertical)
  View_SetBowCant(getF(L"Cant", L"0", L"Bow"));
  if (getF(L"Palm", L"-999", L"Hand") < -900.f) WritePrivateProfileStringW(L"Hand", L"Palm", L"0.6", ini.c_str());   // 0 = poignet sur la manette, 0..1 = paume
  View_SetPalm(getF(L"Palm", L"0.6", L"Hand"));
  View_ConfigureHand(GetPrivateProfileIntW(L"Hand", L"Enabled", 1, ini.c_str()) != 0, getF(L"OffF", L"0", L"Hand"), getF(L"OffL", L"0", L"Hand"), getF(L"OffU", L"0", L"Hand"), getF(L"Pitch", L"0", L"Hand"));
  Input_Configure(GetPrivateProfileIntW(L"Input", L"Enabled", 1, ini.c_str()) != 0, getF(L"TurnSpeed", L"120", L"Input"));
  View_Configure(st, hf, fm, upm);
  Ui_Init(ini.c_str());
  Log("Config: HeadTracking=%d Stereo=%d HFov=%.1f FovModel=%d UnitsPerMeter=%.2f", (int)g_cfgHead, (int)st, hf, fm, upm);
  Log("Config: UseD3D9Ex=%d ForceWindowed=%d (%ls)", (int)g_cfgEx, (int)g_cfgWindowed, ini.c_str());
}

// ---- DXVK livre avec le mod : installe a cote de mm.exe, retire tout seul si le jeu ne demarre pas avec ----
// Un d3d9.dll qui n'est pas le notre (autre mod) n'est jamais touche. ini : [Render] DXVK=0 pour s'en passer.
static std::wstring DxvkFlag() { return ModDir() + L"\\dxvk\\essai.flag"; }
static bool SameFile(const std::wstring& a, const std::wstring& b) {
  FILE *fa = nullptr, *fb = nullptr; bool same = false;
  if (!_wfopen_s(&fa, a.c_str(), L"rb") && !_wfopen_s(&fb, b.c_str(), L"rb")) {
    static char x[65536], y[65536]; same = true;
    for (;;) { const size_t n = fread(x, 1, sizeof x, fa), m = fread(y, 1, sizeof y, fb); if (n != m || memcmp(x, y, n)) { same = false; break; } if (!n) break; }
  }
  if (fa) fclose(fa); if (fb) fclose(fb);
  return same;
}
static void SetupDxvk(const wchar_t* exe, const std::wstring& ini) {
  std::wstring root = exe; root.resize(root.find_last_of(L"\\/") + 1); root += L"d3d9.dll";
  const std::wstring src = ModDir() + L"\\dxvk\\d3d9.dll";
  if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) return;
  const bool present = GetFileAttributesW(root.c_str()) != INVALID_FILE_ATTRIBUTES, ours = present && SameFile(root, src);
  bool want = GetPrivateProfileIntW(L"Render", L"DXVK", 1, ini.c_str()) != 0;
  if (want && ours && GetFileAttributesW(DxvkFlag().c_str()) != INVALID_FILE_ATTRIBUTES) {
    want = false; WritePrivateProfileStringW(L"Render", L"DXVK", L"0", ini.c_str());
    Log("DXVK: le lancement precedent n'a pas affiche d'image -> DXVK desactive (ini [Render] DXVK=1 pour reessayer)");
  }
  if (!want) {
    if (ours && MoveFileExW(root.c_str(), (root + L".off").c_str(), MOVEFILE_REPLACE_EXISTING)) Log("DXVK: retire (prend effet au prochain lancement)");
    DeleteFileW(DxvkFlag().c_str()); return;
  }
  if (present && !ours) { Log("DXVK: un autre d3d9.dll est deja a cote de mm.exe, il n'est pas touche"); return; }
  if (!present) {
    wchar_t sys[MAX_PATH] = {}; GetSystemDirectoryW(sys, MAX_PATH);
    if (GetFileAttributesW((std::wstring(sys) + L"\\vulkan-1.dll").c_str()) == INVALID_FILE_ATTRIBUTES) { Log("DXVK: Vulkan absent, non installe"); return; }
    if (!CopyFileW(src.c_str(), root.c_str(), TRUE)) { Log("DXVK: copie impossible (%lu)", GetLastError()); return; }
    Log("DXVK: installe a cote de mm.exe");
  }
  // temoin efface des que le jeu affiche des images ; seulement si ce lancement utilise bien DXVK
  wchar_t loaded[MAX_PATH] = {}; const HMODULE m = GetModuleHandleW(L"d3d9.dll"); if (m) GetModuleFileNameW(m, loaded, MAX_PATH);
  if (!m || !_wcsicmp(loaded, root.c_str())) { FILE* f = nullptr; if (!_wfopen_s(&f, DxvkFlag().c_str(), L"wb") && f) fclose(f); }
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
  switch (reason) {
  case DLL_PROCESS_ATTACH: {
    DisableThreadLibraryCalls(hMod);
    LogInit(hMod);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    Log("=== Dark Messiah VR - Jalon 6 (build %s %s) ===", __DATE__, __TIME__);
    Log("Process: %ls (pid %lu)", exe, GetCurrentProcessId());
    Log("Mod dir: %ls", ModDir().c_str());
    // DXVK (d3d9.dll a cote de mm.exe) : la couche Vulkan de la surcouche Steam faisait planter a la premiere image -> desactivee pour ce jeu.
    SetEnvironmentVariableW(L"DISABLE_VK_LAYER_VALVE_steam_overlay_1", L"1");
    LoadConfig();
    SetupDxvk(exe, g_iniPath);
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK) { Log("MH_Initialize a echoue: %s", MH_StatusToString(s)); break; }
    if (GetPrivateProfileIntW(L"Render", L"AllowOversize", 1, g_iniPath.c_str()) != 0) InstallFakeDesktop();
    if (g_cfgKeepRunning) {
      HookPtr((void*)&SetWindowsHookExA, (void*)&Hook_SetHookA, (void**)&g_origSetHookA, "SetWindowsHookExA");
      HookPtr((void*)&SetWindowsHookExW, (void*)&Hook_SetHookW, (void**)&g_origSetHookW, "SetWindowsHookExW");
    }
    if (!TryInstall()) {
      Log("d3d9.dll pas encore charge, thread d'attente lance");
      HANDLE th = CreateThread(nullptr, 0, WaitThread, nullptr, 0, nullptr);
      if (th) CloseHandle(th);
    }
    break;
  }
  case DLL_PROCESS_DETACH:
    InterlockedExchange(&g_stop, 1);
    Log("DLL_PROCESS_DETACH (Present=%ld EndScene=%ld)", g_frames, g_scenes);
    if (g_fitW > 0) SetGameRes(g_fitW, g_fitH2, 1);   // le jeu reecrit sa resolution en quittant : on remet celle adaptee au casque
    break;
  }
  return TRUE;
}

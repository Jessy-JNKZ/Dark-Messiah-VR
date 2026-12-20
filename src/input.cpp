// Manettes Touch -> clavier/souris du jeu (SendInput, scancodes : Source lit DirectInput).
#include "input.h"
#include "xr.h"
#include "view.h"
#include "log.h"
#include "trace.h"
#include "rec.h"
#include "ui.h"
#include "bridge.h"
#include "invgrid.h"
#include <windows.h>
#include <psapi.h>
#include <MinHook.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dmvr {
static bool g_on = true, g_logged = false;

enum { SC_W = 0x11, SC_A = 0x1E, SC_S = 0x1F, SC_D = 0x20, SC_SPACE = 0x39, SC_F = 0x21, SC_E = 0x12,
       SC_ESC = 0x01, SC_LSHIFT = 0x2A, SC_LCTRL = 0x1D, SC_TAB = 0x0F, SC_I = 0x17, SC_R = 0x13 };

// ---- angles du joueur via IVEngineClient012 (vtable engine.dll 0x202FB0C4 : slot 21 = GetViewAngles, 22 = SetViewAngles) ----
typedef void*(__cdecl* PFN_CreateInterface)(const char*, int*);
typedef void(__fastcall* PFN_Angles)(void*, void*, float*);
static void* g_engine = nullptr;
static bool Engine() {
  if (g_engine) return true;
  HMODULE e = GetModuleHandleW(L"engine.dll");
  auto ci = e ? (PFN_CreateInterface)GetProcAddress(e, "CreateInterface") : nullptr;
  if (!ci) return false;
  g_engine = ci("VEngineClient012", nullptr);
  Log("Input: IVEngineClient = %p", g_engine);
  return g_engine != nullptr;
}
// chargement d une carte : connecte au serveur mais pas encore en jeu (slot 29 = IsInGame : etat 6 ; slot 30 = IsConnected : etat >= 2)
typedef bool(__fastcall* PFN_Bool)(void*, void*);
static int EngineConnected() {   // -1 : inconnu
  if (!Engine()) return -1;
  __try { void** vt = *reinterpret_cast<void***>(g_engine); return ((PFN_Bool)vt[30])(g_engine, nullptr) ? 1 : 0; }
  __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// IVEngineClient012 slot 9 = ClientCmd (ajoute la commande au tampon de la console)
void Input_CheatSkillPoints(int n) {
  if (!Engine()) return;
  __try {
    void** vt = *reinterpret_cast<void***>(g_engine);
    void* fn = vt[9];
    if (*(DWORD*)fn != 0x0424448B) { Log("Input: ClientCmd inattendu -> points non ajoutes"); return; }
    char cmd[128]; sprintf_s(cmd, "sv_cheats 1;mm_player_add_skillpoints %d;sv_cheats 0\n", n);
    ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, cmd);
    Log("Input: +%d points de competence demandes au jeu", n);
  } __except (EXCEPTION_EXECUTE_HANDLER) { Log("Input: commande de points de competence en echec"); }
}
// marche en bascule : commande console du jeu (la touche d'origine est Alt, qui avec Tab changerait de fenetre Windows).
// Renvoyee chaque seconde tant qu'elle est active : un chargement peut relacher les commandes du jeu.
static bool g_walk = false;
static void WalkSend(bool want) {
  static bool sent = false; static DWORD next = 0;
  const DWORD now = GetTickCount();
  if (want == sent && !(want && (int)(now - next) >= 0)) return;
  if (!Engine()) return;
  __try {
    void* fn = (*reinterpret_cast<void***>(g_engine))[9];
    if (*(DWORD*)fn != 0x0424448B) return;
    ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, want ? "+speed\n" : "-speed\n");
    sent = want; next = now + 1000;
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static bool EngineLoading() {
  if (!Engine()) return false;
  __try { void** vt = *reinterpret_cast<void***>(g_engine); return ((PFN_Bool)vt[30])(g_engine, nullptr) && !((PFN_Bool)vt[29])(g_engine, nullptr); }
  __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Balancement de tete : cvars du jeu, envoyees une fois la partie chargee (puis a chaque changement du reglage).
static int g_bobWant = 0, g_bobSent = -1;
static int g_waterWant = 1;
void Input_SetFastWater(bool on) { g_waterWant = on ? 1 : 0; }
void Input_SetHeadBob(bool on) { g_bobWant = on ? 1 : 0; }
// commandes console de l'ini ([Render] ExtraCmds, separees par ;) : envoyees avec le reglage ci-dessus, a chaque chargement
static char g_extraCmds[260] = {};
void Input_SetExtraCmds(const char* c) { if (c && *c) sprintf_s(g_extraCmds, "%.256s\n", c); else g_extraCmds[0] = 0; }
static void SendHeadBob() {
  static DWORD since = 0;
  if (EngineConnected() != 1 || EngineLoading()) { since = 0; g_bobSent = -1; return; }
  if (!since) since = GetTickCount();
  if (g_bobSent == g_bobWant || GetTickCount() - since < 2000) return;
  __try {
    void** vt = *reinterpret_cast<void***>(g_engine);
    void* fn = vt[9];
    if (*(DWORD*)fn != 0x0424448B) return;
    char cmd[128]; sprintf_s(cmd, "mm_headbobbing %d;arx_head_bobbing %d\n", g_bobWant, g_bobWant);
    ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, cmd);
    g_bobSent = g_bobWant;
    if (g_extraCmds[0]) { ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, g_extraCmds); Log("Input: commandes de l'ini envoyees : %s", g_extraCmds); }
    Log("Input: balancement de tete du jeu %s", g_bobWant ? "active" : "coupe");
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// ---- Mesure de performances : chaque reglage est applique quelques secondes, le joueur immobile, et le temps du jeu est note ----
// ---- Releve du temps processeur : un fil echantillonne l'adresse executee par le fil de rendu et la range par module ----
struct ProfMod { DWORD lo, hi; char name[40]; int run, wait; bool sys; };
static ProfMod g_pm[220]; static int g_npm = 0;
struct ProfHot { int mod; DWORD rva; int n; };
static ProfHot g_ph[4096]; static int g_nph = 0;
static HANDLE g_prThread = nullptr, g_prTarget = nullptr; static volatile LONG g_prRun = 0; static int g_prTotal = 0;
static ULONGLONG g_prCpu0 = 0; static DWORD g_prWall0 = 0;
static int ProfFind(DWORD a) { for (int i = 0; i < g_npm; ++i) if (a >= g_pm[i].lo && a < g_pm[i].hi) return i; return -1; }
// Chaines d'appel des echantillons du moteur : adresse executee + 4 adresses de retour trouvees sur la pile (precedees d'un call).
struct ProfChain { DWORD a[5]; int m[5]; int n; };
static ProfChain g_pc[3000]; static int g_npc = 0;
static bool ProfIsRet(DWORD a) {
  __try { const BYTE* p = (const BYTE*)(uintptr_t)a; return p[-5] == 0xE8 || (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) || (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) || (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10); }
  __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void ProfChainAdd(DWORD eip, int m, const DWORD* stk, int ns) {
  ProfChain c{}; c.m[0] = m; c.a[0] = (eip - g_pm[m].lo) & ~0x3Fu;
  int d = 1;
  for (int i = 0; i < ns && d < 5; ++i) {
    const int q = ProfFind(stk[i]);
    if (q < 0 || g_pm[q].sys || stk[i] - g_pm[q].lo < 0x1010 || !ProfIsRet(stk[i])) continue;
    c.m[d] = q; c.a[d] = stk[i] - g_pm[q].lo; ++d;
  }
  for (int k = 0; k < g_npc; ++k) if (!memcmp(g_pc[k].a, c.a, sizeof c.a) && !memcmp(g_pc[k].m, c.m, sizeof c.m)) { ++g_pc[k].n; return; }
  if (g_npc < 3000) { c.n = 1; g_pc[g_npc++] = c; }
}
static DWORD WINAPI ProfProc(void*) {
  static DWORD stk[384];
  while (g_prRun) {
    Sleep(1);
    CONTEXT c{}; c.ContextFlags = CONTEXT_CONTROL; bool ok = false; int ns = 0;
    if (SuspendThread(g_prTarget) == (DWORD)-1) continue;
    if (GetThreadContext(g_prTarget, &c)) {   // rien d'autre pendant la suspension (pas d'allocation ni de journal)
      ok = true;
      __try { for (; ns < 384; ++ns) stk[ns] = ((const DWORD*)c.Esp)[ns]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    ResumeThread(g_prTarget);
    if (!ok) continue;
    ++g_prTotal;
    int m = ProfFind(c.Eip);
    if (m >= 0 && !g_pm[m].sys) {
      ++g_pm[m].run;
      const DWORD rva = (c.Eip - g_pm[m].lo) & ~0xFFu;
      int k = 0; while (k < g_nph && !(g_ph[k].mod == m && g_ph[k].rva == rva)) ++k;
      if (k == g_nph && g_nph < 4096) g_ph[g_nph++] = { m, rva, 0 };
      if (k < g_nph) ++g_ph[k].n;
      if (!_stricmp(g_pm[m].name, "engine.dll") || !_stricmp(g_pm[m].name, "materialsystem.dll")) ProfChainAdd(c.Eip, m, stk, ns);
    } else {   // dans Windows (attente, noyau) : impute au premier appelant trouve sur la pile
      for (int i = 0; i < ns; ++i) { const int q = ProfFind(stk[i]); if (q >= 0 && !g_pm[q].sys && stk[i] - g_pm[q].lo > 0x1000) { ++g_pm[q].wait; break; } }
    }
  }
  return 0;
}
static ULONGLONG ProfCpu() { FILETIME a, b, k, u; if (!GetThreadTimes(g_prTarget, &a, &b, &k, &u)) return 0; return (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime); }
static void ProfStart() {   // appele par le fil de rendu
  if (g_prThread) return;
  HMODULE mods[220]; DWORD need = 0; g_npm = 0; g_nph = 0; g_prTotal = 0; g_npc = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) return;
  const int n = (int)(need / sizeof(HMODULE)) < 220 ? (int)(need / sizeof(HMODULE)) : 220;
  for (int i = 0; i < n; ++i) {
    MODULEINFO mi{}; ProfMod& p = g_pm[g_npm];
    if (!K32GetModuleInformation(GetCurrentProcess(), mods[i], &mi, sizeof mi) || !K32GetModuleBaseNameA(GetCurrentProcess(), mods[i], p.name, sizeof p.name)) continue;
    p.lo = (DWORD)(uintptr_t)mi.lpBaseOfDll; p.hi = p.lo + mi.SizeOfImage; p.run = p.wait = 0;
    p.sys = !_strnicmp(p.name, "ntdll", 5) || !_strnicmp(p.name, "kernel", 6) || !_strnicmp(p.name, "wow64", 5) || !_strnicmp(p.name, "win32u", 6) || !_strnicmp(p.name, "user32", 6);
    ++g_npm;
  }
  if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_prTarget, 0, FALSE, DUPLICATE_SAME_ACCESS)) return;
  g_prCpu0 = ProfCpu(); g_prWall0 = GetTickCount(); g_prRun = 1;
  g_prThread = CreateThread(nullptr, 0, ProfProc, nullptr, 0, nullptr);
}
static void ProfStop() {
  if (!g_prThread) return;
  g_prRun = 0; WaitForSingleObject(g_prThread, 500); CloseHandle(g_prThread); g_prThread = nullptr;
  const DWORD wall = GetTickCount() - g_prWall0;
  Log("Perf: PROFIL %d echantillons, fil de rendu occupe %.0f %% du temps", g_prTotal, wall ? (ProfCpu() - g_prCpu0) / 100.0 / wall : 0.0);
  CloseHandle(g_prTarget); g_prTarget = nullptr;
  if (g_prTotal <= 0) return;
  for (int i = 0; i < g_npm; ++i) if ((g_pm[i].run + g_pm[i].wait) * 100 >= g_prTotal)
    Log("Perf: PROFIL module %-28s calcul %4.1f %% | attente %4.1f %%", g_pm[i].name, 100.0 * g_pm[i].run / g_prTotal, 100.0 * g_pm[i].wait / g_prTotal);
  for (int t = 0; t < 20; ++t) {
    int best = -1; for (int k = 0; k < g_nph; ++k) if (g_ph[k].n > 0 && (best < 0 || g_ph[k].n > g_ph[best].n)) best = k;
    if (best < 0) break;
    Log("Perf: PROFIL point chaud %s+0x%lX : %.1f %%", g_pm[g_ph[best].mod].name, g_ph[best].rva, 100.0 * g_ph[best].n / g_prTotal);
    g_ph[best].n = 0;
  }
  for (int t = 0; t < 40; ++t) {
    int best = -1; for (int k = 0; k < g_npc; ++k) if (g_pc[k].n > 0 && (best < 0 || g_pc[k].n > g_pc[best].n)) best = k;
    if (best < 0) break;
    const ProfChain& c = g_pc[best]; char line[300] = {}; int o = 0;
    for (int d = 0; d < 5 && c.a[d]; ++d) o += sprintf_s(line + o, sizeof line - o, "%s%.12s+0x%lX", d ? " < " : "", g_pm[c.m[d]].name, c.a[d]);
    Log("Perf: PROFIL chaine %.1f %% %s", 100.0 * c.n / g_prTotal, line);
    g_pc[best].n = 0;
  }
}
// ---- Recherche des commandes du moteur memorisee ----
// Le moteur cherche une commande par son nom en parcourant toute la liste (engine.dll+0x236400). Le client le fait a chaque dessin
// d'une porte, d'un bateau, etc. (C_BaseEntity::DrawBrushModel cherche "mat_force_lightmap_add", qui n'existe pas, donc rien n'est
// garde) : environ 15 % de l'image en exterieur. On memorise le resultat tant que la tete de la liste ne change pas.
typedef void* (__cdecl* PFN_FindCmd)(const char*);
static PFN_FindCmd g_origFindCmd = nullptr;
static void* const* g_cmdHead = nullptr;
static volatile bool g_cmdCache = true;
struct CmdEnt { char name[48]; void* val; bool used; };
static CmdEnt g_cmd[1024]; static void* g_cmdSeen = nullptr; static int g_cmdN = 0;
static SRWLOCK g_cmdLock = SRWLOCK_INIT;
static void* __cdecl Hook_FindCmd(const char* name) {
  if (!g_cmdCache || !name) return g_origFindCmd(name);
  unsigned h = 2166136261u; int len = 0;
  for (; name[len] && len < 48; ++len) h = (h ^ (unsigned char)(name[len] | 0x20)) * 16777619u;
  if (len >= 48) return g_origFindCmd(name);
  AcquireSRWLockExclusive(&g_cmdLock);
  if (*g_cmdHead != g_cmdSeen || g_cmdN > 700) { memset(g_cmd, 0, sizeof g_cmd); g_cmdN = 0; g_cmdSeen = *g_cmdHead; }   // nouvelle commande enregistree : tout est a revoir
  unsigned i = h & 1023;
  while (g_cmd[i].used && _stricmp(g_cmd[i].name, name)) i = (i + 1) & 1023;
  void* v;
  if (g_cmd[i].used) v = g_cmd[i].val;
  else { v = g_origFindCmd(name); strcpy_s(g_cmd[i].name, name); g_cmd[i].val = v; g_cmd[i].used = true; ++g_cmdN; }
  ReleaseSRWLockExclusive(&g_cmdLock);
  return v;
}
static void InstallCmdCache() {   // une fois le moteur charge
  static bool done = false; if (done) return; done = true;
  BYTE* e = (BYTE*)GetModuleHandleW(L"engine.dll"); if (!e) return;
  __try {
    BYTE* f = e + 0x236400;
    if (f[0] != 0x56 || f[1] != 0x8B || f[2] != 0x35 || f[7] != 0x85 || f[8] != 0xF6) { Log("Perf: engine.dll inconnu, recherche des commandes non modifiee"); return; }
    g_cmdHead = *(void* const**)(f + 3);
    if (MH_CreateHook(f, (void*)&Hook_FindCmd, (void**)&g_origFindCmd) != MH_OK || MH_EnableHook(f) != MH_OK) { Log("Perf: hook de recherche des commandes impossible"); return; }
    Log("Perf: recherche des commandes du moteur memorisee");
  } __except (EXCEPTION_EXECUTE_HANDLER) { Log("Perf: recherche des commandes : exception"); }
}
struct BenchStep { const char* name; const char* on; const char* off; };
static const BenchStep kBench[] = {
  { "reference",              "", "" },
  { "sans synchro materielle",  "mat_forcehardwaresync 0", "mat_forcehardwaresync 1" },
  { "reference (fin)",        "", "" },
};
static const int kBenchN = (int)(sizeof kBench / sizeof kBench[0]);
static bool g_pointingNow = false;   // un menu du jeu ou l'inventaire est ouvert
static int g_bench = -2;   // -2 = arrete, -1 = attend la fermeture du menu
static DWORD g_benchT = 0; static double g_bSum = 0, g_bTot = 0; static int g_bN = 0; static long g_bDip = 0;
static void BenchCmd(const char* c) {
  if (!Engine()) return;
  __try {
    void** vt = *reinterpret_cast<void***>(g_engine); void* fn = vt[9];
    if (*(DWORD*)fn != 0x0424448B) return;
    char cmd[200]; sprintf_s(cmd, "%s\n", c);
    ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, cmd);
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void Input_StartBench() { if (g_bench == -2) { g_bench = -1; g_benchT = GetTickCount(); Ui_Close(); Xr_Haptic(0, 0.8f, 80); Xr_Haptic(1, 0.8f, 80); Log("Perf: mesure demandee (fermer le menu et rester immobile)"); } }
static void BenchStop(const char* why) {
  g_cmdCache = true;
  ProfStop();
  if (g_bench >= 0 && kBench[g_bench].off[0]) BenchCmd(kBench[g_bench].off);
  BenchCmd("sv_cheats 0"); g_bench = -2; Log("Perf: mesure %s, reglages du jeu retablis", why);
}
void Input_BenchFrame(double gameMs, double totalMs) {
  if (g_bench == -2) return;
  const DWORD now = GetTickCount();
  if (g_bench >= 0 && (EngineConnected() != 1 || EngineLoading())) { BenchStop("interrompue"); return; }
  if (g_bench == -1) {
    if (g_pointingNow || EngineConnected() != 1 || EngineLoading()) { g_benchT = now; return; }
    if (now - g_benchT < 4000) return;
    BenchCmd("sv_cheats 1"); g_bench = 0; g_benchT = now; g_bSum = g_bTot = 0; g_bN = 0; Xr_Haptic(0, 1.f, 400); Xr_Haptic(1, 1.f, 400); Log("Perf: mesure demarree");
    if (g_origFindCmd) { void* cv = g_origFindCmd("mat_forcehardwaresync"); if (cv) Log("Perf: mat_forcehardwaresync vaut %d avant la mesure", *reinterpret_cast<int*>(*reinterpret_cast<BYTE**>((BYTE*)cv + 0x18) + 0x2C)); else Log("Perf: mat_forcehardwaresync introuvable"); }
    return;
  }
  const DWORD dt = now - g_benchT;
  // Un changement de reglage peut recharger les materiaux (plusieurs secondes) : on repart apres chaque a-coup.
  if (totalMs > 200.0) { g_benchT = now; g_bSum = g_bTot = 0; g_bN = 0; return; }
  if (dt < 3000) { g_bDip = View_DipTotal(); return; }   // le temps que le reglage prenne effet
  if (g_bench == 0) ProfStart();
  g_bSum += gameMs; g_bTot += totalMs; ++g_bN;
  if (dt < (g_bench == 0 ? 11000 : 7000)) return;
  ProfStop();
  Log("Perf: MESURE %-32s jeu %.2f ms | image %.2f ms (%.0f paires/s) | %ld dessins/image", kBench[g_bench].name, g_bSum / g_bN, g_bTot / g_bN, 500.0 * g_bN / g_bTot, (View_DipTotal() - g_bDip) / g_bN);
  if (kBench[g_bench].off[0]) BenchCmd(kBench[g_bench].off);
  if (++g_bench >= kBenchN) { g_bench = -1; BenchCmd("sv_cheats 0"); g_bench = -2; Log("Perf: mesure terminee"); Xr_Haptic(0, 1.f, 500); Xr_Haptic(1, 1.f, 500); return; }
  if (kBench[g_bench].on[0]) BenchCmd(kBench[g_bench].on);
  g_benchT = now; g_bSum = g_bTot = 0; g_bN = 0; Xr_Haptic(1, 0.3f, 40);
}
static bool GetAngles(float a[3]) {
  if (!Engine()) return false;
  ((PFN_Angles)(*reinterpret_cast<void***>(g_engine))[21])(g_engine, nullptr, a); return true;
}
static void SetAngles(float a[3]) {
  if (!Engine()) return;
  while (a[1] > 180.f) a[1] -= 360.f;
  while (a[1] < -180.f) a[1] += 360.f;
  ((PFN_Angles)(*reinterpret_cast<void***>(g_engine))[22])(g_engine, nullptr, a);
}
static float g_arrowPitch = 0.f;
void Input_SetArrowPitch(float deg) { if (deg != g_arrowPitch) Log("Input: correction de tir a l arc = %.1f deg", deg); g_arrowPitch = deg; }
static bool g_invPitch = false;
void Input_SetInvertPitch(bool inv) { g_invPitch = inv; }
void Input_SetYaw(float deg) { float a[3]; if (GetAngles(a)) { a[1] = deg; SetAngles(a); } }
// Rotation demandee par le joueur (cran du stick) : passe par l'orientation du corps tenue par la vue, sinon directement au jeu.
void Input_AddYaw(float deg) { if (View_AddBodyYaw(deg)) return; float a[3]; if (GetAngles(a)) { a[1] += deg; SetAngles(a); } }
// Rendu adapte au casque : resolution du jeu au format des yeux du casque (hauteur g_fitH, largeur selon le champ de vision).
// Pas de commande console (plantage du moteur) : la resolution est ecrite dans le registre du jeu, appliquee au prochain lancement.
static bool g_fitOn = true; static int g_fitH = 1440; static bool g_fitDirty = true;
void Input_SetFitHmd(bool on, int height) { if (height < 720) height = 720; if (height > 2880) height = 2880; if (on != g_fitOn || height != g_fitH) g_fitDirty = true; g_fitOn = on; g_fitH = height; }
static void FitTick() {
  if (!g_fitDirty) return;
  float fh, fv; if (!Xr_GetHmdFov(&fh, &fv)) return;
  g_fitDirty = false;
  Cfg_FitGameRes(g_fitOn, g_fitH, fh, fv);
}


// ---- arme active du joueur (diagnostic) : client.dll VClientEntityList003, m_hActiveWeapon = joueur+0x1FD0 ----
typedef int(__fastcall* PFN_Int)(void*, void*);
typedef void*(__fastcall* PFN_Ent)(void*, void*, int);
static void* g_entList = nullptr;
static void* g_weaponEnt = nullptr;
void* Input_WeaponEntity() { return g_weaponEnt; }
static bool WeaponName(char* out, size_t n) {
  out[0] = 0;
  if (!Engine()) return false;
  if (!g_entList) {
    HMODULE c = GetModuleHandleW(L"client.dll");
    auto ci = c ? (PFN_CreateInterface)GetProcAddress(c, "CreateInterface") : nullptr;
    if (ci) g_entList = ci("VClientEntityList003", nullptr);
    Log("Input: IClientEntityList = %p", g_entList);
    if (!g_entList) return false;
  }
  static int stage = 0; static bool once = false;
  __try {
    stage = 1;
    int lp = 1;   // solo : le joueur local est l'entite 1
    if (lp <= 0) return false;
    stage = 2;
    void** vt = *reinterpret_cast<void***>(g_entList);
    char* pl = (char*)((PFN_Ent)vt[3])(g_entList, nullptr, lp);
    if (!pl) return false;
    stage = 3;
    if (!once) { once = true; Log("Input: diag joueur local=%d ent=%p vt=%p", lp, pl, *(void**)pl); for (int i = 0; i < 0x2200; i += 4) { unsigned v = *(unsigned*)(pl + i); (void)v; } }
    unsigned h = *(unsigned*)(pl + 0x1FD0);
    if (h == 0xFFFFFFFFu || h == 0) { g_weaponEnt = nullptr; strcpy_s(out, n, "(aucune)"); return true; }
    stage = 4;
    { static unsigned lh = 0; if (h != lh) { lh = h; Log("Input: diag handle arme=%08X", h); } }
    char* w = (char*)((PFN_Ent)vt[4])(g_entList, nullptr, (int)h);
    g_weaponEnt = w;
    if (!w) { strcpy_s(out, n, "(handle invalide)"); return true; }
    stage = 5;
    void* net = w + 8;                                           // IClientNetworkable
    void* cc = ((void*(__fastcall*)(void*, void*))(*reinterpret_cast<void***>(net))[2])(net, nullptr);   // GetClientClass
    const char* nm = cc ? *(const char**)((char*)cc + 8) : nullptr;
    strcpy_s(out, n, nm ? nm : "(sans nom)");
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) { Log("Input: diag exception stage=%d", stage); strcpy_s(out, n, "(exception)"); return true; }
}
// ---- PV / mana du joueur local : decalages trouves par nom dans les tables reseau (RecvTable) de sa classe ----
// RecvProp (moteur Dark Messiah, 0x3C octets) : nom +0, type +4, sous-table +0x28, decalage +0x2C. Type 0 = int, 1 = float, 6 = table.
struct StatOff { int off = -1, type = 0; };
static StatOff g_offHp, g_offMaxHp, g_offMana, g_offMaxMana;
static StatOff g_offStam, g_offMaxStam, g_offAdr, g_offMaxAdr, g_offAdrNeed, g_offStealth;
static bool g_statsResolved = false;
static void FindStats(void* tbl, int base, int depth) {
  if (!tbl || depth > 8) return;
  char* props = *(char**)tbl; int n = *(int*)((char*)tbl + 4);
  for (int i = 0; i < n && i < 1024; ++i) {
    char* p = props + i * 0x3C;
    const char* nm = *(const char**)p; int type = *(int*)(p + 4); void* sub = *(void**)(p + 0x28); int off = *(int*)(p + 0x2C);
    if (sub) { FindStats(sub, base + off, depth + 1); continue; }
    if (!nm || (type != 0 && type != 1)) continue;
    StatOff* dst = nullptr;   // Dark Messiah : PV et mana en flottants (m_fHealth, m_fMaxHealth, m_fMana, m_fMaxMana)
    if (!strcmp(nm, "m_fHealth")) dst = &g_offHp;
    else if (!strcmp(nm, "m_fMaxHealth")) dst = &g_offMaxHp;
    else if (!strcmp(nm, "m_fMana")) dst = &g_offMana;
    else if (!strcmp(nm, "m_fMaxMana")) dst = &g_offMaxMana;
    else if (!strcmp(nm, "m_fStamina")) dst = &g_offStam;
    else if (!strcmp(nm, "m_fMaxStamina")) dst = &g_offMaxStam;
    else if (!strcmp(nm, "m_fAdrenaline")) dst = &g_offAdr;
    else if (!strcmp(nm, "m_fMaxAdrenaline")) dst = &g_offMaxAdr;
    else if (!strcmp(nm, "m_fAdrenalineNeeded")) dst = &g_offAdrNeed;
    else if (!strcmp(nm, "m_fStealth")) dst = &g_offStealth;
    if (dst) { dst->off = base + off; dst->type = type; }
  }
}
static float ReadStat(char* pl, const StatOff& s) { return s.type == 1 ? *(float*)(pl + s.off) : (float)*(int*)(pl + s.off); }
static char* LocalPlayer() { void** vt = *reinterpret_cast<void***>(g_entList); return (char*)((PFN_Ent)vt[3])(g_entList, nullptr, 1); }   // solo : entite 1
bool Input_PlayerStats(float* hp, float* maxHp, float* mana, float* maxMana) {
  if (!g_entList) return false;
  __try {
    char* pl = LocalPlayer();
    if (!pl) return false;
    static int tries = 0; static DWORD nextTry = 0;
    if (!g_statsResolved && tries < 15 && GetTickCount() >= nextTry) {   // nouvel essai toutes les 2 s tant que rien n'est trouve
      ++tries; nextTry = GetTickCount() + 2000;
      void* net = pl + 8;                                           // IClientNetworkable -> GetClientClass -> RecvTable (+0xC)
      char* cc = (char*)((void*(__fastcall*)(void*, void*))(*reinterpret_cast<void***>(net))[2])(net, nullptr);
      if (cc) FindStats(*(void**)(cc + 12), 0, 0);
      if (g_offHp.off >= 0 && g_offMaxHp.off >= 0 && g_offMana.off >= 0 && g_offMaxMana.off >= 0) {
        g_statsResolved = true;
        Log("Input: jauges -> PV 0x%X, PV max 0x%X, mana 0x%X, mana max 0x%X", g_offHp.off, g_offMaxHp.off, g_offMana.off, g_offMaxMana.off);
      } else if (tries == 15) Log("Input: jauges : champs PV/mana introuvables");
    }
    if (!g_statsResolved) return false;
    *hp = ReadStat(pl, g_offHp); *maxHp = ReadStat(pl, g_offMaxHp);
    *mana = ReadStat(pl, g_offMana); *maxMana = ReadStat(pl, g_offMaxMana);
    if (*maxHp < 1.f) *maxHp = 100.f;
    if (*maxMana < 1.f) *maxMana = 100.f;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) { static bool e = false; if (!e) { e = true; Log("Input: lecture des jauges : exception"); } return false; }
}

// Furtivite calculee par le jeu (m_fStealth du joueur, client.dll : table de reception a l'offset 0x24C0).
static void StealthTick(bool world, bool crouched) {
  float v = -1.f;
  if (world && g_entList) {
    __try { char* pl = LocalPlayer(); if (pl) v = *(const float*)(pl + 0x24C0); } __except (EXCEPTION_EXECUTE_HANDLER) { v = -1.f; }
  }
  if (!(v >= 0.f && v <= 100.f)) v = -1.f;
  static float logged = -9.f; static DWORD t = 0; static bool seen = false;
  if (v >= 0.f && fabsf(v - logged) > 0.05f && GetTickCount() - t > 500) { t = GetTickCount(); logged = v; Log("Input: furtivite %.2f (accroupi %d)", v, crouched ? 1 : 0); }
  if (v > 0.01f) seen = true;   // sans la competence Camouflage la valeur reste nulle : pas de jauge
  Xr_SetStealth(seen && crouched && v >= 0.f ? (v > 1.5f ? v / 100.f : v) : -1.f);
}
// Endurance (visible tant qu'elle n'est pas pleine) et adrenaline (quand elle change, ou en continu quand le coup est pret).
static void VitalsTick(bool world) {
  float s = -1.f, ms = -1.f, a = -1.f, ma = -1.f, need = -1.f;
  if (world && g_statsResolved) {
    __try { char* pl = LocalPlayer(); if (pl) {
      if (g_offStam.off >= 0 && g_offMaxStam.off >= 0) { s = ReadStat(pl, g_offStam); ms = ReadStat(pl, g_offMaxStam); }
      if (g_offAdr.off >= 0 && g_offMaxAdr.off >= 0) { a = ReadStat(pl, g_offAdr); ma = ReadStat(pl, g_offMaxAdr); }
      if (g_offAdrNeed.off >= 0) need = ReadStat(pl, g_offAdrNeed);
    } } __except (EXCEPTION_EXECUTE_HANDLER) { s = ms = a = ma = need = -1.f; }
  }
  static bool once = false;
  if (!once && g_statsResolved) { once = true; Log("Input: endurance 0x%X/0x%X, adrenaline 0x%X/0x%X seuil 0x%X, furtivite 0x%X", g_offStam.off, g_offMaxStam.off, g_offAdr.off, g_offMaxAdr.off, g_offAdrNeed.off, g_offStealth.off); }
  const DWORD now = GetTickCount();
  static DWORD sT = 0, aT = 0, logT = 0; static float lastA = 0.f;
  float fs = -1.f, fa = -1.f; bool ready = false;
  if (ms > 0.f && s >= 0.f) { if (s < ms - 0.5f) sT = now; if (sT && now - sT < 1200) fs = fminf(fmaxf(s / ms, 0.f), 1.f); }
  if (ma > 0.f && a >= 0.f) {
    const float full = (need > 0.f && need <= ma) ? need : ma;
    ready = a >= full - 0.5f;
    if (fabsf(a - lastA) > 0.5f) { aT = now; lastA = a; }
    if (a > 0.5f && (ready || (aT && now - aT < 4000))) fa = fminf(a / full, 1.f);
  }
  if (world && (fs >= 0.f || fa >= 0.f) && now - logT > 3000) { logT = now; Log("Input: endurance %.0f/%.0f, adrenaline %.0f/%.0f (seuil %.0f)", s, ms, a, ma, need); }
  Xr_SetVitals(fs, fa, ready && fa >= 0.f);
}
// ---- Barre d'objets (9 cases) : inventaire du joueur (DT_LocalPlayerExclusive.m_hInventory @0x2C0C, classe MM_InventoryServer) ----
// m_hItems[50] @0x1388, m_itemCounts[50] @0x1450, m_itemSlots[50] @0x1518 ; la barre = cases 39 a 47. Nom de l'objet : m_szItemName @0xF78.
typedef wchar_t*(__fastcall* PFN_Find)(void*, void*, const char*);
static void* g_loc = nullptr;
static void Localized(const char* token, wchar_t* out, size_t n) {
  out[0] = 0;
  if (false && !g_loc) { HMODULE v = GetModuleHandleW(L"vgui2.dll"); auto ci = v ? (PFN_CreateInterface)GetProcAddress(v, "CreateInterface") : nullptr;
                if (ci) g_loc = ci("VGUI_Localize003", nullptr); static bool l = false; if (!l) { l = true; Log("Input: ILocalize = %p", g_loc); } }
  if (g_loc && token[0]) {
    __try {
      const wchar_t* w = ((PFN_Find)(*reinterpret_cast<void***>(g_loc))[3])(g_loc, nullptr, token);   // ILocalize::Find
      if (w && !IsBadStringPtrW(w, 64)) { wcsncpy_s(out, n, w, _TRUNCATE); return; }
    } __except (EXCEPTION_EXECUTE_HANDLER) { static bool e = false; if (!e) { e = true; Log("Input: traduction : exception"); } g_loc = nullptr; }
  }
  // repli : le jeton lui-meme, sans le suffixe "_name", tirets bas -> espaces
  size_t k = 0; for (const char* c = token; *c && k + 1 < n; ++c) out[k++] = *c == '_' ? L' ' : (wchar_t)(unsigned char)*c;
  out[k] = 0; size_t L = wcslen(out); if (L > 5 && !wcscmp(out + L - 5, L" name")) out[L - 5] = 0;
}
int Input_ReadBelt(BeltSlot out[9]) {
  for (int i = 0; i < 9; ++i) { out[i].used = out[i].active = false; out[i].count = 0; out[i].name[0] = 0; memset(out[i].model, 0, sizeof out[i].model); }
  if (!g_entList) return 0;
  int found = 0;
  __try {
    char* pl = LocalPlayer(); if (!pl) return 0;
    unsigned h = *(unsigned*)(pl + 0x2C0C);
    if (!h || h == 0xFFFFFFFFu) return 0;
    void** vt = *reinterpret_cast<void***>(g_entList);
    char* inv = (char*)((PFN_Ent)vt[4])(g_entList, nullptr, (int)h);
    if (!inv) return 0;
    unsigned act = *(unsigned*)(pl + 0x1FD0);   // m_hActiveWeapon : objet en main
    for (int i = 0; i < 50; ++i) {
      unsigned ih = *(unsigned*)(inv + 0x1388 + i * 4);
      if (!ih || ih == 0xFFFFFFFFu) continue;
      int slot = *(int*)(inv + 0x1518 + i * 4) - 39;
      if (slot < 0 || slot > 8) continue;
      char* it = (char*)((PFN_Ent)vt[4])(g_entList, nullptr, (int)ih);
      char tok[64] = ""; if (it) strncpy_s(tok, it + 0xF78, _TRUNCATE);
      out[slot].used = true; out[slot].active = ih == act; out[slot].count = *(int*)(inv + 0x1450 + i * 4);
      Localized(tok, out[slot].name, 48);
      View_EntityModel(it, out[slot].model, (int)sizeof out[slot].model);
      ++found;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) { static bool e = false; if (!e) { e = true; Log("Input: lecture de la barre : exception"); } }
  return found;
}
// Contenu des cases pour le redessin de l'inventaire (numero de case du jeu : 0-38 sac, 39-47 barre).
static void SendInventoryCells() {
  static dmvr::InvCell cells[dmvr::INV_CELLS];
  memset(cells, 0, sizeof cells);
  if (g_entList) __try {
    char* pl = LocalPlayer(); const unsigned h = pl ? *(unsigned*)(pl + 0x2C0C) : 0;
    if (h && h != 0xFFFFFFFFu) {
      void** vt = *reinterpret_cast<void***>(g_entList);
      char* inv = (char*)((PFN_Ent)vt[4])(g_entList, nullptr, (int)h);
      if (inv) for (int i = 0; i < 50; ++i) {
        const unsigned ih = *(unsigned*)(inv + 0x1388 + i * 4); const int slot = *(int*)(inv + 0x1518 + i * 4);
        if (!ih || ih == 0xFFFFFFFFu || slot < 0 || slot >= dmvr::INV_CELLS) continue;
        char* it = (char*)((PFN_Ent)vt[4])(g_entList, nullptr, (int)ih); if (!it) continue;
        cells[slot].used = true;
        View_EntityModel(it, cells[slot].model, (int)sizeof cells[slot].model);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) { memset(cells, 0, sizeof cells); }
  Bridge_SetInventoryCells(cells);
}
static int g_aimWinMs = 300;
static int g_atkKey = 0; static DWORD g_atkUntil = 0; static bool g_dirKeys = true;   // direction du coup (touche injectee brievement)
void Input_SetSwingDir(bool on) { g_dirKeys = on; }
static bool g_swingOn = true, g_heavyOn = true, g_parryOn = true, g_gestHeld = false, g_trigLatch = false; static float g_swingSpeed = 2.f, g_heavyTime = 0.8f;
static bool g_gripUse = false, g_gripLPrev = false;   // grip gauche avec une arme : utiliser (objet vise a l'appui) sinon parer
static DWORD g_parryOffT = 0;                          // coup de dague gauche en cours : la parade au grip s'efface

void Input_SetSwing(bool on, float speed, bool heavy, bool parry, float heavyTime) {
  g_swingOn = on; g_heavyOn = heavy; g_parryOn = parry; if (speed >= 0.5f) g_swingSpeed = speed; if (heavyTime >= 0.1f) g_heavyTime = heavyTime; }
bool Input_GestureHeld() { return g_gestHeld; }
static bool g_heavyAnimOn = true; static DWORD g_heavyAnimTick = 0;
void Input_SetHeavyAnim(bool on) { g_heavyAnimOn = on; }
static float g_shieldBelow = 0.40f;   // parade au bouclier : la main gauche peut etre jusqu'a cette distance (m) sous les yeux
void Input_SetShieldParry(float below) { if (below != g_shieldBelow) Log("Input: parade au bouclier jusqu'a %.0f cm sous les yeux", below * 100.f); g_shieldBelow = below; }
static unsigned g_heavySeq = 0;   // numero de la charge en cours
static bool g_melee = false, g_bow = false;
bool Input_MeleeHeld() { return g_melee; }
bool Input_HeavyState(unsigned* seq, bool* charging, unsigned long* since) {
  if (!g_heavyAnimOn || !g_heavyAnimTick || !g_melee) return false;   // armes de melee seulement (ni arc, ni sorts)
  const DWORD dt = GetTickCount() - g_heavyAnimTick;
  *seq = g_heavySeq; *charging = dt < 100; *since = dt;
  return true;
}
static bool g_heavyHap = true;
void Input_SetHeavyHaptics(bool on) { g_heavyHap = on; }
static bool g_bowFx = true; static float g_bowTime = 4.0f;
void Input_SetBowFx(bool on, float drawTime) { g_bowFx = on; if (drawTime >= 0.1f) g_bowTime = drawTime; }
static bool g_alertOn = true; static float g_lowHpPct = 25.f, g_lowManaPct = 20.f;
void Input_SetAlerts(bool on, float hpPct, float manaPct) { g_alertOn = on; g_lowHpPct = hpPct; g_lowManaPct = manaPct; }
static bool g_spell = false, g_tk = false;   // sort en main (dont telekinesie) : gachette droite, visee par la main droite
// g_melee : arme de melee tenue -> pas de visee a la main, le corps suit la tete (g_bow et g_melee sont declares plus haut)
static bool g_dagger = false;   // dagues : les deux mains frappent
static bool g_staff = false;
bool Input_DaggerHeld() { return g_dagger; }
bool Input_Armed() { return g_melee || g_bow || g_spell; }
static bool g_bowTrig = false;
bool Input_BowTrigger() { return g_bowTrig; }
static DWORD g_zoomTick = 0;       // derniere image ou le zoom a ete demande
bool Input_Zoom() { return g_zoomTick && GetTickCount() - g_zoomTick < 150; }
static bool g_lensLift = false;
static float g_lensPower = 1.75f;   // grossissement (maximum 2,5 : l'ancien reglage fixe) de la loupe, regle au stick droit (garde jusqu'a la fermeture du jeu)
float Input_LensPower() { return g_lensPower; }
bool Input_LensLift() { return g_lensLift; }
   // arme a distance tenue (arbalete/arc) : visee a la main gauche
static char g_wname[64] = "?";
const char* Input_WeaponName() { return g_wname; }
static bool CursorShowing();
static void WeaponDiag() {
  static DWORD next = 0; static char last[64] = "";
  DWORD now = GetTickCount(); if (now < next) return; next = now + 30;   // court : la sortie d'arme doit etre vue des son debut
  char nm[64]; if (!WeaponName(nm, sizeof nm)) return;
  {   // nouvelle arme ou nouveau sort en main : on laisse le jeu jouer son animation de sortie
    static void* lastEnt = nullptr;
    if (g_weaponEnt && g_weaponEnt != lastEnt && nm[0] != '(') View_StartDraw();
    lastEnt = g_weaponEnt;
  }
  g_bow = strstr(nm, "CrossBow") || strstr(nm, "Bow");
  g_tk = strstr(nm, "Telekinesis") != nullptr;
  g_spell = g_tk || strstr(nm, "MMSpell") != nullptr;   // CMMSpell_weapon_*, CMMTelekinesis_* (pas CWeaponMMStaffSpell : c'est un baton)
  g_melee = !g_bow && !g_spell && nm[0] != '(';       // sinon arme de melee (epee, dague...)
  g_dagger = g_melee && strstr(nm, "Dagger");
  g_staff = g_melee && strstr(nm, "Staff");
  strcpy_s(g_wname, nm);
  if (strcmp(nm, last)) { strcpy_s(last, nm); Log("Input: arme active = %s", nm); }
}

// Bouton X : appui bref = inventaire ; maintenu 0,8 s = clip GIF (demarrage ou arret), meme dans les menus
static DWORD g_invUntil = 0;
static void ClipButton(const VrInput& in) {
  static DWORD since = 0; static bool done = false;
  const DWORD now = GetTickCount();
  if (in.primary[0]) {
    if (!since) { since = now; done = false; }
    else if (!done && now - since >= 800) { done = true; Rec_Toggle(); Xr_Haptic(0, 0.8f, 180); }
  } else {
    if (since && !done) g_invUntil = now + 100;
    since = 0;
  }
}

// ---- session de test : etat complet 10 fois par seconde, marqueur B+Y, captures ----
static void TraceState(VrInput& in, bool focus) {
  if (!Trace_On()) return;
  const DWORD now = GetTickCount();
  static bool wasMark = false; static int nMark = 0;
  const bool mark = in.secondary[0] && in.secondary[1];
  if (mark) {
    if (!wasMark) { ++nMark; Trace("######## MARQUEUR %d (bug signale par le joueur) ########", nMark); Xr_Haptic(0, 0.8f, 120); Xr_Haptic(1, 0.8f, 120); char w[24]; sprintf_s(w, "marqueur%d", nMark); Trace_RequestShot(w); }
    in.secondary[0] = in.secondary[1] = false;   // ni journal ni coup de pied pendant le marqueur
  }
  wasMark = mark;
  static bool pv[2] = { true, true };
  for (int h = 0; h < 2; ++h) if (in.poseValid[h] != pv[h]) { pv[h] = in.poseValid[h]; Trace("SUIVI manette %d %s", h, pv[h] ? "retrouvee" : "PERDUE"); }
  static char lastW[64] = ""; static DWORD changed = 0;
  if (strcmp(lastW, g_wname)) { strcpy_s(lastW, g_wname); changed = now; }
  const bool world = View_InWorld();
  if (world && changed && now - changed > 1800) { changed = 0; Trace_RequestShot("arme"); }
  static DWORD nextShot = 0; if (world && (int)(now - nextShot) >= 0) { nextShot = now + 15000; Trace_RequestShot("periodique"); }
  static DWORD next = 0; if ((int)(now - next) < 0) return; next = now + 100;
  float hp = -1, mhp = -1, mn = -1, mmn = -1; Input_PlayerStats(&hp, &mhp, &mn, &mmn);
  float o[3] = {}, a[3] = {}, hpos[3] = {}, hq[4] = {}; View_GetBaseOrigin(o); GetAngles(a); Xr_GetHead(hpos, hq);
  Trace("ETAT monde=%d curseur=%d focus=%d arme=%s [melee%d dague%d baton%d arc%d sort%d tk%d bouclier%d] geste=%d porte=%d tkTient=%d PV=%.0f/%.0f mana=%.0f/%.0f joueur(%.0f %.0f %.0f) vue(%.0f %.0f)",
        world, CursorShowing(), focus, g_wname, g_melee, g_dagger, g_staff, g_bow, g_spell, g_tk, View_ShieldHeld(), Input_GestureHeld(), View_Carrying(), View_TkHolding(), hp, mhp, mn, mmn, o[0], o[1], o[2], a[0], a[1]);
  Trace("CMD tete(%.2f %.2f %.2f) q(%.2f %.2f %.2f %.2f) | G%d (%.2f %.2f %.2f) q(%.2f %.2f %.2f %.2f) stick(%.2f %.2f) gach %.2f grip %.2f X%d Y%d clic%d | D%d (%.2f %.2f %.2f) q(%.2f %.2f %.2f %.2f) stick(%.2f %.2f) gach %.2f grip %.2f A%d B%d clic%d | menu%d",
        hpos[0], hpos[1], hpos[2], hq[0], hq[1], hq[2], hq[3],
        in.poseValid[0], in.pos[0][0], in.pos[0][1], in.pos[0][2], in.quat[0][0], in.quat[0][1], in.quat[0][2], in.quat[0][3], in.stick[0][0], in.stick[0][1], in.trigger[0], in.squeeze[0], in.primary[0], in.secondary[0], in.thumbClick[0],
        in.poseValid[1], in.pos[1][0], in.pos[1][1], in.pos[1][2], in.quat[1][0], in.quat[1][1], in.quat[1][2], in.quat[1][3], in.stick[1][0], in.stick[1][1], in.trigger[1], in.squeeze[1], in.primary[1], in.secondary[1], in.thumbClick[1], in.menu);
}

// ---- injection ----
static bool g_key[256] = {};
static bool g_mb[2] = {};
static void Key(int sc, bool down) {
  if (g_key[sc] == down) return;
  g_key[sc] = down;
  Trace("TOUCHE scan 0x%02X %s", sc, down ? "appui" : "relache");
  INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wScan = (WORD)sc; in.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
  SendInput(1, &in, sizeof in);
}
static void Mouse(int b, bool down) {
  if (g_mb[b] == down) return;
  g_mb[b] = down;
  Trace("SOURIS bouton %d %s", b, down ? "appui" : "relache");
  INPUT in{}; in.type = INPUT_MOUSE;
  in.mi.dwFlags = b == 0 ? (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP) : (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
  SendInput(1, &in, sizeof in);
}
static void ReleaseAll() {
  for (int i = 0; i < 256; ++i) if (g_key[i]) Key(i, false);
  Mouse(0, false); Mouse(1, false);
}

void Input_Configure(bool enabled, float) { g_on = enabled; }

static bool GameHasFocus() {
  HWND fg = GetForegroundWindow(); DWORD pid = 0;
  if (fg) GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}
// Un clic du pointeur ne doit jamais tomber sur une autre fenetre (barre des taches...) : le jeu perdrait le clavier/souris
// et paraitrait fige dans le casque.
static HWND g_gameWnd = nullptr;
static bool ClickStaysInGame(int x, int y) {
  HWND h = WindowFromPoint(POINT{ x, y }); DWORD pid = 0;
  if (h) GetWindowThreadProcessId(h, &pid);
  if (pid == GetCurrentProcessId()) return true;
  static HWND last = nullptr;
  if (h != last) { last = h; wchar_t c[64] = {}; if (h) GetClassNameW(h, c, 63); Log("Input: clic bloque en (%d,%d), hors du jeu (fenetre \"%ls\")", x, y, c); }
  return false;
}
// Focus perdu malgre tout : une pression sur une gachette ramene le jeu au premier plan (sans Alt+Tab).
static void RefocusGame() {
  if (!g_gameWnd || !IsWindow(g_gameWnd)) return;
  INPUT k{}; k.type = INPUT_KEYBOARD; k.ki.wVk = VK_MENU; SendInput(1, &k, sizeof k);   // sans cela Windows refuse le changement de premier plan
  if (IsIconic(g_gameWnd)) ShowWindow(g_gameWnd, SW_RESTORE);
  const BOOL ok = SetForegroundWindow(g_gameWnd);
  k.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &k, sizeof k);
  Log("Input: jeu ramene au premier plan (%s)", ok ? "ok" : "refuse");
}
static bool CursorShowing() {
  CURSORINFO ci{}; ci.cbSize = sizeof ci;
  return GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor;
}

static DWORD g_clickHideUntil = 0;
static float g_snapDeg = 45.f;
void Input_SetSnapDeg(float d) { if (d >= 5.f) g_snapDeg = d; }
static bool g_smoothTurn = false; static float g_turnSpeed = 120.f;
void Input_SetTurn(bool smooth, float degPerSec) { g_smoothTurn = smooth; if (degPerSec >= 10.f) g_turnSpeed = degPerSec; }
static volatile LONG g_roomFwd = 0, g_roomLeft = 0; static volatile DWORD g_roomLast = 0, g_roomSet = 0;
static volatile bool g_stickMove = false;   // le stick (ou le suivi du corps) demande un deplacement
bool Input_Moving() {
  if (g_stickMove) return true;
  for (int k : { (int)'W', (int)'A', (int)'S', (int)'D', (int)'Z', (int)'Q', VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT }) if (GetAsyncKeyState(k) & 0x8000) return true;
  return false;
}
void Input_SetRoomMove(int fwd, int left) { g_roomFwd = fwd; g_roomLeft = left; g_roomSet = GetTickCount(); }
bool Input_RoomMoveActive() { return g_roomLast && GetTickCount() - g_roomLast < 350; }
static bool g_selArmed = true, g_gripPrev = false; static DWORD g_gripT = 0;
// Sequence de crans de molette (re-selection de la case courante) : -1 = suivant, +1 = precedent
static int g_seq[3] = {}, g_seqN = 0, g_seqI = 0; static DWORD g_seqNext = 0;
static bool g_barAwake = false, g_prevTrigR = false, g_prevTrigL = false, g_prevClickR = false;
static int g_aimFlip = 0, g_aimHand = 1;   // main qui vise : 1 = droite (sorts), 0 = gauche (arc) ; bascule par clic du stick droit   // barre en veille apres une attaque/un sort (gachette droite), reveillee par la molette
int Input_ViewmodelHand() { return g_bow ? 0 : (1 ^ g_aimFlip); }   // arc : toujours la main gauche (le modele tient l'arc a gauche) ; l'inversion ne vaut que pour les sorts
void Input_SetBarIdle(int) {}
static void Wheel(int notches) {
  INPUT m{}; m.type = INPUT_MOUSE; m.mi.dwFlags = MOUSEEVENTF_WHEEL; m.mi.mouseData = (DWORD)(notches * 120);
  SendInput(1, &m, sizeof m);
}
static int g_lastSlot = -1;
static bool g_wheelOn = false; static int g_beltKey = 0; static DWORD g_beltUp = 0;   // roue de selection
static bool g_run = false, g_crouch = false, g_prevClickL = false, g_prevUp = false, g_prevDown = false, g_noJump = false;
static bool g_everInGame = false, g_aimRay = true;
static bool g_snapArmed = true, g_prevPointing = false, g_prevWorld = false;
static int g_hand = 1;
static bool g_savedValid = false; static float g_savedAng[3] = {}, g_savedOrg[3] = {};

// Deplace le curseur : SetCursorPos + evenement souris absolu (visible par DirectInput / raw input).
static void MoveCursorTo(int x, int y) {
  SetCursorPos(x, y);
  int vx = Desk_RealMetric(SM_XVIRTUALSCREEN), vy = Desk_RealMetric(SM_YVIRTUALSCREEN);
  int vw = Desk_RealMetric(SM_CXVIRTUALSCREEN), vh = Desk_RealMetric(SM_CYVIRTUALSCREEN);
  if (vw < 2 || vh < 2) return;
  INPUT m{}; m.type = INPUT_MOUSE;
  m.mi.dx = (LONG)((x - vx) * 65535.0 / (vw - 1)); m.mi.dy = (LONG)((y - vy) * 65535.0 / (vh - 1));
  m.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
  SendInput(1, &m, sizeof m);
}

static float g_wSword = 0.4f, g_wDag = 0.15f, g_wStaff = 0.35f, g_wShield = 0.3f; static bool g_clickLock = true;
void Input_SetWeights(float sword, float dagger, float staff, float shield, bool clickLock) {
  g_wSword = sword; g_wDag = dagger; g_wStaff = staff; g_wShield = shield; g_clickLock = clickLock; }
// Curseur fige au clic : la pression sur la gachette fait bouger le rayon, et un double clic exige deux clics au meme endroit.
// Le curseur reste sur le point vise juste avant la pression (0,7 s apres chaque clic) ; un deplacement franc le libere (glisser).
static void LockCursor(float trig, int radius, int& tx, int& ty) {
  static int fx = 0, fy = 0, lx = 0, ly = 0; static bool down = false, locked = false; static DWORD until = 0;
  const DWORD now = GetTickCount(); const bool press = trig > 0.5f;
  if (locked && !press && (int)(now - until) >= 0) locked = false;
  if (!locked && trig < 0.15f) { fx = tx; fy = ty; }
  if (g_clickLock && press && !down) {
    if (!locked) { const int dx = tx - fx, dy = ty - fy; lx = dx*dx + dy*dy < radius*radius ? fx : tx; ly = dx*dx + dy*dy < radius*radius ? fy : ty; locked = true; }
    until = now + 700;
  }
  down = press;
  if (locked) { const int dx = tx - lx, dy = ty - ly; if (dx*dx + dy*dy < radius*radius) { tx = lx; ty = ly; } else locked = false; }
}


static void CenterCursor() {
  HWND w = GetForegroundWindow(); RECT rc; POINT o{0, 0};
  if (w && GetClientRect(w, &rc) && ClientToScreen(w, &o)) MoveCursorTo(o.x + rc.right / 2, o.y + rc.bottom / 2);
}

// Calibrage des bras : bras ecartes (en croix) et les deux gachettes pressees ~3 s. Envergure moyenne -> portee epaule -> manette.
// Se lance seul au premier demarrage (menus), ou depuis le panneau de reglages. B annule.
static DWORD g_calLoad = 0;
static int g_calS = 0; static DWORD g_calT0 = 0, g_calHold = 0, g_calShow = 0, g_calFirst = 0; static double g_calSum = 0; static int g_calN = 0; static bool g_calAsked = false; static float g_calCm = 0.f, g_calEye = 0.f; static int g_calEyeN = 0; static bool g_calStanding = true;
static bool CalibTick(const VrInput& in, bool menusOnly) {
  const DWORD nw = GetTickCount();
  if (!g_calFirst) g_calFirst = nw;
  if (g_calS == 0) {
    bool want = Ui_CalibWanted();
    if (!want && menusOnly && !g_calAsked && Xr_MenuPlaced()) { if (!g_calLoad) g_calLoad = nw; want = true; g_calAsked = true; }
    if (!want) return false;
    g_calS = g_calLoad ? 5 : 4; g_calHold = 0; g_calSum = 0; g_calN = 0; Log("Calibrage : demarrage");
  }
  if (g_calS == 5) {   // ecran de chargement (logo + barre) avant la page de calibrage
    float p = (float)(nw - g_calLoad) / 3000.f;
    if (p >= 1.f) { g_calS = 4; g_calLoad = 0; }
    else { Ui_SetCalib(5, p, 0, 0.f); return true; }
  }
  if (g_calS == 4) {   // posture : on vise une case avec la manette, gachette pour choisir
    if (in.secondary[1] || in.menu) { g_calS = 0; g_calAsked = true; Ui_SetCalib(0, 0.f, 0, 0.f); Log("Calibrage : annule"); return true; }
    Ui_SetCalib(4, 0.f, 0, 0.f);
    static bool prevT[2] = {}; static bool armed = false;
    float cu = -1.f, cv = -1.f; int pick = -1, hnd = -1;
    for (int h = 0; h < 2; ++h) { float u, v; if (Xr_CalibPointer(h, &u, &v) && (hnd < 0 || in.trigger[h] > in.trigger[hnd])) { hnd = h; cu = u; cv = v; } }
    if (hnd >= 0) pick = Ui_CalibPick(cu, cv);
    Ui_SetCalibCursor(cu, cv);
    bool t0 = in.trigger[0] > 0.6f, t1 = in.trigger[1] > 0.6f;
    if (!t0 && !t1) armed = true;   // il faut relacher les gachettes avant de choisir
    if (armed && pick >= 0 && hnd >= 0 && (in.trigger[hnd] > 0.6f) && !prevT[hnd]) { g_calStanding = pick == 0; Ui_SetCalibPosture(g_calStanding); g_calS = 1; armed = false; Ui_SetCalibCursor(-1.f, -1.f); Log("Calibrage : posture %s", g_calStanding ? "debout" : "assis"); }
    prevT[0] = t0; prevT[1] = t1;
    return true;
  }
  if (g_calS == 3) {
    Ui_SetCalib(3, 1.f, 0, g_calCm);
    if (nw - g_calShow > 3000) { g_calS = 0; Ui_SetCalib(0, 0.f, 0, 0.f); }
    return true;
  }
  if (in.secondary[1] || in.menu) { g_calS = 0; g_calAsked = true; Ui_SetCalib(0, 0.f, 0, 0.f); Log("Calibrage : annule"); return true; }
  const int trig = (in.trigger[0] > 0.6f ? 1 : 0) | (in.trigger[1] > 0.6f ? 2 : 0);
  int hint = 0; bool ok = in.poseValid[0] && in.poseValid[1];
  float d = 0.f;
  if (ok) {
    const float dx = in.pos[0][0] - in.pos[1][0], dy = in.pos[0][1] - in.pos[1][1], dz = in.pos[0][2] - in.pos[1][2];
    d = sqrtf(dx*dx + dy*dy + dz*dz);
    float hp[3], hq[4]; float my = 0.5f * (in.pos[0][1] + in.pos[1][1]);
    bool low = Xr_GetHead(hp, hq) ? (my < hp[1] - 0.55f || my > hp[1] + 0.10f) : false;
    if (in.trigger[0] < 0.6f || in.trigger[1] < 0.6f) hint = 1;
    else if (fabsf(dy) > 0.15f || d < 0.9f || low) hint = 2;
    else if (g_calStanding) { float eh; if (Xr_EyeHeight(&eh) && eh < 1.1f) hint = 3; }
  } else hint = 2;
  if (hint == 0) {
    if (!g_calHold) { g_calHold = nw; g_calSum = 0; g_calN = 0; g_calEye = 0.f; g_calEyeN = 0; }
    if (nw - g_calHold > 600) { g_calSum += d; ++g_calN; float eh; if (Xr_EyeHeight(&eh)) { g_calEye += eh; ++g_calEyeN; } }   // on ignore le debut (mains qui bougent encore)
    float prog = (float)(nw - g_calHold) / 3000.f; if (prog > 1.f) prog = 1.f;
    g_calS = 2; Ui_SetCalib(2, prog, 0, 0.f, trig);
    if (nw - g_calHold >= 3000 && g_calN >= 20) {
      float span = (float)(g_calSum / g_calN), reach = (span - 0.36f) * 0.5f;   // 0,36 m : ecart moyen entre les deux epaules
      float height = 0.f;
      if (g_calStanding && g_calEyeN >= 10) {   // debout : la taille (yeux + ~11 cm) affine l'estimation (grip ~ 38 % de la taille)
        height = g_calEye / g_calEyeN + 0.11f;
        float rh = 0.38f * height;
        Log("Calibrage : taille %.0f cm -> portee estimee %.0f cm (envergure : %.0f cm)", height * 100.f, rh * 100.f, reach * 100.f);
        reach = 0.65f * reach + 0.35f * rh;
      }
      reach = fminf(fmaxf(reach, 0.45f), 0.95f);
      Ui_SaveReach(reach, g_calStanding && height > 0.f, height); g_calCm = reach * 100.f; g_calS = 3; g_calShow = nw;
      Xr_Haptic(0, 0.8f, 120); Xr_Haptic(1, 0.8f, 120);
      Log("Calibrage : envergure %.0f cm -> portee %.0f cm", span * 100.f, reach * 100.f);
      Ui_SetCalib(3, 1.f, 0, g_calCm);
    }
  } else { g_calHold = 0; g_calS = 1; Ui_SetCalib(1, 0.f, hint, 0.f, trig); }
  return true;
}

// Eau : le changement de reglage recharge les materiaux (gel visible). On compare avec la valeur du jeu et on n'envoie que si elle
// differe, des le menu principal et pendant les chargements, au lieu de renvoyer le reglage apres chaque chargement.
static void SendWater() {
  static void* cv[2] = {}; static DWORD sent = 0;
  if (g_bench >= 0 || !g_origFindCmd || !Engine() || (sent && GetTickCount() - sent < 1000)) return;
  __try {
    if (!cv[0]) cv[0] = g_origFindCmd("r_waterforceexpensive");
    if (!cv[1]) cv[1] = g_origFindCmd("r_waterforcereflectentities");
    if (!cv[0] || !cv[1]) return;
    const int want = g_waterWant ? 0 : 1; bool diff = false;
    for (int i = 0; i < 2; ++i) diff |= *reinterpret_cast<int*>(*reinterpret_cast<BYTE**>((BYTE*)cv[i] + 0x18) + 0x2C) != want;   // ConVar : parent, valeur entiere
    if (!diff) return;
    void* fn = (*reinterpret_cast<void***>(g_engine))[9];
    if (*(DWORD*)fn != 0x0424448B) return;
    char w[96]; sprintf_s(w, "r_waterforceexpensive %d;r_waterforcereflectentities %d\n", want, want);
    ((void(__fastcall*)(void*, void*, const char*))fn)(g_engine, nullptr, w);
    sent = GetTickCount(); Log("Input: eau %s", g_waterWant ? "simple (sans reflets)" : "complete");
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void Input_Tick() {
  InstallCmdCache();
  SendWater();
  SendHeadBob();
  FitTick();
  if (!g_on) return;
  VrInput in;
  const bool haveIn = Xr_GetInput(&in), focus = GameHasFocus();
  if (focus) g_gameWnd = GetForegroundWindow();
  { static bool pt = false; const bool t = haveIn && (in.trigger[0] > 0.6f || in.trigger[1] > 0.6f); if (t && !pt && !focus) RefocusGame(); pt = t; }
  if (!haveIn || !focus) { ReleaseAll(); Xr_SetPointing(false, 1, false); Bridge_SetHeavy(-1.f, 0.f); Bridge_SetParry(false); Xr_SetBladeBar(-1.f); Xr_SetBladeParry(false); Xr_SetStealth(-1.f); Xr_SetVitals(-1.f, -1.f, false); g_gestHeld = false; return; }
  if (!g_logged) { g_logged = true; Log("Input: manettes actives"); }
  TraceState(in, true);
  ClipButton(in);

  if (View_Cinematic() && View_GameUIVisible() != 1) {   // scene sur ecran plat : aucune commande de jeu, ni rayon ni jauges ; menu = passer / pause
    static const int held[] = { SC_W, SC_S, SC_A, SC_D, SC_SPACE, SC_LCTRL, SC_LSHIFT, SC_E, SC_R, SC_F, SC_TAB, SC_I };
    for (int sc : held) Key(sc, false);
    Mouse(0, false); Mouse(1, false); Key(SC_ESC, in.menu); g_run = false;
    View_SetFollowHead(false, -1); Xr_SetHandWeight(0, 0.f); Xr_SetHandWeight(1, 0.f); Xr_SetPointing(false, 1, false);
    Xr_SetWristStats(false, 0, 0, 0, 0); Xr_SetStealth(-1.f); Xr_SetVitals(-1.f, -1.f, false); Xr_SetBladeBar(-1.f); Xr_SetBladeParry(false);
    Bridge_SetHeavy(-1.f, 0.f); Bridge_SetParry(false); Bridge_SetAlerts(0.f, 0.f); g_gestHeld = false;
    return;
  }

  bool world = View_InWorld();
  bool pointing = !world || CursorShowing();
  if (pointing != g_prevPointing) {
    Log("Input: mode %s (monde3D=%d)", pointing ? "POINTAGE" : "JEU", (int)world);
    if (pointing && g_prevWorld) {   // on quitte le jeu pour un menu/inventaire : on memorise l'etat de la vue
      g_savedValid = GetAngles(g_savedAng) && View_GetBaseOrigin(g_savedOrg);
    } else if (!pointing) {
      // retour au jeu : le curseur deplace dans le menu a ete lu comme un mouvement de souris -> on restaure les angles,
      // sauf si le joueur a ete deplace (chargement d'un autre niveau).
      float o[3];
      if (g_savedValid && View_GetBaseOrigin(o)) {
        float d2 = 0; for (int i = 0; i < 3; ++i) d2 += (o[i] - g_savedOrg[i]) * (o[i] - g_savedOrg[i]);
        if (d2 < 100.f * 100.f) { SetAngles(g_savedAng); View_SetBodyYaw(g_savedAng[1]); Log("Input: angles de vue restaures apres le menu"); }
      }
      g_savedValid = false;
      CenterCursor();
    }
    g_prevPointing = pointing;
  }
  g_prevWorld = world && !pointing;
  if (!pointing) g_prevWorld = world;

  InstallCmdCache();
  g_pointingNow = pointing;
  if (!pointing) g_everInGame = true;
  Xr_SetEverInGame(g_everInGame);
  static DWORD curSince = 0; { DWORD nc = GetTickCount(); if (!world && CursorShowing()) { if (!curSince) curSince = nc; } else curSince = 0; }
  static DWORD menuTick = 0; if (in.menu) menuTick = GetTickCount();
  const bool quickShow = !g_everInGame || GetTickCount() - menuTick < 3000;   // menu de demarrage ou pause voulu par le joueur : aucun delai
  const bool loadingNow = EngineLoading() || (EngineConnected() == 1 && !g_everInGame);   // chargement, ou cinematique d intro (connecte, aucune partie jouee encore)
  const bool clickHide = (int)(g_clickHideUntil - GetTickCount()) > 0;   // clic sur le menu du jeu : un chargement peut bloquer le rendu, on retire le panneau avant
  const int gameUi = View_GameUIVisible();
  const bool cineNow = gameUi == 0 && (!world || !g_everInGame);   // image a plat sans menu du jeu = cinematique : ni panneau ni embleme
  { bool supp = loadingNow || cineNow || clickHide || (!world && !quickShow && (!curSince || GetTickCount() - curSince < 400)); if (!world && quickShow && !CursorShowing()) supp = true;  static int prevS = -1; if ((int)supp != prevS) { prevS = supp; Log("Input: panneau de reglages VR %s (monde3D=%d curseur=%d menuJeu=%d)", supp ? "MASQUE (cinematique / chargement)" : "autorise", (int)world, (int)CursorShowing(), gameUi); } Ui_SetSuppressed(supp); }
  Ui_SetAllowed(!world || !g_everInGame);   // reglages VR : menus (pause, demarrage) ; pas dans l'inventaire en jeu
  // boutons communs
  Key(SC_ESC, in.menu);
  Key(SC_I, (int)(g_invUntil - GetTickCount()) > 0);   // inventaire : appui bref sur X (envoye au relachement)

  if (pointing) {
    // plus de commandes de jeu : le rayon de la manette pointe le curseur, la gachette clique
    Key(SC_W, false); Key(SC_S, false); Key(SC_A, false); Key(SC_D, false); Key(SC_SPACE, false); Key(SC_LCTRL, false);
    Key(SC_LSHIFT, false); Key(SC_E, false); Key(SC_R, false); Key(SC_F, false); Key(SC_TAB, in.secondary[0]);
    Mouse(1, false);
    if (CalibTick(in, !world || !g_everInGame)) { Mouse(0, false); Xr_SetPointing(true, g_hand, !world || !g_everInGame); return; }
    View_SetFollowHead(false, -1);
    Xr_SetHandWeight(0, 0.f); Xr_SetHandWeight(1, 0.f);
    g_run = g_crouch = false;
    if (in.trigger[0] > 0.5f && in.trigger[1] < 0.3f) g_hand = 0; else if (in.trigger[1] > 0.5f) g_hand = 1;
    Xr_SetPointing(true, g_hand, !world || !g_everInGame);
    Xr_SetWristStats(false, 0, 0, 0, 0);
    Xr_SetStealth(-1.f);
    Xr_SetVitals(-1.f, -1.f, false);
    Bridge_SetBeltGrab(false); Bridge_SetInventoryBack(world && gameUi != 1); Bridge_SetHeavy(-1.f, 0.f); Bridge_SetParry(false); Xr_SetBladeBar(-1.f); Xr_SetBladeParry(false); Bridge_SetAlerts(0.f, 0.f); g_gestHeld = false;
    if (g_wheelOn) { g_wheelOn = false; Xr_SetWheel(false, nullptr); }
    if (world && gameUi != 1) SendInventoryCells();
    static bool prevClkL = false, prevTrig = false;
    if (in.thumbClick[0] && !prevClkL) Ui_Toggle();             // clic stick gauche : afficher/masquer les reglages VR
    prevClkL = in.thumbClick[0];
    {   // stick droit haut/bas : defilement du panneau de reglages VR (repetition tant qu'il est pousse)
      static DWORD nextScroll = 0; float sy = in.stick[1][1]; DWORD nw = GetTickCount();
      if (Ui_IsOpen() && fabsf(sy) > 0.5f) { if ((int)(nw - nextScroll) >= 0) { Ui_Scroll(sy > 0 ? -1 : 1); nextScroll = nw + 160; } }
      else nextScroll = nw;
    }
    float u, v;
    {   // panneau de reglages VR : prioritaire sur le curseur du jeu
      float pu = 0, pv = -1; bool uiHit = Ui_Visible() && Xr_UiPointer(g_hand, &pu, &pv);
      bool trig = Ui_Visible() && in.trigger[g_hand] > 0.5f;
      Ui_Pointer(uiHit ? pu : -1.f, uiHit ? pv : -1.f, trig);
      { static bool pt = false; if (trig && !pt && !uiHit) g_clickHideUntil = GetTickCount() + 1500; pt = trig; }
      if (uiHit) { Mouse(0, false); return; }
    }
    if (Xr_MenuPointer(g_hand, &u, &v)) {
      bool inGame = false;
      static bool once = false; if (!once) { once = true; Log("Input: pointeur actif main %d u=%.2f v=%.2f", g_hand, u, v); }
      HWND w = GetForegroundWindow(); RECT rc; POINT o{0, 0};
      if (w && GetClientRect(w, &rc) && ClientToScreen(w, &o)) {
        u = fminf(fmaxf(u, 0.f), 1.f); v = fminf(fmaxf(v, 0.f), 1.f);
        int tx = o.x + (int)(u * (rc.right - 1)), ty = o.y + (int)(v * (rc.bottom - 1));
        { float ks, kt; POINT oo; if (Desk_CursorScale(w, &ks, &kt, &oo)) { tx = o.x + (int)(u * (rc.right - 1) / ks); ty = o.y + (int)(v * (rc.bottom - 1) / kt); } }
        LockCursor(in.trigger[g_hand], (int)(rc.right * 0.035f) + 4, tx, ty);
        inGame = ClickStaysInGame(tx, ty);
        MoveCursorTo(tx, ty);
        static int diag = 0;
        if (diag < 6 && ++diag) { POINT cp{}; GetCursorPos(&cp); Log("Input: diag curseur cible=(%d,%d) reel=(%d,%d) fenetre client=%ldx%ld origine=(%ld,%ld) hwnd=%p visible=%d", tx, ty, (int)cp.x, (int)cp.y, rc.right, rc.bottom, o.x, o.y, (void*)w, (int)CursorShowing()); }
      }
      Mouse(0, in.trigger[g_hand] > 0.5f && inGame);
    } else Mouse(0, false);
    return;
  }

  Xr_SetPointing(false, g_hand, false);
  // Visee : tant que la gachette droite est enfoncee, les coups et les sorts partent dans l'axe de la main droite
  // stick droit : clic court = inversion de la main de visee ; appui long (>= 300 ms) = roue de selection de la barre.
  // En relachant, la case visee par la main droite est choisie (touche 1..9 = usebelt). Le stick droit est neutralise pendant la roue.
  {
    static DWORD clickT = 0, nextBelt = 0; static BeltSlot belt[9];
    DWORD nw0 = GetTickCount();
    static DWORD pollT = 0;
    // Ranger un sort : le jeu ne le range pas quand on rappuie sur sa case (il le reequipe). On reprend donc la derniere arme,
    // puis on rappuie sur sa case pour la ranger : mains vides. Le clic suivant ressort le sort.
    static int lastWeapon = -1, holStep = 0, holSpell = -1, redraw = -1; static DWORD holT = 0;
    if ((int)(nw0 - pollT) >= 0 && !g_wheelOn) { pollT = nw0 + 700; BeltSlot pb[9]; if (Input_ReadBelt(pb)) for (int j = 0; j < 9; ++j) if (pb[j].active) { g_lastSlot = j; lastWeapon = j; } }   // memorise la case equipee
    DWORD nw = GetTickCount();
    if (holStep) {
      if ((g_melee || g_bow) && !g_beltKey && nw - holT >= 900) {
        Key(0x02 + lastWeapon, true); g_beltKey = 0x02 + lastWeapon; g_beltUp = nw + 80; holStep = 0; redraw = holSpell;
        Log("Input: sort range (arme de la case %d rangee a son tour)", lastWeapon + 1);
      } else if (nw - holT > 3000) { holStep = 0; Log("Input: rangement du sort abandonne (l'arme n'est pas sortie)"); }
    }
    if (in.thumbClick[1] && !g_prevClickR) clickT = nw;
    if (in.thumbClick[1] && (g_wheelOn ? (int)(nw - nextBelt) >= 0 : nw - clickT >= 300)) {
      if (!g_wheelOn) Xr_Haptic(1, 0.45f, 35);                   // ouverture de la roue
      g_wheelOn = true;
      Input_ReadBelt(belt); nextBelt = nw + 500; Xr_SetWheel(true, belt);
    }
    if (!in.thumbClick[1] && g_prevClickR) {
      if (g_wheelOn) {
        int k = Xr_WheelSel(); Xr_SetWheel(false, nullptr); g_wheelOn = false;
        if (k >= 0 && belt[k].used) { Key(0x02 + k, true); g_beltKey = 0x02 + k; g_beltUp = nw + 80; g_lastSlot = k; holStep = 0; redraw = -1; Log("Input: roue -> case %d", k + 1);
                                      Xr_Haptic(1, 0.85f, 70); }   // objet choisi : impulsion franche
      } else if (nw - clickT < 300 && g_spell && !holStep) {   // sort en main : le ranger
        BeltSlot bl[9]; Input_ReadBelt(bl);
        if (lastWeapon < 0 || !bl[lastWeapon].used) {   // aucune arme sortie depuis le lancement : on en cherche une dans la barre par son nom
          static const wchar_t* kW[] = { L"sword", L"dag", L"bow", L"staff", L"axe", L"mace", L"hammer", L"blade" };
          lastWeapon = -1;
          for (int j = 0; j < 9 && lastWeapon < 0; ++j) if (bl[j].used) {
            wchar_t n[48]; wcsncpy_s(n, bl[j].name, _TRUNCATE); _wcslwr_s(n);
            for (const wchar_t* w : kW) if (wcsstr(n, w)) { lastWeapon = j; break; } }
        }
        if (lastWeapon >= 0) {
          holSpell = g_lastSlot == lastWeapon ? -1 : g_lastSlot; holStep = 1; holT = nw;
          Key(0x02 + lastWeapon, true); g_beltKey = 0x02 + lastWeapon; g_beltUp = nw + 80; Xr_Haptic(1, 0.6f, 50);
          Log("Input: clic stick droit : ranger le sort via la case %d", lastWeapon + 1);
        } else Log("Input: clic stick droit : aucune arme dans la barre pour ranger le sort");
      } else if (nw - clickT < 300 && !holStep) {   // clic bref : reutiliser l objet en main (ranger l arme, ressortir un sort...)
        int cur = -1; BeltSlot bl[9]; if (Input_ReadBelt(bl)) for (int j = 0; j < 9; ++j) if (bl[j].active) cur = j;
        Log("Input: clic stick droit : case active=%d, derniere=%d", cur + 1, g_lastSlot + 1);
        if (cur < 0) cur = redraw >= 0 ? redraw : g_lastSlot;
        redraw = -1;
        if (cur >= 0 && !bl[cur].used) Log("Input: clic stick droit : la case %d est vide", cur + 1);
        if (cur >= 0 && bl[cur].used) { Key(0x02 + cur, true); g_beltKey = 0x02 + cur; g_beltUp = nw + 80; g_lastSlot = cur; Xr_Haptic(1, 0.6f, 50); Log("Input: clic stick droit -> reutilise la case %d", cur + 1); }
      }
    }
    g_prevClickR = in.thumbClick[1];
    if (g_beltKey && (int)(nw - g_beltUp) >= 0) { Key(g_beltKey, false); g_beltKey = 0; }
    if (g_wheelOn) { in.stick[1][0] = in.stick[1][1] = 0.f; }
    {   // survol d'une case de la roue : petit clic (plus marque sur une case occupee)
      static int lastSel = -1;
      int s = g_wheelOn ? Xr_WheelSel() : -1;
      if (g_wheelOn && s != lastSel && s >= 0) Xr_Haptic(1, belt[s].used ? 0.35f : 0.15f, 20);
      lastSel = s;
    }
  }
  if (!pointing) WeaponDiag();
  Bridge_SetBeltGrab(world);
  Bridge_SetInventoryBack(false);
  { float hp, mhp, mn, mmn; bool ok = Input_PlayerStats(&hp, &mhp, &mn, &mmn);   // jauges sur le dos de la main gauche
    if (!ok) hp = mhp = mn = mmn = -1.f;                                        // valeurs inconnues : la plaque s'affiche avec "?"
    Xr_SetWristStats(world, hp, mhp, mn, mmn);
    StealthTick(world, g_crouch);
    VitalsTick(world);
    // Alertes : PV bas = battement de coeur (halo rouge pulse, PV restants rouge lumineux, double vibration dans les deux mains) ;
    // mana basse = halo bleu fixe et mana restant bleu lumineux. Le coeur bat plus vite quand les PV baissent.
    static double beatT0 = 0; static int beatStep = 0; static bool wasLow = false, wasLowMana = false;
    LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qc);
    const double t = (double)qc.QuadPart / (double)qf.QuadPart;
    const bool lowHp = g_alertOn && world && ok && mhp > 0.f && hp > 0.f && hp <= mhp * g_lowHpPct * 0.01f;
    const bool lowMana = g_alertOn && world && ok && mmn > 0.f && mn <= mmn * g_lowManaPct * 0.01f;
    float hpGlow = 0.f, hpHalo = 0.f;
    if (lowHp) {
      float sev = 1.f - hp / (mhp * g_lowHpPct * 0.01f);              // 0 au seuil, 1 a 0 PV
      double period = 1.0 - 0.35 * sev;
      if (!wasLow) { beatT0 = t; beatStep = 0; Log("Input: alerte PV bas (%.0f / %.0f)", hp, mhp); }
      double ph = fmod(t - beatT0, period);
      float p1 = expf(-(float)((ph - 0.00) * (ph - 0.00)) / 0.004f), p2 = 0.7f * expf(-(float)((ph - 0.22) * (ph - 0.22)) / 0.004f);
      float pulse = fmaxf(p1, p2);
      hpGlow = 0.35f + 0.65f * pulse;
      hpHalo = (0.6f + 0.3f * sev) * (0.45f + 0.55f * pulse);
      int step = (int)((t - beatT0) / period) * 2 + (ph >= 0.22 ? 1 : 0);   // une vibration par battement (double : "boum-boum")
      if (step != beatStep) { beatStep = step; float a = (step & 1) ? 0.3f : 0.5f; a *= 0.8f + 0.4f * sev; Xr_Haptic(0, a, 60); Xr_Haptic(1, a * 0.8f, 60); }
    } else if (wasLow) Log("Input: fin d'alerte PV bas");
    if (lowMana && !wasLowMana) Log("Input: alerte mana basse (%.0f / %.0f)", mn, mmn);
    wasLow = lowHp; wasLowMana = lowMana;
    Xr_SetWristAlert(hpGlow, lowMana ? 1.f : 0.f);
    Xr_SetWristShield(View_ShieldHeld());
    Bridge_SetAlerts(hpHalo, lowMana ? 0.6f : 0.f); }
  g_aimHand = g_bow ? 0 : (1 ^ g_aimFlip);   // arbalete/arc : main gauche, sinon main droite
  // Le corps suit toujours la tete. Seul l'arc/arbalete : pendant que la gachette droite tend l'arc (et un court instant apres le
  // relachement, moment du tir), la direction suit la main de visee (gauche).
  const bool aiming = g_bow && in.trigger[1] > 0.2f && in.poseValid[g_aimHand];   // rayon affiche tant que l'arc est tendu
  static bool prevAimTrig = false; static DWORD aimUntil = 0; static bool aimTail = false;
  {
    bool t = in.trigger[1] > 0.2f; DWORD nw = GetTickCount();
    if (prevAimTrig && !t) { aimUntil = nw + g_aimWinMs; aimTail = true; }
    prevAimTrig = t;
    if (aimTail && (int)(aimUntil - nw) <= 0) aimTail = false;
  }
  // Sorts : la direction suit la main droite pendant le lancer (et un instant apres : le sort part a la fin du geste du personnage).
  // Telekinesie : en permanence tant qu'on n'avance pas, pour choisir l'objet avec la manette.
  static DWORD spellUntil = 0;
  { const DWORD nw = GetTickCount(); if (g_spell && (g_tk ? in.squeeze[1] > 0.6f : in.trigger[1] > 0.2f)) spellUntil = nw + 900; }
  // hors lancer : la main guide tant qu'on ne marche pas (apercu des pieges, choix de l'objet) ; le suivi du corps compte comme marcher
  const bool walking = fabsf(in.stick[0][0]) > 0.3f || fabsf(in.stick[0][1]) > 0.3f || g_roomFwd || g_roomLeft;
  const bool spellAim = g_spell && in.poseValid[1] && ((int)(spellUntil - GetTickCount()) > 0 || !walking);
  const bool bowAim = g_bow && in.poseValid[g_aimHand] && (aiming || aimTail);
  const bool aimNow = bowAim || spellAim;
  const int aimHand = spellAim ? 1 : g_aimHand;
  {   // le tangage du joueur suit la tete (cordes/echelles), ou la main droite pendant la visee.
      // L'image n'est pas affectee : la vue n'utilise que le lacet du jeu + la rotation complete de la tete.
    float hp[3], hq[4], a[3];
    const float* q = nullptr;
    float bo[3], bd[3], bq[4];
    if (aimNow) { q = in.quat[aimHand]; if (bowAim && aimHand == 0 && Xr_BowAim(bo, bd, bq)) q = bq; }   // arc : axe main droite -> main gauche
    else if (Xr_GetHead(hp, hq)) q = hq;
    if (q && GetAngles(a)) {
      float fy = 2.f * (q[3] * q[0] - q[1] * q[2]);                    // composante verticale de l'axe de visee
      fy = fminf(fmaxf(fy, -1.f), 1.f);
      float pitch = -asinf(fy) * 57.29578f; if (g_invPitch) pitch = -pitch;   // Source : positif = regard vers le bas
      { static bool lastAim = false; static float hd = 0.f; if (!aimNow) hd = pitch; if (bowAim != lastAim) { lastAim = bowAim; Log("Input: visee arc %s : tangage envoye %.1f (tete %.1f, correction %.1f, arme %s)", aimNow ? "DEBUT" : "FIN", pitch - (bowAim ? g_arrowPitch : 0.f), hd, g_arrowPitch, g_bow ? "arc" : (g_spell ? "sort" : "autre")); } }
      if (bowAim) pitch -= g_arrowPitch;                               // reglage utilisateur : correction de la direction du tir a l arc
      if (fabsf(a[0] - pitch) > 0.5f || fabsf(a[2]) > 0.5f) { a[0] = pitch; a[2] = 0.f; SetAngles(a); }
    }
  }
  const float th = 0.45f;
  float lx = in.stick[0][0], ly = in.stick[0][1];
  // bouton A : mode selection de la barre (re-selection de la case courante, puis stick gauche gauche/droite = objet
  // precedent/suivant). Il se ferme par un nouvel appui, une gachette, ou apres 3 s sans changement d'objet.
  static bool selMode = false; static DWORD selLast = 0; static bool prevA = false;
  {
    DWORD nw = GetTickCount();
    bool click = false;   // bouton A : plus aucune fonction (ancien mode de selection de la barre, remplace par la roue)
    prevA = in.primary[1];
    if (click) { selMode = !selMode; selLast = nw; Log("Input: barre d'objets %s", selMode ? "ouverte (bouton A)" : "fermee"); }
    if (selMode && (in.trigger[0] > 0.5f || in.trigger[1] > 0.5f || nw - selLast > 3000)) { selMode = false; Log("Input: barre d'objets fermee"); }
  }
  // stick gauche : clic = course ; double clic = marche (bascule, rien a maintenir)
  if (in.thumbClick[0] && !g_prevClickL) {
    static DWORD lastClick = 0; static bool walkBefore = false; const DWORD t = GetTickCount();   // walkBefore : la course du 1er clic coupe la marche avant le 2e
    if (lastClick && t - lastClick < 400) { g_walk = !walkBefore; g_run = false; lastClick = 0; Xr_Haptic(0, 0.6f, g_walk ? 150 : 50); Log("Input: marche %s", g_walk ? "activee" : "coupee"); }
    else { walkBefore = g_walk; g_run = !g_run; lastClick = t; }
  }
  g_prevClickL = in.thumbClick[0];
  bool grip = selMode;
  if (grip) { lx = ly = 0.f; }
  {   // suivi du corps : si le stick gauche est au repos, on marche vers la tete (touches demandees par la vue)
    int rf = (int)g_roomFwd, rl = (int)g_roomLeft;
    bool idle = fabsf(in.stick[0][0]) < 0.2f && fabsf(in.stick[0][1]) < 0.2f && !grip;
    bool fresh = GetTickCount() - g_roomSet < 200;   // la vue 3D n'est plus rendue (menu, chargement) : on n'avance plus
    const bool follow = idle && fresh && (rf || rl);
    if (idle && fresh && (rf || rl)) { ly = (float)rf; lx = (float)-rl; g_run = false; g_roomLast = GetTickCount(); }
    WalkSend(g_walk && !g_run && !follow);   // le rattrapage de la tete (suivi du corps) garde sa vitesse normale
  }
  g_stickMove = fabsf(lx) > th || fabsf(ly) > th;
  { const bool ak = g_atkKey && (int)(g_atkUntil - GetTickCount()) > 0;   // direction du coup d epee : touche de deplacement correspondante, brievement
    Key(SC_W, ly > th || (ak && g_atkKey == SC_W)); Key(SC_S, ly < -th); Key(SC_D, lx > th || (ak && g_atkKey == SC_D)); Key(SC_A, lx < -th || (ak && g_atkKey == SC_A)); }
  {
    float sx = in.stick[0][0];
    DWORD now2 = GetTickCount();
    // prise gauche : "droite puis gauche" -> le jeu reselectionne la case courante. Quand la barre est en veille (aucune molette depuis
    // un moment), le premier cran ne fait qu'afficher la selection : on envoie d'abord un cran de "reveil".
    if (grip && !g_gripPrev) {
      bool idle = !g_barAwake;
      g_seqN = 0; if (idle) g_seq[g_seqN++] = -1;
      g_seq[g_seqN++] = -1; g_seq[g_seqN++] = 1;
      g_seqI = 0; g_seqNext = now2; g_gripT = now2;
      Log("Input: prise gauche -> re-selection de la case courante (%s)", idle ? "barre en veille : reveil + droite/gauche" : "barre active : droite/gauche");
    }
    if (g_seqI < g_seqN && now2 >= g_seqNext) { Wheel(g_seq[g_seqI++]); g_seqNext = now2; g_barAwake = true; }
    g_gripPrev = grip;
    if (grip) {
      if (now2 - g_gripT > 400 && g_selArmed && fabsf(sx) > 0.6f) { g_selArmed = false; selLast = now2; Wheel(sx > 0 ? -1 : 1); g_barAwake = true; Log("Input: objet %s", sx > 0 ? "suivant" : "precedent"); }
      else if (fabsf(sx) < 0.3f) g_selArmed = true;
    } else g_selArmed = true;
  }
  // course : un clic sur le stick gauche l'enclenche, elle s'arrete quand on relache la direction (ou nouveau clic)
  if (lx * lx + ly * ly < 0.2f * 0.2f) g_run = false;
  if (g_run && g_walk) { g_walk = false; Log("Input: course -> marche coupee"); }   // courir quitte le mode marche : a l arret on ne le reprend pas
  Key(SC_LSHIFT, g_run);
  // stick droit bas : s'accroupir (reste actif) ; stick droit haut : se relever s'il est accroupi, sinon saut
  bool up = in.stick[1][1] > 0.7f, down = in.stick[1][1] < -0.7f;
  {   // loupe ouverte : le stick droit haut/bas regle le grossissement, saut et accroupissement sont bloques
    const bool lensOn = g_bow && in.trigger[0] > 0.5f && in.trigger[1] > 0.5f;
    static bool lensHold = false; static DWORD lensT = 0;
    const DWORD now = GetTickCount(); const float dt = fminf((now - lensT) * 0.001f, 0.05f); lensT = now;
    const float zx = in.stick[1][0], zy = in.stick[1][1];
    if (lensOn) {
      lensHold = true;
      if (fabsf(zy) > 0.3f && fabsf(zy) > fabsf(zx)) g_lensPower = fminf(fmaxf(g_lensPower * expf(zy * dt * 0.8f), LENS_MIN), LENS_MAX);
    } else if (fabsf(zy) < 0.3f) lensHold = false;   // le stick doit revenir au centre avant de refaire sauter
    if (lensHold) up = down = false;
  }
  if (down && !g_prevDown) g_crouch = true;
  if (up && !g_prevUp) { if (g_crouch) { g_crouch = false; g_noJump = true; } else g_noJump = false; }
  g_prevUp = up; g_prevDown = down;
  Key(SC_LCTRL, g_crouch);
  Key(SC_SPACE, up && !g_noJump);
  Key(SC_F, in.secondary[1]);                       // B : coup de pied
  // Utiliser / ramasser demande une main libre : l'arme de melee occupe la droite ; l'arc, le bouclier ou la seconde dague la gauche.
  {   // poids de l'arme tenue : les mains qui la portent suivent la manette avec de l'inertie (melee seulement)
    const bool staff = g_melee && g_weaponEnt && g_staff;
    const float right = !g_melee ? 0.f : (g_dagger ? g_wDag : (staff ? g_wStaff : g_wSword));
    const float left = !g_melee ? 0.f : (g_dagger ? g_wDag : (View_ShieldHeld() ? g_wShield : 0.f));
    Xr_SetHandWeight(1, right); Xr_SetHandWeight(0, left);
  }
  const bool freeR = !g_melee && !g_spell, freeL = !g_bow && !g_dagger && !View_ShieldHeld();
  {   // aide a l'ecran : les commandes de ce qu'on tient
    int kind = WH_NONE;
    if (!g_wheelOn) kind = View_Carrying() ? WH_CARRY : g_bow ? WH_BOW : g_tk ? WH_TK : g_spell ? WH_SPELL : !g_melee ? WH_NONE : View_ShieldHeld() ? WH_SHIELD : g_dagger ? WH_DAGGER : WH_MELEE;
    Xr_SetWeaponHelp(kind, g_swingOn, g_heavyOn, g_parryOn);
    if (!g_wheelOn) Ui_SetHeldWeapon(g_bow ? 5 : !g_melee ? -1 : View_ShieldHeld() ? 3 : g_dagger ? 1 : g_staff ? 2 : 0);
  }
  Xr_SetGripState(g_tk ? 4 : (freeR && freeL ? 0 : (freeL ? 1 : (freeR ? 2 : 3))));
  { const bool gl = in.squeeze[0] > 0.6f; float a, b, c, d;
    if (gl && !g_gripLPrev) g_gripUse = View_AimTargetRect(&a, &b, &c, &d);
    g_gripLPrev = gl; }
  Key(SC_E, (freeR && in.squeeze[1] > 0.6f) || (freeL && in.squeeze[0] > 0.6f && (!g_melee || g_gripUse)));
  Key(SC_TAB, in.secondary[0]);                     // Y : journal
  // Epee (arme de melee en main droite), gestes mesures par rapport a la tete :
  //  - coup normal : geste rapide de la main droite (vitesse sur ~40 ms >= seuil) = appui bref sur l'attaque. Il faut ralentir
  //    sous 40 % du seuil avant le coup suivant (et 350 ms minimum entre deux coups) ;
  //  - attaque lourde : main levee (au niveau des yeux ou au-dessus, ou au-dessus de l'epaule en arriere de la tete) pendant 200 ms
  //    -> l'attaque est maintenue (le jeu charge), puis le geste rapide la relache (le coup lourd part). Sans geste, elle part apres 3 s ;
  //  - parade : main devant soi, lame (axe -Z de la prise de la manette) proche de l'horizontale et en travers du corps, tenue
  //    100 ms -> parade maintenue tant que la position est gardee.
  // Un coup doit aussi parcourir au moins 15 cm en ~90 ms (pas un simple sursaut du poignet).
  // Ne comptent pas : un geste vers soi (main qui revient vers la tete ou vers l'arriere), le balancement des bras d'une course
  // (mains en opposition de phase, ou main gauche aussi rapide pendant un deplacement au stick ; ignore 0,4 s apres) et les sauts
  // de suivi (> 12 m/s), un bras qu'on leve (mouvement surtout vers le haut) ou qu'on laisse retomber (vers le bas, main basse).
  bool swingDown = false, parryDown = false;
  {
    const int HN = 32; struct S { double t; float p[3], l[3]; bool lv; }; static S hist[HN]; static int hn = 0, hi = 0;
    static double runUntil = 0, lastRej = 0, lastDiag = 0;
    static bool armed = true, charging = false, parrying = false;
    static double pulseEnd = 0, lastHit = 0, raiseT = -1, chargeT = 0, guardT = -1, unguardT = -1;
    LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qc);
    const double t = (double)qc.QuadPart / (double)qf.QuadPart;
    float hp[3], hq[4]; float speed = 0.f; bool raised = false, guard = false, strike = false, headHigh = false;
    bool strikeL = false; float spL = 0.f; int dirL = 0;   // main gauche (dagues)
    const bool trigHeld = in.trigger[1] > 0.5f;
    const bool gripHeld = in.squeeze[1] > 0.6f;           // epee : la prise droite autorise les coups (prise + gachette = attaque lourde)
    static double pulseBegin = 0; static int pendDir = 0; pendDir = 0;
    if (!trigHeld) g_trigLatch = false;
    if (in.poseValid[1] && Xr_GetHead(hp, hq)) {
      float rel[3]; for (int k = 0; k < 3; ++k) rel[k] = in.pos[1][k] - hp[k];
      if (hn == 0 || t - hist[(hi + HN - 1) % HN].t >= 0.005) {   // un echantillon toutes les 5 ms au plus (32 couvrent >= 160 ms)
        S& s = hist[hi]; s.t = t; for (int k = 0; k < 3; ++k) s.p[k] = rel[k];
        s.lv = in.poseValid[0]; for (int k = 0; k < 3; ++k) s.l[k] = in.pos[0][k] - hp[k];
        hi = (hi + 1) % HN; if (hn < HN) ++hn;
      }
      const S& cur = hist[(hi + HN - 1) % HN];
      float v[3] = {}, vl[3] = {}; float speedL = 0.f; bool lOk = false;
      float disp = 0.f;                                    // distance parcourue sur ~90 ms
      for (int j = 1; j < hn; ++j) {
        const S& o = hist[(hi + HN - 1 - j) % HN]; double dt = cur.t - o.t;
        if (dt < 0.09 && j < hn - 1) continue;
        if (dt < 0.25) { float dx = cur.p[0] - o.p[0], dy = cur.p[1] - o.p[1], dz = cur.p[2] - o.p[2]; disp = sqrtf(dx * dx + dy * dy + dz * dz); }
        break;
      }
      for (int j = 1; j < hn; ++j) {                       // echantillon le plus recent d'au moins 30 ms
        const S& o = hist[(hi + HN - 1 - j) % HN]; double dt = cur.t - o.t;
        if (dt < 0.03) continue;
        if (dt < 0.15) {
          for (int k = 0; k < 3; ++k) v[k] = (cur.p[k] - o.p[k]) / (float)dt;
          speed = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
          if (cur.lv && o.lv) { lOk = true; for (int k = 0; k < 3; ++k) vl[k] = (cur.l[k] - o.l[k]) / (float)dt;
                                speedL = sqrtf(vl[0] * vl[0] + vl[1] * vl[1] + vl[2] * vl[2]); }
        }
        break;
      }
      // reperes : avant de la tete (horizontal) et axe de la lame (-Z de la prise de la manette)
      const float* h = hq; const float* q = in.gripValid[1] ? in.gripQuat[1] : in.quat[1];
      float fx = -2.f * (h[0] * h[2] + h[3] * h[1]), fz = -(1.f - 2.f * (h[0] * h[0] + h[1] * h[1]));
      float fl = sqrtf(fx * fx + fz * fz); if (fl > 1e-3f) { fx /= fl; fz /= fl; }
      float bx = -2.f * (q[0] * q[2] + q[3] * q[1]), by = -2.f * (q[1] * q[2] - q[3] * q[0]), bz = -(1.f - 2.f * (q[0] * q[0] + q[1] * q[1]));
      float bh = sqrtf(bx * bx + bz * bz);
      float ahead = rel[0] * fx + rel[2] * fz;             // distance de la main devant la tete
      raised = rel[1] > -0.08f || (ahead < 0.f && rel[1] > -0.30f);
      headHigh = rel[1] > -0.06f;                          // manette au niveau des yeux / de la tete ou plus haut
      // filtres du coup : sens (pas vers soi), course, saut de suivi
      if (speed >= g_swingSpeed) {
        float rl = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]); if (rl < 0.05f) rl = 0.05f;
        float radial = (v[0] * rel[0] + v[1] * rel[1] + v[2] * rel[2]) / rl;   // > 0 : la main s'eloigne de la tete
        float fwd = v[0] * fx + v[2] * fz;                                    // > 0 : vers l'avant
        bool stick = fabsf(in.stick[0][0]) > 0.3f || fabsf(in.stick[0][1]) > 0.3f;
        bool anti = lOk && speedL > 0.35f * speed && (v[0] * vl[0] + v[1] * vl[1] + v[2] * vl[2]) < -0.2f * speed * speedL;
        bool both = lOk && stick && speedL > 0.5f * g_swingSpeed;
        if (anti || both) runUntil = t + 0.4;
        const char* why = nullptr;
        if (speed > 12.f) why = "saut de suivi";
        else if (t < runUntil) why = "balancement de course";
        else if (radial < -0.3f * speed || fwd < -0.35f * speed) why = "vers soi";
        else if (v[1] > 0.75f * speed) why = "bras leve";
        else if (v[1] < -0.8f * speed && rel[1] < -0.35f) why = "bras qui retombe";
        else if (disp < 0.15f) why = "geste trop court";
        if (!why) {
          strike = true;
          if (g_dirKeys) {   // classement du geste (repere de la tete) : lateral -> A/D, sinon aucune touche (pas de coup d estoc dans le jeu)
            float lat = v[0] * (-fz) + v[2] * fx, fw = v[0] * fx + v[2] * fz, vt = fabsf(v[1]) * 0.8f;
            if (fabsf(lat) >= fabsf(fw) && fabsf(lat) >= vt) pendDir = lat > 0.f ? SC_D : SC_A;
          }
        }
        else if (t - lastRej > 0.3 && g_melee) { lastRej = t; Log("Input: geste ignore (%s, %.1f m/s, %.0f cm, eloignement %.1f, avant %.1f, main G %.1f)", why, speed, disp * 100.f, radial, fwd, speedL); }
      }
      spL = speedL;
      if (g_dagger && lOk && speedL >= g_swingSpeed && speedL <= 12.f && t >= runUntil) {   // coup de la dague gauche : memes filtres que la droite
        const float* lp = cur.l; float rl = sqrtf(lp[0] * lp[0] + lp[1] * lp[1] + lp[2] * lp[2]); if (rl < 0.05f) rl = 0.05f;
        const float radial = (vl[0] * lp[0] + vl[1] * lp[1] + vl[2] * lp[2]) / rl, fwd = vl[0] * fx + vl[2] * fz;
        float dispL = 0.f;
        for (int j = 1; j < hn; ++j) { const S& o = hist[(hi + HN - 1 - j) % HN]; double dt = cur.t - o.t; if (dt < 0.09 && j < hn - 1) continue;
          if (dt < 0.25 && o.lv) { float dx = cur.l[0] - o.l[0], dy = cur.l[1] - o.l[1], dz = cur.l[2] - o.l[2]; dispL = sqrtf(dx * dx + dy * dy + dz * dz); } break; }
        const bool stickL = fabsf(in.stick[0][0]) > 0.3f || fabsf(in.stick[0][1]) > 0.3f;
        strikeL = radial >= -0.3f * speedL && fwd >= -0.35f * speedL && vl[1] <= 0.75f * speedL && !(vl[1] < -0.8f * speedL && lp[1] < -0.35f) && dispL >= 0.15f && !(stickL && speed > 0.5f * g_swingSpeed);
        if (strikeL && g_dirKeys) { const float lat = vl[0] * (-fz) + vl[2] * fx, vt = fabsf(vl[1]) * 0.8f; if (fabsf(lat) >= fabsf(fwd) && fabsf(lat) >= vt) dirL = lat > 0.f ? SC_D : SC_A; }
      }
      float across = bh > 1e-3f ? fabsf((bx * fx + bz * fz) / bh) : 1.f;   // 0 = lame en travers, 1 = lame vers l'avant
      guard = ahead > 0.08f && rel[1] < 0.25f && rel[1] > -0.60f && fabsf(by) < 0.6f && across < 0.7f && speed < 1.5f;
      if (View_ShieldHeld()) {   // bouclier equipe : on pare en levant le bouclier (main gauche devant soi, a hauteur de poitrine), plus avec la lame
        guard = false;
        if (in.poseValid[0]) {
          const float lx0 = in.pos[0][0] - hp[0], ly0 = in.pos[0][1] - hp[1], lz0 = in.pos[0][2] - hp[2];
          guard = !gripHeld && lx0 * fx + lz0 * fz > 0.25f && ly0 > -g_shieldBelow && ly0 < 0.20f;   // bouclier devant soi (hauteur reglable) ; la prise droite (attaque) baisse la garde
        }
      }
      if (g_melee && !View_ShieldHeld() && !guard && ahead > 0.08f && speed < 0.8f && t - lastDiag > 1.0) {   // DIAG garde : pourquoi la parade ne prend pas
        lastDiag = t;
        Log("Input: garde ? devant %.0f cm, hauteur %.0f cm, lame verticale %.2f, lame vers l'avant %.2f, %.1f m/s (prise %s)",
            ahead * 100.f, rel[1] * 100.f, by, across, speed, in.gripValid[1] ? "oui" : "non");
      }
    } else hn = 0;
    const bool can = g_swingOn && g_melee && !g_wheelOn;
    if (!can) { armed = true; if (charging) { charging = false; } parrying = false; raiseT = guardT = unguardT = -1; }
    else {
      // parade
      if (g_parryOn && !charging) {
        if (guard) { unguardT = -1; if (guardT < 0) guardT = t; if (!parrying && t - guardT > 0.1) { parrying = true; Log("Input: parade par geste"); } }
        else { guardT = -1; if (parrying) { if (unguardT < 0) unguardT = t; if (t - unguardT > 0.15) { parrying = false; Log("Input: fin de parade"); } } }
      } else parrying = false;
      if (View_ShieldHeld() && gripHeld) { parrying = false; guardT = -1; }   // bouclier : attaquer passe avant la garde
      // attaque lourde : charge
      // la charge ne demarre que manette a hauteur de la tete (ou plus haut) ET gachette droite enfoncee
      if (g_heavyOn && !charging && !parrying) {
        if (gripHeld && trigHeld && !g_trigLatch) { charging = true; chargeT = t; armed = true; g_trigLatch = true; ++g_heavySeq; Log("Input: attaque lourde - charge (grip + gachette)"); }
      }
      if (charging) {
        bool let = !trigHeld || !gripHeld;                    // gachette ou prise relachee sans frappe : l attaque part quand meme
        if ((armed && strike) || let || t - chargeT > g_heavyTime + 2.5) {
          Log("Input: attaque lourde - frappe (%s, %.1f m/s, charge %.1f s, %s)", let ? "gachette relachee" : "geste", speed, t - chargeT, t - chargeT >= g_heavyTime ? "PRETE" : "trop tot");
          charging = false; armed = false; lastHit = t; raiseT = -1;
          pulseBegin = t; pulseEnd = t + 0.05; if (pendDir) { g_atkKey = pendDir; g_atkUntil = GetTickCount() + 160; }   // la souris reste enfoncee un instant : la touche de direction est deja tenue
        } else if (!armed && speed < g_swingSpeed * 0.4f) armed = true;
      } else if (!parrying) {
        if (armed && strike && !gripHeld && t - lastRej > 0.3 && g_melee) { lastRej = t; Log("Input: geste ignore (prise droite non enfoncee, %.1f m/s)", speed); }
        if (armed && strike && gripHeld && !trigHeld && t - lastHit > 0.35) {
          armed = false; lastHit = t; raiseT = -1;
          const double dl = pendDir ? 0.04 : 0.0; pulseBegin = t + dl; pulseEnd = t + dl + 0.09;   // le clic attend que la touche de direction soit enfoncee
          if (pendDir) { g_atkKey = pendDir; g_atkUntil = GetTickCount() + 200; }
          Log("Input: coup d'epee par geste (%.1f m/s)", speed);
        } else if (!armed && speed < g_swingSpeed * 0.4f) armed = true;
      }
    }
    if (can && g_dagger) {   // dague gauche : prise gauche + geste = meme clic d attaque
      static bool armedL = true; static double lastHitL = 0;
      if (armedL && strikeL && in.squeeze[0] > 0.6f && !charging && !parrying && t - lastHitL > 0.35 && t > pulseEnd + 0.05) {
        armedL = false; lastHitL = t;
        const double dl = in.squeeze[0] > 0.6f ? 0.08 : (dirL ? 0.04 : 0.0); pulseBegin = t + dl; pulseEnd = t + dl + 0.09;   // le temps de baisser la parade
        g_parryOffT = GetTickCount() + 450;
        if (dirL) { g_atkKey = dirL; g_atkUntil = GetTickCount() + 200; }
        Log("Input: coup de dague gauche par geste (%.1f m/s)", spL);
      } else if (!armedL && spL < g_swingSpeed * 0.4f) armedL = true;
    }
    if (charging) g_heavyAnimTick = GetTickCount();
    swingDown = (t >= pulseBegin && t < pulseEnd) || charging;
    parryDown = parrying;
    g_gestHeld = swingDown || parryDown;
    {   // vibrations de la manette droite : grondement croissant pendant la charge, coup net quand l'attaque est prete,
        // rappel leger toutes les 0,5 s tant qu'elle attend la frappe
      static double nextHap = 0; static bool wasReady = false;
      if (charging && g_heavyHap) {
        float c = (float)((t - chargeT) / g_heavyTime); bool ready = c >= 1.f;
        if (ready && !wasReady) { Xr_Haptic(1, 1.f, 120); nextHap = t + 0.5; }
        else if (!ready && t >= nextHap) { Xr_Haptic(1, 0.12f + 0.38f * c, 70); nextHap = t + 0.05; }
        else if (ready && t >= nextHap) { Xr_Haptic(1, 0.45f, 40); nextHap = t + 0.5; }
        wasReady = ready;
      } else { wasReady = false; nextHap = 0; }
    }
    if (charging) { float c = (float)((t - chargeT) / g_heavyTime); Xr_SetBladeBar(c);   // la charge s affiche sur la lame (plus de halo plein ecran)
                  }
    else Xr_SetBladeBar(-1.f);
    Bridge_SetHeavy(-1.f, 0.f);
  }
  // parade aux touches (les deux modes) : grip gauche ou gachette gauche avec une arme de melee. Le jeu joue alors son animation.
  const bool freeHandL = !g_dagger && !View_ShieldHeld();
  const bool btnParry = g_melee && !g_wheelOn && !swingDown && in.trigger[1] <= 0.5f && (int)(GetTickCount() - g_parryOffT) >= 0 &&
                        ((in.squeeze[0] > 0.6f && !(freeHandL && g_gripUse)) || in.trigger[0] > 0.5f);
  { static bool was = false; if (btnParry != was) { was = btnParry; Log("Input: parade aux touches %s", btnParry ? "levee" : "baissee"); } }
  View_SetParryAnim(btnParry);
  if (btnParry) g_gestHeld = true;
  {   // indicateur de parade (geste ou touches) : halo bleu + petite vibration au debut
    static bool wasParry = false;
    bool p = g_melee && (parryDown || btnParry);
    if (p && !wasParry && g_heavyHap) Xr_Haptic(1, 0.6f, 50);
    Bridge_SetParry(false); Xr_SetBladeParry(p); wasParry = p;
  }
  // Arc : pendant que la gachette droite tend la corde, vibrations (pas de jauge : l'animation du jeu montre la tension)
  // qui simulent la tension : grondement dans la main qui tire (droite) proportionnel a l'ecartement des mains, petits craquements,
  // un declic quand la corde est tendue a fond, puis le claquement de la corde au tir (main de l'arc surtout).
  {
    static bool drawing = false, ready = false; static double postT = -1e9; static double drawT = 0, nextHap = 0, nextCreak = 0; static float d0 = 0.f;
    LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qc);
    const double t = (double)qc.QuadPart / (double)qf.QuadPart;
    g_bowTrig = g_bow && in.trigger[1] > 0.5f;
    Bridge_SetHeavyMode(g_bow);
    const bool pull = g_bow && g_bowFx && in.trigger[1] > 0.5f && !g_wheelOn;
    float dh = 0.f;
    if (in.poseValid[0] && in.poseValid[1]) { float dx = in.pos[0][0] - in.pos[1][0], dy = in.pos[0][1] - in.pos[1][1], dz = in.pos[0][2] - in.pos[1][2]; dh = sqrtf(dx * dx + dy * dy + dz * dz); }
    // La jauge suit l'animation de l'arc du jeu (vide pendant l'encochage) ; a defaut, le temps de tension regle.
    float gameFrac = 0.f; bool fast = false; const bool game = g_bow && View_BowDraw(&gameFrac, &fast);
    static bool sawGame = false, wasFill = false;
    if (game && gameFrac > 0.f && !wasFill) Log("Input: arc - tension dans le jeu (%s)", fast ? "enchainee" : "normale");
    wasFill = game && gameFrac > 0.f;
    if (pull && !drawing) sawGame = false;
    if (pull && !drawing) { drawing = true; ready = false; drawT = t; d0 = dh; nextHap = nextCreak = t; }
    if (drawing && !pull) {
      if (g_bow && t - drawT > 0.25) { Xr_Haptic(0, 1.f, 90); Xr_Haptic(1, 0.6f, 50); Log("Input: arc - tir (tension %.1f s, %s)", t - drawT, ready ? "PLEINE" : "partielle"); }
      drawing = false; postT = drawT;   // le tir part quand meme a la fin de la charge : la jauge continue
    }
    if (drawing) {
      if (game && gameFrac > 0.f) sawGame = true;
      float prog = game && (sawGame || t - drawT < 2.5) ? gameFrac : (float)((t - drawT) / g_bowTime);
      float tens = fminf(fmaxf((dh - d0) / 0.35f, 0.f), 1.f);          // corde tiree : 35 cm d'ecartement = tension maximale
      tens = fmaxf(tens, fminf(prog, 1.f) * 0.6f);                     // sans geste de tirage, la tension suit le temps
      if (!ready && prog >= 1.f) { ready = true; Xr_Haptic(1, 1.0f, 140); Xr_Haptic(0, 1.0f, 140); nextHap = t + 0.16; }   // declic net : la corde est prete
      else if (t >= nextHap) {
        float a = 0.06f + 0.42f * tens;
        if (t >= nextCreak) { a += 0.18f; nextCreak = t + 0.18 + 0.12 * (1.f - tens); }   // craquement des fibres
        Xr_Haptic(1, fminf(a, 1.f), 45); Xr_Haptic(0, fminf(a * 0.35f, 1.f), 45); nextHap = t + 0.04;
      }
    }
  }
  // Arme de melee avec gestes actifs : la gachette droite frappe aussi (sauf avec la prise droite : attaque lourde).
  // Arc, sorts, mains nues : gachettes comme avant.
  const bool gestOnly = g_melee && g_swingOn;
  const bool bareHand = !g_bow && !g_melee && !g_spell;   // rien en main : le clic gauche ferait ressortir la derniere arme -> la gachette droite ne sert qu'a fermer l'index
  static bool tkLatch = false, prevDrop = false;   // telekinesie : gachette gauche = poser l'objet ; ensuite le grip doit etre relache
  { const bool dr = in.trigger[0] > 0.5f; if (g_tk && dr && !prevDrop && View_TkHolding()) View_TkDrop(); prevDrop = dr; }
  if (View_TkDropped()) { tkLatch = true; Xr_Haptic(1, 0.6f, 40); }
  if (in.squeeze[1] < 0.3f) tkLatch = false;
  { static bool prevThrow = false;   // lancer d'un objet tenu : le jeu joue son animation
    const bool th = !g_tk && ((!bareHand && in.trigger[1] > 0.5f) || (bareHand && in.primary[1]));
    if (th && !prevThrow && View_Carrying()) View_StartThrow();
    prevThrow = th; }
  Mouse(0, g_tk ? (!tkLatch && in.squeeze[1] > 0.6f) : (!bareHand && ((!gestOnly && in.trigger[1] > 0.5f) || swingDown || (gestOnly && in.trigger[1] > 0.5f && !g_trigLatch && !g_wheelOn && !(g_heavyOn && in.squeeze[1] > 0.6f)))) || (bareHand && in.primary[1]));   // telekinesie : au grip droit     // gachette droite (ou geste d epee) : attaque ; mains vides : bouton A = clic gauche (baliste)
  { bool tr = in.trigger[1] > 0.5f; if (tr && !g_prevTrigR) g_barAwake = false; g_prevTrigR = tr; }
  { bool tl = in.trigger[0] > 0.5f; if (tl && !g_prevTrigL) g_barAwake = false; g_prevTrigL = tl; }   // idem pour la gachette gauche   // le jeu remet la barre en veille apres l'action
  // avec un sort, le clic droit du jeu repasse a l'arme : la gachette gauche ne l'envoie pas (telekinesie : elle pose l'objet)
  // arc en main : la gachette gauche (main qui tient l'arc) sort la loupe de visee (dessinee par le pont), arc tendu
  const bool zoom = g_bow && in.trigger[0] > 0.5f && in.trigger[1] > 0.5f;   // seulement corde tendue
  if (zoom) g_zoomTick = GetTickCount();
  // La visee reste relevee apres le relachement de la corde, tant que le tir n'est pas parti (sinon la fleche partait plus bas
  // que le reticule). Elle s'annule si la loupe est refermee corde toujours tendue, ou a la fin de la visee.
  if (zoom) g_lensLift = true;
  else if (!bowAim || (in.trigger[1] > 0.5f && GetTickCount() - g_zoomTick > 200)) g_lensLift = false;

  Mouse(1, parryDown || btnParry || (!g_melee && !g_bow && !g_spell && in.trigger[0] > 0.5f));   // parade (geste ou touches) ; mains nues : gachette gauche

  // deplacement / attaque dans la direction de la tete
  bool moving = fabsf(lx) > 0.3f || fabsf(ly) > 0.3f || in.trigger[0] > 0.5f || in.trigger[1] > 0.5f;
  // le deplacement suit toujours la tete ; la main ne guide la direction que lorsqu'on vise sans pousser le stick
  const bool stickMoving = fabsf(lx) > 0.3f || fabsf(ly) > 0.3f;
  // en jeu, le corps du joueur suit toujours le regard (l'image reste inchangee) ; main de visee seulement si on vise sans pousser le stick
  (void)moving;
  View_SetFollowHead(true, aimNow ? aimHand : -1);
  Xr_SetAiming((aiming || spellAim) && g_aimRay && !Input_Zoom(), aimHand, g_bow && aimHand == 0);   // loupe : son reticule remplace la ligne

  // stick droit gauche/droite : rotation par crans de 45 deg
  float rx = in.stick[1][0];
  static DWORD lastTurnT = 0, snapPulse = 0; DWORD nwT = GetTickCount();
  float dtT = lastTurnT ? (nwT - lastTurnT) * 0.001f : 0.f; if (dtT > 0.1f) dtT = 0.1f; lastTurnT = nwT;
  float turnAct = 0.f;
  if (g_smoothTurn) {   // rotation fluide : vitesse proportionnelle a l'inclinaison du stick droit
    const float dz = 0.2f;
    if (fabsf(rx) > dz) { float s = (fabsf(rx) - dz) / (1.f - dz); Input_AddYaw((rx > 0 ? -1.f : 1.f) * s * g_turnSpeed * dtT); turnAct = s; }
  } else {
    if (g_snapArmed && fabsf(rx) > 0.75f) { g_snapArmed = false; snapPulse = nwT + 350; Input_AddYaw(rx > 0 ? -g_snapDeg : g_snapDeg); Log("Input: cran de rotation %s", rx > 0 ? "droite" : "gauche"); }
    else if (fabsf(rx) < 0.35f) g_snapArmed = true;
    if ((int)(snapPulse - nwT) > 0) turnAct = 0.8f;
  }
  { float mv = fminf(1.f, fmaxf(fabsf(lx), fabsf(ly))); if (!stickMoving) mv = 0.f; Xr_SetComfortActivity(fmaxf(mv, turnAct)); }
}
}

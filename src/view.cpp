// Jalon 3 : suivi de tete 6DoF applique a la camera du jeu via ClientModeShared::OverrideView.
//
// Analyse statique de mm\bin\client.dll (timestamp 0x456C62BB) :
//   ClientModeShared::OverrideView(CViewSetup*) = RVA 0x5ECC0 (slot 16 de la vtable ClientModeHLNormal/Shared)
//   Disposition CViewSetup deduite du desassemblage : fov @0x28, origin @0x30 (Vector), angles @0x48 (QAngle).
#include "view.h"
#include "input.h"
#include "xr.h"
#include "bridge.h"
#include "log.h"
#include "trace.h"
#include <MinHook.h>
#include <cmath>
#include <cstring>

namespace dmvr {
static const DWORD  kClientTimestamp = 0x456C62BB;
static const DWORD  kOverrideViewRva = 0x5ECC0;
static const BYTE   kPrologue[4]     = { 0x83, 0xEC, 0x40, 0xE8 };
static const size_t kOffFov = 0x28, kOffOrigin = 0x30, kOffAngles = 0x48;
static float g_upmCfg = 39.37f, g_userEyeM = 0.f, g_eyeLiftU = 0.f;
static float g_unitsPerMeter = 39.37f;   // hauteur des yeux 64 u = 1,6 m
static const float  kRad2Deg = 57.29577951f, kDeg2Rad = 0.01745329252f;

typedef void(__fastcall* PFN_OverrideView)(void*, void*, BYTE*);
static PFN_OverrideView g_orig = nullptr;
static bool g_installed = false, g_enabled = true, g_failed = false;
static unsigned g_calls = 0;
static bool g_haveNeutral = false, g_badLogged = false;
static float g_yaw0 = 0, g_p0[3] = {};
static float g_yaw0View = 0;   // g_yaw0 tel qu'utilise pour la vue de l'image en cours (coherent avec le lacet du jeu g_lastBase[4])
static bool g_f9 = false, g_f10 = false;
// -- stereo (rendu alterne gauche/droite)
static bool g_stereoCfg = true;
static float g_cfgHFovDeg = 0.f;
static int g_fovModel = 0;
static UINT g_bbW = 2560, g_bbH = 1440;
static int g_eye = 0;
static unsigned g_viewCalls = 0;
static StereoEye g_cur{};
static bool g_curStereo = false;
// Valeurs ecrites a l'appel precedent : si le moteur ne reconstruit pas la vue (menu, vue figee),
// on repart de la base d'origine au lieu de cumuler les decalages a chaque frame.
static float g_lastOut[6] = {}, g_lastBase[6] = {};
static bool g_haveLast = false;

struct M3 { float m[3][3]; };
static M3 Mul(const M3& a, const M3& b) {
  M3 r{};
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
  return r;
}
static M3 FromQuat(const float q[4]) {  // x y z w
  float x = q[0], y = q[1], z = q[2], w = q[3];
  M3 r{};
  r.m[0][0] = 1 - 2*(y*y + z*z); r.m[0][1] = 2*(x*y - z*w);     r.m[0][2] = 2*(x*z + y*w);
  r.m[1][0] = 2*(x*y + z*w);     r.m[1][1] = 1 - 2*(x*x + z*z); r.m[1][2] = 2*(y*z - x*w);
  r.m[2][0] = 2*(x*z - y*w);     r.m[2][1] = 2*(y*z + x*w);     r.m[2][2] = 1 - 2*(x*x + y*y);
  return r;
}
static M3 RotY(float a) { float c = cosf(a), s = sinf(a); return M3{{{c,0,s},{0,1,0},{-s,0,c}}}; }
static M3 Transpose(const M3& a) { M3 r; for (int i=0;i<3;++i) for (int j=0;j<3;++j) r.m[i][j]=a.m[j][i]; return r; }
// Base OpenXR (x droite, y haut, -z devant) -> Source (x devant, y gauche, z haut)
static const M3 C = {{{0,0,-1},{-1,0,0},{0,1,0}}};

// Convention Source : colonnes = devant, gauche, haut
static M3 AngleMatrix(float pitch, float yaw, float roll) {
  float sp = sinf(pitch*kDeg2Rad), cp = cosf(pitch*kDeg2Rad), sy = sinf(yaw*kDeg2Rad), cy = cosf(yaw*kDeg2Rad),
        sr = sinf(roll*kDeg2Rad),  cr = cosf(roll*kDeg2Rad);
  M3 r{};
  r.m[0][0] = cp*cy; r.m[1][0] = cp*sy; r.m[2][0] = -sp;
  r.m[0][1] = sr*sp*cy + cr*-sy; r.m[1][1] = sr*sp*sy + cr*cy; r.m[2][1] = sr*cp;
  r.m[0][2] = cr*sp*cy + -sr*-sy; r.m[1][2] = cr*sp*sy + -sr*cy; r.m[2][2] = cr*cp;
  return r;
}
static void MatrixAngles(const M3& r, float out[3]) {
  float fx = r.m[0][0], fy = r.m[1][0], fz = r.m[2][0];
  float lx = r.m[0][1], ly = r.m[1][1], lz = r.m[2][1], uz = r.m[2][2];
  float xy = sqrtf(fx*fx + fy*fy);
  if (xy > 0.001f) { out[1] = atan2f(fy, fx)*kRad2Deg; out[0] = atan2f(-fz, xy)*kRad2Deg; out[2] = atan2f(lz, uz)*kRad2Deg; }
  else             { out[1] = atan2f(-lx, ly)*kRad2Deg; out[0] = atan2f(-fz, xy)*kRad2Deg; out[2] = 0; }
}

static void CaptureNeutral(const float pos[3], const float q[4]) {
  M3 r = FromQuat(q);
  g_yaw0 = atan2f(r.m[0][2], r.m[2][2]);
  for (int i = 0; i < 3; ++i) g_p0[i] = pos[i];
  g_haveNeutral = true;
  Log("View: pose neutre capturee (yaw %.1f deg, pos %.2f %.2f %.2f m)", g_yaw0*kRad2Deg, pos[0], pos[1], pos[2]);
}

static DWORD g_lastCmdTick = 0, g_lastViewTick = 0;
static bool g_followHead = false; static int g_followHand = -1;
static void RunConsoleCmds();
static bool g_fitHmd = true;   // rendu adapte au casque (champ de vision du casque au lieu de HFov)
// Suivi du corps : quand la tete s'eloigne du personnage (deplacement reel), on fait marcher le personnage vers elle,
// et on deplace la pose neutre du meme trajet -> la camera reste fixe dans le monde pendant que le corps la rattrape.
static bool g_room = true, g_roomOn = false, g_havePrevBase = false; static float g_roomDz = 0.12f, g_prevBase[3] = {};
static int g_roomLogF = 9, g_roomLogL = 9;
// Orientation du corps tenue par le mod : elle ne change que par les actions du joueur (tete, cran de rotation).
// Si le jeu impose une autre orientation (cinematique qui "aimante" le regard), elle est ignoree pour la vue et corrigee.
static float g_bodyYaw = 0.f; static bool g_haveBody = false, g_forced = false; static int g_forcedN = 0; static DWORD g_forcedT = 0;
static float WrapDeg(float a) { while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f; return a; }
static DWORD g_roomProgT = 0; static float g_roomBlockOff = -1.f;   // corps bloque (mur, parapet) : on cesse de pousser

static void __fastcall Hook_OverrideView(void* self, void* edx, BYTE* v) {
  g_orig(self, edx, v);
  ++g_calls;
  float* f = (float*)v;
  if (g_calls <= 3) {
    Log("OverrideView appel #%u pSetup=%p", g_calls, (void*)v);
    for (int i = 0; i < 0x60; i += 16)
      Log("  +%02X: %10.3f %10.3f %10.3f %10.3f", i, f[i/4], f[i/4+1], f[i/4+2], f[i/4+3]);
  }
  if (!g_enabled) return;
  if (View_Cinematic() && View_GameUIVisible() != 1) return;   // vue du jeu intacte : le pont l'affiche sur l'ecran plat

  float* fov = (float*)(v + kOffFov); float* org = (float*)(v + kOffOrigin); float* ang = (float*)(v + kOffAngles);
  bool sane = std::isfinite(*fov) && *fov > 10.f && *fov < 170.f && std::isfinite(ang[0]) && std::isfinite(ang[1]) &&
              std::isfinite(ang[2]) && fabsf(ang[0]) <= 90.5f && fabsf(ang[2]) <= 180.5f && std::isfinite(org[0]);
  if (!sane) {
    if (!g_badLogged) { Log("View: CViewSetup incoherente (fov=%.2f angles=%.1f %.1f %.1f) -> pas de modification", *fov, ang[0], ang[1], ang[2]); g_badLogged = true; }
    return;
  }

  float pos[3], q[4], headPos[3], headQ[4];
  if (!Xr_GetHead(headPos, headQ)) return;
  ++g_viewCalls; g_curStereo = false;
  {   // commandes console : a la reprise de la vue 3D (nouveau niveau) puis toutes les 10 s
    DWORD now = GetTickCount();
    if (g_lastViewTick && now - g_lastViewTick > 1500) g_haveNeutral = false;   // reprise de la vue 3D (niveau, pause) : on recentre sur la tete
    if (now - g_lastViewTick > 1500 || now - g_lastCmdTick > 10000) { RunConsoleCmds(); g_lastCmdTick = now; }
    g_lastViewTick = now;
  }
  bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
  if (f10 && !g_f10) { g_fovModel ^= 1; Log("View: FovModel -> %d", g_fovModel); }
  g_f10 = f10;
  for (int i = 0; i < 3; ++i) pos[i] = headPos[i];
  for (int i = 0; i < 4; ++i) q[i] = headQ[i];
  float autoH = 0.f, ep[3], eq[4];
  if (g_stereoCfg && Xr_GetEyePose(g_eye, ep, eq, &autoH)) {
    float hfov = g_cfgHFovDeg > 1.f ? g_cfgHFovDeg * kDeg2Rad : fminf(autoH, 110.f * kDeg2Rad);
    float fh, fv;
    if (g_fitHmd && Xr_GetHmdFov(&fh, &fv) && fabsf((float)g_bbW / (float)g_bbH - tanf(fh) / tanf(fv)) < 0.06f)
      hfov = 2.f * fh;   // rendu adapte au casque (image deja au format du casque) : champ horizontal = celui du casque
    float hh = hfov * 0.5f;
    float hv = atanf(tanf(hh) * (float)g_bbH / (float)g_bbW);
    float setF = (g_fovModel == 0) ? hfov * kRad2Deg
                                   : 2.f * atanf(tanf(hh) / (((float)g_bbW / (float)g_bbH) * 0.75f)) * kRad2Deg;
    *fov = setF;
    *(float*)(v + kOffFov + 4) = setF;   // fovViewmodel : le bras/l'arme sont rendus avec le meme champ que le monde (sinon ils sortent du cadre)
    for (int i = 0; i < 3; ++i) pos[i] = ep[i];
    for (int i = 0; i < 4; ++i) q[i] = eq[i];
    for (int i = 0; i < 3; ++i) g_cur.pos[i] = ep[i];
    for (int i = 0; i < 4; ++i) g_cur.quat[i] = eq[i];
    g_cur.hh = hh; g_cur.hv = hv; g_curStereo = true;
  }
  if (g_haveLast && !memcmp(org, g_lastOut, 12) && !memcmp(ang, g_lastOut + 3, 12)) {   // vue non reconstruite
    memcpy(org, g_lastBase, 12); memcpy(ang, g_lastBase + 3, 12);
  }
  memcpy(g_lastBase, org, 12); memcpy(g_lastBase + 3, ang, 12);
  bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
  if (!g_haveNeutral || (f9 && !g_f9)) { CaptureNeutral(headPos, headQ); g_bodyYaw = ang[1]; g_haveBody = true; g_forcedN = 0; }   // reprise : on repart de l'orientation du jeu
  g_f9 = f9;
  {
    DWORD nw = GetTickCount();
    if (fabsf(WrapDeg(ang[1] - g_bodyYaw)) > 0.5f) {
      Input_SetYaw(g_bodyYaw);   // absolu : sans effet cumulatif si le jeu applique avec une image de retard
      if (++g_forcedN == 4 && !g_forced) { g_forced = true; Log("View: le jeu impose l'orientation (%.0f au lieu de %.0f deg) -> ignoree, vue libre", ang[1], g_bodyYaw); }
      if (g_forcedN >= 4) g_forcedT = nw;
    } else g_forcedN = 0;
    if (g_forced && nw - g_forcedT > 2000) { g_forced = false; Log("View: le jeu n'impose plus l'orientation"); }
    ang[1] = g_bodyYaw; g_lastBase[4] = g_bodyYaw;
  }

  g_yaw0View = g_yaw0;   // les mains/armes de cette image utilisent ce meme couple (lacet tete, lacet jeu)
  M3 ry = RotY(-g_yaw0);
  M3 rRel = Mul(ry, FromQuat(q));
  M3 rSrc = Mul(Mul(C, rRel), Transpose(C));

  float d[3] = { pos[0]-g_p0[0], pos[1]-g_p0[1], pos[2]-g_p0[2] };
  float rel[3], src[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*d[0] + ry.m[i][1]*d[1] + ry.m[i][2]*d[2];
  for (int i = 0; i < 3; ++i) src[i] = (C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2]) * g_unitsPerMeter;

  M3 game = AngleMatrix(0.f, ang[1], 0.f);   // seul le lacet du jeu compte : l'inclinaison verticale vient de la tete (sauvegarde regardant en l'air)
  M3 yawOnly = AngleMatrix(0, ang[1], 0);
  if (g_room && g_curStereo) {
    // decalage horizontal tete/corps mesure au centre de la tete (pas a l'oeil rendu : les deux yeux alternent a ~6 cm d'ecart)
    float hs[3];
    {
      float hd[3] = { headPos[0]-g_p0[0], headPos[1]-g_p0[1], headPos[2]-g_p0[2] }, hr[3];
      for (int i = 0; i < 3; ++i) hr[i] = ry.m[i][0]*hd[0] + ry.m[i][1]*hd[1] + ry.m[i][2]*hd[2];
      for (int i = 0; i < 3; ++i) hs[i] = (C.m[i][0]*hr[0] + C.m[i][1]*hr[1] + C.m[i][2]*hr[2]) * g_unitsPerMeter;
    }
    float off = sqrtf(hs[0]*hs[0] + hs[1]*hs[1]);   // unites, repere joueur : x devant, y gauche
    // 1) le corps a avance sous l'effet du suivi : on retire ce trajet du decalage (projete sur sa direction, sans le depasser)
    if (g_havePrevBase && Input_RoomMoveActive() && off > 0.01f) {
      float dw0 = org[0] - g_prevBase[0], dw1 = org[1] - g_prevBase[1];
      if (dw0*dw0 + dw1*dw1 < 40.f*40.f) {   // pas de teleportation / chargement
        float lf = yawOnly.m[0][0]*dw0 + yawOnly.m[1][0]*dw1, ll = yawOnly.m[0][1]*dw0 + yawOnly.m[1][1]*dw1;
        float p = (lf*hs[0] + ll*hs[1]) / off; if (p < 0.f) p = 0.f; if (p > off) p = off;
        float s0 = hs[0]/off*p, s1 = hs[1]/off*p;
        src[0] -= s0; src[1] -= s1; hs[0] -= s0; hs[1] -= s1; off -= p;
        if (p > 0.05f) g_roomProgT = GetTickCount();
        // meme trajet en espace de suivi : d = ry^T * C^T * src / upm  (C^T * (s0,s1,0) = (-s1, 0, -s0))
        float r0 = -s1 / g_unitsPerMeter, r2 = -s0 / g_unitsPerMeter;
        float dd[3]; for (int i = 0; i < 3; ++i) dd[i] = ry.m[0][i]*r0 + ry.m[2][i]*r2;
        g_p0[0] += dd[0]; g_p0[2] += dd[2];
      }
    }
    // 2) marche vers la tete (hysteresis : demarre au-dela de la marge, s'arrete pres du centre)
    float offM = off / g_unitsPerMeter;
    if (!g_roomOn && offM > g_roomDz) g_roomOn = true;
    else if (g_roomOn && offM < g_roomDz * 0.3f) g_roomOn = false;
    {   // blocage : plus d'avancee depuis 0,5 s alors qu'on pousse -> arret, jusqu'a ce que la tete revienne ou s'eloigne encore
      DWORD nw = GetTickCount();
      if (!g_roomOn) g_roomProgT = nw;
      else if (g_roomBlockOff < 0.f && nw - g_roomProgT > 500) { g_roomBlockOff = offM; Log("View: suivi du corps -> bloque (obstacle), ecart %.0f cm", offM * 100.f); }
      if (g_roomBlockOff >= 0.f) {
        if (offM < g_roomDz * 0.5f || offM > g_roomBlockOff + g_roomDz) { g_roomBlockOff = -1.f; g_roomProgT = nw; }
        else g_roomOn = false;
      }
    }
    int fw = 0, lf = 0;
    if (g_roomOn && off > 0.01f) { float cf = hs[0]/off, cl = hs[1]/off; fw = cf > 0.38f ? 1 : (cf < -0.38f ? -1 : 0); lf = cl > 0.38f ? 1 : (cl < -0.38f ? -1 : 0); }
    Input_SetRoomMove(fw, lf);
    if (fw != g_roomLogF || lf != g_roomLogL) {
      if (fw || lf) Log("View: suivi du corps -> marche (avant %d, gauche %d), ecart %.0f cm", fw, lf, offM * 100.f);
      else if (g_roomLogF != 9) Log("View: suivi du corps -> arret (ecart %.0f cm)", offM * 100.f);
      g_roomLogF = fw; g_roomLogL = lf;
    }
  }
  g_prevBase[0] = org[0]; g_prevBase[1] = org[1]; g_prevBase[2] = org[2]; g_havePrevBase = true;
  for (int i = 0; i < 3; ++i) org[i] += yawOnly.m[i][0]*src[0] + yawOnly.m[i][1]*src[1] + yawOnly.m[i][2]*src[2];
  org[2] += g_eyeLiftU;   // taille du joueur
  MatrixAngles(Mul(game, rSrc), ang);
  memcpy(g_lastOut, org, 12); memcpy(g_lastOut + 3, ang, 12);
  g_haveLast = true;
  // Deplacement dans la direction de la tete : on reporte le lacet de la tete (par rapport a la pose neutre) dans les angles du joueur,
  // et on retire le meme angle de la pose neutre -> l'image ne bouge pas, mais la marche/l'attaque suivent maintenant le regard.
  if (g_followHead && g_stereoCfg && g_curStereo) {
    const float* fq = headQ; VrInput vi; float handQ[4];
    if (g_followHand >= 0 && Xr_GetInput(&vi) && vi.poseValid[g_followHand]) {   // visee : main (arc : axe main droite -> main gauche)
      for (int i = 0; i < 4; ++i) handQ[i] = vi.quat[g_followHand][i]; fq = handQ;
      float bo[3], bd[3], bq[4]; if (g_followHand == 0 && Xr_BowAim(bo, bd, bq)) { for (int i = 0; i < 4; ++i) handQ[i] = bq[i]; }
    }
    M3 hr = FromQuat(fq);
    float th = atan2f(hr.m[0][2], hr.m[2][2]) - g_yaw0;
    th = atan2f(sinf(th), cosf(th));
    if (fabsf(th) > 0.03f) { g_bodyYaw = WrapDeg(g_bodyYaw + th * kRad2Deg); Input_SetYaw(g_bodyYaw); g_yaw0 += th; }
  }
}

// ---- CEngineVGui::Paint(mode) : debut du dessin 2D (HUD en jeu = mode 2, menus = mode 1) ----
// engine.dll (timestamp 0x456C6273) : CEngineVGui::Paint = RVA 0x1A6410 (slot 15 de la vtable), thiscall, 1 argument.
static const DWORD kEngineTimestamp = 0x456C6273, kPaintRva = 0x1A6410;
static const BYTE  kPaintPrologue[3] = { 0x6A, 0xFF, 0x68 };
typedef void(__fastcall* PFN_Paint)(void*, void*, int);
static PFN_Paint g_origPaint = nullptr;
static bool g_paintHooked = false, g_paintFailed = false;
static unsigned g_splits = 0, g_splitFails = 0;

// ---- DIAG : arbre des panneaux VGUI (IPanel VGUI_Panel009, vtable verifiee dans vgui2.dll : 0 destructeur,
//      14 SetVisible, 15 IsVisible, 17 GetChildCount, 18 GetChild, 37 GetName, 38 GetClassName, 10 GetAbsPos, 5 GetSize ;
//      IEngineVGui001 : 1 GetPanel, 22 IsGameUIVisible) ----
typedef unsigned VPANEL;
static void* g_ipanel = nullptr; static void* g_evgui = nullptr;
template <class R, class... A> static R VCall(void* o, int i, A... a) {
  typedef R(__thiscall* F)(void*, A...); return ((F)(*(void***)o)[i])(o, a...);
}
static bool IsTextPtr(const char* s) {
  if (!s || IsBadReadPtr(s, 1)) return false;
  for (int i = 0; i < 64; ++i) { if (IsBadReadPtr(s + i, 1)) return false; char c = s[i]; if (!c) return i > 0; if (c < 32 || c > 126) return false; }
  return true;
}
// Panneaux du HUD du jeu masques en VR : le reticule (HudCrosshair) et l'icone d'action (HudActionIcon) encadrent
// l'objet vise a plat sur l'ecran, ce qui flotte devant les yeux et ne colle pas a l'objet en stereo.
static bool g_hideAim = true;
static DWORD g_actionTick = 0; static bool g_actionLogged = false;
void View_SetHideAim(bool on) { g_hideAim = on; }
bool View_AimTarget() { return g_actionTick && GetTickCount() - g_actionTick < 200; }
// CHudActionIcon::Paint s'arrete des que la cible est un PNJ (IsNPC, fonction 139) : aucun cadre a capter. On lit la meme cible que lui
// dans client.dll (joueur local puis handle en +0x24E0), apres verification du code des deux fonctions appelees.
int View_UseTarget(wchar_t* name, int n) {
  static int ok = -1; static const unsigned char *fLocal = nullptr, *fUse = nullptr;
  name[0] = 0;
  __try {
    if (ok < 0) {
      HMODULE c = GetModuleHandleW(L"client.dll"); if (!c) return 0;
      fLocal = (const unsigned char*)c + 0x1EEC90; fUse = (const unsigned char*)c + 0x2270F0;
      const unsigned char* fA = (const unsigned char*)c + 0xBA40; const unsigned char* fW = (const unsigned char*)c + 0x1F9EA0;   // nom interne / nom affiche
      static const unsigned char kA[7] = { 0x8D, 0x81, 0x78, 0x0F, 0, 0, 0xC3 }, kW[7] = { 0x8D, 0x81, 0x98, 0x0F, 0, 0, 0xC3 };
      ok = fLocal[0] == 0xA1 && fLocal[5] == 0xC3 && fUse[0] == 0x81 && fUse[1] == 0xC1 && fUse[2] == 0xE0 && fUse[3] == 0x24 && fUse[6] == 0xE9 && !memcmp(fA, kA, 7) && !memcmp(fW, kW, 7);
      Log("View: cible utilisable %s", ok ? "lue dans client.dll" : "indisponible (code inattendu)");
    }
    if (!ok) return 0;
    void* pl = ((void*(__cdecl*)())fLocal)(); if (!pl) return 0;
    void* t = ((void*(__fastcall*)(void*, void*))fUse)(pl, nullptr); if (!t) return 0;
    void** vt = *(void***)t;
    const bool npc = ((bool(__fastcall*)(void*, void*))vt[139])(t, nullptr);
    const char* a = (const char*)t + 0xF78;
    if (a[0] && strncmp(a, "Unnamed Item", 12)) {
      const wchar_t* w = (const wchar_t*)((const char*)t + 0xF98);
      int i = 0; for (; i < n - 1 && w[i] >= 32; ++i) name[i] = w[i]; name[i] = 0;
    } else if (!npc && ((bool(__fastcall*)(void*, void*))vt[138])(t, nullptr)) wcsncpy_s(name, n, L"Corps", _TRUNCATE);
    { static void* seen = nullptr; static int ns = 0; if (t != seen && ns < 60) { seen = t; ++ns; Log("View: cible %p %s \"%.31s\" nom affiche %d car.", t, npc ? "PNJ" : "objet", a[0] >= 32 ? a : "", (int)wcslen(name)); } }
    return npc ? 2 : 1;
  } __except (EXCEPTION_EXECUTE_HANDLER) { name[0] = 0; return 0; }
}
bool View_AddBodyYaw(float deg) { if (!g_haveBody) return false; g_bodyYaw = WrapDeg(g_bodyYaw + deg); Input_SetYaw(g_bodyYaw); return true; }
void View_SetBodyYaw(float deg) { g_bodyYaw = WrapDeg(deg); }
void View_SetRoomScale(bool on, float dz) { static int prevOn = -1; static float prevDz = -1.f; if ((int)on == prevOn && dz == prevDz) return; prevOn = on; prevDz = dz;
  g_room = on; if (dz > 0.02f) g_roomDz = dz; if (!on) { g_roomOn = false; Input_SetRoomMove(0, 0); } Log("View: suivi du corps %s (marge %.0f cm)", on ? "actif" : "inactif", g_roomDz * 100.f); }
static const char* kAimPanels[] = { "HudCrosshair", "HudActionIcon" };
static VPANEL g_aimPanel[2] = {}; static bool g_aimSeen[2] = {};
static VPANEL g_sheetPanel = 0;
static void FindPanels(VPANEL p, int depth) {
  if (depth > 4) return;
  const char* nm = VCall<const char*>(g_ipanel, 37, p);
  if (IsTextPtr(nm)) for (int k = 0; k < 2; ++k) if (!strcmp(nm, kAimPanels[k])) g_aimPanel[k] = p;
  if (IsTextPtr(nm) && !strcmp(nm, "HudCharacterSheet")) g_sheetPanel = p;
  int kids = VCall<int>(g_ipanel, 17, p);
  for (int i = 0; i < kids && i < 200; ++i) FindPanels(VCall<VPANEL>(g_ipanel, 18, p, i), depth + 1);
}
// DIAG : decrit un panneau et ses enfants (nom, classe, visible, position absolue, taille) ; ne journalise que les changements.
static void DumpPanel(VPANEL p, int depth, const char* tag) {
  if (depth > 3) return;
  const char* nm = VCall<const char*>(g_ipanel, 37, p); const char* cl = VCall<const char*>(g_ipanel, 38, p);
  int x = 0, y = 0, w = 0, h = 0; VCall<void>(g_ipanel, 10, p, &x, &y); VCall<void>(g_ipanel, 5, p, &w, &h);
  bool vis = VCall<bool>(g_ipanel, 15, p);
  static char last[64][96]; static int cnt = 0; static int logs = 0;
  char cur[96]; sprintf_s(cur, "%d %s %s v%d %d,%d %dx%d", depth, IsTextPtr(nm) ? nm : "?", IsTextPtr(cl) ? cl : "?", vis, x, y, w, h);
  char key[96]; sprintf_s(key, "%08X", p);
  int slot = -1; for (int i = 0; i < cnt; ++i) if (!strncmp(last[i], key, 8)) { slot = i; break; }
  if (slot < 0 && cnt < 64) { slot = cnt++; strncpy_s(last[slot], key, 8); last[slot][8] = 0; }
  if (slot >= 0) { char full[96]; sprintf_s(full, "%s|%s", key, cur);
    if (strcmp(last[slot], full) && logs < 400) { strcpy_s(last[slot], full); ++logs; Log("DIAG %s %s", tag, cur); } }
  int kids = VCall<int>(g_ipanel, 17, p);
  for (int i = 0; i < kids && i < 16; ++i) DumpPanel(VCall<VPANEL>(g_ipanel, 18, p, i), depth + 1, tag);
}
// ---- Crochets sur le dessin VGUI : on voit ce que dessine HudActionIcon (cadre de l'objet vise) sans l'afficher ----
// Table de fonctions de l'objet reel derriere VGUI_Surface028 (vguimatsurface.dll, verifiee par desassemblage) :
// 8 PushMakeCurrent(panneau, bool) ret 8 ; 9 PopMakeCurrent(panneau) ret 4 ; 12 DrawFilledRect, 15 DrawOutlinedRect, 16 DrawLine,
// 35 DrawTexturedRect (4 entiers, ret 0x10).
typedef void(__fastcall* PFN_Draw4)(void*, void*, int, int, int, int);
typedef void(__fastcall* PFN_Push)(void*, void*, unsigned, int);
typedef void(__fastcall* PFN_Pop)(void*, void*, unsigned);
static PFN_Draw4 g_oFill, g_oOutl, g_oLine, g_oTex; static PFN_Push g_oPush; static PFN_Pop g_oPop;
static bool g_surfHooked = false;
static unsigned g_pstack[24]; static int g_psp = 0; static int g_hudW = 1024, g_hudH = 720;
struct AimRect { int n; int x0, y0, x1, y1; };
static AimRect g_frameRect = {}, g_lastRect = {}; static DWORD g_lastRectTick = 0;
static int InAimPanel() { for (int i = 0; i < g_psp; ++i) for (int k = 0; k < 2; ++k) if (g_aimPanel[k] && g_pstack[i] == g_aimPanel[k]) return k + 1; return 0; }
static void NoteRect(int a, int b, int c, int d) {
  int x0 = a < c ? a : c, x1 = a < c ? c : a, y0 = b < d ? b : d, y1 = b < d ? d : b;
  if (x1 - x0 >= 1000 && y1 - y0 >= 700) return;   // fond plein ecran eventuel
  AimRect& r = g_frameRect;
  if (!r.n) { r.x0 = x0; r.y0 = y0; r.x1 = x1; r.y1 = y1; }
  else { if (x0 < r.x0) r.x0 = x0; if (y0 < r.y0) r.y0 = y0; if (x1 > r.x1) r.x1 = x1; if (y1 > r.y1) r.y1 = y1; }
  ++r.n;
}
// Fiche du personnage : les rectangles pleins qu'elle dessine sont les fonds de ses infobulles, repris en fenetres opaques.
struct SheetFill { int r[4]; DWORD t; };
static SheetFill g_fills[8] = {};
static void NoteSheetFill(int a, int b, int c, int d) {
  bool in = false; for (int i = 0; i < g_psp; ++i) if (g_sheetPanel && g_pstack[i] == g_sheetPanel) in = true;
  if (!in) return;
  const int r[4] = { a < c ? a : c, b < d ? b : d, a < c ? c : a, b < d ? d : b };
  static int seen[60][4]; static int ns = 0; int k = 0;
  for (; k < ns; ++k) if (!memcmp(seen[k], r, sizeof r)) break;
  if (k == ns && ns < 60) { memcpy(seen[ns++], r, sizeof r); Log("DIAG fiche : fond %d,%d - %d,%d", r[0], r[1], r[2], r[3]); }
  const int w = r[2] - r[0], h = r[3] - r[1];
  if (w < 90 || h < 14 || w > 1200 || h > 1400) return;   // petits traits et voile plein ecran ecartes
  const DWORD now = GetTickCount(); int slot = 0;
  for (int i = 0; i < 8; ++i) { if (!memcmp(g_fills[i].r, r, sizeof r)) { slot = i; break; } if (g_fills[i].t < g_fills[slot].t) slot = i; }
  memcpy(g_fills[slot].r, r, sizeof r); g_fills[slot].t = now;
}
// Messages du jeu ("Objectif ajoute", conseils) : le fond que dessine HudHintDisplay*, repris dans le casque meme quand le HUD est masque.
static SheetFill g_hints[2] = {};
// Cinematiques du jeu : reconnues a leurs bandes noires (HudCinematicBars), rendues a plat sur un ecran (une seule vue au lieu de deux).
static DWORD g_cineTick = 0; static bool g_cineFlat = true;
void View_SetCineFlat(bool on) { g_cineFlat = on; }
bool View_Cinematic() { return g_cineFlat && g_cineTick && GetTickCount() - g_cineTick < 500; }
static void NoteCineBars(int a, int b, int c, int d) {
  if (abs(d - b) < 8 || abs(c - a) < 600) return;   // bandes repliees ou autre dessin
  const unsigned top = g_psp > 0 ? g_pstack[g_psp - 1] : 0;
  if (!top || !g_ipanel) return;
  const char* nm = VCall<const char*>(g_ipanel, 37, top);
  if (!IsTextPtr(nm) || strcmp(nm, "HudCinematicBars")) return;
  if (!View_Cinematic() && g_cineFlat) Log("View: cinematique -> ecran plat");
  g_cineTick = GetTickCount();
}
static void NoteHintFill(int a, int b, int c, int d) {
  const unsigned top = g_psp > 0 ? g_pstack[g_psp - 1] : 0;
  if (!top || !g_ipanel) return;
  const char* nm = VCall<const char*>(g_ipanel, 37, top);
  if (!IsTextPtr(nm) || strncmp(nm, "HudHintDisplay", 14)) return;
  int x = 0, y = 0; VCall<void>(g_ipanel, 10, top, &x, &y);   // IPanel::GetAbsPos : les dessins sont relatifs au panneau
  const int r[4] = { x + (a < c ? a : c), y + (b < d ? b : d), x + (a < c ? c : a), y + (b < d ? d : b) };
  if (r[2] - r[0] < 90 || r[3] - r[1] < 14 || r[2] - r[0] > 2000 || r[3] - r[1] > 600) return;
  SheetFill& f = g_hints[nm[14] ? 1 : 0];
  static int logs = 0; if (logs < 12 && memcmp(f.r, r, sizeof r)) { ++logs; Log("VGUI: message du jeu %s en %d,%d - %d,%d", nm, r[0], r[1], r[2], r[3]); }
  memcpy(f.r, r, sizeof r); f.t = GetTickCount();
}
int View_HintRects(int (*out)[4], int max) {
  const DWORD now = GetTickCount(); int n = 0;
  for (int i = 0; i < 2 && n < max; ++i) if (g_hints[i].t && now - g_hints[i].t < 150) memcpy(out[n++], g_hints[i].r, sizeof g_hints[i].r);
  return n;
}
int View_SheetFills(int (*out)[4], int max) {
  const DWORD now = GetTickCount(); int n = View_HintRects(out, max);
  for (int i = 0; i < 8 && n < max; ++i) if (g_fills[i].t && now - g_fills[i].t < 150) memcpy(out[n++], g_fills[i].r, sizeof g_fills[i].r);
  return n;
}
static void DiagDraw(int K, int a, int b, int c, int d) {   // DIAG : premiers couples (panneau courant, fonction) vus
  static unsigned seen[40][2]; static int ns = 0;
  unsigned top = g_psp > 0 ? g_pstack[g_psp - 1] : 0;
  for (int i = 0; i < ns; ++i) if (seen[i][0] == top && seen[i][1] == (unsigned)K) return;
  if (ns >= 40) return;
  seen[ns][0] = top; seen[ns][1] = K; ++ns;
  const char* nm = top && g_ipanel ? VCall<const char*>(g_ipanel, 37, top) : nullptr;
  Log("DIAG dessin f%d panneau %08X '%s' profondeur %d (%d,%d,%d,%d)", K, top, IsTextPtr(nm) ? nm : "?", g_psp, a, b, c, d);
}
// Voiles plein ecran du jeu (adrenaline, sous l'eau, mort proche) : poses sur le plan du HUD ils formaient un grand rectangle
// autour de l'inventaire. En jeu, on ne les dessine pas.
static bool ScreenVeil(int a, int b, int c, int d) {
  if (!g_bbW || abs(c - a) < (int)g_bbW * 9 / 10 || abs(d - b) < (int)g_bbH * 9 / 10) return false;
  if (!View_InWorld() || View_GameUIVisible() != 0) return false;   // menus et cinematiques : rien de change
  static bool logged = false; if (!logged) { logged = true; Log("View: voile plein ecran ecarte (%d,%d - %d,%d)", a, b, c, d); }
  return true;
}
template <int K> static void __fastcall Hook_Draw4(void* self, void* edx, int a, int b, int c, int d) {
  DiagDraw(K, a, b, c, d);
  if (K == 3 && ScreenVeil(a, b, c, d)) return;
  if (K == 0) { NoteSheetFill(a, b, c, d); NoteHintFill(a, b, c, d); NoteCineBars(a, b, c, d); }
  int in = InAimPanel();
  if (in == 2) NoteRect(a, b, c, d);
  if (in && g_hideAim) return;   // reticule et cadre : plus dessines (remplaces par le libelle VR)
  (K == 0 ? g_oFill : K == 1 ? g_oOutl : K == 2 ? g_oLine : g_oTex)(self, edx, a, b, c, d);
}
typedef void(__fastcall* PFN_Draw8)(void*, void*, int, int, int, int, int, int, int, int);
static PFN_Draw8 g_oSub;
static void __fastcall Hook_Sub(void* self, void* edx, int a, int b, int c, int d, int e, int f, int g, int h) {   // DrawTexturedSubRect : le cadre d'objet
  int in = InAimPanel();
  if (in == 2) NoteRect(a, b, c, d);
  if (in && g_hideAim) return;
  g_oSub(self, edx, a, b, c, d, e, f, g, h);
}
static void __fastcall Hook_Push(void* self, void* edx, unsigned p, int b) {
  if (g_psp < 24) g_pstack[g_psp++] = p;
  for (int k = 0; k < 2; ++k) if (g_aimPanel[k] && p == g_aimPanel[k]) { static bool sk[2]; if (!sk[k]) { sk[k] = true; Log("DIAG PushMakeCurrent %s", kAimPanels[k]); } }
  g_oPush(self, edx, p, b);
}
// DIAG : enregistreur sur toutes les fonctions de la table (stub machine : preserve registres et pile, puis saute a l'originale)
static void* g_origSlots[160]; static bool g_slotSeen[160];
static void __cdecl LogSlot(int k) {
  int in = InAimPanel(); if (!in || g_slotSeen[k]) return;
  g_slotSeen[k] = true; Log("DIAG fonction %d appelee dans %s", k, kAimPanels[in - 1]);
}
static void InstallSlotLoggers(void** vt) {
  BYTE* mem = (BYTE*)VirtualAlloc(nullptr, 4096 * 2, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); if (!mem) return;
  DWORD old; if (!VirtualProtect(&vt[0], 140 * sizeof(void*), PAGE_READWRITE, &old)) return;
  BYTE* p = mem;
  for (int k = 4; k < 133; ++k) {
    if (k == 8 || k == 9 || k == 12 || k == 15 || k == 16 || k == 35 || k == 100) continue;
    g_origSlots[k] = vt[k]; BYTE* st = p;
    *p++ = 0x9C; *p++ = 0x60; *p++ = 0x68; *(int*)p = k; p += 4;
    *p++ = 0xE8; *(int*)p = (int)((BYTE*)LogSlot - (p + 4)); p += 4;
    *p++ = 0x83; *p++ = 0xC4; *p++ = 0x04; *p++ = 0x61; *p++ = 0x9D;
    *p++ = 0xFF; *p++ = 0x25; *(void***)p = &g_origSlots[k]; p += 4;
    vt[k] = st;
  }
  g_oSub = (PFN_Draw8)vt[100]; vt[100] = (void*)Hook_Sub;
  VirtualProtect(&vt[0], 140 * sizeof(void*), old, &old);
}
static void __fastcall Hook_Pop(void* self, void* edx, unsigned p) { if (g_psp > 0) --g_psp; g_oPop(self, edx, p); }
// fin d'image du HUD : le rectangle accumule devient le dernier connu
static void AimRectFrameEnd() {
  static int lastN = -1; static unsigned logs = 0;
  if (g_frameRect.n) { g_lastRect = g_frameRect; g_lastRectTick = GetTickCount(); }
  if ((g_frameRect.n > 0) != (lastN > 0) && logs < 40) { ++logs; Log("DIAG cadre d'objet : %d dessins, rect %d,%d - %d,%d", g_frameRect.n, g_frameRect.x0, g_frameRect.y0, g_frameRect.x1, g_frameRect.y1); }
  else if (g_frameRect.n && logs < 40 && GetTickCount() % 8 == 0) { ++logs; Log("DIAG cadre d'objet : %d dessins, rect %d,%d - %d,%d", g_frameRect.n, g_frameRect.x0, g_frameRect.y0, g_frameRect.x1, g_frameRect.y1); }
  lastN = g_frameRect.n; g_frameRect = AimRect{}; g_psp = 0;
}
bool View_AimTargetRect(float* cx, float* cy, float* w, float* h) {   // rectangle (0..1 de l'ecran 1024x720) du dernier cadre d'objet dessine
  if (!g_surfHooked || GetTickCount() - g_lastRectTick > 150 || !g_lastRect.n) return false;
  // toutes les valeurs en hauteurs d'ecran (la largeur de la vue 3D n'est pas celle du panneau)
  *cx = 0.5f * (g_lastRect.x0 + g_lastRect.x1) / g_hudH; *cy = 0.5f * (g_lastRect.y0 + g_lastRect.y1) / g_hudH;
  *w = (float)(g_lastRect.x1 - g_lastRect.x0) / g_hudH; *h = (float)(g_lastRect.y1 - g_lastRect.y0) / g_hudH; return true;
}
static void InstallSurfaceHooks() {
  HMODULE sm = GetModuleHandleW(L"vguimatsurface.dll");
  auto cs = sm ? (void*(__cdecl*)(const char*, int*))GetProcAddress(sm, "CreateInterface") : nullptr;
  void* s = cs ? cs("VGUI_Surface028", nullptr) : nullptr;
  if (!s) { Log("VGUI: ISurface028 absente, cadre d'objet non capte"); return; }
  void* in = *(void**)((char*)s + 8); void** vt = in ? *(void***)in : nullptr;
  // verification : memes octets de prologue que ceux releves par desassemblage (les 4 dessins commencent par cmp byte [esi+0x23],0 apres mov esi,ecx)
  HMODULE im = nullptr;
  if (!vt || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)vt[12], &im) || im != sm) { Log("VGUI: table de dessin inattendue, crochets non poses"); return; }
  const unsigned rva[] = { 0x161B0, 0x13330, 0x15680, 0x167F0, 0x19110, 0x17E80 };   // 12, 15, 16, 35, 8, 9
  const int slot[] = { 12, 15, 16, 35, 8, 9 };
  for (int i = 0; i < 6; ++i) if ((unsigned)((char*)vt[slot[i]] - (char*)sm) != rva[i]) { Log("VGUI: fonction %d a une adresse inattendue (%X), crochets non poses", slot[i], (unsigned)((char*)vt[slot[i]] - (char*)sm)); return; }
  DWORD old;
  if (!VirtualProtect(&vt[8], 29 * sizeof(void*), PAGE_READWRITE, &old)) return;
  g_oPush = (PFN_Push)vt[8]; g_oPop = (PFN_Pop)vt[9]; g_oFill = (PFN_Draw4)vt[12]; g_oOutl = (PFN_Draw4)vt[15]; g_oLine = (PFN_Draw4)vt[16]; g_oTex = (PFN_Draw4)vt[35 - 0];
  vt[8] = (void*)Hook_Push; vt[9] = (void*)Hook_Pop; vt[12] = (void*)Hook_Draw4<0>; vt[15] = (void*)Hook_Draw4<1>; vt[16] = (void*)Hook_Draw4<2>;
  VirtualProtect(&vt[8], 29 * sizeof(void*), old, &old);
  if (VirtualProtect(&vt[35], sizeof(void*), PAGE_READWRITE, &old)) { vt[35] = (void*)Hook_Draw4<3>; VirtualProtect(&vt[35], sizeof(void*), old, &old); }
  InstallSlotLoggers(vt);
  g_surfHooked = true; Log("VGUI: crochets de dessin poses (cadre d'objet capte, reticule non dessine)");
}
static void HideAimPanels() {
  static bool init = false, broken = false; static DWORD nextScan = 0;
  if (broken) return;
  if (!init) {
    init = true;
    HMODULE v = GetModuleHandleW(L"vgui2.dll"), e = GetModuleHandleW(L"engine.dll");
    auto cv = v ? (void*(__cdecl*)(const char*, int*))GetProcAddress(v, "CreateInterface") : nullptr;
    auto ce = e ? (void*(__cdecl*)(const char*, int*))GetProcAddress(e, "CreateInterface") : nullptr;
    g_ipanel = cv ? cv("VGUI_Panel009", nullptr) : nullptr; g_evgui = ce ? ce("VEngineVGui001", nullptr) : nullptr;
    InstallSurfaceHooks();
    if (!g_ipanel || !g_evgui) { broken = true; Log("VGUI: interfaces absentes, reticule du jeu non masque"); return; }
  }
  __try {
    DWORD now = GetTickCount();
    if ((int)(now - nextScan) >= 0) {   // les panneaux peuvent etre recrees (changement de niveau) : nouvelle recherche toutes les 3 s
      nextScan = now + 3000;
      VPANEL root = VCall<VPANEL>(g_evgui, 1, 0);
      VPANEL old[2] = { g_aimPanel[0], g_aimPanel[1] }; g_aimPanel[0] = g_aimPanel[1] = 0;
      if (root) FindPanels(root, 0);
      if (g_aimPanel[0]) { int w = 0, h = 0; VCall<void>(g_ipanel, 5, g_aimPanel[0], &w, &h); if (w > 200 && h > 200 && (w != g_hudW || h != g_hudH)) { g_hudW = w; g_hudH = h; Log("VGUI: espace du HUD %dx%d", w, h); } }
      for (int k = 0; k < 2; ++k) if (g_aimPanel[k] && g_aimPanel[k] != old[k]) Log("VGUI: %s trouve (%08X)", kAimPanels[k], g_aimPanel[k]);
    }
    if (!g_hideAim || g_surfHooked) return;   // crochets de dessin poses : les panneaux restent visibles mais ne dessinent rien
    for (int k = 0; k < 2; ++k) {
      VPANEL p = g_aimPanel[k]; if (!p) continue;
      if (VCall<bool>(g_ipanel, 15, p)) {
        // NB : HudActionIcon est un panneau plein ecran (1024x720, sans enfants) que le jeu remet visible a chaque image
        // et qui dessine lui-meme le cadre : sa visibilite ne dit rien sur l'objet vise (g_actionTick reste donc inutilise).
        if (!g_aimSeen[k]) { g_aimSeen[k] = true; Log("VGUI: %s voulait s'afficher -> masque", kAimPanels[k]); }
        VCall<void>(g_ipanel, 14, p, false);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) { broken = true; Log("VGUI: exception, masquage du reticule desactive"); }
}
// IEngineVGui::IsGameUIVisible : fonction 22 dans l'engine.dll de Dark Messiah (la 2 du SDK public est ici une autre
// fonction, avec un argument : l'appeler decalait la pile et corrompait les registres d'Input_Tick -> plantage).
// On verifie le debut du code avant d'appeler : cmp dword ptr [ecx+N],0 ; jne ; xor al,al ; ret
int View_GameUIVisible() {
  static int ok = -1;
  __try {
    if (!g_evgui) {
      HMODULE e = GetModuleHandleW(L"engine.dll");
      auto ce = e ? (void*(__cdecl*)(const char*, int*))GetProcAddress(e, "CreateInterface") : nullptr;
      g_evgui = ce ? ce("VEngineVGui001", nullptr) : nullptr;
      if (!g_evgui) return -1;
    }
    if (ok < 0) {
      const unsigned char* f = (const unsigned char*)(*(void***)g_evgui)[22];
      ok = f[0] == 0x83 && f[1] == 0x79 && f[3] == 0x00 && f[4] == 0x75 && f[6] == 0x32 && f[7] == 0xC0 && f[8] == 0xC3;
      Log("VGUI: IsGameUIVisible %s", ok ? "reconnue" : "non reconnue (masquage en cinematique desactive)");
    }
    return ok ? (VCall<bool>(g_evgui, 22) ? 1 : 0) : -1;
  } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

static void __fastcall Hook_Paint(void* self, void* edx, int mode) {
  if (mode & 2) { AimRectFrameEnd(); HideAimPanels(); }
  if (g_enabled && g_curStereo && g_viewCalls > 0 && (mode & 3)) {
    if (Bridge_SplitScene()) { if (++g_splits == 1) Log("View: separation scene/HUD active (Paint mode=%d)", mode); }
    else if (++g_splitFails == 1) Log("View: separation scene/HUD impossible (backbuffer n'est pas la cible courante ?)");
  }
  g_origPaint(self, edx, mode);
}

static void InstallPaintHook() {
  if (g_paintHooked || g_paintFailed) return;
  HMODULE m = GetModuleHandleW(L"engine.dll");
  if (!m) return;
  BYTE* base = (BYTE*)m;
  auto* nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  BYTE* target = base + kPaintRva;
  if (nt->FileHeader.TimeDateStamp != kEngineTimestamp || memcmp(target, kPaintPrologue, 3) != 0) {
    Log("View: engine.dll inattendu (timestamp 0x%08lX) -> HUD non separe", (unsigned long)nt->FileHeader.TimeDateStamp);
    g_paintFailed = true; return;
  }
  MH_STATUS s = MH_CreateHook(target, (void*)&Hook_Paint, (void**)&g_origPaint);
  if (s == MH_OK) s = MH_EnableHook(target);
  if (s != MH_OK) { Log("View: hook CEngineVGui::Paint ECHEC: %s", MH_StatusToString(s)); g_paintFailed = true; return; }
  g_paintHooked = true;
  Log("View: hook CEngineVGui::Paint installe (cible %p)", (void*)target);
}

// ---- Masquage du viewmodel (bras/arme colles a la camera) : hook direct de la decision de rendu client.dll ----
// client.dll RVA 0x1CFFA0 : thiscall(bool) -> bool "dessiner le viewmodel ?" (lit r_drawviewmodel). On force false.
// Aucune commande console (sv_cheats provoquait un crash dans shaderapidx9 pendant le chargement).
typedef bool(__fastcall* PFN_DrawVM)(void*, void*, bool);
static PFN_DrawVM g_origDrawVM = nullptr;
static bool g_hideViewmodel = true, g_vmHooked = false, g_dbgHideVm = false;   // g_dbgHideVm : bascule F10 (diagnostic)
static const BYTE kVmPrologue[10] = {0x80,0x3D,0x60,0x50,0x52,0x24,0x00,0x56,0x8B,0xF1};

void View_ConfigureConsole(bool hideViewmodel, const char*) { g_hideViewmodel = hideViewmodel; }
void View_SetFitHmd(bool on) { g_fitHmd = on; }

static bool g_inDrawVM = false; static volatile long g_dipTotal = 0;
void View_CountDip() { ++g_dipTotal; }
long View_DipTotal() { return g_dipTotal; }
static bool __fastcall Hook_DrawViewModel(void* self, void* edx, bool a) {
  if (g_hideViewmodel || g_dbgHideVm) return false;
  long b0 = g_dipTotal;
  g_inDrawVM = true; bool r = g_origDrawVM(self, edx, a); g_inDrawVM = false;
  { static int nl = 0; static DWORD lt = 0; DWORD nw = GetTickCount(); if (nl < 12 && nw - lt > 2000) { lt = nw; ++nl; Log("DIAG DrawViewModel : %ld appels de dessin D3D9 pendant l'appel (total %ld)", g_dipTotal - b0, g_dipTotal); } }
  return r;
}
// DIAG : formes de dessin (sommets, triangles) du modele de vue ; F10 en masque une a la fois pour distinguer les bras de l'arme
static unsigned g_vmSig[96][2]; static int g_nVmSig = 0, g_dbgSkipSig = -1;
bool View_InDrawVM() { return g_inDrawVM; }
bool View_VmDrawSkip(unsigned nv, unsigned pc) {
  int k = -1; for (int i = 0; i < g_nVmSig; ++i) if (g_vmSig[i][0] == nv && g_vmSig[i][1] == pc) { k = i; break; }
  if (k < 0 && g_nVmSig < 96) { k = g_nVmSig; g_vmSig[k][0] = nv; g_vmSig[k][1] = pc; ++g_nVmSig; Log("DIAG dessin viewmodel : forme #%d = %u sommets, %u triangles", k, nv, pc); }
  return k >= 0 && k == g_dbgSkipSig;
}
static void RunConsoleCmds() {}

static void InstallViewmodelHook(BYTE* clientBase) {
  if (g_vmHooked) return;
  BYTE* t = clientBase + 0x1CFFA0;
  if (memcmp(t, kVmPrologue, sizeof kVmPrologue) != 0) { Log("View: prologue viewmodel inattendu -> masquage desactive"); g_vmHooked = true; return; }
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_DrawViewModel, (void**)&g_origDrawVM);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook viewmodel %s (cible %p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
  g_vmHooked = true;
}


// ---- Bras/arme sur la manette : apres C_BaseViewModel::CalcView (client RVA 0x2044E0, thiscall, 4 args, ret 0x10), on remplace
// l'origine/les angles calcules par ceux de la manette (meme transformation que la camera). SetLocalOrigin = RVA 0x21FB10, SetLocalAngles = RVA 0x21FBA0.
typedef void(__fastcall* PFN_VMCalc)(void*, void*, void*, void*, void*, void*);
typedef void(__fastcall* PFN_SetVec)(void*, void*, float*);
static void* g_vmSelfs[4] = {}; static int g_nVmSelfs = 0;
static bool IsVmSelf(void* e) { for (int i = 0; i < g_nVmSelfs; ++i) if (g_vmSelfs[i] == e) return true; return false; }
// table tournante : chaque chargement de partie recree les viewmodels, la plus ancienne entree est remplacee
static void AddVmSelf(void* e) {
  if (IsVmSelf(e)) return;
  static int next = 0; const int k = g_nVmSelfs < 4 ? g_nVmSelfs++ : (next++ & 3);
  g_vmSelfs[k] = e; Log("View: viewmodel #%d = %p", k + 1, e);
}
static PFN_VMCalc g_origVMCalc = nullptr;
static PFN_SetVec g_setOrigin = nullptr, g_setAngles = nullptr;
static bool g_handOn = true, g_handHooked = false;
static float g_handOff[3] = {0, 0, 0}, g_handPitch = 0.f;
static float g_palm = 0.6f;   // 0 = poignet sur la manette ; 0..1 = point de la paume (os main -> base du majeur) sur la manette
void View_SetPalm(float k) { g_palm = k; }
static float g_handRot[2][2][3] = {};   // [0 = mains nues, 1 = avec arme][0 = gauche, 1 = droite][roulis, tangage, lacet] (degres)
static float g_drawHand[2][6] = {};   // [main][x, y, z (cm), roulis, tangage, lacet (deg)] : correction des mains pendant le tirage a l'arc
void View_SetDrawHand(int hand, float px, float py, float pz, float rx, float ry, float rz) { float* d = g_drawHand[hand & 1]; d[0] = px; d[1] = py; d[2] = pz; d[3] = rx; d[4] = ry; d[5] = rz; }
void View_SetHandRot(int armed, int hand, float roll, float pitch, float yaw) { float* r = g_handRot[armed & 1][hand & 1]; r[0] = roll; r[1] = pitch; r[2] = yaw; }
void View_ConfigureHand(bool on, float f, float l, float u, float pitchDeg) { g_handOn = on; g_handOff[0] = f; g_handOff[1] = l; g_handOff[2] = u; g_handPitch = pitchDeg; }

// Pose monde d'une manette (origine + orientation Source), meme transformation que la camera. Sans decalage d'arme.
// Encochage : animation d'origine du jeu (bras, arc et fleche), comme pour les attaques lourdes, pendant toute la sequence de
// tension de l'arc ; les manettes reprennent quand la corde est prete.
static bool g_nkActive = false; static DWORD g_nkSt = 0; static bool g_nockAnim = true;
static bool HandPose(int h, float org[3], M3& M) {
  VrInput vi;
  if (!g_haveLast || !g_haveNeutral || !Xr_GetInput(&vi) || !vi.poseValid[h]) return false;
  M3 ry = RotY(-g_yaw0View);
  float d[3] = { vi.pos[h][0]-g_p0[0], vi.pos[h][1]-g_p0[1], vi.pos[h][2]-g_p0[2] };
  float rel[3], src[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*d[0] + ry.m[i][1]*d[1] + ry.m[i][2]*d[2];
  for (int i = 0; i < 3; ++i) src[i] = (C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2]) * g_unitsPerMeter;
  M3 game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  M3 rSrc = Mul(Mul(C, Mul(ry, FromQuat(vi.quat[h]))), Transpose(C));
  M = Mul(game, rSrc);
  for (int i = 0; i < 3; ++i) org[i] = g_lastBase[i] + game.m[i][0]*src[0] + game.m[i][1]*src[1] + game.m[i][2]*src[2];
  org[2] += g_eyeLiftU;
  return true;
}

// Direction du coude reelle (suivi du corps) dans le repere monde du jeu : composante de (coude - epaule) perpendiculaire a (main - epaule).
static bool ElbowPole(int h, float out[3]) {
  VrInput vi;
  if (!g_haveLast || !g_haveNeutral || !Xr_GetInput(&vi) || !vi.poseValid[h]) return false;
  if (!vi.bodyValid[h]) {   // pas de suivi du corps : le coude pend vers le bas et un peu vers l'exterieur (repere du jeu : z haut, y gauche)
    M3 g = AngleMatrix(0.f, g_lastBase[4], 0.f);
    float side = (h == 1) ? -0.45f : 0.45f;
    float w[3]; for (int i = 0; i < 3; ++i) w[i] = -g.m[i][2] + side * g.m[i][1];
    float n = sqrtf(w[0]*w[0] + w[1]*w[1] + w[2]*w[2]);
    out[0] = w[0]/n; out[1] = w[1]/n; out[2] = w[2]/n;
    return true;
  }
  float dr[3], vr[3];
  for (int i = 0; i < 3; ++i) { dr[i] = vi.pos[h][i] - vi.shoulder[h][i]; vr[i] = vi.elbow[h][i] - vi.shoulder[h][i]; }
  float l = sqrtf(dr[0]*dr[0] + dr[1]*dr[1] + dr[2]*dr[2]); if (l < 0.05f) return false;
  for (int i = 0; i < 3; ++i) dr[i] /= l;
  float k = vr[0]*dr[0] + vr[1]*dr[1] + vr[2]*dr[2];
  for (int i = 0; i < 3; ++i) vr[i] -= k * dr[i];
  M3 ry = RotY(-g_yaw0View); M3 game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  float rel[3], src[3], w[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*vr[0] + ry.m[i][1]*vr[1] + ry.m[i][2]*vr[2];
  for (int i = 0; i < 3; ++i) src[i] = C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2];
  for (int i = 0; i < 3; ++i) w[i] = game.m[i][0]*src[0] + game.m[i][1]*src[1] + game.m[i][2]*src[2];
  float n = sqrtf(w[0]*w[0] + w[1]*w[1] + w[2]*w[2]); if (n < 1e-4f) return false;
  out[0] = w[0]/n; out[1] = w[1]/n; out[2] = w[2]/n;
  return true;
}

// Decalage (unites Source) de la tete par rapport a sa pose neutre, dans le repere du jeu (lacet seulement).
static bool HeadShift(float out[3]) {
  float hp[3], hq[4];
  if (!g_haveLast || !g_haveNeutral || !Xr_GetHead(hp, hq)) return false;
  M3 ry = RotY(-g_yaw0View);
  float d[3] = { hp[0]-g_p0[0], hp[1]-g_p0[1], hp[2]-g_p0[2] };
  float rel[3], src[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*d[0] + ry.m[i][1]*d[1] + ry.m[i][2]*d[2];
  for (int i = 0; i < 3; ++i) src[i] = (C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2]) * g_unitsPerMeter;
  M3 game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  for (int i = 0; i < 3; ++i) out[i] = game.m[i][0]*src[0] + game.m[i][1]*src[1] + game.m[i][2]*src[2];
  return true;
}

static bool HeavyNative();   // attaque lourde : animation d'origine du jeu en cours
// test : animation (numero, nom, vitesse) jouee par les modeles proches quand un arc est en main ; une ligne a chaque changement
static void TraceBowAnim(const void* ent, const char* sh) {
  struct Last { const void* ent; int seq; float rate; }; static Last last[12]; static int n = 0;
  if (!strstr(Input_WeaponName(), "Bow")) return;
  __try {
    const int seq = *(const int*)((const char*)ent + 0x1878);          // C_BaseAnimating::m_nSequence
    const float rate = *(const float*)((const char*)ent + 0x165C);     // m_flPlaybackRate
    int k = 0; while (k < n && last[k].ent != ent) ++k;
    if (k == n) { if (n >= 12) return; last[n++] = { ent, -1, 0.f }; }
    if (last[k].seq == seq && fabsf(last[k].rate - rate) < 0.01f) return;
    last[k].seq = seq; last[k].rate = rate;
    const int num = *(const int*)(sh + 0xBC), idx = *(const int*)(sh + 0xC0);
    const char* label = "?"; const char* act = "?";
    if (seq >= 0 && seq < num && num < 2000 && idx > 0) { const char* d = sh + idx + seq * 212; label = d + *(const int*)(d + 4); act = d + *(const int*)(d + 8); }
    char m[65]; memcpy(m, sh + 12, 64); m[64] = 0;
    Trace("SEQ modele=%s ent=%p seq=%d/%d nom=%.48s activite=%.48s vitesse=%.2f", m, ent, seq, num, label, act, rate);
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}


// Le modele (corps + bras) suit la tete ; chaque bras est ensuite place sur sa manette par IK dans SetupBones.
static void __fastcall Hook_VMCalc(void* self, void* edx, void* a1, void* a2, void* a3, void* a4) {
  g_origVMCalc(self, edx, a1, a2, a3, a4);
  AddVmSelf(self);
  if (!g_handOn || !g_enabled || !Xr_StereoActive()) return;
  float sh[3];
  if (!HeadShift(sh)) return;
  float* o = (float*)((char*)self + 0x440);
  float org[3] = { o[0] + sh[0], o[1] + sh[1], o[2] + sh[2] };
  if (HeavyNative()) org[2] += g_eyeLiftU;   // animation d'origine : bras a la hauteur des yeux de la VR
  g_setOrigin(self, nullptr, org);
}

// ---- Os du viewmodel : C_BaseAnimating::SetupBones (renderable vtable slot 15, client RVA 0x20F160, thiscall, ret 0x14, this = entite+4).
// GetModelPtr (CStudioHdr*) = RVA 0x208180 (ecx = entite). studiohdr_t : numbones @0x9C, boneindex @0xA0 ; mstudiobone_t = 216 octets (nom @0, parent @4).
typedef void*(__fastcall* PFN_GetModelPtr)(void*, void*);
typedef bool(__fastcall* PFN_SetupBones)(void*, void*, float*, int, int, float, void*);
static PFN_SetupBones g_origSetup = nullptr;
static PFN_GetModelPtr g_getModelPtr = nullptr;

// --- IK 2 os pour le bras libre (celui qui ne tient pas l'arme) : epaule -> coude -> poignet, cible = manette correspondante
struct V3f { float x, y, z; };
static V3f Vs(V3f a, V3f b) { return { a.x-b.x, a.y-b.y, a.z-b.z }; }
static V3f Va(V3f a, V3f b) { return { a.x+b.x, a.y+b.y, a.z+b.z }; }
static V3f Vm(V3f a, float k) { return { a.x*k, a.y*k, a.z*k }; }
static float Vd(V3f a, V3f b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V3f Vc(V3f a, V3f b) { return { a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x }; }
static float Vl(V3f a) { return sqrtf(Vd(a, a)); }
static V3f Vn(V3f a) { float l = Vl(a); return l > 1e-6f ? Vm(a, 1.f / l) : V3f{0, 0, 0}; }
static M3 ArcRot(V3f a, V3f b) {   // rotation la plus courte a -> b (vecteurs unitaires)
  M3 r = {{{1,0,0},{0,1,0},{0,0,1}}};
  float c = Vd(a, b);
  if (c < -0.9999f) { V3f p = fabsf(a.x) < 0.9f ? V3f{1,0,0} : V3f{0,1,0}; V3f ax = Vn(Vc(a, p)); for (int i=0;i<3;++i) for (int j=0;j<3;++j) r.m[i][j] = 2.f*((float*)&ax)[i]*((float*)&ax)[j] - (i==j?1.f:0.f); return r; }
  V3f v = Vc(a, b); float k = 1.f / (1.f + c);
  float K[3][3] = {{0,-v.z,v.y},{v.z,0,-v.x},{-v.y,v.x,0}};
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { float k2 = 0; for (int q = 0; q < 3; ++q) k2 += K[i][q]*K[q][j]; r.m[i][j] += K[i][j] + k2*k; }
  return r;
}
static V3f BonePos(float* out, int i) { float* m = out + i*12; return { m[3], m[7], m[11] }; }
static void RotateBone(float* out, int i, const M3& R, V3f pivot) {   // fait tourner l'os i autour du pivot
  float* m = out + i*12;
  V3f p = Vs({ m[3], m[7], m[11] }, pivot);
  V3f q = { R.m[0][0]*p.x + R.m[0][1]*p.y + R.m[0][2]*p.z, R.m[1][0]*p.x + R.m[1][1]*p.y + R.m[1][2]*p.z, R.m[2][0]*p.x + R.m[2][1]*p.y + R.m[2][2]*p.z };
  float nr[3][3];
  for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) nr[r][c] = R.m[r][0]*m[0*4+c] + R.m[r][1]*m[1*4+c] + R.m[r][2]*m[2*4+c];
  for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4+c] = nr[r][c];
  m[3] = pivot.x + q.x; m[7] = pivot.y + q.y; m[11] = pivot.z + q.z;
}

// fing : doigts A,B,C,D puis pouce, 4 os chacun ; ord : index, majeur, annulaire, auriculaire (indices dans fing)
struct ArmDef { int clav = -1; int sh = -1, el = -1, wr = -1, hand = -1, knuckle = -1; int fing[5][4]; bool fingOk = false; mutable int ord[4]; mutable bool ordOk = false; mutable float bendSign = 1.f; int subSh[64]; int nSh = 0; int subEl[64]; int nEl = 0; int subWr[64]; int nWr = 0; };
struct ModelArms { void* hdr = nullptr; ArmDef arm[2]; bool first = false; };   // first : modele 'first_*' (bras + armes en vue subjective)
static ModelArms g_models[6]; static int g_nModels = 0;
static DWORD g_modelUse[6] = {};     // dernier emploi de chaque case : quand la table est pleine, la moins recente est reprise
static bool g_modelFresh[6] = {};    // case reprise : l'etat memorise pour l'ancien modele doit etre oublie
static int g_curModel = 0;
static bool g_hideSpine = false;   // DESACTIVE : reduire SK_Spine_* supprimait le haut du corps du joueur (le torse, visible avant)
static bool g_resetClav = true, g_dbgNoDetilt = true;   // F12 / F8 : bascules de diagnostic
static float g_modelScale = 1.f;   // reglage VR : echelle du modele 3D du personnage (hors bras)
void View_SetModelScale(float s) { g_modelScale = fminf(fmaxf(s, 0.5f), 1.5f); }
static float g_spellBackCm = 12.f;   // reglage VR : recul du corps avec un sort, a l'arret
void View_SetSpellBodyBack(float cm) { g_spellBackCm = fminf(fmaxf(cm, -10.f), 40.f); }
static bool g_freezeTorso = false;   // DESACTIVE : le gel de pose etirait le corps quand la tete tourne (haut fige, bas anime)
static ArmDef* g_arm = nullptr;   // bras du modele courant (0 = gauche, 1 = droite)
static bool g_hideFirstSleeves = false;   // masque les manches du modele first (F9 pour basculer)
static bool g_curFirst = true;   // le modele courant est celui sans arme (first_)
static float g_shBackWpnCm = 0.f; // recul supplementaire des epaules avec une arme (cm)
void View_SetShoulderBackWeapon(float cm) { g_shBackWpnCm = cm; }
static bool g_hideWpnArms = false;
void View_SetHideWeaponArms(bool on) { g_hideWpnArms = on; }
static bool Descends(const int* parent, int j, int root) { for (int n = 0; j >= 0 && n < 128; ++n) { if (j == root) return true; j = parent[j]; } return false; }
static void BuildArms(char* sh, ArmDef* armOut) {
  int nb = *(int*)(sh + 0x9C), bi = *(int*)(sh + 0xA0);
  if (nb > 128) nb = 128;
  int parent[128]; const char* names[128];
  for (int i = 0; i < nb; ++i) { char* b = sh + bi + i * 216; parent[i] = *(int*)(b + 4); names[i] = b + *(int*)b; }
  { char buf[1800]; int n = 0; buf[0] = 0;   // DIAG : tous les os (index:nom<parent) pour reperer les os auxiliaires du biceps / de l'epaule
    for (int i = 0; i < nb && n < 1700; ++i) { char lo[64]; strncpy_s(lo, names[i], _TRUNCATE); _strlwr_s(lo); if (strstr(lo, "finger") || strstr(lo, "thumb")) continue; n += sprintf_s(buf + n, sizeof buf - n, " %d:%s<%d", i, names[i], parent[i]); }
    Log("View: os du modele (%d) :%s", nb, buf); }
  const char* pre[2] = { "SK_L_", "SK_R_" };
  for (int a = 0; a < 2; ++a) {
    ArmDef& A = armOut[a]; A = ArmDef();
    char n1[32], n2[32], n3[32];
    sprintf_s(n1, "%sShoulder", pre[a]); sprintf_s(n2, "%sElbow", pre[a]); sprintf_s(n3, "%sWrist", pre[a]);
    for (int i = 0; i < nb; ++i) { if (!_stricmp(names[i], n1)) A.sh = i; else if (!_stricmp(names[i], n2)) A.el = i; else if (!_stricmp(names[i], n3)) A.wr = i; }
    if (A.sh < 0 || A.el < 0 || A.wr < 0) { A.sh = -1; continue; }
    A.clav = parent[A.sh] >= 0 && parent[A.sh] < nb ? parent[A.sh] : -1;   // clavicule : suit a moitie le decalage de l'epaule (degrade de peau, pas de dechirure)
    { char n4[32], n5[32]; sprintf_s(n4, "%sHand", pre[a]); sprintf_s(n5, "%sFinger_C1", pre[a]);   // paume : entre l'os de la main et la base du majeur
      for (int i = 0; i < nb; ++i) { if (!_stricmp(names[i], n4)) A.hand = i; else if (!_stricmp(names[i], n5)) A.knuckle = i; } }
    for (int i = 0; i < nb; ++i) { if (Descends(parent, i, A.sh) && A.nSh < 64) A.subSh[A.nSh++] = i; if (Descends(parent, i, A.el) && A.nEl < 64) A.subEl[A.nEl++] = i; if (Descends(parent, i, A.wr) && A.nWr < 64) A.subWr[A.nWr++] = i; }
    Log("View: bras %s : epaule %d coude %d poignet %d main %d majeur %d (%d os dans la chaine)", a ? "droit" : "gauche", A.sh, A.el, A.wr, A.hand, A.knuckle, A.nSh);
    if (A.hand >= 0) {   // diagnostic : os de la main (doigts) avec leur parent, pour piloter la fermeture des doigts
      char buf[900]; int n = 0; buf[0] = 0;
      for (int i = 0; i < nb && n < 800; ++i) if (i != A.hand && Descends(parent, i, A.hand)) n += sprintf_s(buf + n, sizeof buf - n, " %d:%s<%d", i, names[i], parent[i]);
      Log("View: doigts %s :%s", a ? "droit" : "gauche", buf);
      A.fingOk = true;   // chaines des doigts par nom (la casse et le prefixe varient : "SK_R_Finger_A1", "Sk_R_Thumb_1", "SK_Finger_D1")
      for (int f = 0; f < 5 && A.fingOk; ++f) for (int k = 0; k < 4; ++k) {
        char pat[24]; if (f < 4) sprintf_s(pat, "finger_%c%d", 'a' + f, k + 1); else sprintf_s(pat, "thumb_%d", k + 1);
        int found = -1;
        for (int i = 0; i < nb; ++i) { char lo[64]; strncpy_s(lo, names[i], _TRUNCATE); _strlwr_s(lo); if (strstr(lo, pat) && Descends(parent, i, A.hand) && i != A.hand) { found = i; break; } }
        A.fing[f][k] = found; if (found < 0) { A.fingOk = false; break; }
      }
      if (!A.fingOk) Log("View: doigts %s : chaines incompletes -> animation des doigts impossible", a ? "droit" : "gauche");
    }
  }
}

// Calibrage des bras : portee reelle du joueur (epaule -> manette, metres ; 0 = pas de calibrage) et ajustement fin (facteur).
// Les segments du bras du modele sont allonges pour que la portee du modele (poignet + paume) egale celle du joueur.
static float g_userReachM = 0.f, g_armAdj = 1.f, g_palmLenU = 2.5f, g_armK = 1.f;
void View_SetUserReach(float m) { g_userReachM = m; }
void View_SetArmAdjust(float k) { g_armAdj = k; }
static void TranslateSub(float* out, const int* sub, int n, V3f t) { for (int k = 0; k < n; ++k) { float* m = out + sub[k]*12; m[3] += t.x; m[7] += t.y; m[11] += t.z; } }
static float g_dbgT[3] = {}, g_dbgS0[3] = {}, g_dbgB0[3] = {};
static float g_torsoTurn = 0.f;   // rotation (rad, autour de la verticale) du buste du joueur pendant le tirage de la corde : epaules alignees sur la fleche
static float g_shDropCm = 15.f;   // epaules du joueur sous les yeux (cm)
void View_SetShoulderDrop(float cm) { g_shDropCm = cm; }
// Epaule reelle du joueur (monde) : centre de la tete (pas l'oeil rendu : les deux yeux alternent) puis yeux -> epaule, meme transformation que les mains.
static bool HeadCenter(float o[3]) {
  float hp[3], hq[4];
  if (!g_haveLast || !g_haveNeutral || !Xr_GetHead(hp, hq)) return false;
  M3 ry = RotY(-g_yaw0View), game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  float d[3] = { hp[0]-g_p0[0], hp[1]-g_p0[1], hp[2]-g_p0[2] }, rel[3], src[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*d[0] + ry.m[i][1]*d[1] + ry.m[i][2]*d[2];
  for (int i = 0; i < 3; ++i) src[i] = (C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2]) * g_unitsPerMeter;
  for (int i = 0; i < 3; ++i) o[i] = g_lastBase[i] + game.m[i][0]*src[0] + game.m[i][1]*src[1] + game.m[i][2]*src[2];
  o[2] += g_eyeLiftU;
  return true;
}
static bool ShoulderTarget(int hnd, V3f* St) {
  float hp[3], hq[4];
  if (!g_haveLast || !g_haveNeutral || !Xr_GetHead(hp, hq)) return false;
  M3 ry = RotY(-g_yaw0View), game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  float d[3] = { hp[0]-g_p0[0], hp[1]-g_p0[1], hp[2]-g_p0[2] }, rel[3], src[3];
  for (int i = 0; i < 3; ++i) rel[i] = ry.m[i][0]*d[0] + ry.m[i][1]*d[1] + ry.m[i][2]*d[2];
  for (int i = 0; i < 3; ++i) src[i] = (C.m[i][0]*rel[0] + C.m[i][1]*rel[1] + C.m[i][2]*rel[2]) * g_unitsPerMeter;
  const float up = g_unitsPerMeter;
  const float cT = cosf(g_torsoTurn), sT = sinf(g_torsoTurn), ox = (-0.08f - (g_curFirst ? g_shBackWpnCm * 0.01f : 0.f)) * up, oy = (hnd == 1 ? -1.f : 1.f) * 0.18f * up;
  float off[3] = { ox * cT - oy * sT, ox * sT + oy * cT, -g_shDropCm * 0.01f * up };   // repere du jeu : x devant, y gauche, z haut (via 'game')
  float w[3] = { src[0], src[1], src[2] };
  (void)w;
  float o[3] = { g_lastBase[0], g_lastBase[1], g_lastBase[2] };
  for (int i = 0; i < 3; ++i) o[i] += game.m[i][0]*src[0] + game.m[i][1]*src[1] + game.m[i][2]*src[2] + game.m[i][0]*off[0] + game.m[i][1]*off[1] + game.m[i][2]*off[2];
  o[2] += g_eyeLiftU;
  *St = { o[0], o[1], o[2] };
  return true;
}
static void ShiftShoulder(float* out, const ArmDef& A, V3f t) {
  TranslateSub(out, A.subSh, A.nSh, t);
  if (A.clav >= 0) { float* m = out + A.clav*12; m[3] += t.x * 0.5f; m[7] += t.y * 0.5f; m[11] += t.z * 0.5f; }
}
static float g_clavScale = 1.f, g_shScale = 1.f;   // echelle de l'os de la clavicule (ferme l'ouverture de la manche)
static float g_sleeveBackU = 0.f;   // recul maximal de l'ouverture de la manche le long du bras (unites), applique seulement pendant la rotation du buste (tirage de la corde)
static void SolveArm(float* out, const ArmDef& A, V3f target, const V3f* pole = nullptr, int hnd = -1) {
  if (g_userReachM > 0.f && hnd >= 0) {   // calibre : l'epaule du modele est posee sur l'epaule reelle du joueur (le gros du decalage est deja applique a tout le squelette)
    V3f St;
    if (!ShoulderTarget(hnd, &St)) St = BonePos(out, A.sh);
    V3f S0 = BonePos(out, A.sh);
    ShiftShoulder(out, A, Vs(St, S0));
  }
  V3f S = BonePos(out, A.sh), E = BonePos(out, A.el), W = BonePos(out, A.wr);
  float l1 = Vl(Vs(E, S)), l2 = Vl(Vs(W, E));
  if (g_userReachM > 0.f && l1 > 1e-3f && l2 > 1e-3f) {
    float k = (g_userReachM * g_armAdj * g_unitsPerMeter - g_palmLenU) / (l1 + l2);
    k = fminf(fmaxf(k, 0.7f), 1.7f);
    float kLog = k;
    if (fabsf(kLog - g_armK) > 0.03f) { g_armK = kLog; Log("BRAS: etirement x%.2f (portee joueur %.0f cm, modele %.0f cm)", k, g_userReachM * g_armAdj * 100.f, (l1 + l2) / g_unitsPerMeter * 100.f); }
    if (hnd >= 0) {   // main tres pres de l'epaule (corde tiree a fond) : les segments raccourcissent un peu au lieu de se replier a plat ; l'epaule ne bouge pas
      float d0 = Vl(Vs(target, S)), kf = d0 / (0.65f * (l1 + l2));
      if (kf < k) k = fmaxf(kf, 0.6f);
    }
    if (fabsf(k - 1.f) > 0.003f) {
      V3f t1 = Vm(Vs(E, S), k - 1.f), t2 = Vm(Vs(W, E), k - 1.f);
      TranslateSub(out, A.subEl, A.nEl, t1); TranslateSub(out, A.subWr, A.nWr, t2);
      E = BonePos(out, A.el); W = BonePos(out, A.wr); l1 *= k; l2 *= k;
    }
  }
  V3f dv = Vs(target, S); float d = Vl(dv);
  { static int seen[16][2]; static int ns = 0; int a = (int)(l1 * 20.f), b = (int)(l2 * 20.f); bool known = false;
    for (int i = 0; i < ns; ++i) if (seen[i][0] == a && seen[i][1] == b) known = true;
    if (!known && ns < 16) { seen[ns][0] = a; seen[ns][1] = b; ++ns; Log("BRAS: segments %.2f + %.2f = %.2f (portee), cible a %.2f du bras, bras %s", l1, l2, l1 + l2, d, d > l1 + l2 ? "TENDU AU MAX" : "plie"); } }
  if (d < 1e-3f || l1 < 1e-3f || l2 < 1e-3f) return;
  V3f dir = Vm(dv, 1.f / d);
  float dc = fminf(fmaxf(d, fabsf(l1 - l2) + 0.05f), l1 + l2 - 0.05f);
  float aa = (l1*l1 - l2*l2 + dc*dc) / (2.f*dc), hh = sqrtf(fmaxf(l1*l1 - aa*aa, 0.f));
  V3f se = pole ? *pole : Vs(E, S); V3f pv = Vs(se, Vm(dir, Vd(se, dir)));   // pole : direction reelle du coude (suivi du corps)
  if (pole && Vl(pv) < 1e-3f) { se = Vs(E, S); pv = Vs(se, Vm(dir, Vd(se, dir))); }
  if (Vl(pv) < 1e-3f) pv = Vs({0, 0, -1}, Vm(dir, -dir.z));
  pv = Vn(pv);
  V3f E2 = Va(Va(S, Vm(dir, aa)), Vm(pv, hh));
  M3 R1 = ArcRot(Vn(Vs(E, S)), Vn(Vs(E2, S)));
  for (int k = 0; k < A.nSh; ++k) RotateBone(out, A.subSh[k], R1, S);
  V3f E1 = BonePos(out, A.el), W1 = BonePos(out, A.wr);
  V3f Tp = Va(S, Vm(dir, dc));
  M3 R2 = ArcRot(Vn(Vs(W1, E1)), Vn(Vs(Tp, E1)));
  for (int k = 0; k < A.nEl; ++k) RotateBone(out, A.subEl[k], R2, E1);
  float slv = g_sleeveBackU * fminf(fabsf(g_torsoTurn) / 0.5f, 1.f);
  if (slv > 0.05f && hnd >= 0 && g_userReachM > 0.f) {   // l'ouverture de la manche (clavicule + epaule) est tiree vers l'arriere le long du bras : la manche s'allonge et son bord creux sort du champ de vision
    V3f ax = Vs(BonePos(out, A.el), BonePos(out, A.sh)); float al = Vl(ax);
    if (al > 1e-3f) {
      V3f b = Vm(ax, -slv / al);
      int ids[2] = { A.sh, A.clav };
      for (int q = 0; q < 2; ++q) if (ids[q] >= 0) { float* m = out + ids[q] * 12; m[3] += b.x; m[7] += b.y; m[11] += b.z; }
    }
  }
  if (hnd >= 0 && g_userReachM > 0.f && A.clav >= 0 && g_clavScale < 0.999f) {   // le pan evase du bout de l'epaule (lie a la clavicule) se replie contre l'articulation : clavicule collee sur l'epaule, orientation de l'epaule, echelle reduite
    const float* ms = out + A.sh * 12; float* mc = out + A.clav * 12;
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) mc[r*4 + c] = ms[r*4 + c] * g_clavScale; mc[r*4 + 3] = ms[r*4 + 3]; }
  }
}

// --- Main figee : l'orientation du poignet et la pose des doigts ne suivent plus les animations du jeu (sortie d'arme, attaque).
// Pour chaque arme tenue (et chaque main), on memorise la pose de la main quand elle reste immobile un moment hors action ;
// ensuite la main est toujours posee avec cette reference, orientee par la manette.
struct HandRef { void* key = nullptr; int hand = -1; bool ok = false; DWORD since = 0; float K[9], L[64][12], cK[9], cL[64][12], iL[64][12]; bool iOk = false; M3 C; };   // iL : derniere pose hors action (geste / gachettes)   // C : poignet relatif a la manette
static HandRef g_handRefs[64]; static int g_nHandRefs = 0;
static HandRef* HandRefFor(void* key, int hand) {
  for (int i = 0; i < g_nHandRefs; ++i) if (g_handRefs[i].key == key && g_handRefs[i].hand == hand) return &g_handRefs[i];
  HandRef* r = &g_handRefs[g_nHandRefs < 64 ? g_nHandRefs++ : 63]; *r = HandRef(); r->key = key; r->hand = hand; return r;
}
// Pose la main (sous-arbre du poignet) : orientation du poignet = Mc * K, os enfants = locaux L (relatifs au poignet).
static void PoseHand(float* data, const float* orig, const ArmDef& A, const M3& Mc, const M3& G, const M3& B, bool actionHeld, bool update, bool gameAct, const char* bones) {
  float* w = data + A.wr * 12; V3f pw = { w[3], w[7], w[11] };
  M3 Wa = {{{ w[0], w[1], w[2] }, { w[4], w[5], w[6] }, { w[8], w[9], w[10] }}};   // poignet apres IK
  const float* wo = orig + A.wr * 12; V3f po = { wo[3], wo[7], wo[11] };
  M3 Wo = {{{ wo[0], wo[1], wo[2] }, { wo[4], wo[5], wo[6] }, { wo[8], wo[9], wo[10] }}};   // poignet de l'animation du jeu
  M3 WoT = Transpose(Wo);
  // pose de l'animation du jeu exprimee dans le repere de vue (K) et du poignet (L) : independante des manettes
  M3 Kc = Mul(Transpose(G), Wo); float curL[64][12];
  for (int q = 0; q < A.nWr && q < 64; ++q) {
    const float* m = orig + A.subWr[q] * 12; float* l = curL[q];
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) l[r*4+c] = WoT.m[r][0]*m[0*4+c] + WoT.m[r][1]*m[1*4+c] + WoT.m[r][2]*m[2*4+c];
      l[r*4+3] = WoT.m[r][0]*(m[3]-po.x) + WoT.m[r][1]*(m[7]-po.y) + WoT.m[r][2]*(m[11]-po.z);
    }
  }
  const bool bare = !Input_Armed();
  if (bare) {   // mains nues : pose de reference du modele (.mdl, mstudiobone::poseToBone), jamais celle d'une animation. La pose
    // memorisee apres avoir range une arme figeait les mains a moitie fermees quand la partie avait ete chargee arme en main.
    const float* w = (const float*)(bones + A.wr * 216 + 96);
    for (int q = 0; q < A.nWr && q < 64; ++q) {
      const float* c = (const float*)(bones + A.subWr[q] * 216 + 96); float* l = curL[q];
      float inv[3]; for (int i = 0; i < 3; ++i) inv[i] = -(c[0*4+i]*c[3] + c[1*4+i]*c[7] + c[2*4+i]*c[11]);   // origine de l'os dans le repere du modele
      for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) l[r*4+k] = w[r*4+0]*c[k*4+0] + w[r*4+1]*c[k*4+1] + w[r*4+2]*c[k*4+2];
        l[r*4+3] = w[r*4+0]*inv[0] + w[r*4+1]*inv[1] + w[r*4+2]*inv[2] + w[r*4+3];
      }
    }
  }
  void* key = bare ? nullptr : (Input_WeaponEntity() ? (void*)Input_WeaponEntity() : (void*)1);
  HandRef* hr = HandRefFor(key, (int)(&A - g_arm) + 2 * g_curModel);   // une reference par main ET par modele de bras (os differents)
  if (bare) { memcpy(hr->L, curL, sizeof hr->L); hr->ok = true; }
  // detection d'une pose immobile (main au repos) -> reference
  float dk = 0.f, dl = 0.f;
  for (int i = 0; i < 9; ++i) dk = fmaxf(dk, fabsf((&Kc.m[0][0])[i] - hr->cK[i]));
  for (int q = 0; q < A.nWr && q < 64; ++q) for (int k = 0; k < 12; ++k) dl = fmaxf(dl, fabsf(curL[q][k] - hr->cL[q][k]) * ((k & 3) == 3 ? 0.05f : 1.f));
  DWORD now = GetTickCount();
  if (!update) {}
  else if (dl > 0.01f || actionHeld || hr->since == 0) { memcpy(hr->cK, &Kc.m[0][0], sizeof hr->cK); memcpy(hr->cL, curL, sizeof hr->cL); hr->since = now; }
  (void)Wa; (void)dk;
  if (update && !actionHeld && now - hr->since > 700 && hr->since != 0) {   // doigts : pose de repos memorisee (relative au poignet)
    if (!hr->ok) Log("View: pose des doigts %d memorisee pour l'arme %p (animations du jeu ignorees ensuite)", hr->hand, hr->key);
    if (!bare || !hr->ok) memcpy(hr->L, hr->cL, sizeof hr->L);   // mains nues : la pose du debut est figee (une pose de combat ne doit pas la remplacer)
    hr->ok = true;
  }
  // orientation du poignet = manette * orientation du poignet dans la pose de reference du modele (fixe, issue du fichier .mdl) :
  // ne depend ni de l'animation, ni de la flexion du bras, ni d'une capture -> toujours la meme, reglee par les rotations X/Y/Z.
  M3 Wf = Mul(Mc, B);
  // pendant une action du jeu (parade, attaque, charge), son animation tourne la paume : on garde la derniere pose hors action
  if (update && !gameAct) { memcpy(hr->iL, curL, sizeof hr->iL); hr->iOk = true; }
  const bool useIdle = !hr->ok && hr->iOk && gameAct;
  // Mains nues : l'orientation de la main par rapport au poignet est celle relevee une fois sur le modele sans arme (player_basic),
  // quel que soit le modele affiche ensuite (le modele "en garde" du combat la tourne).
  static M3 bareH[2]; static bool bareOk[2] = {};
  const int hi = (int)(&A - g_arm); int iH = -1; for (int q = 0; q < A.nWr && q < 64; ++q) if (A.subWr[q] == A.hand) iH = q;
  M3 fix = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; float at[3] = { 0, 0, 0 };
  if (bare && iH >= 0) {
    const float* l = hr->ok ? hr->L[iH] : curL[iH];
    const M3 H = {{{ l[0], l[1], l[2] }, { l[4], l[5], l[6] }, { l[8], l[9], l[10] }}};
    if (!bareOk[hi] && hr->ok && !g_curFirst) { bareH[hi] = H; bareOk[hi] = true; }
    if (bareOk[hi]) { fix = Mul(bareH[hi], Transpose(H)); at[0] = l[3]; at[1] = l[7]; at[2] = l[11]; }
  }
  for (int q = 0; q < A.nWr && q < 64; ++q) {
    const float* l0 = hr->ok ? hr->L[q] : (useIdle ? hr->iL[q] : curL[q]); float* m = data + A.subWr[q] * 12;
    float l[12]; memcpy(l, l0, sizeof l);
    if (bare && bareOk[hi] && A.subWr[q] != A.wr) {   // la main et les doigts pivotent ensemble autour du centre de la main
      const float d[3] = { l0[3] - at[0], l0[7] - at[1], l0[11] - at[2] };
      for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) l[r*4+c] = fix.m[r][0]*l0[0*4+c] + fix.m[r][1]*l0[1*4+c] + fix.m[r][2]*l0[2*4+c];
        l[r*4+3] = at[r] + fix.m[r][0]*d[0] + fix.m[r][1]*d[1] + fix.m[r][2]*d[2];
      }
    }
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) m[r*4+c] = Wf.m[r][0]*l[0*4+c] + Wf.m[r][1]*l[1*4+c] + Wf.m[r][2]*l[2*4+c];
    }
    m[3] = pw.x + Wf.m[0][0]*l[3] + Wf.m[0][1]*l[7] + Wf.m[0][2]*l[11];
    m[7] = pw.y + Wf.m[1][0]*l[3] + Wf.m[1][1]*l[7] + Wf.m[1][2]*l[11];
    m[11] = pw.z + Wf.m[2][0]*l[3] + Wf.m[2][1]*l[7] + Wf.m[2][2]*l[11];
  }
}

// --- Doigts : fermeture (grip) / index (gachette). L'index est le doigt le plus proche du pouce, puis majeur, annulaire, auriculaire.
static M3 AxisAngle(V3f ax, float a) {
  float c = cosf(a), s = sinf(a), t = 1.f - c; V3f u = Vn(ax);
  return M3{{{ t*u.x*u.x + c, t*u.x*u.y - s*u.z, t*u.x*u.z + s*u.y },
             { t*u.x*u.y + s*u.z, t*u.y*u.y + c, t*u.y*u.z - s*u.x },
             { t*u.x*u.z - s*u.y, t*u.y*u.z + s*u.x, t*u.z*u.z + c }}};
}
static bool g_fingOn = true, g_fingInv = false; static float g_fingAmp = 1.f;
void View_SetFingers(bool on, bool invert, float amp) { g_fingOn = on; g_fingInv = invert; g_fingAmp = amp; }
static bool IdentifyFingers(const float* orig, const ArmDef& A, int hnd) {
  V3f T = { orig[A.fing[4][0]*12+3], orig[A.fing[4][0]*12+7], orig[A.fing[4][0]*12+11] };
  float dist[4];
  for (int f = 0; f < 4; ++f) { const float* m = orig + A.fing[f][0]*12; dist[f] = Vl(Vs({ m[3], m[7], m[11] }, T)); }
  for (int f = 0; f < 4; ++f) if (!(dist[f] > 0.5f && dist[f] < 50.f)) return false;   // os pas encore calcules (zeros) : on reessaie a l'image suivante
  // Les noms d'os sont fixes (A = index ... D = auriculaire). Les trier par distance au pouce donnait un ordre faux quand des os
  // n'etaient pas encore calcules (vu sur la main droite : index et auriculaire inverses, doigts plies a l'envers).
  for (int i = 0; i < 4; ++i) A.ord[i] = i;
  const int* ord = A.ord;
  // Sens de flexion fixe : les deux mains sont en miroir, le produit (travers de la paume x doigt) change donc de signe de l'une
  // a l'autre. Le deduire de la pose du moment retournait parfois les doigts de la main droite.
  A.bendSign = hnd ? -1.f : 1.f; A.ordOk = true;
  static const char* nm[4] = { "A", "B", "C", "D" };
  Log("View: doigts %s identifies : index=%s majeur=%s annulaire=%s auriculaire=%s (distances au pouce %.2f %.2f %.2f %.2f), flexion %+.0f",
      hnd ? "droite" : "gauche", nm[ord[0]], nm[ord[1]], nm[ord[2]], nm[ord[3]], dist[ord[0]], dist[ord[1]], dist[ord[2]], dist[ord[3]], A.bendSign);
  return true;
}
// pose : fermeture voulue (0..1) de index, majeur, annulaire, auriculaire, pouce (prise de la corde) ; nullptr = grip / gachette
static void DriveFingers(float* data, const float* orig, const ArmDef& A, int hnd, float grip, float trig, const float* pose = nullptr) {
  if (!A.fingOk) return;
  if (!A.ordOk && !IdentifyFingers(orig, A, hnd)) return;
  static float cg[2] = {}, ct[2] = {}; static DWORD last = 0;
  DWORD now = GetTickCount(); float dt = last ? (now - last) * 0.001f : 0.f; if (dt > 0.1f) dt = 0.1f;
  if (hnd == 0 || pose) last = now;   // pas de temps partage : la main gauche passe d'abord
  float k = fminf(1.f, dt * 14.f); if (dt == 0.f) k = 1.f;
  static float fs[2][5];
  if (pose) { for (int i = 0; i < 5; ++i) fs[hnd][i] += (pose[i] - fs[hnd][i]) * k; cg[hnd] = ct[hnd] = 0.f; }
  else { for (int i = 0; i < 5; ++i) fs[hnd][i] = 0.f; cg[hnd] += (grip - cg[hnd]) * k; ct[hnd] += (trig - ct[hnd]) * k; if (cg[hnd] < 0.01f && ct[hnd] < 0.01f) return; }
  auto P = [&](int f, int k2) { return BonePos(data, A.fing[f][k2]); };
  V3f l = Vn(Vs(P(A.ord[3], 0), P(A.ord[0], 0)));                       // travers de la paume (index -> auriculaire)
  V3f dM = Vn(Vs(P(A.ord[1], 1), P(A.ord[1], 0)));
  const float sgn = (A.bendSign >= 0.f ? 1.f : -1.f) * (g_fingInv ? -1.f : 1.f);
  V3f pn = Vm(Vc(l, dM), sgn);                                          // direction de la paume
  static const float kMax[3] = { 55.f, 70.f, 45.f };                    // flexion maximale des 3 articulations (deg)
  for (int i = 0; i < 4; ++i) {
    int f = A.ord[i]; float c = pose ? fs[hnd][i] * g_fingAmp : (i == 0 ? ct[hnd] - 0.35f * cg[hnd] * (1.f - ct[hnd]) : cg[hnd]) * g_fingAmp;   // index : legerement redresse quand il pointe
    if (c > -0.01f && c < 0.01f) continue; if (c > 1.2f) c = 1.2f;
    for (int j = 0; j < 3; ++j) {
      M3 R = AxisAngle(l, sgn * kMax[j] * kDeg2Rad * c);
      V3f pv = BonePos(data, A.fing[f][j]);
      for (int q = j; q < 4; ++q) RotateBone(data, A.fing[f][q], R, pv);
    }
  }
  // pouce : se rabat en travers de la paume, vers la base du majeur (decalee du cote paume)
  float ct2 = pose ? fminf(fs[hnd][4] * g_fingAmp, 1.f) : fminf(cg[hnd] * g_fingAmp, 1.f) + ct[hnd] * 0.2f; if (ct2 > 1.f) ct2 = 1.f;
  if (ct2 > 0.f) {
    V3f mb = P(A.ord[1], 0); float seg = Vl(Vs(P(A.ord[1], 2), P(A.ord[1], 1)));
    V3f target = Va(mb, Vm(pn, seg * 0.6f));
    static const float kW[3] = { 0.4f, 0.6f, 0.6f };
    for (int j = 0; j < 3; ++j) {
      V3f pv = BonePos(data, A.fing[4][j]);
      V3f d = Vn(Vs(BonePos(data, A.fing[4][j + 1]), pv)), t = Vn(Vs(target, pv));
      if (Vl(d) < 0.5f || Vl(t) < 0.5f) continue;
      V3f bl = Vn(Va(Vm(d, 1.f - kW[j] * ct2), Vm(t, kW[j] * ct2)));
      M3 R = ArcRot(d, bl);
      for (int q = j; q < 4; ++q) RotateBone(data, A.fing[4][q], R, pv);
    }
  }
}

static bool SameBytes(const void* p, const void* ref, size_t n) { __try { return memcmp(p, ref, n) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
static int g_cacheOff = -2;   // decalage (dans l'entite) du pointeur vers le cache d'os ; -1 = introuvable
static float* CacheOf(void* ent) { if (g_cacheOff < 0) return nullptr; float* c = *(float**)((char*)ent + g_cacheOff); return ((uintptr_t)c > 0x10000) ? c : nullptr; }

static float g_lastProc[6][128 * 12];   // derniere sortie traitee, par modele : evite d'appliquer deux fois la meme IK
static void* g_noArms[64]; static int g_nNoArms = 0;   // modeles deja examines sans os de bras
static float g_snapO[128 * 12], g_snapP[128 * 12]; static bool g_snapOk = false; static const ArmDef* g_snapArms = nullptr;   // os du viewmodel : d'origine (jeu) et poses (manettes)

// L'arme (entite separee, fixee a la main du modele d'origine) : on lui applique le deplacement rigide poignet d'origine -> poignet pose.
static bool g_bowFlip = true; static float g_bowReach = 30.f * 0.3937f, g_bowGain = 1.5f; static int g_bowStrBone = -1; static int g_bowHide = 0; static unsigned g_bowHideMask = 0;
void View_SetBowHideMask(unsigned m) { g_bowHideMask = m; }
static float g_bowCant = 0.f;   // inclinaison de l'arc tendu autour de la ligne de visee (degres)
void View_SetBowCant(float deg) { g_bowCant = deg; }
static float g_bowHandGap = 0.f;   // ecart main droite -> fleche/corde le long de la fleche (unites Source, positif = vers l'arc)
void View_SetBowHandGap(float cm) { g_bowHandGap = cm * 0.3937f; }
static float g_bowNockBack = 0.f;   // recul du point d'accroche de la corde le long de la fleche (unites Source)
void View_SetBowNock(float cm) { g_bowNockBack = cm * 0.3937f; }
static float g_bowPos[3] = {0, 0, 0};   // decalage de l'arc dans son propre repere (unites Source)
void View_SetBowPos(float x, float y, float z) { g_bowPos[0] = x * 0.3937f; g_bowPos[1] = y * 0.3937f; g_bowPos[2] = z * 0.3937f; }
static V3f BowGrip(const float* B) { return { B[3] + B[0]*g_bowPos[0] + B[1]*g_bowPos[1] + B[2]*g_bowPos[2], B[7] + B[4]*g_bowPos[0] + B[5]*g_bowPos[1] + B[6]*g_bowPos[2], B[11] + B[8]*g_bowPos[0] + B[9]*g_bowPos[1] + B[10]*g_bowPos[2] }; }
// Reglages dans la main par type d'arme : 0 epee (et haches, masses...), 1 dague droite, 2 baton, 3 bouclier, 4 dague gauche.
static float g_wRot[5][3] = {}, g_wPos[5][3] = {};   // degres ; unites Source dans le repere de l'arme
void View_SetWeaponAdj(int k, float rx, float ry, float rz, float px, float py, float pz) {
  if (k < 0 || k > 4) return;
  g_wRot[k][0] = rx; g_wRot[k][1] = ry; g_wRot[k][2] = rz;
  g_wPos[k][0] = px * 0.3937f; g_wPos[k][1] = py * 0.3937f; g_wPos[k][2] = pz * 0.3937f;
}
// Baton : dans l'animation du jeu il est tenu a deux mains et ne passe pas dans la paume droite. On translate le modele pour que son
// axe (grand cote de sa boite englobante) passe par le centre de la paume ; la position le long du manche reste celle du jeu.
static void CenterShaftInPalm(const char* sh, float* data, int nb, const ArmDef& A) {
  if (A.hand < 0 || A.knuckle < 0 || IsBadReadPtr(sh + 104, 24)) return;
  float mn[3], mx[3]; memcpy(mn, sh + 104, 12); memcpy(mx, sh + 116, 12);
  float ext[3]; for (int i = 0; i < 3; ++i) ext[i] = mx[i] - mn[i];
  int iB = 0; for (int i = 1; i < 3; ++i) if (ext[i] > ext[iB]) iB = i;
  int iM = iB == 0 ? 1 : 0; for (int i = 0; i < 3; ++i) if (i != iB && ext[i] > ext[iM]) iM = i;
  if (ext[iB] < 3.f * ext[iM]) return;   // pas un manche
  const char* b0 = sh + *(const int*)(sh + 0xA0); if (IsBadReadPtr(b0 + 96, 48)) return;
  const float* p2b = (const float*)(b0 + 96);   // modele -> os 0
  float c[3], l[3], d[3] = { 0, 0, 0 }, cw[3], aw[3]; for (int i = 0; i < 3; ++i) c[i] = 0.5f * (mn[i] + mx[i]); d[iB] = 1.f;
  for (int r = 0; r < 3; ++r) l[r] = p2b[r*4]*c[0] + p2b[r*4+1]*c[1] + p2b[r*4+2]*c[2] + p2b[r*4+3];
  for (int r = 0; r < 3; ++r) cw[r] = data[r*4]*l[0] + data[r*4+1]*l[1] + data[r*4+2]*l[2] + data[r*4+3];
  for (int r = 0; r < 3; ++r) l[r] = p2b[r*4]*d[0] + p2b[r*4+1]*d[1] + p2b[r*4+2]*d[2];
  for (int r = 0; r < 3; ++r) aw[r] = data[r*4]*l[0] + data[r*4+1]*l[1] + data[r*4+2]*l[2];
  V3f axis = Vn({ aw[0], aw[1], aw[2] });
  V3f hp = BonePos(g_snapP, A.hand), kp = BonePos(g_snapP, A.knuckle), pc = Va(hp, Vm(Vs(kp, hp), g_palm));
  V3f v = Vs(pc, { cw[0], cw[1], cw[2] });
  V3f t = Vs(v, Vm(axis, v.x*axis.x + v.y*axis.y + v.z*axis.z));
  if (Vl(t) > 20.f) return;
  for (int b = 0; b < nb; ++b) { float* m = data + b*12; m[3] += t.x; m[7] += t.y; m[11] += t.z; }
  static int nl = 0; if (nl < 3) { ++nl; Log("View: baton recentre dans la paume (ecart corrige %.1f unites)", Vl(t)); }
}

static float g_swordPos[3] = {};   // decalage de l arme de melee dans la main (unites Source, repere de l arme)
void View_SetSwordPos(float x, float y, float z) { g_swordPos[0] = x * 0.3937f; g_swordPos[1] = y * 0.3937f; g_swordPos[2] = z * 0.3937f; }
static float g_bowRot[2][3] = {};   // [0 = arc en main, 1 = corde tiree][X, Y, Z] (degres, repere de l'arc)
void View_SetBowRot(int drawn, float x, float y, float z) { float* r = g_bowRot[drawn & 1]; r[0] = x; r[1] = y; r[2] = z; }
// Tourne tout l'arc de (X, Y, Z) degres dans son propre repere (os 0), autour du pivot.
static void BowLocalRot(float* data, int nb, const float* rot, V3f pv) {
  if (rot[0] == 0.f && rot[1] == 0.f && rot[2] == 0.f) return;
  float a = rot[0] * kDeg2Rad, b = rot[1] * kDeg2Rad, y = rot[2] * kDeg2Rad;
  M3 Rx = {{{1, 0, 0}, {0, cosf(a), -sinf(a)}, {0, sinf(a), cosf(a)}}};
  M3 Ry = {{{cosf(b), 0, sinf(b)}, {0, 1, 0}, {-sinf(b), 0, cosf(b)}}};
  M3 Rz = {{{cosf(y), -sinf(y), 0}, {sinf(y), cosf(y), 0}, {0, 0, 1}}};
  M3 Rl = Mul(Rz, Mul(Ry, Rx));
  M3 B, Bt; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { B.m[i][j] = data[i*4+j]; Bt.m[j][i] = data[i*4+j]; }
  M3 Rw = Mul(Mul(B, Rl), Bt);
  for (int i = 0; i < nb; ++i) RotateBone(data, i, Rw, pv);
}
void View_ConfigureBow(bool flip, float reachCm, float gain, int strBone, int hide) { g_bowHide = hide; g_bowFlip = flip; g_bowReach = fmaxf(reachCm, 5.f) * 0.3937f; g_bowGain = gain; g_bowStrBone = strBone; }
static float g_aimAxis[3] = {1, 0, 0}, g_aimHand[3] = {0, 0, 0}; static DWORD g_aimTick = 0;   // axe de l'arc (main droite visible -> poignee) et position de cette main, pour la fleche
// Axe et point de depart de la fleche dans le repere OpenXR (pour la ligne de visee et la direction du tir) : meme axe que l'arc et la fleche.
bool View_BowAxisXr(float o[3], float d[3]) {
  if (GetTickCount() - g_aimTick > 150 || !g_haveLast || !g_haveNeutral) return false;
  VrInput vi; if (!Xr_GetInput(&vi) || !vi.poseValid[1]) return false;
  M3 ry = RotY(-g_yaw0View); M3 game = AngleMatrix(0.f, g_lastBase[4], 0.f);
  M3 R = Mul(game, Mul(C, ry));   // vecteur OpenXR -> vecteur du jeu (comme HandPose) ; la transposee fait l'inverse
  V3f a = { g_aimAxis[0], g_aimAxis[1], g_aimAxis[2] };
  V3f x = Vn({ R.m[0][0]*a.x + R.m[1][0]*a.y + R.m[2][0]*a.z, R.m[0][1]*a.x + R.m[1][1]*a.y + R.m[2][1]*a.z, R.m[0][2]*a.x + R.m[1][2]*a.y + R.m[2][2]*a.z });
  if (Vl(x) < 0.5f) return false;
  const float gapM = (g_bowHandGap - g_bowNockBack) / g_unitsPerMeter;
  d[0] = x.x; d[1] = x.y; d[2] = x.z;
  for (int i = 0; i < 3; ++i) o[i] = vi.pos[1][i] + d[i] * gapM;
  return true;
}
static float g_handFrameAxis[3] = {1, 0, 0}; static DWORD g_handFrameTick = 0;   // axe avant reellement applique a la main (repere de tir) : c'est l'avant de l'arc tenu dans cette main
static DWORD g_nockTick = 0;   // derniere fois qu'une fleche encochee a ete placee
static float g_nockPos[3] = {0, 0, 0};   // position monde de la fleche encochee (VR), pour la faire partir de la
static bool g_nockOk = false;
static float g_bowDrawn[32 * 12]; static float g_bowDrawnMax = 0.f;   // pose "corde tendue a fond" de l'animation du jeu (repere de l'os 0)
static float g_bowRest[32 * 12]; static int g_bowRestN = 0; static bool g_bowRestOk = false, g_bowNocked = false; static float g_bowD0 = 0.f;   // forme de repos de l'arc, tirage
// Gachette pressee (ou relachee depuis moins de 600 ms) : les animations de tirage du jeu sont ignorees pour l'arc.
static DWORD g_trigTick = 0;
static bool BowTriggerHeld() {
  DWORD now = GetTickCount();
  { VrInput vin; if (Xr_GetInput(&vin) && (vin.trigger[0] > 0.2f || vin.trigger[1] > 0.2f)) g_trigTick = now; }
  return g_trigTick && now - g_trigTick < 600;
}
static DWORD g_bowSeen = 0;   // derniere fois qu'un arc tenu en main a ete traite
static float g_bowRel[12]; static bool g_bowRelOk = false;   // os 0 de l'arc dans le repere de l'os d'accroche (main d'origine), au repos
static DWORD g_shieldTick = 0;
bool View_ShieldHeld() { return g_shieldTick && GetTickCount() - g_shieldTick < 500; }
// Attaque lourde (armes de melee) : on laisse le jeu jouer son animation d'origine (bras, mains, arme, bouclier), sans aucune
// correction par les manettes. Elle commence avec la charge et finit quand la main d'origine est revenue a sa place de depart
// (2,5 s au plus apres la frappe).
static bool g_hfActive = false; static DWORD g_hfEnd = 0;
// Lancer d'un objet porte : meme principe (animation d'origine), jusqu'a ce que la main d'origine ne bouge plus (1,5 s au plus).
static bool g_thActive = false; static DWORD g_thStart = 0;
void View_StartThrow() { g_thActive = true; g_thStart = GetTickCount(); Log("View: lancer d'objet - animation d'origine du jeu"); }
// sortie d'une arme ou d'un sort : le jeu joue son animation d'origine (meme fin que le lancer : main revenue au calme, 1,5 s au plus)
// View_StartThrow sert de base ; l'arc est alors laisse lui aussi au jeu.
static DWORD g_prTick = 0;   // derniere image avec la parade aux touches
void View_SetParryAnim(bool on) { if (on) g_prTick = GetTickCount(); }
void View_StartDraw() { g_thActive = true; g_thStart = GetTickCount(); Log("View: sortie d'arme/sort - animation d'origine du jeu"); }
// Encochage a l'arc : le jeu amene la fleche du dos jusqu'a la corde avec sa main droite. Pendant cette phase (debut du tirage),
// les bras et l'arc restent a l'animation d'origine ; ensuite les manettes reprennent (tension, visee).
void View_SetNockAnim(bool on) { g_nockAnim = on; }
static const void* g_bowEnt = nullptr;   // l'arc du joueur (pour lire son animation)
static DWORD g_bowEntTick = 0;
static void NockUpdate() {
  // Des l'appui sur la gachette : le jeu amene la fleche du dos a l'arc (~1,1 s), puis le tend (sequence 1 ou 4), puis la corde
  // est prete (sequence 2) et les manettes reprennent. L'appui est lu sur la gachette elle-meme (et non sur BowTriggerHeld, qui
  // la garde 600 ms) : sinon les tirs en rafale ne sont pas vus. Relachee tot, le jeu finit quand meme le geste puis tire.
  static bool wasHeld = false, drawn = false; static DWORD &st = g_nkSt;
  const DWORD now = GetTickCount();
  VrInput vin; if (!Xr_GetInput(&vin)) return;
  const bool held = vin.trigger[1] > (wasHeld ? 0.3f : 0.5f), press = held && !wasHeld;
  wasHeld = held;
  if (!g_nockAnim || !g_bowEnt || now - g_bowEntTick > 1500) { g_nkActive = false; return; }
  int seq = -1;
  __try { seq = *(const int*)((const char*)g_bowEnt + 0x1878); } __except (EXCEPTION_EXECUTE_HANDLER) { g_nkActive = false; return; }
  if (press && seq != 2) { g_nkActive = true; drawn = false; st = now; Log("View: encochage - animation d'origine du jeu depuis la gachette (sequence %d)", seq); }
  if (!g_nkActive) return;
  if (seq == 1 || seq == 4) { drawn = true; return; }
  if ((drawn && (seq == 2 || now - st > 300)) || (!held && now - st >= 1800) || now - st >= 3000) {
    g_nkActive = false; Log("View: encochage - fin de l'animation d'origine (%lu ms, sequence %d)", now - st, seq);
  }
}
// parade aux touches : le jeu garde la main 250 ms apres le relachement (retour de l'arme)
static bool HeavyNative() {
  if (g_prTick && GetTickCount() - g_prTick >= 250) { g_prTick = 0; g_hfEnd = GetTickCount(); }
  unsigned seq; bool ch; unsigned long since;
  if (g_hfActive && !Input_HeavyState(&seq, &ch, &since)) { g_hfActive = false; g_hfEnd = GetTickCount(); }
  if (g_thActive && GetTickCount() - g_thStart > 1500) { g_thActive = false; g_hfEnd = GetTickCount(); }
  return g_hfActive || g_thActive || g_nkActive || g_prTick;
}
static void HeavyUpdate(V3f p) {   // p : main droite d'origine dans le repere du viewmodel
  if (g_thActive) {
    static V3f last = { 0, 0, 0 }; static DWORD calm = 0, st = 0;
    const DWORD t = GetTickCount();
    if (st != g_thStart) { st = g_thStart; last = p; calm = 0; }
    if (Vl(Vs(p, last)) < 0.15f) { if (!calm) calm = t; } else calm = 0;
    last = p;
    if (t - g_thStart > 500 && calm && t - calm > 150) { g_thActive = false; g_hfEnd = t; Log("View: fin de l'animation d'origine (%lu ms)", t - g_thStart); }
  }
  unsigned seq; bool ch; unsigned long since;
  if (!Input_HeavyState(&seq, &ch, &since)) return;
  static unsigned cur = 0; static V3f ref = { 0, 0, 0 }; static DWORD calm = 0;
  const DWORD now = GetTickCount();
  if (seq != cur) { cur = seq; ref = p; calm = 0; if (ch) { g_hfActive = true; Log("View: attaque lourde - animation d'origine du jeu"); } }
  if (!g_hfActive) return;
  if (ch) { calm = 0; return; }
  if (since > 350 && Vl(Vs(p, ref)) < 2.5f) { if (!calm) calm = now; } else calm = 0;
  if ((calm && now - calm > 150) || since > 2500) {
    g_hfActive = false; g_hfEnd = now;
    Log("View: attaque lourde - fin de l'animation (%lu ms apres la charge%s)", (unsigned long)since, since > 2500 ? ", duree maximale" : "");
  }
}

// Tension reelle de la corde, lue sur l'animation de l'arc du jeu. Sequences de Bow_Long relevees : 1 = tension (~0,99 s),
// 2 = tendue ; 4 et 5 = les memes pour un tir enchaine avec Archerie 3 (~0,51 s) ; 3 = repos.
bool View_BowDraw(float* frac, bool* fast) {
  static int last = -1; static DWORD since = 0; static bool quick = false;
  const DWORD now = GetTickCount();
  if (!g_bowEnt || now - g_bowEntTick > 1000) { last = -1; return false; }
  int seq = -1;
  __try { seq = *(const int*)((const char*)g_bowEnt + 0x1878); } __except (EXCEPTION_EXECUTE_HANDLER) { g_bowEnt = nullptr; return false; }
  if (seq < 0 || seq > 5) return false;
  if (seq != last) { last = seq; since = now; if (seq == 1 || seq == 2) quick = false; else if (seq == 4 || seq == 5) quick = true; }
  *fast = quick;
  if (seq == 2 || seq == 5) *frac = 1.f;
  else if (seq == 1 || seq == 4) *frac = fminf(fmaxf((now - since) / (seq == 4 ? 510.f : 990.f), 0.02f), 0.98f);
  else *frac = 0.f;
  return true;
}
static void WeaponFix(void* ent, float* out, int nMax, bool isArrow, bool isBow, bool isShield = false, int kind = 0) {
  if (!g_snapOk || !g_snapArms) return;
  if (g_nkActive && ((isBow && ent == g_bowEnt) || isArrow)) { if (isBow) g_bowSeen = g_bowEntTick = GetTickCount(); return; }   // seul l'arc du joueur : d'autres arcs de la scene (sol, PNJ) faisaient clignoter l'animation
  if (HeavyNative() && (g_thActive || (!isBow && !isArrow))) return;
  if (isArrow) {   // seule la fleche de l'arc tendu va dans la main : une fleche au sol sous les pieds (a moins de 40 unites des bras) y etait aussi placee
    float fr = 0.f; bool fa = false; static DWORD lastDraw = 0; const DWORD nw = GetTickCount();
    if (View_BowDraw(&fr, &fa) && fr > 0.f) lastDraw = nw;
    if (nw - lastDraw > 600) return;
  }
  void* hdr = g_getModelPtr(ent, nullptr);
  char* sh = hdr ? *(char**)hdr : nullptr;
  if (!sh) return;
  int nb = *(int*)(sh + 0x9C); if (nb > 128) nb = 128;
  if (out && nb > nMax) nb = nMax;
  float* cache = CacheOf(ent);
  float* data = out ? out : cache;
  if (!data || nb < 1) return;
  // memoire par entite : si les os sont ceux qu'on a deja produits, on ne les retraite pas (pas de double application)
  struct Memo { void* ent = nullptr; int hand = 0; float bones[32 * 12]; };
  static Memo memo[64]; static int nMemo = 0, memoNext = 0;
  if (nb > 32) nb = 32;
  size_t bytes = (size_t)nb * 48;
  Memo* mm = nullptr;
  for (int i = 0; i < nMemo; ++i) if (memo[i].ent == ent) mm = &memo[i];
  if (mm && SameBytes(data, mm->bones, bytes)) { if (out && cache && cache != out) memcpy(cache, out, bytes); return; }
  V3f wp = BonePos(data, 0);
  int best = -1, bestBone = -1; float bd = 1e30f;   // os du bras (d'origine) le plus proche de l'origine de l'arme = os d'accroche
  for (int h = 0; h < 2; ++h) {
    const ArmDef& A = g_snapArms[h];
    if (A.sh < 0) continue;
    for (int q = 0; q < A.nSh; ++q) {
      int k = A.subSh[q];
      float d = Vl(Vs(wp, BonePos(g_snapO, k)));
      if (d < bd) { bd = d; best = h; bestBone = k; }
    }
  }
  if (isShield) {   // bouclier (modele items\armors\shield*) : toujours sur la main gauche ; seul celui du joueur est proche de sa main d'origine
    const ArmDef& L = g_snapArms[0]; if (L.sh < 0) return;
    best = 0; bestBone = L.hand >= 0 ? L.hand : L.wr; bd = Vl(Vs(wp, BonePos(g_snapO, bestBone)));
    static DWORD lg = 0; static int nl = 0; DWORD nw = GetTickCount();
    if (nw - lg > 3000 && nl < 60) { lg = nw; ++nl; Log("View: bouclier %p a %.1f unites de la main gauche d'origine (%s)", ent, bd, bd > 30.f ? "laisse en place" : "accroche a la main"); }
    if (bd > 30.f) return;
    g_shieldTick = nw;
  }
  if (bestBone < 0 || bd > 40.f) return;   // pendant l'encochage la fleche part du dos : bien plus loin que 40 unites des bras   // 40 unites (~1 m) : sinon arme au sol / portee par un PNJ
  // Une arme tenue colle a la main d'origine (3 a 4 unites). Une epee au sol regardee en baissant les yeux passe sous les 40
  // unites du bras (11 a 57 constates) et sautait devant le torse : il faut avoir ete pres de la main (ou l'avoir ete il y a
  // moins de 1,5 s, pour les animations et les rotations brusques). Le baton garde de la marge (origine loin de la poignee).
  if (!isArrow) {
    float dh = 1e30f;
    for (int h = 0; h < 2; ++h) { const ArmDef& A = g_snapArms[h]; const int hb = A.hand >= 0 ? A.hand : A.wr; if (A.sh >= 0 && hb >= 0) dh = fminf(dh, Vl(Vs(wp, BonePos(g_snapO, hb)))); }
    static void* heldEnt[32] = {}; static DWORD heldT[32] = {}; static int heldNext = 0;
    int k = -1; for (int i = 0; i < 32; ++i) if (heldEnt[i] == ent) k = i;
    const DWORD nw = GetTickCount();
    // Arc tendu : l'animation du jeu eloigne sa main d'origine de l'arc (26 unites constates) ; sans cela l'arc etait laisse au
    // placement du jeu pendant une demi-seconde (il pivotait puis revenait).
    if (isBow && k >= 0 && BowTriggerHeld()) heldT[k] = nw;
    if (dh < (kind == 2 ? 24.f : 10.f)) { if (k < 0) { k = heldNext; heldNext = (heldNext + 1) % 32; heldEnt[k] = ent; } heldT[k] = nw; }
    else if (k < 0 || nw - heldT[k] > 1500) {
      static void* said = nullptr; if (said != ent) { said = ent; Log("View: arme %p laissee en place, a %.0f unites de la main (au sol ou portee par un autre)", ent, dh); }
      return;
    }
  }
  if (!isBow && !isArrow && !isShield) {   // epee, dague... : accroche toujours a l'os de la main (l'os le plus proche pouvait etre un doigt ou
                              // l'avant-bras ; pendant les animations du jeu (parade) l'arme tournait alors par rapport a la main)
    const ArmDef& A = g_snapArms[best];
    int hb = A.hand >= 0 ? A.hand : A.wr;
    static int lastHb[2] = { -2, -2 }; if (hb != lastHb[best]) { lastHb[best] = hb; Log("View: arme de melee accrochee a l'os %d (main %d, os le plus proche %d)", hb, best, bestBone); }
    if (hb >= 0) bestBone = hb;
  }
  if (isBow) {   // accroche a l'os de la main (pilote par la manette seule) : l'os le plus proche pouvait etre un doigt ou l'avant-bras,
                 // que l'animation de tirage/relachement du jeu deplace -> l'arc glissait hors de la main
    const ArmDef& A = g_snapArms[best]; int hb = A.hand >= 0 ? A.hand : A.wr;
    static int lastHb = -2; if (hb != lastHb) { lastHb = hb; Log("View: arc accroche a l'os %d (main %d, os le plus proche %d)", hb, best, bestBone); }
    if (hb >= 0) bestBone = hb;
  }
  if (isBow) {   // pendant le tirage, l'animation deplace l'arc : on garde l'os d'accroche choisi au repos
    static int restBone = -1, restHand = -1;
    if (!BowTriggerHeld() && !(GetTickCount() - g_nockTick < 150)) { restBone = bestBone; restHand = best; }
    else if (restBone >= 0) { bestBone = restBone; best = restHand; }
  }
  if (isArrow) {   // fleche encochee : posee sur la main droite, pointee vers la main gauche (arc tenu a gauche)
    float oR[3], oL[3]; M3 mR, mL;
    if (HandPose(1, oR, mR) && HandPose(0, oL, mL)) {
      V3f f = Vn({ oL[0]-oR[0], oL[1]-oR[1], oL[2]-oR[2] });
      V3f hp0 = { oR[0], oR[1], oR[2] };
      if (GetTickCount() - g_aimTick < 120) { f = { g_aimAxis[0], g_aimAxis[1], g_aimAxis[2] }; hp0 = { g_aimHand[0], g_aimHand[1], g_aimHand[2] }; oR[0] = hp0.x; oR[1] = hp0.y; oR[2] = hp0.z; }   // meme axe et meme main que l'arc
      if (Vl(f) > 0.5f) {
        V3f y = Vn(Vc({0, 0, 1}, f)); if (Vl(y) < 0.1f) y = { 0, 1, 0 };   // repere Source : x avant, y gauche, z haut
        V3f z = Vc(f, y);
        float* m = data;
        m[0] = f.x; m[4] = f.y; m[8] = f.z;
        m[1] = y.x; m[5] = y.y; m[9] = y.z;
        m[2] = z.x; m[6] = z.y; m[10] = z.z;
        m[3] = oR[0] + f.x * g_bowHandGap; m[7] = oR[1] + f.y * g_bowHandGap; m[11] = oR[2] + f.z * g_bowHandGap;   // ecart main droite -> fleche (axe de la fleche)
        g_nockTick = GetTickCount();
        g_nockPos[0] = m[3]; g_nockPos[1] = m[7]; g_nockPos[2] = m[11]; g_nockOk = true;
        if (!mm) { if (nMemo < 64) mm = &memo[nMemo++]; else { mm = &memo[memoNext]; memoNext = (memoNext + 1) % 64; } mm->ent = ent; }
        if (mm) { mm->hand = 1; memcpy(mm->bones, data, bytes); }
        if (out && cache && cache != out) memcpy(cache, out, bytes);
      }
    }
    return;
  }
  const float* O = g_snapO + bestBone * 12; const float* P = g_snapP + bestBone * 12;
  if (isBow) { g_bowSeen = GetTickCount(); g_bowEnt = ent; g_bowEntTick = g_bowSeen; }
  bool bowHeld = isBow && BowTriggerHeld();
  if (isBow) {   // position de l'arc par rapport a la main : memorisee au repos, figee quand la gachette est pressee
    const float* B0 = data;
    float rel[12];   // O^-1 * B0
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) rel[r*4+c] = O[0*4+r]*B0[0*4+c] + O[1*4+r]*B0[1*4+c] + O[2*4+r]*B0[2*4+c];
      rel[r*4+3] = O[0*4+r]*(B0[3]-O[3]) + O[1*4+r]*(B0[7]-O[7]) + O[2*4+r]*(B0[11]-O[11]);
    }
    if (!bowHeld && !(GetTickCount() - g_nockTick < 150)) { memcpy(g_bowRel, rel, sizeof rel); g_bowRelOk = true; }
    else if (g_bowRelOk) {
      float nb0[12];   // os 0 voulu = O * relRepos
      for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) nb0[r*4+c] = O[r*4+0]*g_bowRel[0*4+c] + O[r*4+1]*g_bowRel[1*4+c] + O[r*4+2]*g_bowRel[2*4+c];
        nb0[r*4+3] = O[r*4+3] + O[r*4+0]*g_bowRel[3] + O[r*4+1]*g_bowRel[7] + O[r*4+2]*g_bowRel[11];
      }
      // D = nb0 * B0^-1, applique a tous les os (deplacement rigide)
      M3 D; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) D.m[i][j] = nb0[i*4+0]*B0[j*4+0] + nb0[i*4+1]*B0[j*4+1] + nb0[i*4+2]*B0[j*4+2];
      float dp[3] = { nb0[3] - B0[3], nb0[7] - B0[7], nb0[11] - B0[11] };
      V3f pv = { B0[3], B0[7], B0[11] };
      for (int b = 0; b < nb; ++b) { RotateBone(data, b, D, pv); float* m = data + b*12; m[3] += dp[0]; m[7] += dp[1]; m[11] += dp[2]; }
    }
  }
  if (!isBow && !isArrow) {   // epee, dague... : position dans la main memorisee par arme, seulement quand elle est immobile et hors action ;
    // ensuite toujours appliquee : les animations du jeu (garde, coups, charge) ne font plus tourner l'arme dans la main.
    struct Rel { void* ent = nullptr; int hand = -1; float rest[12], last[12], calm[12]; DWORD since = 0, idle = 0; float calmDiff = 1e9f; bool ok = false; };
    // position connue par modele et par main : reprise aussitot par toute nouvelle arme identique
    struct Known { const char* sh = nullptr; int hand = -1; float rest[12]; };
    static Known known[16]; static int nKnown = 0, knownNext = 0;
    Known* kn = nullptr; for (int i = 0; i < nKnown; ++i) if (known[i].sh == sh && known[i].hand == best) kn = &known[i];
    auto remember = [&](const float* r) {
      if (!kn) { if (nKnown < 16) kn = &known[nKnown++]; else { kn = &known[knownNext]; knownNext = (knownNext + 1) % 16; } kn->sh = sh; kn->hand = best; }
      memcpy(kn->rest, r, sizeof kn->rest);
    };
    static Rel rels[32]; static int nRel = 0, relNext = 0; static DWORD actTick = 0;   // plusieurs armes de melee sont traitees a chaque image
    DWORD now = GetTickCount();
    bool act = Input_GestureHeld() || (g_hfEnd && now - g_hfEnd < 600);
    { VrInput vin; if (Xr_GetInput(&vin) && (vin.trigger[0] > 0.2f || vin.trigger[1] > 0.2f)) act = true; }
    if (act) actTick = now;
    const bool frozen = actTick && now - actTick < 700;
    Rel* re = nullptr;
    for (int i = 0; i < nRel; ++i) if (rels[i].ent == ent) re = &rels[i];
    if (!re) { if (nRel < 32) re = &rels[nRel++]; else { re = &rels[relNext]; relNext = (relNext + 1) % 32; } *re = Rel(); re->ent = ent; re->hand = best; }
    if (re->hand != best) { *re = Rel(); re->ent = ent; re->hand = best; }   // la memoire d'une main ne vaut pas pour l'autre
    const float* B0 = data; float rel[12];   // O^-1 * B0
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) rel[r*4+c] = O[0*4+r]*B0[0*4+c] + O[1*4+r]*B0[1*4+c] + O[2*4+r]*B0[2*4+c];
      rel[r*4+3] = O[0*4+r]*(B0[3]-O[3]) + O[1*4+r]*(B0[7]-O[7]) + O[2*4+r]*(B0[11]-O[11]);
    }
    float diff = 0.f; for (int k = 0; k < 12; ++k) diff = fmaxf(diff, fabsf(rel[k] - re->last[k]) * ((k & 3) == 3 ? 0.05f : 1.f));
    // une dague tenue est a quelques unites de sa main ; plus loin, c'est l'animation de sortie (ou l'autre main) : a ne pas memoriser
    const bool held = kind != 1 || rel[3]*rel[3] + rel[7]*rel[7] + rel[11]*rel[11] < 64.f;
    if (act || re->since == 0 || diff > 0.02f) { memcpy(re->last, rel, sizeof rel); re->since = now; }
    else if (held && !frozen && now - re->since > 400) { if (!re->ok) Log("View: arme de melee %p - position dans la main memorisee", ent); memcpy(re->rest, rel, sizeof rel); re->ok = true; remember(rel); }
    // La dague gauche bouge sans arret au repos : elle n'etait jamais "immobile", donc jamais memorisee, et se decalait.
    // On reprend la position connue ; sinon, apres 1,5 s sans action, l'instant le plus calme observe.
    if (act || frozen) { re->idle = 0; re->calmDiff = 1e9f; }
    else {
      if (!re->idle) re->idle = now;
      if (held && diff < re->calmDiff) { re->calmDiff = diff; memcpy(re->calm, rel, sizeof rel); }
    }
    if (!re->ok && kn) { memcpy(re->rest, kn->rest, sizeof rel); re->ok = true; }
    else if (!re->ok && re->idle && now - re->idle > 1500 && re->calmDiff < 1e8f) {
      memcpy(re->rest, re->calm, sizeof rel); re->ok = true; remember(re->calm);
      Log("View: arme de melee %p (main %d) - position prise a l'instant le plus calme", ent, best);
    }
    if (re->ok) {
      float nb0[12];   // os 0 voulu = O * relRepos
      for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) nb0[r*4+c] = O[r*4+0]*re->rest[0*4+c] + O[r*4+1]*re->rest[1*4+c] + O[r*4+2]*re->rest[2*4+c];
        nb0[r*4+3] = O[r*4+3] + O[r*4+0]*re->rest[3] + O[r*4+1]*re->rest[7] + O[r*4+2]*re->rest[11];
      }
      M3 D; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) D.m[i][j] = nb0[i*4+0]*B0[j*4+0] + nb0[i*4+1]*B0[j*4+1] + nb0[i*4+2]*B0[j*4+2];
      float dp[3] = { nb0[3] - B0[3], nb0[7] - B0[7], nb0[11] - B0[11] };
      V3f pv = { B0[3], B0[7], B0[11] };
      for (int b = 0; b < nb; ++b) { RotateBone(data, b, D, pv); float* m = data + b*12; m[3] += dp[0]; m[7] += dp[1]; m[11] += dp[2]; }
    }
  }
  float R[3][3];
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) R[i][j] = P[i*4+0]*O[j*4+0] + P[i*4+1]*O[j*4+1] + P[i*4+2]*O[j*4+2];   // Rp * Ro^T
  float po[3] = { O[3], O[7], O[11] }, pp[3] = { P[3], P[7], P[11] }, tr[3];
  for (int i = 0; i < 3; ++i) tr[i] = pp[i] - (R[i][0]*po[0] + R[i][1]*po[1] + R[i][2]*po[2]);
  for (int b = 0; b < nb; ++b) {
    float* m = data + b*12; float nm[12];
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) nm[r*4+c] = R[r][0]*m[0*4+c] + R[r][1]*m[1*4+c] + R[r][2]*m[2*4+c];
      nm[r*4+3] = R[r][0]*m[3] + R[r][1]*m[7] + R[r][2]*m[11] + tr[r];
    }
    memcpy(m, nm, sizeof nm);
  }
  if (!isBow && !isArrow) {   // bouclier et armes de melee : placement reglable par type d'arme
    const int k = isShield ? 3 : (kind == 1 && best == 0 ? 4 : kind);   // les deux dagues ont chacune leurs reglages
    if (k == 2 && best == 1) CenterShaftInPalm(sh, data, nb, g_snapArms[best]);
    BowLocalRot(data, nb, g_wRot[k], BonePos(data, 0));   // rotation autour de l'origine de l'arme (la poignee), dans son repere
    const float* p = g_wPos[k];
    if (p[0] != 0.f || p[1] != 0.f || p[2] != 0.f) {
      const float* B = data; float t[3] = { B[0]*p[0] + B[1]*p[1] + B[2]*p[2], B[4]*p[0] + B[5]*p[1] + B[6]*p[2], B[8]*p[0] + B[9]*p[1] + B[10]*p[2] };
      for (int b = 0; b < nb; ++b) { float* m = data + b*12; m[3] += t[0]; m[7] += t[1]; m[11] += t[2]; }
    }
  }
  if (Trace_On()) {   // test : ou est l'arme par rapport a l'os de la main qui la tient (doit rester constant)
    struct W { void* ent; float off[3]; DWORD next; };
    static W ws[16]; static int nws = 0, wn = 0;
    W* w = nullptr; for (int i = 0; i < nws; ++i) if (ws[i].ent == ent) w = &ws[i];
    const DWORD nwT = GetTickCount();
    const float* Hm = g_snapP + bestBone * 12;
    const V3f wp = BonePos(data, 0), hp = BonePos(g_snapP, bestBone), d = Vs(wp, hp);
    const float loc[3] = { Hm[0]*d.x + Hm[4]*d.y + Hm[8]*d.z, Hm[1]*d.x + Hm[5]*d.y + Hm[9]*d.z, Hm[2]*d.x + Hm[6]*d.y + Hm[10]*d.z };
    float jump = 0.f;
    if (!w) { if (nws < 16) w = &ws[nws++]; else { w = &ws[wn]; wn = (wn + 1) % 16; } w->ent = ent; w->next = 0; }
    else jump = fabsf(loc[0]-w->off[0]) + fabsf(loc[1]-w->off[1]) + fabsf(loc[2]-w->off[2]);
    const bool bad = jump > 3.f;
    if (bad || (int)(nwT - w->next) >= 0) {
      w->next = nwT + 500;
      char nm[65] = ""; void* h2 = g_getModelPtr(ent, nullptr); char* s2 = h2 ? *(char**)h2 : nullptr; if (s2) { memcpy(nm, s2 + 12, 64); nm[64] = 0; }
      Trace("ARME %s ent=%p main=%c os=%d dans-la-main(%.1f %.1f %.1f) distance %.1f%s", nm, ent, best ? 'D' : 'G', bestBone, loc[0], loc[1], loc[2], Vl(d),
            bad ? "  <== ANOMALIE l'arme a saute dans la main" : "");
      if (bad) Trace_RequestShot("arme_saut");
    }
    w->off[0] = loc[0]; w->off[1] = loc[1]; w->off[2] = loc[2];
  }
  if (!isBow && !isArrow && !isShield) {   // DIAG epee : axes de l'arme dans le repere de la manette (constants si l'arme suit la manette)
    static DWORD nextD = 0; DWORD nw = GetTickCount();
    float o[3]; M3 Mh;
    if (nw >= nextD && HandPose(best, o, Mh)) {
      nextD = nw + 500;
      const float* m = data; float ax[3][3];
      for (int c = 0; c < 3; ++c) for (int k = 0; k < 3; ++k)   // colonne c de l'os 0 exprimee dans le repere manette : M^T * col
        ax[c][k] = Mh.m[0][k]*m[0*4+c] + Mh.m[1][k]*m[1*4+c] + Mh.m[2][k]*m[2*4+c];
      float ph[3];   // colonne X de l'os d'accroche pose (P) dans le repere manette
      for (int k = 0; k < 3; ++k) ph[k] = Mh.m[0][k]*P[0] + Mh.m[1][k]*P[4] + Mh.m[2][k]*P[8];
      float oh[3];   // colonne X de l'os d'accroche d'origine (O, anime par le jeu) dans le repere manette
      for (int k = 0; k < 3; ++k) oh[k] = Mh.m[0][k]*O[0] + Mh.m[1][k]*O[4] + Mh.m[2][k]*O[8];
      Log("View: DIAG epee %s os=%d main=%d ent=%p X(%.2f %.2f %.2f) Z(%.2f %.2f %.2f) | main posee X(%.2f %.2f %.2f) | main jeu X(%.2f %.2f %.2f)",
          Input_GestureHeld() ? "ACTION" : "repos", bestBone, best, ent,
          ax[0][0], ax[0][1], ax[0][2], ax[2][0], ax[2][1], ax[2][2], ph[0], ph[1], ph[2], oh[0], oh[1], oh[2]);
    }
  }
  if (isBow && !(GetTickCount() - g_nockTick < 150)) {   // arc en main : correction d'orientation reglable (autour de la main gauche)
    float oL[3]; M3 mL; V3f pv = BonePos(data, 0);
    pv = BowGrip(data);
    (void)oL; (void)mL; HandPose(0, oL, mL);
    BowLocalRot(data, nb, g_bowRot[0], pv);
  }
  if (isBow && GetTickCount() - g_nockTick < 150) {   // corde tendue : l'arc s'aligne sur l'axe main droite -> main gauche (comme la fleche)
    float oR[3], oL[3]; M3 mR, mL;
    if (HandPose(1, oR, mR) && HandPose(0, oL, mL)) {
      V3f f = Vn({ oL[0]-oR[0], oL[1]-oR[1], oL[2]-oR[2] });
      V3f hv = { oR[0], oR[1], oR[2] };   // la corde reste sur la manette : les reglages de position de la main droite arc tendu decalent la main par rapport a elle
      V3f c = Vn({ mL.m[0][0], mL.m[1][0], mL.m[2][0] });   // avant actuel de l'arc = avant de la manette gauche...
      if (GetTickCount() - g_handFrameTick < 100) c = { g_handFrameAxis[0], g_handFrameAxis[1], g_handFrameAxis[2] };   // ...sauf pendant le tir : la main est deja tournee sur l'axe de visee, l'arc la suit (sinon la rotation est comptee deux fois)
      if (Vl(f) > 0.5f && Vl(c) > 0.5f) {
        V3f pv = BowGrip(data);   // pivot = poignee de l'arc (os 0 + decalage reglable) : elle reste dans la main
        { V3f fg = Vs(pv, hv); if (Vl(fg) > 5.f) f = Vn(fg); g_aimAxis[0] = f.x; g_aimAxis[1] = f.y; g_aimAxis[2] = f.z; g_aimHand[0] = hv.x; g_aimHand[1] = hv.y; g_aimHand[2] = hv.z; g_aimTick = GetTickCount(); }   // axe du jeu = de la main droite vers la POIGNEE (pas vers la manette gauche) : la corde passe ainsi toujours par la main
        M3 R2 = ArcRot(c, f);
        for (int b = 0; b < nb; ++b) RotateBone(data, b, R2, pv);
        // Inclinaison : l'arc tourne autour de la ligne de visee pour que ses branches restent verticales (+ Cant degres),
        // quelle que soit la facon dont la manette gauche est tenue.
        if (g_bowRestOk && nb == g_bowRestN && nb > 20) {
          const float* M0 = data; const float* t1 = g_bowRest + 10*12; const float* t2 = g_bowRest + 20*12;
          float ul[3] = { t1[3]-t2[3], t1[7]-t2[7], t1[11]-t2[11] };   // axe des branches (repere de l'os 0)
          V3f u = { M0[0]*ul[0] + M0[1]*ul[1] + M0[2]*ul[2], M0[4]*ul[0] + M0[5]*ul[1] + M0[6]*ul[2], M0[8]*ul[0] + M0[9]*ul[1] + M0[10]*ul[2] };
          // Loupe ouverte : l'arc se penche (haut vers la droite, poignee dans la main) pour que sa branche ne barre pas la cible.
          static float lensCant = 0.f; static DWORD lensT = 0;
          if (GetTickCount() - lensT > 150) lensCant = 0.f;   // nouvel encochage : on ne reprend pas l'inclinaison laissee par la loupe au tir precedent
          { const DWORD nw = GetTickCount(); const float want0 = Input_Zoom() ? 35.f : 0.f, step = fminf((float)(nw - lensT), 50.f) * 0.25f;   // 35 degres en ~0,15 s
            if (nw != lensT) { lensCant += fmaxf(-step, fminf(step, want0 - lensCant)); lensT = nw; } }
          V3f up = Vn(Vs(u, Vm(f, Vd(u, f))));
          V3f want = Vn(Vs({0, 0, 1}, Vm(f, f.z)));
          if (Vl(up) > 0.5f && Vl(want) > 0.5f) {
            float ca = (g_bowCant + lensCant) * kDeg2Rad, cc = cosf(ca), ss = sinf(ca);
            V3f side = Vc(f, want); want = Vn(Va(Vm(want, cc), Vm(side, ss)));
            M3 R4 = ArcRot(up, want);
            for (int b = 0; b < nb; ++b) RotateBone(data, b, R4, pv);
          }
        }
        BowLocalRot(data, nb, g_bowRot[1], pv);   // corde tiree : correction d'orientation reglable
      }
      // Pose de tirage du jeu (fixe) : memorisee relative a l'os 0, on garde celle ou la corde est la plus reculee.
      if (g_bowRestOk && nb == g_bowRestN && nb > 21) {
        const float* M0 = data; float tmp[32 * 12];
        for (int i = 0; i < nb; ++i) {
          const float* m = data + i*12; float* rl = tmp + i*12;
          for (int r = 0; r < 3; ++r) {
            for (int c2 = 0; c2 < 3; ++c2) rl[r*4+c2] = M0[0*4+r]*m[0*4+c2] + M0[1*4+r]*m[1*4+c2] + M0[2*4+r]*m[2*4+c2];
            rl[r*4+3] = M0[0*4+r]*(m[3]-M0[3]) + M0[1*4+r]*(m[7]-M0[7]) + M0[2*4+r]*(m[11]-M0[11]);
          }
        }
        float dz = 0.f; for (int k = 0; k < 3; ++k) { float e = tmp[11*12 + k*4+3] - g_bowRest[11*12 + k*4+3]; dz += e*e; }
        dz = sqrtf(dz);
        if (dz > g_bowDrawnMax + 0.05f) { g_bowDrawnMax = dz; memcpy(g_bowDrawn, tmp, sizeof(float) * 12 * nb);
          static int nlog = 0; if (nlog++ < 3) Log("View: arc - pose de tirage du jeu memorisee (corde reculee de %.1f)", dz); }
      }
      // Animation de tirage du jeu remplacee : on remet les branches au repos, puis on les fait plier selon l'ecartement des mains.
      if (g_bowRestOk && nb == g_bowRestN) {
        const float* M0 = data;
        float dH = Vl(Vs({ oL[0], oL[1], oL[2] }, { oR[0], oR[1], oR[2] }));
        if (!g_bowNocked) g_bowD0 = dH;
        bool useDrawn = g_bowDrawnMax > 5.f;
        float tt = fminf(fmaxf(dH - g_bowD0, 0.f) / g_bowReach, 1.f) * g_bowGain;   // 0 = repos, 1 = pose de tirage du jeu
        if (tt > 2.f) tt = 2.f;
        for (int i = 1; i < nb; ++i) {
          float bl[12]; const float* rl = g_bowRest + i*12; float* m = data + i*12;
          if (useDrawn) { const float* dr = g_bowDrawn + i*12; for (int k = 0; k < 12; ++k) bl[k] = rl[k] + (dr[k] - rl[k]) * tt; rl = bl; }
          for (int r = 0; r < 3; ++r) {
            for (int c2 = 0; c2 < 3; ++c2) m[r*4+c2] = M0[r*4+0]*rl[0*4+c2] + M0[r*4+1]*rl[1*4+c2] + M0[r*4+2]*rl[2*4+c2];
            m[r*4+3] = M0[r*4+3] + M0[r*4+0]*rl[3] + M0[r*4+1]*rl[7] + M0[r*4+2]*rl[11];
          }
        }
        float d = Vl(Vs({ oL[0], oL[1], oL[2] }, { oR[0], oR[1], oR[2] }));
        if (!g_bowNocked) g_bowD0 = d;
        float pull = fminf(fmaxf(d - g_bowD0, 0.f), g_bowReach);    // unites Source
        float theta = (pull / g_bowReach) * 0.9f * g_bowGain / 8.f; // flexion totale (~50 deg x Gain) repartie sur 8 articulations
        int bi = *(int*)(sh + 0xA0); int par[32];
        for (int i = 0; i < nb; ++i) par[i] = *(int*)(sh + bi + i*216 + 4);
        const int chains[2][2] = { {1, 9}, {12, 19} };               // branche haute SK_Bow_01..09, basse SK_Bow_10..17 (charnieres)
        const int tips[2] = { 10, 20 };
        for (int ch = 0; ch < 2 && theta > 1e-4f && !useDrawn; ++ch) {   // repli (pose du jeu pas encore vue) : flexion par charnieres
          V3f u = Vs(BonePos(data, tips[ch]), BonePos(data, 0));
          V3f ax = Vn(Vc(u, g_bowFlip ? f : Vm(f, -1.f)));           // Flip=1 : sens actuel ; Flip=0 : sens inverse (reglable dans l'ini)
          if (Vl(ax) < 1e-3f) continue;
          float cs = cosf(theta), sn = sinf(theta), t1 = 1.f - cs;
          M3 R = {{{ cs + ax.x*ax.x*t1,        ax.x*ax.y*t1 - ax.z*sn,  ax.x*ax.z*t1 + ax.y*sn },
                   { ax.y*ax.x*t1 + ax.z*sn,   cs + ax.y*ax.y*t1,       ax.y*ax.z*t1 - ax.x*sn },
                   { ax.z*ax.x*t1 - ax.y*sn,   ax.z*ax.y*t1 + ax.x*sn,  cs + ax.z*ax.z*t1 }}};
          for (int j = chains[ch][0]; j <= chains[ch][1]; ++j) {
            V3f pj = BonePos(data, j);
            for (int k = j + 1; k < nb; ++k) if (k != j && Descends(par, k, j)) RotateBone(data, k, R, pj);
          }
        }
        if (nb > 21) {   // milieu de la corde : les os joint18 (11) et joint19 (21) portent le sommet de la corde -> ramenes sur la main droite
          V3f sp = Va(hv, Vm(f, g_bowHandGap - g_bowNockBack));   // point d'accroche : recule (ou avance) le long de la fleche
          for (int sb = 11; sb <= 21; sb += 10) { float* m = data + sb * 12; m[3] = sp.x; m[7] = sp.y; m[11] = sp.z; }
        }
        g_bowNocked = true;
        {   // DIAG : geometrie reelle de l'arc tendu (toutes positions en unites Source ; cm = unites / 0.3937)
          static DWORD nextLog = 0; static int nLog = 0; DWORD tn = GetTickCount();
          if ((int)(tn - nextLog) >= 0 && nLog < 700) { nextLog = tn + 100; ++nLog;
            V3f pv2 = BowGrip(data); V3f fc = Vn({ oL[0]-oR[0], oL[1]-oR[1], oL[2]-oR[2] });
            V3f bx = Vn({ data[0], data[4], data[8] }), str = BonePos(data, 11);
            V3f toStr = Vs(str, hv); V3f gl = Vs(pv2, hv);
            float cf = fminf(fmaxf(Vd(f, fc), -1.f), 1.f), cb = fminf(fmaxf(Vd(f, bx), -1.f), 1.f);
            Log("ARC2: ctrlD %.1f %.1f %.1f | ctrlG %.1f %.1f %.1f | mainVisible %.1f %.1f %.1f | pivot %.1f %.1f %.1f | corde %.1f %.1f %.1f | axe %.3f %.3f %.3f | ecart axe/manettes %.1f deg | ecart axe/axeX_arc %.1f deg | ctrlD->mainVisible %.1f cm | mainVisible->pivot %.1f cm | pivot->ctrlG %.1f cm | corde->main %.1f cm",
                oR[0], oR[1], oR[2], oL[0], oL[1], oL[2], hv.x, hv.y, hv.z, pv2.x, pv2.y, pv2.z, str.x, str.y, str.z, f.x, f.y, f.z,
                acosf(cf) * 57.2958f, acosf(cb) * 57.2958f, Vl(Vs(hv, { oR[0], oR[1], oR[2] })) / 0.3937f, Vl(gl) / 0.3937f, Vl(Vs(pv2, { oL[0], oL[1], oL[2] })) / 0.3937f, Vl(toStr) / 0.3937f); }
        }
      }
    }
  }
  if (isBow && !(GetTickCount() - g_nockTick < 150)) {   // au repos : on memorise la forme de l'arc (relative a l'os 0) pour pouvoir la restaurer pendant le tirage
    g_bowNocked = false;
    // Gachette pressee (ou relachee depuis peu) : l'animation de tirage du jeu est ignoree, l'arc garde sa forme de repos.
    bool frozen = g_bowRestOk && nb == g_bowRestN && bowHeld;
    if (frozen) {
      const float* M0 = data;
      for (int i = 1; i < nb; ++i) {
        const float* rl = g_bowRest + i*12; float* m = data + i*12;
        for (int r = 0; r < 3; ++r) {
          for (int c2 = 0; c2 < 3; ++c2) m[r*4+c2] = M0[r*4+0]*rl[0*4+c2] + M0[r*4+1]*rl[1*4+c2] + M0[r*4+2]*rl[2*4+c2];
          m[r*4+3] = M0[r*4+3] + M0[r*4+0]*rl[3] + M0[r*4+1]*rl[7] + M0[r*4+2]*rl[11];
        }
      }
    }
    if (!frozen && nb <= 32) {
      const float* M0 = data; g_bowRestN = nb;
      for (int i = 0; i < nb; ++i) {
        const float* m = data + i*12; float* rl = g_bowRest + i*12;
        for (int r = 0; r < 3; ++r) {
          for (int c2 = 0; c2 < 3; ++c2) rl[r*4+c2] = M0[0*4+r]*m[0*4+c2] + M0[1*4+r]*m[1*4+c2] + M0[2*4+r]*m[2*4+c2];   // R0^T * Ri
          rl[r*4+3] = M0[0*4+r]*(m[3]-M0[3]) + M0[1*4+r]*(m[7]-M0[7]) + M0[2*4+r]*(m[11]-M0[11]);                      // R0^T * (pi - p0)
        }
      }
      g_bowRestOk = true;
    }
  }
  if (isBow && g_bowHideMask && nb > 21) {   // diagnostic : os de l'arc ecrases par masque binaire (recherche des os qui portent la corde)
    V3f p0 = BonePos(data, 0);
    for (int b = 0; b < nb && b < 32; ++b) if (g_bowHideMask & (1u << b)) { float* m = data + b*12; for (int k = 0; k < 12; ++k) m[k] = 0.f; m[3] = p0.x; m[7] = p0.y; m[11] = p0.z; }
  }
  if (isBow && g_bowHide && nb > 21) {   // corde d'origine masquee : les deux os de ses extremites sont ramenes au meme point, echelle nulle
    V3f p0 = BonePos(data, 0);
    const int hb[2] = { 11, 21 };
    if (g_bowHide >= 2) { for (int b = 0; b < nb; ++b) { float* m = data + b*12; for (int k = 0; k < 12; ++k) m[k] = 0.f; m[3] = p0.x; m[7] = p0.y; m[11] = p0.z; } }   // test : tout l'arc ecrase -> la corde reste-t-elle ?
    else for (int q = 0; q < 2; ++q) { float* m = data + hb[q]*12; for (int k = 0; k < 12; ++k) m[k] = 0.f; m[3] = p0.x; m[7] = p0.y; m[11] = p0.z; }
  }
  if (isBow && (g_bowPos[0] != 0.f || g_bowPos[1] != 0.f || g_bowPos[2] != 0.f)) {   // decalage reglable de l'arc (repere de l'arc), la corde tiree reste sur la main
    const float* B = data;
    float t[3] = { B[0]*g_bowPos[0] + B[1]*g_bowPos[1] + B[2]*g_bowPos[2], B[4]*g_bowPos[0] + B[5]*g_bowPos[1] + B[6]*g_bowPos[2], B[8]*g_bowPos[0] + B[9]*g_bowPos[1] + B[10]*g_bowPos[2] };
    const bool nocked = GetTickCount() - g_nockTick < 150;
    for (int b = 0; b < nb; ++b) { if (nocked && nb > 21 && (b == 11 || b == 21)) continue; float* m = data + b*12; m[3] += t[0]; m[7] += t[1]; m[11] += t[2]; }
  }
  if (isBow && nb > 20 && g_bowRestOk && nb == g_bowRestN) {   // repere reel de l'arc (apres tous les ajustements) pour la jauge : exprime dans le repere de la manette gauche
    float oL[3]; M3 mL;
    if (HandPose(0, oL, mL)) {
      const float* M0 = data; const float* t1 = g_bowRest + 10*12; const float* t2 = g_bowRest + 20*12;
      float ul[3] = { t1[3]-t2[3], t1[7]-t2[7], t1[11]-t2[11] };
      V3f u = Vn({ M0[0]*ul[0] + M0[1]*ul[1] + M0[2]*ul[2], M0[4]*ul[0] + M0[5]*ul[1] + M0[6]*ul[2], M0[8]*ul[0] + M0[9]*ul[1] + M0[10]*ul[2] });
      if (u.z < 0.f) u = Vm(u, -1.f);                                   // branche haute = vers le haut du monde
      V3f f = (GetTickCount() - g_aimTick < 150) ? V3f{ g_aimAxis[0], g_aimAxis[1], g_aimAxis[2] } : Vn({ mL.m[0][0], mL.m[1][0], mL.m[2][0] });
      V3f nf = Vm(f, -1.f), Z = Vn(Vs(nf, Vm(u, Vd(nf, u))));        // normale de la jauge : vers le joueur, perpendiculaire a la branche
      if (Vl(u) > 0.5f && Vl(Z) > 0.5f) {
        V3f X = { u.y*Z.z - u.z*Z.y, u.z*Z.x - u.x*Z.z, u.x*Z.y - u.y*Z.x };   // X = Y x Z
        M3 Mt = Transpose(mL), Ct = Transpose(C);
        auto lv = [&](V3f w) { float t[3] = { Mt.m[0][0]*w.x + Mt.m[0][1]*w.y + Mt.m[0][2]*w.z, Mt.m[1][0]*w.x + Mt.m[1][1]*w.y + Mt.m[1][2]*w.z, Mt.m[2][0]*w.x + Mt.m[2][1]*w.y + Mt.m[2][2]*w.z };
                               return V3f{ Ct.m[0][0]*t[0] + Ct.m[0][1]*t[1] + Ct.m[0][2]*t[2], Ct.m[1][0]*t[0] + Ct.m[1][1]*t[1] + Ct.m[1][2]*t[2], Ct.m[2][0]*t[0] + Ct.m[2][1]*t[1] + Ct.m[2][2]*t[2] }; };
        V3f pv = BowGrip(data), d = Vs(pv, { oL[0], oL[1], oL[2] });
        V3f p = Vm(lv(d), 1.f / g_unitsPerMeter), a = lv(X), b = lv(u), c = lv(Z);   // colonnes X, Y, Z de la jauge dans le repere manette (OpenXR)
        float tr = a.x + b.y + c.z, q[4];
        if (tr > 0.f) { float s = sqrtf(tr + 1.f) * 2.f; q[3] = 0.25f * s; q[0] = (b.z - c.y) / s; q[1] = (c.x - a.z) / s; q[2] = (a.y - b.x) / s; }
        else if (a.x > b.y && a.x > c.z) { float s = sqrtf(1.f + a.x - b.y - c.z) * 2.f; q[3] = (b.z - c.y) / s; q[0] = 0.25f * s; q[1] = (b.x + a.y) / s; q[2] = (c.x + a.z) / s; }
        else if (b.y > c.z) { float s = sqrtf(1.f + b.y - a.x - c.z) * 2.f; q[3] = (c.x - a.z) / s; q[0] = (b.x + a.y) / s; q[1] = 0.25f * s; q[2] = (c.y + b.z) / s; }
        else { float s = sqrtf(1.f + c.z - a.x - b.y) * 2.f; q[3] = (a.y - b.x) / s; q[0] = (c.x + a.z) / s; q[1] = (c.y + b.z) / s; q[2] = 0.25f * s; }
        { static DWORD lg = 0; static int nlg = 0; DWORD nw = GetTickCount(); if (nw - lg > 1500 && nlg < 60) { lg = nw; ++nlg; Log("View: repere arc (local manette) pos %.3f %.3f %.3f | X %.2f %.2f %.2f | Y(branche) %.2f %.2f %.2f | Z %.2f %.2f %.2f", p.x, p.y, p.z, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z); } }
        VrInput vi2; if (Xr_GetInput(&vi2) && vi2.poseValid[0]) { float pp[3] = { p.x, p.y, p.z }; Xr_SetBowFrame(pp, q, vi2.pos[0], vi2.quat[0]); }
      }
    }
  }
  if (!isBow && !isArrow && !isShield && best >= 0) {   // repere reel de l'epee (axes du modele deduits de sa boite englobante) pour les barres de charge / parade sur la lame
    float ex[2][3]; bool okh = !IsBadReadPtr(sh + 104, 24);
    if (okh) { memcpy(ex[0], sh + 104, 12); memcpy(ex[1], sh + 116, 12); }
    float oH[3]; M3 mH;
    if (okh && HandPose(best, oH, mH)) {
      float ext[3]; for (int i = 0; i < 3; ++i) ext[i] = ex[1][i] - ex[0][i];
      int iB = 0, iT = 0; for (int i = 1; i < 3; ++i) { if (ext[i] > ext[iB]) iB = i; if (ext[i] < ext[iT]) iT = i; }
      if (iB != iT && ext[iB] > 3.f * ext[iT]) {   // une lame : bien plus longue qu'epaisse
        const float sB = fabsf(ex[1][iB]) >= fabsf(ex[0][iB]) ? 1.f : -1.f;   // la pointe est du cote le plus eloigne de l'origine (la poignee)
        const float* M0 = data;
        // la boite englobante est dans l espace du modele (pose de reference) : on passe dans le repere de l os 0 par sa matrice poseToBone, puis dans le monde par sa matrice courante
        const char* b0 = sh + *(int*)(sh + 0xA0); const float* pb = IsBadReadPtr(b0 + 96, 48) ? nullptr : (const float*)(b0 + 96);
        auto wv = [&](int ax, float sg) { float a[3] = { 0, 0, 0 }; a[ax] = sg;
          float l[3] = { a[0], a[1], a[2] }; if (pb) { l[0] = pb[0]*a[0] + pb[1]*a[1] + pb[2]*a[2]; l[1] = pb[4]*a[0] + pb[5]*a[1] + pb[6]*a[2]; l[2] = pb[8]*a[0] + pb[9]*a[1] + pb[10]*a[2]; }
          return Vn({ M0[0]*l[0] + M0[1]*l[1] + M0[2]*l[2], M0[4]*l[0] + M0[5]*l[1] + M0[6]*l[2], M0[8]*l[0] + M0[9]*l[1] + M0[10]*l[2] }); };
        V3f Y = wv(iB, sB), Zv = wv(iT, 1.f);
        V3f X = Vn({ Y.y*Zv.z - Y.z*Zv.y, Y.z*Zv.x - Y.x*Zv.z, Y.x*Zv.y - Y.y*Zv.x });   // X = Y x Z
        V3f Z = { X.y*Y.z - X.z*Y.y, X.z*Y.x - X.x*Y.z, X.x*Y.y - X.y*Y.x };               // Z = X x Y (repere orthonorme)
        M3 Mt = Transpose(mH), Ct = Transpose(C);
        auto lv = [&](V3f w) { float t[3] = { Mt.m[0][0]*w.x + Mt.m[0][1]*w.y + Mt.m[0][2]*w.z, Mt.m[1][0]*w.x + Mt.m[1][1]*w.y + Mt.m[1][2]*w.z, Mt.m[2][0]*w.x + Mt.m[2][1]*w.y + Mt.m[2][2]*w.z };
                               return V3f{ Ct.m[0][0]*t[0] + Ct.m[0][1]*t[1] + Ct.m[0][2]*t[2], Ct.m[1][0]*t[0] + Ct.m[1][1]*t[1] + Ct.m[1][2]*t[2], Ct.m[2][0]*t[0] + Ct.m[2][1]*t[1] + Ct.m[2][2]*t[2] }; };
        V3f p = Vm(lv(Vs({ M0[3], M0[7], M0[11] }, { oH[0], oH[1], oH[2] })), 1.f / g_unitsPerMeter), a = lv(X), b = lv(Y), c = lv(Z);
        { static int nl = 0; static DWORD tl = 0; if (nl < 40 && GetTickCount() - tl > 1000) { tl = GetTickCount(); ++nl; Log("View: repere epee main %d - boite %.0f %.0f %.0f, lame axe %d (%+.0f), Y monde %.2f %.2f %.2f | lame en repere manette %.2f %.2f %.2f | face %.2f %.2f %.2f", best, ext[0], ext[1], ext[2], iB, sB, Y.x, Y.y, Y.z, b.x, b.y, b.z, c.x, c.y, c.z); } }
        float tr = a.x + b.y + c.z, q[4];
        if (tr > 0.f) { float s = sqrtf(tr + 1.f) * 2.f; q[3] = 0.25f * s; q[0] = (b.z - c.y) / s; q[1] = (c.x - a.z) / s; q[2] = (a.y - b.x) / s; }
        else if (a.x > b.y && a.x > c.z) { float s = sqrtf(1.f + a.x - b.y - c.z) * 2.f; q[3] = (b.z - c.y) / s; q[0] = 0.25f * s; q[1] = (b.x + a.y) / s; q[2] = (c.x + a.z) / s; }
        else if (b.y > c.z) { float s = sqrtf(1.f + b.y - a.x - c.z) * 2.f; q[3] = (c.x - a.z) / s; q[0] = (b.x + a.y) / s; q[1] = 0.25f * s; q[2] = (c.y + b.z) / s; }
        else { float s = sqrtf(1.f + c.z - a.x - b.y) * 2.f; q[3] = (a.y - b.x) / s; q[0] = (c.x + a.z) / s; q[1] = (c.y + b.z) / s; q[2] = 0.25f * s; }
        VrInput vi3; if (Xr_GetInput(&vi3) && vi3.poseValid[best]) { float pp[3] = { p.x, p.y, p.z }; Xr_SetBladeFrame(pp, q, vi3.pos[best], vi3.quat[best]); }
      }
    }
  }
  if (!mm) { if (nMemo < 64) mm = &memo[nMemo++]; else { mm = &memo[memoNext]; memoNext = (memoNext + 1) % 64; } mm->ent = ent; }
  if (mm) { mm->hand = best; memcpy(mm->bones, data, bytes); }
  if (out && cache && cache != out) memcpy(cache, out, bytes);
  static bool logged = false; if (!logged) { logged = true; Log("View: arme deplacee avec la main %d (tampon=%s cache=%s)", best, out ? "oui" : "non", cache ? "oui" : "non"); }
}

// Les armes proches des mains sont accrochees au joueur : sans filtre, en combat, l'epee, l'arc ou le carquois d'un PNJ a
// moins d'un metre se retrouvaient dans ses mains. On compare la famille du modele a celle de l'arme equipee.
// (Reste possible : un PNJ tres proche avec une arme de la meme famille.)
static int WeaponFamily(const char* s) {   // s en minuscules
  if (strstr(s, "quiver")) return 5;
  if (strstr(s, "dagger") || strstr(s, "dg_ash")) return 1;
  if (strstr(s, "staff")) return 2;
  if (strstr(s, "sword")) return 3;
  if (strstr(s, "bow") || strstr(s, "arrow")) return 4;
  return 0;                                 // inconnue
}
static bool PlayerWeaponModel(const char* model) {
  char eq[64]; strncpy_s(eq, Input_WeaponName(), _TRUNCATE); _strlwr_s(eq);
  if (strstr(eq, "(aucune)") || strstr(eq, "mmspell") || strstr(eq, "telekinesis")) return false;   // mains vides ou sort : aucune arme a placer
  const int m = WeaponFamily(model), e = WeaponFamily(eq);
  if (m == 5) return false;                 // carquois : jamais tenu en main
  return !m || !e || m == e;
}

bool View_EntityModel(void* ent, char* out, int n) {
  if (!g_getModelPtr || !ent || n < 65) return false;
  __try {
    void* hdr = g_getModelPtr(ent, nullptr);
    const char* sh = hdr ? *(const char**)hdr : nullptr;
    if (!sh) return false;
    memcpy(out, sh + 12, 64); out[64] = 0;   // studiohdr_t::name
    return out[0] != 0;
  } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool __fastcall Hook_SetupBones(void* renderable, void* edx, float* out, int nMax, int mask, float t, void* a5) {
  bool r = g_origSetup(renderable, edx, out, nMax, mask, t, a5);
  void* ent = (char*)renderable - 4;
  if (!g_getModelPtr || !g_handOn || !g_enabled || !Xr_StereoActive()) return r;
  bool vm = IsVmSelf(ent);
  void* hdr = g_getModelPtr(ent, nullptr);
  char* sh = hdr ? *(char**)hdr : nullptr;
  if (!sh) return r;
  if (Trace_On() && out) TraceBowAnim(ent, sh);
  if (!vm) {
    char lo[64]; memcpy(lo, sh + 12, 64); lo[63] = 0;
    for (char* p = lo; *p; ++p) { if (*p == '/') *p = '\\'; else if (*p >= 'A' && *p <= 'Z') *p += 32; }
    if (strstr(lo, "items\\armors\\shield")) { WeaponFix(ent, out, nMax, false, false, true); return r; }   // bouclier : suit la main gauche
    if (strstr(lo, "items\\weapons")) {
      if (!PlayerWeaponModel(lo)) return r;   // arme d'un PNJ (autre famille que celle en main) : on n'y touche pas
      const int kind = strstr(lo, "dagger") || strstr(lo, "dg_ash") ? 1 : (strstr(lo, "\\staff") ? 2 : 0);
      WeaponFix(ent, out, nMax, strstr(lo, "arrows\\") != nullptr, strstr(lo, "bow") != nullptr, false, kind); return r; }   // arme (epee, arc, fleche) : suit la main si elle en est proche
    if (!strstr(lo, "\\player\\")) return r;                                       // seuls les modeles du joueur ont des bras a piloter
  }
  int idx = -1;
  for (int i = 0; i < g_nModels; ++i) if (g_models[i].hdr == hdr) idx = i;
  if (idx < 0) {
    if (!vm) { for (int i = 0; i < g_nNoArms; ++i) if (g_noArms[i] == hdr) return r; }
    // Chaque chargement de partie donne de nouveaux modeles. Avant, la table pleine (6) les faisait ignorer : les bras et les
    // armes n'etaient plus pilotes jusqu'au redemarrage du jeu. On reprend maintenant la case la moins recemment utilisee.
    int slot = g_nModels;
    if (slot >= 6) { slot = 0; const DWORD nu = GetTickCount(); for (int i = 1; i < 6; ++i) if (nu - g_modelUse[i] > nu - g_modelUse[slot]) slot = i; }
    ModelArms& M = g_models[slot]; M = ModelArms(); M.hdr = hdr;
    BuildArms(sh, M.arm);
    if (!vm && M.arm[0].sh < 0 && M.arm[1].sh < 0) { if (g_nNoArms < 64) g_noArms[g_nNoArms++] = hdr; return r; }   // modele quelconque (PNJ, decor...)
    { char lo[64]; memcpy(lo, sh + 12, 64); lo[63] = 0; for (char* p = lo; *p; ++p) if (*p >= 'A' && *p <= 'Z') *p += 32; M.first = strstr(lo, "first_") != nullptr; }
    idx = slot; if (slot == g_nModels) ++g_nModels;
    memset(g_lastProc[slot], 0, sizeof g_lastProc[slot]); g_modelFresh[slot] = true;
    { char nm[65]; memcpy(nm, sh + 12, 64); nm[64] = 0;
      Log("View: nouveau modele de bras %p (%d os) entite %p%s nom=\"%s\" first=%d", hdr, *(int*)(sh + 0x9C), ent, vm ? "" : " (detecte par les os)", nm, (int)M.first); }
    if (!vm) AddVmSelf(ent);
  }
  g_modelUse[idx] = GetTickCount();
  int nb = *(int*)(sh + 0x9C); if (nb > 128) nb = 128;
  // Le premier modele charge (corps ou bras, ordre variable) ne permet pas toujours de trouver le cache, et les bras peuvent
  // n'arriver que plusieurs minutes plus tard : apres 600 essais on continue, 4 fois par seconde, sans jamais abandonner
  // (sans cache, les armes ne sont deplacees que dans une partie des passes de rendu et clignotent).
  // mm.exe peut allouer au-dessus de 2 Go (textures HD) : ne pas limiter les adresses a 0x7FFF0000, sinon le cache n'est jamais trouve.
  static int cacheTries = 0; static DWORD cacheLast = 0;
  if (g_cacheOff < 0 && out && nb > 4 && nb <= nMax && (cacheTries < 600 || GetTickCount() - cacheLast > 250)) {   // recherche du cache d'os de l'entite (les armes l'utilisent pour se fixer a la main)
    ++cacheTries; cacheLast = GetTickCount();
    g_cacheOff = -1;
    for (int off = 0; off < 0x3000; off += 4) {
      float* c = *(float**)((char*)ent + off);
      if ((uintptr_t)c > 0x10000 && (uintptr_t)c < 0xFFFF0000u && c != out && SameBytes(c, out, 48 * 4)) { g_cacheOff = off; Log("View: cache d'os viewmodel trouve a l'entite+0x%X", off); break; }
    }
    if (g_cacheOff < 0 && cacheTries == 600) Log("View: cache d'os viewmodel introuvable (600 essais), nouvelle tentative 4 fois par seconde");
  }
  float* cache = CacheOf(ent);
  float* data = out ? out : cache;                          // appel sans tampon (fixation des armes) : on travaille sur le cache
  if (!data) return r;
  size_t bytes = (size_t)nb * 48;
  if (cache && cache != data && SameBytes(cache, g_lastProc[idx], bytes)) { memcpy(data, g_lastProc[idx], bytes); return r; }   // deja traite ce cycle
  if (data == cache && SameBytes(cache, g_lastProc[idx], bytes)) return r;
  g_arm = g_models[idx].arm; g_curModel = idx; g_curFirst = g_models[idx].first;
  float* va = (float*)((char*)ent + 0x324);                 // angles du viewmodel calcules par le jeu
  M3 G = AngleMatrix(va[0], va[1], va[2]);
  if (g_models[idx].first && g_arm[1].sh >= 0) {   // os encore d'origine ici
    const int hb = g_arm[1].hand >= 0 ? g_arm[1].hand : g_arm[1].wr;
    if (hb >= 0 && hb < nb) {
      const V3f d = Vs(BonePos(data, hb), BonePos(data, 0));
      const V3f pRight = { G.m[0][0]*d.x + G.m[1][0]*d.y + G.m[2][0]*d.z, G.m[0][1]*d.x + G.m[1][1]*d.y + G.m[2][1]*d.z, G.m[0][2]*d.x + G.m[1][2]*d.y + G.m[2][2]*d.z };
      HeavyUpdate(pRight);
      const int hl = g_arm[0].hand >= 0 ? g_arm[0].hand : g_arm[0].wr;
      if (g_arm[0].sh >= 0 && hl >= 0 && hl < nb) {
        const V3f dl = Vs(BonePos(data, hl), BonePos(data, 0));
        NockUpdate();
      }
    }
  }
  if (HeavyNative()) {
    if (!g_models[idx].first && nb <= 128) {   // le corps : ses bras feraient double avec ceux du viewmodel -> replies sur l'epaule
      for (int a = 0; a < 2; ++a) { const ArmDef& A = g_arm[a]; if (A.sh < 0) continue;
        const V3f s = BonePos(data, A.sh);
        for (int q = 0; q < A.nSh; ++q) { float* m = data + A.subSh[q] * 12; for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4 + c] = 0.f; m[3] = s.x; m[7] = s.y; m[11] = s.z; } }
      memcpy(g_lastProc[idx], data, bytes);
      if (cache && cache != data) memcpy(cache, data, bytes);
    }
    return r;
  }
  float pr = g_handPitch * kDeg2Rad, cs = cosf(pr), sn = sinf(pr);
  M3 rp = {{{cs, 0, sn}, {0, 1, 0}, {-sn, 0, cs}}};
  bool did = false, hiddenFirst = false;
  if (g_models[idx].first && nb <= 128) {   // arc : pendant le tirage, tout le modele des bras garde sa pose de repos (epaules, corps)
    static float rest[128 * 12]; static int restN = 0;
    DWORD now = GetTickCount();
    bool bowOn = now - g_bowSeen < 500;
    bool held = bowOn && (BowTriggerHeld() || now - g_nockTick < 150);
    const float* M0 = data;
    if (!held) {
      for (int i = 0; i < nb; ++i) { const float* m = data + i*12; float* rl = rest + i*12;
        for (int r = 0; r < 3; ++r) {
          for (int c2 = 0; c2 < 3; ++c2) rl[r*4+c2] = M0[0*4+r]*m[0*4+c2] + M0[1*4+r]*m[1*4+c2] + M0[2*4+r]*m[2*4+c2];
          rl[r*4+3] = M0[0*4+r]*(m[3]-M0[3]) + M0[1*4+r]*(m[7]-M0[7]) + M0[2*4+r]*(m[11]-M0[11]);
        } }
      restN = nb;
    } else if (restN == nb) {
      for (int i = 1; i < nb; ++i) { const float* rl = rest + i*12; float* m = data + i*12; float nm[12];
        for (int r = 0; r < 3; ++r) {
          for (int c2 = 0; c2 < 3; ++c2) nm[r*4+c2] = M0[r*4+0]*rl[0*4+c2] + M0[r*4+1]*rl[1*4+c2] + M0[r*4+2]*rl[2*4+c2];
          nm[r*4+3] = M0[r*4+3] + M0[r*4+0]*rl[3] + M0[r*4+1]*rl[7] + M0[r*4+2]*rl[11];
        }
        memcpy(m, nm, sizeof nm); }
    }
  }
  if (g_models[idx].first) memcpy(g_snapO, data, bytes);     // os d'origine, avant IK
  if (nb <= 128) {   // sorts : leur posture immobile avance tout le corps vers la camera (la marche est normale) ; a l'arret on reprend la posture d'avant le sort
    struct BodyBone { char name[32]; float loc[12]; };
    static BodyBone ref[40], pend[40]; static int nRef = 0, nPend = 0;
    static float refRoot[12], refSp4[12], pendRoot[12], pendSp4[12]; static bool refOk = false, pendOk = false;
    static char lastW[64] = ""; static DWORD wT = 0, sampleT = 0, moveT = 0, blendT = 0; static float lastPos[2] = {}, blend = 0.f; static bool logged[6] = {};
    const DWORD nwS = GetTickCount();
    const char* w = Input_WeaponName(); const bool spell = strstr(w, "Spell") || strstr(w, "Telekinesis");
    if (strcmp(w, lastW)) { strncpy_s(lastW, w, _TRUNCATE); wT = nwS; pendOk = false; }
    { const float dx = g_lastBase[0] - lastPos[0], dy = g_lastBase[1] - lastPos[1];
      if (dx*dx + dy*dy > 1.f) { lastPos[0] = g_lastBase[0]; lastPos[1] = g_lastBase[1]; moveT = nwS; } }
    const bool posStill = nwS - moveT > 150;
    const bool still = posStill || !Input_Moving();   // joystick relache : la posture est reprise tout de suite, sans attendre la fin de la glissade
    { const float dt = blendT ? fminf((nwS - blendT) * 0.001f, 0.1f) : 0.f; blendT = nwS;
      blend = fminf(fmaxf(blend + (spell && still ? dt / 0.08f : -dt / 0.15f), 0.f), 1.f); }
    const int bn = *(const int*)(sh + 0xA0);
    auto name = [&](int i) { const char* b = sh + bn + i * 216; return b + *(const int*)b; };
    auto parent = [&](int i) { return *(const int*)(sh + bn + i * 216 + 4); };
    auto body = [](const char* s) { return !_strnicmp(s, "SK_Root", 7) || !_strnicmp(s, "SK_Spine", 8) || !_strnicmp(s, "SK_Neck", 7) || !_strnicmp(s, "SK_Head", 7) || !_strnicmp(s, "SK_Camera", 9)
      || strstr(s, "Collarbone") || strstr(s, "_Leg") || strstr(s, "_Knee") || strstr(s, "_Ankle") || strstr(s, "_Heel") || strstr(s, "_Toe"); };
    auto toLocal = [](const float* p, const float* c, float* out) {   // p^-1 * c
      for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) out[r*4+k] = p[r]*c[k] + p[4+r]*c[4+k] + p[8+r]*c[8+k];
        out[r*4+3] = p[r]*(c[3]-p[3]) + p[4+r]*(c[7]-p[7]) + p[8+r]*(c[11]-p[11]); } };
    auto compose = [](const float* p, const float* l, float* out) {   // p * l
      for (int r = 0; r < 3; ++r) { for (int k = 0; k < 4; ++k) out[r*4+k] = p[r*4]*l[k] + p[r*4+1]*l[4+k] + p[r*4+2]*l[8+k]; out[r*4+3] += p[r*4+3]; } };
    auto toCam = [&](const float* m, float* out) {   // repere de la camera
      const float P[3] = { m[3] - g_lastBase[0], m[7] - g_lastBase[1], m[11] - g_lastBase[2] };
      for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) out[r*4+k] = G.m[0][r]*m[k] + G.m[1][r]*m[4+k] + G.m[2][r]*m[8+k];
        out[r*4+3] = G.m[0][r]*P[0] + G.m[1][r]*P[1] + G.m[2][r]*P[2]; } };
    auto fromCam = [&](const float* c, float* m) {
      for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) m[r*4+k] = G.m[r][0]*c[k] + G.m[r][1]*c[4+k] + G.m[r][2]*c[8+k];
        m[r*4+3] = g_lastBase[r] + G.m[r][0]*c[3] + G.m[r][1]*c[7] + G.m[r][2]*c[11]; } };
    int root = -1, sp4 = -1;
    for (int i = 0; i < nb; ++i) { if (!_stricmp(name(i), "SK_Root")) root = i; else if (!_stricmp(name(i), "SK_Spine_4")) sp4 = i; }
    if (Trace_On() && sp4 >= 0) {   // test : position du corps telle que le jeu l'anime, dans le repere de la camera
      static DWORD t[6]; if (nwS - t[idx] > 700) { t[idx] = nwS; float a[12], b[12]; toCam(data + sp4 * 12, b); if (root >= 0) toCam(data + root * 12, a); else memset(a, 0, sizeof a);
        Trace("CORPS modele%d arme=%s arret=%d bassin(%.1f %.1f %.1f) poitrine(%.1f %.1f %.1f)", idx, w, (int)still, a[3], a[7], a[11], b[3], b[7], b[11]); }
    }
    if (!spell) {
      if (idx < 6) logged[idx] = false;
      if (root >= 0 && sp4 >= 0 && posStill && !HeavyNative() && nwS - wT > 1500 && nwS - sampleT > 500) {   // l'echantillon precedent est valide (toujours au repos), on en prend un nouveau
        sampleT = nwS;
        if (pendOk) { memcpy(ref, pend, nPend * sizeof(BodyBone)); nRef = nPend; memcpy(refRoot, pendRoot, sizeof refRoot); memcpy(refSp4, pendSp4, sizeof refSp4); refOk = true; }
        nPend = 0;
        for (int i = 0; i < nb && nPend < 40; ++i) { const int p = parent(i); if (!body(name(i)) || p < 0 || p >= nb) continue;
          strncpy_s(pend[nPend].name, name(i), _TRUNCATE); toLocal(data + p * 12, data + i * 12, pend[nPend].loc); ++nPend; }
        toCam(data + root * 12, pendRoot); toCam(data + sp4 * 12, pendSp4); pendOk = true;
      }
    }
    if (blend > 0.f) {
      static float was[128 * 12]; memcpy(was, data, bytes); bool moved[128] = {};
      for (int i = 0; i < nb; ++i) {   // les parents precedent leurs enfants
        const int p = parent(i); float* m = data + i * 12;
        if (!refOk) break;
        if (i == root) { fromCam(refRoot, m); moved[i] = true; }
        else if (i == sp4 && (p < 0 || p >= nb)) { fromCam(refSp4, m); moved[i] = true; }   // le modele "first" commence a la poitrine
        else if (p >= 0 && p < nb && body(name(i))) { for (int q = 0; q < nRef; ++q) if (!_stricmp(ref[q].name, name(i))) { compose(data + p * 12, ref[q].loc, m); moved[i] = true; break; } }
        if (!moved[i] && p >= 0 && p < nb && moved[p]) { float l[12]; toLocal(was + p * 12, was + i * 12, l); compose(data + p * 12, l, m); moved[i] = true; }   // bras et doigts suivent
      }
      if (blend < 1.f) for (int i = 0; i < nb * 12; ++i) data[i] = was[i] + (data[i] - was[i]) * blend;
      { const float u = g_spellBackCm * 0.01f * g_unitsPerMeter * blend;   // recul horizontal : le redressement applique plus loin transforme l'axe avant de la camera en axe avant du corps
        for (int i = 0; i < nb; ++i) for (int r = 0; r < 3; ++r) data[i*12 + r*4 + 3] -= G.m[r][0] * u; }
      if (idx < 6 && !logged[idx] && blend >= 1.f) { logged[idx] = true; Log("View: sort en main, a l'arret - posture d'avant le sort reprise (modele %d)", idx); }
    }
  }
  static float orig[128 * 12]; if (nb <= 128) memcpy(orig, data, bytes);
  if (g_userReachM > 0.f && nb <= 128 && g_arm[1].sh >= 0) {   // tout le squelette (torse compris) suit le decalage des epaules : pas d'etirement du maillage
    {   // torse fige : les animations du jeu (marche, tir) font tourner les os du corps et la pointe des manches ; on memorise la pose du torse (hors bras) dans le repere de la camera, apres l'animation d'apparition, et on la rejoue
      static float snap[6][128 * 12]; static bool snapOk[6]; static DWORD seen[6]; DWORD nwF = GetTickCount();
      if (g_modelFresh[idx]) { g_modelFresh[idx] = false; snapOk[idx] = false; seen[idx] = 0; }
      if (!seen[idx]) seen[idx] = nwF;
      if (!g_freezeTorso) goto noFreeze;
      bool armB[128] = {}; for (int a = 0; a < 2; ++a) for (int k = 0; k < g_arm[a].nSh; ++k) armB[g_arm[a].subSh[k]] = true;
      const bool heldB = nwF - g_nockTick < 400;
      bool upB[128] = {}; { int bn = *(int*)(sh + 0xA0); for (int i = 0; i < nb; ++i) { const char* nm = sh + bn + i * 216 + *(int*)(sh + bn + i * 216);
        upB[i] = !_strnicmp(nm, "SK_Spine", 8) || !_strnicmp(nm, "SK_Root", 7) || !_strnicmp(nm, "SK_Neck", 7) || !_strnicmp(nm, "SK_Head", 7) || !_strnicmp(nm, "SK_Camera", 9) || strstr(nm, "Collarbone"); } }   // seulement le haut du corps : les jambes et le bassin gardent l'animation du jeu
      for (int i = 0; i < nb; ++i) { if (armB[i] || !upB[i]) continue;
        float* m = data + i * 12; float* sn = snap[idx] + i * 12;
        if (!snapOk[idx]) continue;
        float R3[9];
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) R3[r*3+c] = G.m[r][0]*sn[0*4+c] + G.m[r][1]*sn[1*4+c] + G.m[r][2]*sn[2*4+c];
        float P3[3] = { G.m[0][0]*sn[3] + G.m[0][1]*sn[7] + G.m[0][2]*sn[11], G.m[1][0]*sn[3] + G.m[1][1]*sn[7] + G.m[1][2]*sn[11], G.m[2][0]*sn[3] + G.m[2][1]*sn[7] + G.m[2][2]*sn[11] };
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) { m[r*4+c] = R3[r*3+c]; orig[i*12 + r*4 + c] = R3[r*3+c]; }
        m[3] = g_lastBase[0] + P3[0]; m[7] = g_lastBase[1] + P3[1]; m[11] = g_lastBase[2] + P3[2];
        orig[i*12 + 3] = m[3]; orig[i*12 + 7] = m[7]; orig[i*12 + 11] = m[11];
      }
      if (!snapOk[idx] && nwF - seen[idx] > 2500 && !heldB) {   // pose de repos : 2,5 s apres l'apparition du modele (animation de sortie terminee)
        for (int i = 0; i < nb; ++i) { const float* m = data + i * 12; float* sn = snap[idx] + i * 12;
          float P[3] = { m[3] - g_lastBase[0], m[7] - g_lastBase[1], m[11] - g_lastBase[2] };
          for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) sn[r*4+c] = G.m[0][r]*m[0*4+c] + G.m[1][r]*m[1*4+c] + G.m[2][r]*m[2*4+c];
          for (int r = 0; r < 3; ++r) sn[r*4+3] = G.m[0][r]*P[0] + G.m[1][r]*P[1] + G.m[2][r]*P[2]; }
        snapOk[idx] = true; Log("View: pose du torse memorisee pour le modele %d (%d os)", idx, nb);
      }
      noFreeze:;
    }
    {   // le corps reste droit : le viewmodel est rive a la camera (tangage, roulis) ; on retire cette inclinaison du torse (hors bras), autour de la camera
      {   // buste : pendant le tirage, le joueur tourne le corps vers la cible (epaules alignees sur la fleche) ; le jeu ne peut pas tourner le corps seul, on tourne donc le buste du modele
        static DWORD lastT = 0; DWORD nwT = GetTickCount(); float dt = lastT ? fminf((nwT - lastT) * 0.001f, 0.1f) : 0.f; lastT = nwT;
        float want = 0.f; VrInput hv;
        if (nwT - g_nockTick < 150 && nwT - g_aimTick < 150 && Xr_GetInput(&hv) && hv.poseValid[0] && hv.poseValid[1]) {
          M3 gm = AngleMatrix(0.f, g_lastBase[4], 0.f);
          float fx = g_aimAxis[0]*gm.m[0][0] + g_aimAxis[1]*gm.m[1][0] + g_aimAxis[2]*gm.m[2][0];
          float fy = g_aimAxis[0]*gm.m[0][1] + g_aimAxis[1]*gm.m[1][1] + g_aimAxis[2]*gm.m[2][1];
          if (fx*fx + fy*fy > 0.04f) {
            float th = atan2f(fy, fx) - 1.5707963f; th = atan2f(sinf(th), cosf(th));   // de l'axe des epaules (gauche) vers la fleche
            float dx = hv.pos[0][0]-hv.pos[1][0], dy = hv.pos[0][1]-hv.pos[1][1], dz = hv.pos[0][2]-hv.pos[1][2];
            float w = (sqrtf(dx*dx + dy*dy + dz*dz) - 0.20f) / 0.25f; w = fminf(fmaxf(w, 0.f), 1.f); w = w * w * (3.f - 2.f * w);   // distance de tirage -> 0..1
            want = (40.f / 90.f) * w * th;   // rotation partielle (40 deg au plus pour une visee de face) : a fond, l'epaule gauche ne doit pas arriver devant la tete
          }
        }
        g_torsoTurn += (want - g_torsoTurn) * (1.f - expf(-dt / 0.12f));
      }
      M3 Gy = AngleMatrix(0.f, va[1], 0.f), Rz = {{{cosf(g_torsoTurn), -sinf(g_torsoTurn), 0.f}, {sinf(g_torsoTurn), cosf(g_torsoTurn), 0.f}, {0.f, 0.f, 1.f}}}, Rb = Mul(Rz, Mul(Gy, Transpose(G)));
      bool arm[128] = {};
      for (int a = 0; a < 2; ++a) for (int k = 0; k < g_arm[a].nSh; ++k) arm[g_arm[a].subSh[k]] = true;
      for (int i = 0; i < nb; ++i) { if (arm[i] || (g_dbgNoDetilt && g_models[idx].first)) continue;
        for (float* b : { data, orig }) {
          float* m = b + i*12; float R3[9], P[3] = { m[3] - g_lastBase[0], m[7] - g_lastBase[1], m[11] - g_lastBase[2] };
          for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) R3[r*3+c] = Rb.m[r][0]*m[0*4+c] + Rb.m[r][1]*m[1*4+c] + Rb.m[r][2]*m[2*4+c];
          for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4+c] = R3[r*3+c];
          m[3] = g_lastBase[0] + Rb.m[0][0]*P[0] + Rb.m[0][1]*P[1] + Rb.m[0][2]*P[2];
          m[7] = g_lastBase[1] + Rb.m[1][0]*P[0] + Rb.m[1][1]*P[1] + Rb.m[1][2]*P[2];
          m[11] = g_lastBase[2] + Rb.m[2][0]*P[0] + Rb.m[2][1]*P[1] + Rb.m[2][2]*P[2];
        }
      }
    }
    float hc[3];
    if (HeadCenter(hc)) {   // le corps suit la tete (centre) : meme decalage que la camera ; seules les epaules sont ensuite placees sur celles du joueur
      V3f T = { hc[0] - g_lastBase[0], hc[1] - g_lastBase[1], hc[2] - g_lastBase[2] };
      V3f St1;   // les epaules du joueur sont plus hautes que celles du modele : le haut du corps monte de la moitie de l'ecart (l'autre moitie est absorbee par le bras)
      if (ShoulderTarget(1, &St1)) { float extra = (St1.z - hc[2]) - (BonePos(data, g_arm[1].sh).z - g_lastBase[2]); if (extra > 0.f) T.z += 0.5f * fminf(extra, 8.f); }
      g_dbgT[0] = T.x; g_dbgT[1] = T.y; g_dbgT[2] = T.z; { V3f s0 = BonePos(data, g_arm[1].sh), b0 = BonePos(data, 0); g_dbgS0[0] = s0.x; g_dbgS0[1] = s0.y; g_dbgS0[2] = s0.z; g_dbgB0[0] = b0.x; g_dbgB0[1] = b0.y; g_dbgB0[2] = b0.z; }
      for (int i = 0; i < nb; ++i) { for (float* b : { data, orig }) { b[i*12+3] += T.x; b[i*12+7] += T.y; b[i*12+11] += T.z; } }
      if (fabsf(g_modelScale - 1.f) > 0.005f) {   // reglage VR : echelle du modele 3D (hors bras) autour du point au sol sous la tete ; plus petit = la camera monte par rapport au buste
        const float fx = hc[0], fy = hc[1], fz = hc[2] - (64.f + g_eyeLiftU), sc = g_modelScale;
        bool armS[128] = {}; for (int a = 0; a < 2; ++a) for (int k = 0; k < g_arm[a].nSh; ++k) armS[g_arm[a].subSh[k]] = true;
        for (int i = 0; i < nb; ++i) { if (armS[i]) continue;
          for (float* b : { data, orig }) { float* m = b + i*12;
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4 + c] *= sc;
            m[3] = fx + sc * (m[3] - fx); m[7] = fy + sc * (m[7] - fy); m[11] = fz + sc * (m[11] - fz); } }
      }
    }
  }
  if (g_userReachM > 0.f && g_resetClav && nb <= 128) {   // clavicules : l'animation "arme prete" les releve (pans d'epaule dresses en ailes) ; on remet leur orientation a celle de la pose de repos du squelette, relativement a leur parent
    const int bi = *(int*)(sh + 0xA0);
    for (int a = 0; a < 2; ++a) {
      const ArmDef& Ac = g_arm[a]; if (Ac.clav < 0) continue;
      const int par = *(int*)(sh + bi + Ac.clav * 216 + 4); if (par < 0 || par >= nb) continue;
      const float* pc = (const float*)(sh + bi + Ac.clav * 216 + 96); const float* pp = (const float*)(sh + bi + par * 216 + 96);
      float Bc[3][3], Bp[3][3], Rel[3][3];
      for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) { Bc[r][c] = pc[c*4 + r]; Bp[r][c] = pp[c*4 + r]; }
      for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) Rel[r][c] = Bp[0][r]*Bc[0][c] + Bp[1][r]*Bc[1][c] + Bp[2][r]*Bc[2][c];   // Bp^T * Bc
      for (float* b : { data, orig }) {
        const float* mp = b + par * 12; float* mc = b + Ac.clav * 12; float nr[3][3];
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) nr[r][c] = mp[r*4+0]*Rel[0][c] + mp[r*4+1]*Rel[1][c] + mp[r*4+2]*Rel[2][c];
        if (b == data) { static int nlog[2] = {}; if (nlog[a] < 3) { ++nlog[a]; float tr = 0.f; for (int r = 0; r < 3; ++r) tr += mc[r*4+0]*nr[r][0] + mc[r*4+1]*nr[r][1] + mc[r*4+2]*nr[r][2];
          Log("View: clavicule %d (modele %d) : ecart a la pose de repos %.0f deg", a, idx, acosf(fminf(fmaxf((tr - 1.f) * 0.5f, -1.f), 1.f)) * 57.2958f); } }
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) mc[r*4+c] = nr[r][c];
      }
    }
  }
  bool actionHeld = Input_GestureHeld();   // geste d'epee (parade/charge/coup) : l'animation du jeu ne doit pas devenir la pose de repos
  bool gameAct = actionHeld;   // actions qui declenchent une animation du jeu (pas la prise / squeeze)
  { VrInput vin; if (Xr_GetInput(&vin)) { gameAct = gameAct || vin.trigger[0] > 0.2f || vin.trigger[1] > 0.2f;
                                          actionHeld = gameAct || vin.squeeze[1] > 0.6f; } }
  { static DWORD lastAct = 0; if (gameAct) lastAct = GetTickCount(); else if (GetTickCount() - lastAct < 400) gameAct = true; }   // fin d'animation
  if (g_hfEnd && GetTickCount() - g_hfEnd < 600) gameAct = actionHeld = true;   // l'animation lourde finit : elle ne devient pas la pose de repos
  for (int hnd = 0; hnd < 2; ++hnd) {
    float org[3]; M3 M;
    const ArmDef& A = g_arm[hnd];
    if (A.sh < 0 || !HandPose(hnd, org, M)) continue;
    const bool drawing = g_models[idx].first && GetTickCount() - g_nockTick < 150;
    if (drawing) {   // corde tendue : l'arc prend l'axe de visee, la main gauche (arc) et la droite (corde) suivent cet axe
      float oR[3], oL[3]; M3 mR, mL;
      if (HandPose(1, oR, mR) && HandPose(0, oL, mL)) {
        V3f f = Vn({ oL[0]-oR[0], oL[1]-oR[1], oL[2]-oR[2] });
        if (GetTickCount() - g_aimTick < 120) f = { g_aimAxis[0], g_aimAxis[1], g_aimAxis[2] };   // meme axe que l'arc : la main pointe dans le sens de la fleche
        if (Vl(f) > 0.5f) {
          g_handFrameAxis[0] = f.x; g_handFrameAxis[1] = f.y; g_handFrameAxis[2] = f.z; g_handFrameTick = GetTickCount();
          V3f y = Vn(Vc({0, 0, 1}, f)); if (Vl(y) < 0.1f) y = { 0, 1, 0 };
          V3f z = Vc(f, y);
          float ca = g_bowCant * kDeg2Rad; z = Vn(Va(Vm(z, cosf(ca)), Vm(Vc(f, z), sinf(ca)))); y = Vc(z, f);
          M.m[0][0] = f.x; M.m[1][0] = f.y; M.m[2][0] = f.z;
          M.m[0][1] = y.x; M.m[1][1] = y.y; M.m[2][1] = y.z;
          M.m[0][2] = z.x; M.m[1][2] = z.y; M.m[2][2] = z.z;
        }
      }
    }
    float off[3] = { g_handOff[0] * 0.3937f, g_handOff[1] * (hnd == 1 ? 1.f : -1.f) * 0.3937f, g_handOff[2] * 0.3937f };
    if (drawing) { const float* d = g_drawHand[hnd]; off[0] += d[0] * 0.3937f; off[1] += d[1] * (hnd == 1 ? 1.f : -1.f) * 0.3937f; off[2] += d[2] * 0.3937f; }
    for (int i = 0; i < 3; ++i) org[i] += M.m[i][0]*off[0] + M.m[i][1]*off[1] + M.m[i][2]*off[2];
    float pl[3]; bool hasPole = ElbowPole(hnd, pl);
    if (drawing && hnd == 1) {   // corde tendue, sans suivi du corps : le coude de la main de corde part vers l'arriere et l'exterieur, a hauteur de l'epaule (pas vers le bas)
      VrInput bv; bool tracked = Xr_GetInput(&bv) && bv.bodyValid[1];
      if (!tracked) {
        M3 g = AngleMatrix(0.f, g_lastBase[4], 0.f); const float w[3] = { -0.6f, -1.f, 0.25f };
        float l = sqrtf(w[0]*w[0] + w[1]*w[1] + w[2]*w[2]);
        for (int i = 0; i < 3; ++i) pl[i] = (g.m[i][0]*w[0] + g.m[i][1]*w[1] + g.m[i][2]*w[2]) / l;
        hasPole = true;
      }
    }
    V3f pole = { pl[0], pl[1], pl[2] };
    M3 R3 = Mul(Mul(M, rp), Transpose(G));                  // poignet : orientation de la manette relative a celle du modele
    M3 Bw;   // orientation du poignet dans la pose de reference du modele (mstudiobone::poseToBone, offset 96 : on prend la transposee)
    {
      const float* p2b = (const float*)(sh + *(int*)(sh + 0xA0) + A.wr * 216 + 96);
      for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) Bw.m[r][c] = p2b[c*4+r];
      static void* loggedB[8] = {}; static int nlb = 0; bool seen = false;
      for (int i = 0; i < nlb; ++i) if (loggedB[i] == (void*)(sh + hnd)) seen = true;
      if (!seen && nlb < 8) { loggedB[nlb++] = (void*)(sh + hnd);
        float n0 = sqrtf(Bw.m[0][0]*Bw.m[0][0] + Bw.m[1][0]*Bw.m[1][0] + Bw.m[2][0]*Bw.m[2][0]);
        Log("View: poignet %d pose de reference : %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f (norme col0 %.2f)", hnd,
            Bw.m[0][0], Bw.m[0][1], Bw.m[0][2], Bw.m[1][0], Bw.m[1][1], Bw.m[1][2], Bw.m[2][0], Bw.m[2][1], Bw.m[2][2], n0); }
    }
    M3 Rc;   // correction d'orientation des mains (reglages VR, par main) : roulis, tangage, lacet dans le repere de la manette
    {
      const float* hr = g_handRot[Input_Armed() ? 1 : 0][hnd];
      float a = hr[0] * kDeg2Rad, b = hr[1] * kDeg2Rad, y = hr[2] * kDeg2Rad;
      if (drawing) { a += g_drawHand[hnd][3] * kDeg2Rad; b += g_drawHand[hnd][4] * kDeg2Rad; y += g_drawHand[hnd][5] * kDeg2Rad; }   // se cumule avec la correction d'arme
      M3 Rx = {{{1, 0, 0}, {0, cosf(a), -sinf(a)}, {0, sinf(a), cosf(a)}}};
      M3 Ry = {{{cosf(b), 0, sinf(b)}, {0, 1, 0}, {-sinf(b), 0, cosf(b)}}};
      M3 Rz = {{{cosf(y), -sinf(y), 0}, {sinf(y), cosf(y), 0}, {0, 0, 1}}};
      Rc = Mul(Rz, Mul(Ry, Rx));
    }
    R3 = Mul(Mul(Mul(M, rp), Rc), Transpose(G));
    V3f tgt = { org[0], org[1], org[2] };
    M3 Mc = Mul(Mul(M, rp), Rc);
    // La manette est tenue dans la paume, pas au poignet : 1re passe pour mesurer l'ecart poignet -> paume une fois la main orientee,
    // puis on recommence (depuis la pose d'origine) avec une cible reculee de cet ecart.
    bool palm = g_palm > 0.f && A.hand >= 0 && A.knuckle >= 0 && nb <= 128;
    for (int pass = palm ? 0 : 1; pass < 2; ++pass) {
      if (pass == 1 && palm) for (int k = 0; k < A.nSh; ++k) memcpy(data + A.subSh[k]*12, orig + A.subSh[k]*12, 48);
      if (pass == 1 && palm && A.clav >= 0) memcpy(data + A.clav*12, orig + A.clav*12, 48);
      SolveArm(data, A, tgt, hasPole ? &pole : nullptr, hnd);
      if (pass == 1) {   // DIAG : geometrie du bras (corde tendue ou non)
        static DWORD lastD[2] = {}; static int nD = 0; DWORD nwd = GetTickCount();
        if (nwd - lastD[hnd] > (drawing ? 250u : 600u) && nD < 1500) { lastD[hnd] = nwd; ++nD;
          V3f S = BonePos(data, A.sh), E = BonePos(data, A.el), W = BonePos(data, A.wr);
          float cam[3] = { g_lastOut[0], g_lastOut[1], g_lastOut[2] };
          Log("DIAG bras %d %s modele%d%s: cam(%.1f %.1f %.1f) epaule(%.1f %.1f %.1f) coude(%.1f %.1f %.1f) poignet(%.1f %.1f %.1f) cible(%.1f %.1f %.1f) | coude-cam %.1f, epaule-cam %.1f, epaule-cible %.1f, pole %s(%.2f %.2f %.2f) k=%.2f lift=%.1f | T(%.1f %.1f %.1f) epauleAvantT(%.1f %.1f %.1f) os0(%.1f %.1f %.1f)",
              hnd, drawing ? "corde" : "repos", idx, g_models[idx].first ? "(first)" : "(autre)", cam[0], cam[1], cam[2], S.x, S.y, S.z, E.x, E.y, E.z, W.x, W.y, W.z, tgt.x, tgt.y, tgt.z,
              sqrtf((E.x-cam[0])*(E.x-cam[0]) + (E.y-cam[1])*(E.y-cam[1]) + (E.z-cam[2])*(E.z-cam[2])),
              sqrtf((S.x-cam[0])*(S.x-cam[0]) + (S.y-cam[1])*(S.y-cam[1]) + (S.z-cam[2])*(S.z-cam[2])),
              Vl(Vs(tgt, S)), hasPole ? "oui" : "non", pole.x, pole.y, pole.z, g_armK, g_eyeLiftU, g_dbgT[0], g_dbgT[1], g_dbgT[2], g_dbgS0[0], g_dbgS0[1], g_dbgS0[2], g_dbgB0[0], g_dbgB0[1], g_dbgB0[2]); }
      }
      PoseHand(data, orig, A, Mc, G, Bw, actionHeld, pass == 1, gameAct, sh + *(const int*)(sh + 0xA0));   // main orientee par la manette seule (+ figee, sans animations du jeu)
      (void)R3;
      if (pass == 1 && Trace_On() && A.hand >= 0 && A.knuckle >= 0 && nb <= 128) {   // test : la paume tombe-t-elle sur la manette ?
        const V3f hp = BonePos(data, A.hand), kp = BonePos(data, A.knuckle), pc = Va(hp, Vm(Vs(kp, hp), g_palm));
        const V3f want = { org[0], org[1], org[2] };
        const float err = Vl(Vs(pc, want)), reach = Vl(Vs(want, BonePos(data, A.sh)));
        static DWORD nextT[8][2]; static DWORD nextA = 0; const DWORD nwT = GetTickCount();
        const bool bad = err > 4.f && !drawing;
        if ((int)(nwT - nextT[idx & 7][hnd]) >= 0 || (bad && (int)(nwT - nextA) >= 0)) {
          nextT[idx & 7][hnd] = nwT + 200; if (bad) nextA = nwT + 1000;
          Trace("MAIN %c modele%d%s erreur %.1f u | manette-cam(%.1f %.1f %.1f) paume-cam(%.1f %.1f %.1f) epaule->manette %.1f%s%s", hnd ? 'D' : 'G', idx, g_models[idx].first ? "(arme)" : "", err,
                want.x - g_lastOut[0], want.y - g_lastOut[1], want.z - g_lastOut[2], pc.x - g_lastOut[0], pc.y - g_lastOut[1], pc.z - g_lastOut[2], reach,
                drawing ? " corde" : "", bad ? "  <== ANOMALIE main loin de la manette" : "");
          if (bad && err > 8.f) Trace_RequestShot("main");
        }
      }
      if (pass == 0) {
        V3f hp = BonePos(data, A.hand), kp = BonePos(data, A.knuckle);
        V3f pc = Va(hp, Vm(Vs(kp, hp), g_palm));               // centre de la paume
        { float pl2 = Vl(Vs(pc, BonePos(data, A.wr))); if (pl2 > 0.5f && pl2 < 8.f) g_palmLenU = pl2; }   // ecart poignet -> paume (pour la portee)
        tgt = Vs(tgt, Vs(pc, BonePos(data, A.wr)));            // le poignet recule pour que la paume tombe sur la manette
      }
    }
    {   // arc : la main de l'arc garde sa prise ; la main de la corde peut pointer (grip) tant qu'on ne tire pas
      const bool bowOn = GetTickCount() - g_bowSeen < 500, nocking = GetTickCount() - g_nockTick < 150;
      VrInput fin; float gr = 0.f, tr = 0.f; bool have = Xr_GetInput(&fin); if (have) { gr = fin.squeeze[hnd]; tr = fin.trigger[hnd]; }
      bool ok = g_fingOn && A.hand >= 0 && nb <= 128;
      if (ok && bowOn && hnd == 1 && nocking) {   // corde tendue : index et majeur accrochent la corde (legerement replies), pouce, annulaire et auriculaire fermes
        static const float kStr[5] = { 0.45f, 0.45f, 1.f, 1.f, 1.f };
        DriveFingers(data, orig, A, hnd, 0.f, 0.f, kStr); ok = false;
      }
      if (bowOn) { if (hnd == 0 || nocking || tr > 0.2f) ok = false; tr = 0.f; }
      else if ((hnd == 1 && Input_WeaponEntity()) || Input_MeleeHeld()) ok = false;   // arme tenue : le grip sert a parer, pas aux doigts
      if (ok) DriveFingers(data, orig, A, hnd, gr, tr);
    }
    did = true;
  }
  { static bool k8 = false; bool d8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0; if (d8 && !k8) { g_dbgNoDetilt = !g_dbgNoDetilt; Log("DIAG F8: redressement du corps sur le modele first (arme) %s", g_dbgNoDetilt ? "desactive (defaut)" : "ACTIF"); } k8 = d8; }
  {   // le pan evase des manches est lie aux os SK_Spine_* (trouves par diagnostic) : echelle 0 pour chaque modele de bras (56 os : index 0 ; 73 os : index 1 a 4)
    static char* cSh[8] = {}; static int cIdx[8][6], cN[8]; static int nc = 0, cNext = 0; int ci = -1;
    for (int q = 0; q < nc; ++q) if (cSh[q] == sh) ci = q;
    if (ci < 0) {
      ci = nc < 8 ? nc++ : (cNext++ & 7); cSh[ci] = sh; cN[ci] = 0;
      int bi = *(int*)(sh + 0xA0);
      for (int i = 0; i < nb && cN[ci] < 6; ++i) { const char* nm = sh + bi + i * 216 + *(int*)(sh + bi + i * 216); if (!_strnicmp(nm, "SK_Spine_", 9)) cIdx[ci][cN[ci]++] = i; }
    }
    if (ci >= 0 && g_hideSpine) for (int q = 0; q < cN[ci]; ++q) { float* m0 = data + cIdx[ci][q] * 12; for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m0[r*4 + c] = 0.f; }
  }
  if (nb >= 2) {   // DIAG (F7) : masque (echelle 0) un os non-doigt a chaque appui, tous modeles confondus, pour trouver celui qui porte le pan evase
    int L[128], nl = 0; int bi = *(int*)(sh + 0xA0);
    for (int i = 0; i < nb && nl < 128; ++i) { const char* nm = sh + bi + i * 216 + *(int*)(sh + bi + i * 216); char lo[64]; strncpy_s(lo, nm, _TRUNCATE); _strlwr_s(lo); if (!strstr(lo, "finger") && !strstr(lo, "thumb")) L[nl++] = i; }
    static int st = -1; static bool kp = false;
    bool dn = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    if (dn && !kp) { st = st + 1 >= nl ? -1 : st + 1;
      if (st >= 0) Log("DIAG F7: os masque n=%d/%d (index %d : %s)", st + 1, nl, L[st], sh + bi + L[st] * 216 + *(int*)(sh + bi + L[st] * 216)); else Log("DIAG F7: aucun os masque"); }
    kp = dn;
    if (st >= 0 && st < nl) { float* m = data + L[st] * 12; for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4 + c] = 0.f; }
  }
  if (did && g_models[idx].first) { memcpy(g_snapP, data, bytes); g_snapArms = g_models[idx].arm; g_snapOk = true; }
  {   // F9 : bascule le masquage des manches du modele "first" (56 os, dessine par-dessus le corps avec une arme) ; les mains et l'arme restent
    static bool s_dbg = false;   // F11 : bascule (diagnostic) l affichage des bras du viewmodel ; par defaut ils sont masques (reglage)
    { static bool k10 = false; bool d10 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0; if (d10 && !k10) { s_dbg = !s_dbg; Log("DIAG F11: bras du viewmodel %s", (g_hideWpnArms != s_dbg) ? "masques" : "visibles"); } k10 = d10; }
    if (did && (g_hideWpnArms != s_dbg) && g_models[idx].first && nb <= 128) {
      if (cache && cache != data) memcpy(cache, data, bytes);   // le cache reste intact (l arme s y accroche)
      for (int b = 0; b < nb; ++b) { float* m = data + b * 12; m[11] -= 30000.f; }
      hiddenFirst = true;
    }
    if (did && g_hideFirstSleeves && g_models[idx].first && nb <= 128) {
      const int bi2 = *(int*)(sh + 0xA0);
      for (int a = 0; a < 2; ++a) { const ArmDef& Ah = g_arm[a]; if (Ah.sh < 0 || Ah.wr < 0) continue;
        int ids[4] = { Ah.clav, Ah.sh, Ah.el, *(int*)(sh + bi2 + Ah.wr * 216 + 4) };   // clavicule, epaule, coude, avant-bras
        for (int q = 0; q < 4; ++q) if (ids[q] >= 0 && ids[q] < nb) { float* m = data + ids[q] * 12; for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m[r*4 + c] = 0.f; } }
    }
  }
  if (did && nb <= 128) {   // DIAG epaules en avant : orientation du buste et des clavicules (repere du lacet du corps), ecart a la pose de repos ; ecrit seulement quand ca change
    static float last[6][3], lastP[6][3]; static DWORD lt[6]; DWORD nwT = GetTickCount();
    if (nwT - lt[idx] > 2000) {   // sans plafond : le defaut apparait apres des combats, donc tard dans la session
      const int bi = *(int*)(sh + 0xA0); const char* want[3] = { "SK_Spine_4", "SK_L_Collarbone", "SK_R_Collarbone" }; float dev[3] = { 0, 0, 0 };
      M3 Y = AngleMatrix(0.f, g_lastBase[4], 0.f);
      for (int q = 0; q < 3; ++q) for (int i = 0; i < nb; ++i) {
        const char* b = sh + bi + i * 216; if (_stricmp(b + *(int*)b, want[q])) continue;
        const float* p2b = (const float*)(b + 96); const float* m = data + i * 12; float tr = 0.f;
        for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) tr += (Y.m[0][r]*m[0*4+c] + Y.m[1][r]*m[1*4+c] + Y.m[2][r]*m[2*4+c]) * p2b[c*4 + r];
        dev[q] = acosf(fminf(fmaxf((tr - 1.f) * 0.5f, -1.f), 1.f)) * 57.2958f; break;
      }
      float pos[3] = { 0, 0, 0 };   // poitrine dans le repere de la camera : un buste avance ou monte fait voir les manches
      for (int i = 0; i < nb; ++i) { const char* b = sh + bi + i * 216; if (_stricmp(b + *(int*)b, "SK_Spine_4")) continue;
        const float* m = data + i * 12; const float P[3] = { m[3] - g_lastBase[0], m[7] - g_lastBase[1], m[11] - g_lastBase[2] };
        for (int r = 0; r < 3; ++r) pos[r] = G.m[0][r]*P[0] + G.m[1][r]*P[1] + G.m[2][r]*P[2]; break; }
      if (fabsf(dev[0]-last[idx][0]) > 8.f || fabsf(dev[1]-last[idx][1]) > 8.f || fabsf(dev[2]-last[idx][2]) > 8.f
          || fabsf(pos[0]-lastP[idx][0]) > 3.f || fabsf(pos[1]-lastP[idx][1]) > 3.f || fabsf(pos[2]-lastP[idx][2]) > 3.f) {
        lt[idx] = nwT; memcpy(last[idx], dev, sizeof dev); memcpy(lastP[idx], pos, sizeof pos);
        Log("BUSTE modele%d%s : colonne %.0f deg, clavicule G %.0f, D %.0f (torsion %.0f) | poitrine %.1f %.1f %.1f | %s", idx, g_models[idx].first ? "(first)" : "", dev[0], dev[1], dev[2], g_torsoTurn * 57.2958f, pos[0], pos[1], pos[2], Input_WeaponEntity() ? "arme" : "mains nues");
      }
    }
  }
  if (did) {
    memcpy(g_lastProc[idx], data, bytes);
    if (cache && cache != data && !hiddenFirst) memcpy(cache, data, bytes);
    static bool logged = false; if (!logged) { logged = true; Log("View: os traites (tampon=%s cache=%s)", out ? "oui" : "non", cache ? "oui" : "non"); }
  }
  return r;
}

static void InstallBoneHook(BYTE* clientBase) {
  static bool done = false; if (done) return; done = true;
  static const BYTE p[8] = { 0x81, 0xEC, 0x4C, 0x0E, 0x00, 0x00, 0x53, 0x55 };
  BYTE* t = clientBase + 0x20F160;
  if (memcmp(t, p, 8) != 0 || clientBase[0x208180] != 0x56) { Log("View: prologue SetupBones inattendu -> os non pilotes"); return; }
  g_getModelPtr = (PFN_GetModelPtr)(clientBase + 0x208180);
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_SetupBones, (void**)&g_origSetup);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook SetupBones %s (cible %p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
}

static void InstallHandHook(BYTE* clientBase) {
  if (g_handHooked) return;
  g_handHooked = true;
  static const BYTE pCalc[8] = { 0xA1, 0x58, 0x9C, 0x3C, 0x24, 0x8B, 0x40, 0x04 };
  static const BYTE pSetO[4] = { 0x83, 0xEC, 0x60, 0x55 }, pSetA[5] = { 0x53, 0x56, 0x57, 0x8B, 0xF1 };
  BYTE* t = clientBase + 0x2044E0;
  // pCalc contient une adresse absolue (relogee si client.dll n'est pas charge a 0x24000000) : on ne compare que les opcodes
  bool okCalc = t[0] == pCalc[0] && memcmp(t + 5, pCalc + 5, 3) == 0;
  if (!okCalc || memcmp(clientBase + 0x21FBA0, pSetO, 4) || memcmp(clientBase + 0x21FB10, pSetA, 5)) { Log("View: prologues viewmodel inattendus -> arme non asservie"); return; }
  g_setOrigin = (PFN_SetVec)(clientBase + 0x21FB10); g_setAngles = (PFN_SetVec)(clientBase + 0x21FBA0);   // verifie au diag : 0x21FB10 ecrit +0x440 (origine), 0x21FBA0 ecrit +0x324 (angles)
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_VMCalc, (void**)&g_origVMCalc);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook viewmodel CalcView %s (cible %p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
}

void View_SetHFov(float deg) { g_cfgHFovDeg = deg; }
void View_SetFollowHead(bool on, int hand) { g_followHead = on; g_followHand = hand; }
bool View_GetBaseOrigin(float o[3]) { if (!g_haveLast) return false; for (int i = 0; i < 3; ++i) o[i] = g_lastBase[i]; return true; }
bool View_InWorld() { return Xr_StereoActive(); }
void View_SetEnabled(bool on) { g_enabled = on; }
// Taille du joueur : la camera (et les mains) sont relevees de la difference entre la hauteur reelle des yeux du joueur et celle du personnage (64 u).
static void UpdateUpm() {
  g_unitsPerMeter = g_upmCfg;
  float l = 0.f;
  if (g_userEyeM > 1.0f && g_userEyeM < 2.3f) l = fminf(fmaxf(g_userEyeM * g_unitsPerMeter - 64.f, -10.f), 12.f);
  if (fabsf(l - g_eyeLiftU) > 0.01f) { g_eyeLiftU = l; Log("View: taille du joueur -> yeux releves de %.1f u (%.0f cm ; yeux reels %.0f cm)", l, l / g_unitsPerMeter * 100.f, g_userEyeM * 100.f); }
}
void View_Configure(bool stereo, float hfovDeg, int fovModel, float upm) {
  g_stereoCfg = stereo; g_cfgHFovDeg = hfovDeg; g_fovModel = fovModel; if (upm > 1.f) g_upmCfg = upm; UpdateUpm();
}
void View_SetUserEye(float m) { g_userEyeM = m; UpdateUpm(); }
void View_SetBackbuffer(UINT w, UINT h) { g_bbW = w; g_bbH = h; }

static void SrvWeaponSample();
bool View_ConsumeFrame(StereoEye* out, int* eye) {
  SrvWeaponSample();
  bool st = g_viewCalls > 0 && g_curStereo && g_enabled;
  if (st) { *out = g_cur; *eye = g_eye; g_eye ^= 1; }
  g_viewCalls = 0; g_curStereo = false;
  return st;
}

// Identification d'objets du serveur par RTTI (nom de classe lu via la vtable) : sur et borne, contrairement a un parcours de pointeurs.
static bool RttiName(const void* p, char* out, int n) {
  out[0] = 0;
  if ((uintptr_t)p < 0x10000 || (uintptr_t)p > 0x7FFE0000u || ((uintptr_t)p & 3)) return false;
  __try {
    void** vt = *(void***)p;
    HMODULE sv = GetModuleHandleW(L"server.dll"); if (!sv) return false;
    auto* nt = (IMAGE_NT_HEADERS32*)((BYTE*)sv + ((IMAGE_DOS_HEADER*)sv)->e_lfanew);
    if ((BYTE*)vt < (BYTE*)sv || (BYTE*)vt >= (BYTE*)sv + nt->OptionalHeader.SizeOfImage) return false;
    BYTE* col = (BYTE*)vt[-1];
    if ((BYTE*)col < (BYTE*)sv || (BYTE*)col >= (BYTE*)sv + nt->OptionalHeader.SizeOfImage) return false;
    BYTE* td = *(BYTE**)(col + 12);
    if ((BYTE*)td < (BYTE*)sv || (BYTE*)td >= (BYTE*)sv + nt->OptionalHeader.SizeOfImage) return false;
    const char* s = (const char*)(td + 8);
    if (s[0] != '.' || s[1] != '?') return false;
    int i = 0; for (; i < n - 1 && s[i] >= 32 && s[i] < 127; ++i) out[i] = s[i]; out[i] = 0; return i > 4;
  } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void FindOwners(void* arrow, void* stackTop, void* retAddr) {
  char nm[96]; int found = 0;
  HMODULE sv = GetModuleHandleW(L"server.dll");
  Log("View: owners - retour du lancement = server.dll+0x%X", (unsigned)((BYTE*)retAddr - (BYTE*)sv));
  if (RttiName(arrow, nm, sizeof nm)) Log("View: owners - fleche = %s", nm);
  for (int o = 0; o < 0x2200 && found < 40; o += 4) {   // champs de la fleche
    void* v = nullptr; __try { v = *(void**)((char*)arrow + o); } __except (EXCEPTION_EXECUTE_HANDLER) { break; }
    if (v != arrow && RttiName(v, nm, sizeof nm)) { Log("View: owners - fleche+0x%X -> %p %s", o, v, nm); ++found; }
  }
  for (int o = 0; o < 0x1000 && found < 80; o += 4) {   // pile appelante
    void* v = nullptr; __try { v = *(void**)((char*)stackTop + o); } __except (EXCEPTION_EXECUTE_HANDLER) { break; }
    if (v != arrow && RttiName(v, nm, sizeof nm)) { Log("View: owners - pile+0x%X -> %p %s", o, v, nm); ++found; }
  }
}
// ---- Arme et viewmodel cote serveur : retrouves par RTTI, puis suivis pendant la charge de l'arc (diagnostic du delai de tir) ----
static bool ReadableRegion(const MEMORY_BASIC_INFORMATION& m) {
  if (m.State != MEM_COMMIT || (m.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
  return (m.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)) != 0;
}
static int ScanDwords(uintptr_t lo, uintptr_t hi, DWORD val, DWORD* out, int maxOut, bool heapOnly) {
  int n = 0; MEMORY_BASIC_INFORMATION mbi; uintptr_t p = lo;
  while (p < hi && VirtualQuery((void*)p, &mbi, sizeof mbi) == sizeof mbi) {
    uintptr_t b = (uintptr_t)mbi.BaseAddress, e = b + mbi.RegionSize; if (e <= p) break;
    bool ok = ReadableRegion(mbi) && (!heapOnly || (mbi.Protect == PAGE_READWRITE && mbi.Type == MEM_PRIVATE && mbi.RegionSize < (64u << 20)));
    if (ok) {
      uintptr_t s = b < lo ? lo : b, t = e > hi ? hi : e;
      __try { for (DWORD* q = (DWORD*)((s + 3) & ~3u); (uintptr_t)(q + 1) <= t; ++q) if (*q == val && n < maxOut) out[n++] = (DWORD)(uintptr_t)q; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    p = e;
  }
  return n;
}
static void* g_srvCand[4] = {}; static int g_srvNC = 0;
static void* FindObjectByRtti(const char* typeName) {
  HMODULE sv = GetModuleHandleW(L"server.dll"); if (!sv) return nullptr;
  auto* nt = (IMAGE_NT_HEADERS32*)((BYTE*)sv + ((IMAGE_DOS_HEADER*)sv)->e_lfanew);
  uintptr_t lo = (uintptr_t)sv, hi = lo + nt->OptionalHeader.SizeOfImage; size_t L = strlen(typeName);
  uintptr_t td = 0;
  { MEMORY_BASIC_INFORMATION mbi; uintptr_t p = lo;
    while (!td && p < hi && VirtualQuery((void*)p, &mbi, sizeof mbi) == sizeof mbi) {
      uintptr_t b = (uintptr_t)mbi.BaseAddress, e = b + mbi.RegionSize; if (e <= p) break;
      if (ReadableRegion(mbi)) { uintptr_t s = b < lo ? lo : b, t = e > hi ? hi : e;
        __try { for (uintptr_t a = s; a + L < t; ++a) if (*(char*)a == typeName[0] && memcmp((void*)a, typeName, L + 1) == 0) { td = a - 8; break; } } __except (EXCEPTION_EXECUTE_HANDLER) {} }
      p = e; } }
  if (!td) { Log("View: serveur - type %s introuvable", typeName); return nullptr; }
  DWORD colsAt[8]; int nc = ScanDwords(lo, hi, (DWORD)td, colsAt, 8, false); DWORD vt = 0;
  for (int i = 0; i < nc && !vt; ++i) {
    DWORD col = colsAt[i] - 12; DWORD vtAt[4];
    __try { if (*(DWORD*)col != 0) continue; } __except (EXCEPTION_EXECUTE_HANDLER) { continue; }
    if (ScanDwords(lo, hi, col, vtAt, 4, false) > 0) vt = vtAt[0] + 4;
  }
  if (!vt) { Log("View: serveur - vtable de %s introuvable", typeName); return nullptr; }
  DWORD objs[8]; int no = ScanDwords(0x10000, 0x7FFE0000u, vt, objs, 8, true);
  Log("View: serveur - %s : vtable %p, %d objet(s)", typeName, (void*)vt, no);
  for (int i = 0; i < no; ++i) Log("View: serveur -   objet %p", (void*)objs[i]);
  g_srvNC = 0; for (int i = 0; i < no; ++i) if (objs[i] > 0x2000000 && g_srvNC < 4) g_srvCand[g_srvNC++] = (void*)objs[i];   // les objets bas (donnees statiques) ne sont pas des entites
  return g_srvNC > 0 ? g_srvCand[0] : nullptr;
}
static void* g_srvWeapon = nullptr; static void* g_srvViewModel = nullptr; static bool g_srvTried = false;
static bool g_srvDiag = false;   // ini [Bow] SrvDiag=1 : diagnostic du serveur (recherche arme/viewmodel + suivi pendant la charge)
void View_SetSrvDiag(bool on) { g_srvDiag = on; g_srvTried = !on; }
static void SrvFind(void* viewModelFromStack) {
  if (g_srvTried) return; g_srvTried = true; g_srvViewModel = viewModelFromStack;
  const char* names[] = { ".?AVCWeaponArxCrossBow@@", ".?AVCWeaponArxBow@@", ".?AVCArxCrossBow@@" };
  for (const char* n : names) { g_srvWeapon = FindObjectByRtti(n); if (g_srvWeapon) break; }
  Log("View: serveur - arme %p, viewmodel %p", g_srvWeapon, g_srvViewModel);
}
static void SrvWeaponSample() {
  if (!g_srvWeapon) return;
  static const int N = 0x600; static bool prev = false, active = false, printed = false; static DWORD t0 = 0;
  static DWORD last[3][N], first[3][N], tFirst[3][N]; static unsigned short cnt[3][N]; static int presses = 0;
  void* obj[3] = { g_srvCand[0], g_srvNC > 1 ? g_srvCand[1] : nullptr, g_srvViewModel };
  const bool trig = Input_BowTrigger(); const DWORD now = GetTickCount();
  if (trig && !prev && presses < 4) {
    ++presses; active = true; printed = false; t0 = now; memset(cnt, 0, sizeof cnt);
    for (int k = 0; k < 3; ++k) { if (!obj[k]) continue; __try { memcpy(last[k], obj[k], sizeof last[k]); memcpy(first[k], obj[k], sizeof first[k]); } __except (EXCEPTION_EXECUTE_HANDLER) { active = false; } }
    Log("View: serveur - appui #%d", presses);
  }
  if (!trig && prev && active) Log("View: serveur - relachement a +%lums", now - t0);
  prev = trig;
  if (!active) return;
  for (int k = 0; k < 3; ++k) {
    if (!obj[k]) continue; DWORD cur[N];
    __try { memcpy(cur, obj[k], sizeof cur); } __except (EXCEPTION_EXECUTE_HANDLER) { continue; }
    for (int i = 0; i < N; ++i) if (cur[i] != last[k][i]) { if (!cnt[k][i]) tFirst[k][i] = now - t0; if (cnt[k][i] < 60000) ++cnt[k][i]; last[k][i] = cur[k ? i : i]; }
  }
  if (!printed && now - t0 > 4500) {
    printed = true; active = false;
    for (int k = 0; k < 3; ++k) { int n = 0; if (!obj[k]) continue; Log("View: serveur - resume %s", k == 0 ? "arme A" : (k == 1 ? "arme B" : "viewmodel"));
      for (int i = 0; i < N && n < 100; ++i) if (cnt[k][i] >= 1 && cnt[k][i] <= 12) {
        float ff, fl; memcpy(&ff, &first[k][i], 4); memcpy(&fl, &last[k][i], 4);
        Log("View: serveur - %s +0x%04X x%u des +%lums : %d -> %d (float %.3f -> %.3f)", k == 0 ? "A" : (k == 1 ? "B" : "vm"), i * 4, (unsigned)cnt[k][i], tFirst[k][i], (int)first[k][i], (int)last[k][i], ff, fl); ++n; }
      int m = 0; for (int i = 0; i < N && m < 70; ++i) if (cnt[k][i] > 12) { float ff, fl; memcpy(&ff, &first[k][i], 4); memcpy(&fl, &last[k][i], 4); if (fabsf(ff) < 1e5f && fabsf(fl) < 1e5f) { Log("View: serveur - %s FREQ +0x%04X x%u : float %.4f -> %.4f", k == 0 ? "A" : (k == 1 ? "B" : "vm"), i * 4, (unsigned)cnt[k][i], ff, fl); ++m; } } }
  }
}
// Tir : la fleche reelle (serveur) est creee a la position d'origine du jeu ; au lancement on la deplace sur la fleche VR encochee.
typedef void (__fastcall *PFN_ArrowLaunch)(void* self, void* edx);
typedef void (__thiscall *PFN_SetAbsOrigin)(void* self, const float* v);
static PFN_ArrowLaunch g_origLaunch = nullptr;
static float g_arrowOff[3] = {0, 0, 0};   // decalage du point de depart de la fleche (unites Source), ini [Bow] ArrowOffX/Y/Z en cm
static int g_arrowMove = 0;   // ini [Bow] ArrowMove : 1 = SetAbsOrigin avant lancement (desactive : envoyait la fleche en haut a gauche), 2 = ecriture directe apres lancement (essai)
void View_SetArrowMove(int mode) { g_arrowMove = mode; }
void View_SetArrowOffset(float x, float y, float z) { g_arrowOff[0] = x * 0.3937f; g_arrowOff[1] = y * 0.3937f; g_arrowOff[2] = z * 0.3937f; }
static void __fastcall Hook_ArrowLaunch(void* self, void* edx) {
  if (g_srvDiag) { static int od = 0; if (od++ < 2) { int marker = 0; FindOwners(self, &marker, _ReturnAddress()); } }
  if (!g_srvTried) { void* vm = nullptr; int mk = 0; char nm[96]; for (int o = 0; o < 0x1000 && !vm; o += 4) { void* v = nullptr; __try { v = *(void**)((char*)&mk + o); } __except (EXCEPTION_EXECUTE_HANDLER) { break; } if (RttiName(v, nm, sizeof nm) && strstr(nm, "CBaseViewModel")) vm = v; } SrvFind(vm); }
  if (g_nockOk && g_enabled && GetTickCount() - g_nockTick < 500) {
    float* cur = (float*)((char*)self + 0x6C4);   // origine absolue de la fleche (serveur)
    float dx = g_nockPos[0]-cur[0], dy = g_nockPos[1]-cur[1], dz = g_nockPos[2]-cur[2];
    float d = sqrtf(dx*dx + dy*dy + dz*dz);
    static int n = 0; if (n++ < 6) Log("View: tir - fleche du jeu (%.0f %.0f %.0f) -> fleche VR (%.0f %.0f %.0f), ecart %.1f", cur[0], cur[1], cur[2], g_nockPos[0], g_nockPos[1], g_nockPos[2], d);
    if (g_arrowMove == 1 && d < 200.f) { float np[3] = { g_nockPos[0] + g_arrowOff[0], g_nockPos[1] + g_arrowOff[1], g_nockPos[2] + g_arrowOff[2] }; ((PFN_SetAbsOrigin)((BYTE*)GetModuleHandleW(L"server.dll") + 0x3C5B40 - 0x0))(self, np); }
  }
  if (g_arrowMove == 3 && g_nockOk && g_enabled && GetTickCount() - g_nockTick < 500) {   // ecriture directe AVANT le lancement aussi (le sillage bleu part alors de la fleche VR)
    __try { float np[3] = { g_nockPos[0] + g_arrowOff[0], g_nockPos[1] + g_arrowOff[1], g_nockPos[2] + g_arrowOff[2] }; memcpy((char*)self + 0x6C4, np, 12); memcpy((char*)self + 0x750, np, 12); } __except (EXCEPTION_EXECUTE_HANDLER) {}
  }
  g_origLaunch(self, edx);
  if ((g_arrowMove == 2 || g_arrowMove == 3) && g_nockOk && g_enabled && GetTickCount() - g_nockTick < 500) {
    __try { float np[3] = { g_nockPos[0] + g_arrowOff[0], g_nockPos[1] + g_arrowOff[1], g_nockPos[2] + g_arrowOff[2] }; float* a = (float*)((char*)self + 0x6C4); float* b = (float*)((char*)self + 0x750); memcpy(a, np, 12); memcpy(b, np, 12); Log("View: tir - fleche deplacee (ecriture directe) -> (%.0f %.0f %.0f)", np[0], np[1], np[2]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
  }
}
static void InstallServerHook() {
  static bool done = false; if (done) return;
  HMODULE m = GetModuleHandleW(L"server.dll"); if (!m) return;
  done = true;
  BYTE* base = (BYTE*)m;
  auto* nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  static const BYTE p[12] = { 0x83, 0xEC, 0x4C, 0x53, 0x55, 0x56, 0x57, 0x6A, 0x00, 0x6A, 0x00, 0x68 };
  BYTE* t = base + 0x4F5E20;
  if (nt->OptionalHeader.SizeOfImage < 0x500000 || memcmp(t, p, 12) != 0 || base[0x3C5B40] != 0x83 || base[0x3C5B41] != 0xEC) { Log("View: server.dll inattendu -> tir de fleche non corrige"); return; }
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_ArrowLaunch, (void**)&g_origLaunch);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook lancement de fleche %s (%p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
}

// ---- Sorts : depart du projectile depuis la main droite ----
// server.dll RVA 0x47CC20 : « position et angles de depart du sort » (thiscall, this = sort, 2 sorties : Vector position, QAngle angles),
// utilisee par le lancer et par la pose des pieges. Pour le joueur, on remplace les deux par la main droite visible.
typedef void(__fastcall* PFN_SpellOrg)(void*, void*, float*, float*);
static PFN_SpellOrg g_origSpellOrg = nullptr;
static void* (__fastcall* g_spellOwner)(void*, void*) = nullptr;
static void* (__cdecl* g_localPlayerSv)() = nullptr;
static void* (__cdecl* g_playerByIndex)(int) = nullptr;
// Solo : le joueur est le n° 1. (La fonction 0x145470 est UTIL_GetCommandClient : elle ne repond que pendant une commande console.)
static void* __cdecl LocalPlayerSv() { return g_playerByIndex(1); }
static bool g_spellFromHand = true;
static float g_spellOff[3] = {4.f, 0.f, 0.f}, g_spellRot[2] = {0.f, 0.f};   // avant, droite, haut (unites) ; inclinaison vers le haut, vers la droite (deg)
void View_SetSpellOrigin(bool fromHand, float fwdCm, float rightCm, float upCm, float pitchDeg, float yawDeg) {
  g_spellFromHand = fromHand; g_spellOff[0] = fwdCm * 0.3937f; g_spellOff[1] = rightCm * 0.3937f; g_spellOff[2] = upCm * 0.3937f;
  g_spellRot[0] = pitchDeg; g_spellRot[1] = yawDeg;
}
static void __fastcall Hook_SpellOrg(void* self, void* edx, float* pos, float* ang) {
  g_origSpellOrg(self, edx, pos, ang);
  if (!g_spellFromHand || !g_enabled || !Xr_StereoActive()) return;
  __try {
    void* owner = g_spellOwner(self, nullptr);
    if (!owner || owner != g_localPlayerSv()) return;   // les sorts des PNJ ne sont pas touches
    float o[3]; M3 M;
    if (!HandPose(1, o, M)) return;
    float f[3], l[3], u[3]; for (int i = 0; i < 3; ++i) { f[i] = M.m[i][0]; l[i] = M.m[i][1]; u[i] = M.m[i][2]; }
    const float p = g_spellRot[0] * 0.0174533f, y = g_spellRot[1] * 0.0174533f;
    float d[3]; for (int i = 0; i < 3; ++i) d[i] = (f[i] * cosf(p) + u[i] * sinf(p)) * cosf(y) - l[i] * sinf(y);
    const float h = sqrtf(d[0]*d[0] + d[1]*d[1]); if (h < 1e-4f && fabsf(d[2]) < 1e-4f) return;
    { static int n = 0; static DWORD last = 0; if (n < 30 && GetTickCount() - last > 2000) { last = GetTickCount(); ++n;
        Log("View: depart de sort deplace : (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)", pos[0], pos[1], pos[2], o[0], o[1], o[2]); } }
    for (int i = 0; i < 3; ++i) pos[i] = o[i] + f[i] * g_spellOff[0] - l[i] * g_spellOff[1] + u[i] * g_spellOff[2];
    ang[0] = -atan2f(d[2], h) * 57.29578f; ang[1] = atan2f(d[1], d[0]) * 57.29578f; ang[2] = 0.f;
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// ---- Objets portes (caisse, tonneau, decor) ----
// On sait seulement QUAND un objet est porte (pour garder l'animation de lancer), via server.dll CGrabController::UpdateObject
// (RVA 0x4688D0 et 0x4C4340). Le placement reste celui du jeu : le faire suivre la main a ete essaye puis abandonne (le corps pivotait).
typedef bool(__fastcall* PFN_Grab)(void*, void*, void*, float);
static PFN_Grab g_origGrab = nullptr;
static PFN_Grab g_origGrabMM = nullptr;   // version MMTelekinesis_CGrabController
typedef void(__fastcall* PFN_TkHold)(void*, void*);
static PFN_TkHold g_origTkHold = nullptr;   // RVA 0x4C48E0 : appele a chaque image tant que la telekinesie tient un objet
static void (__fastcall* g_tkDetach)(void*, void*, int, int) = nullptr;   // RVA 0x4C2840 : DetachObject(son, lance)
static bool g_inTkHold = false; static DWORD g_tkHoldT = 0, g_tkDropReq = 0; static bool g_tkDone = false;
bool View_TkHolding() { return g_tkHoldT && GetTickCount() - g_tkHoldT < 200; }
void View_TkDrop() { g_tkDropReq = GetTickCount(); }
bool View_TkDropped() { const bool d = g_tkDone; g_tkDone = false; return d; }
static void __fastcall Hook_TkHold(void* weapon, void* edx) {
  g_tkHoldT = GetTickCount();
  if (g_tkDropReq && GetTickCount() - g_tkDropReq < 300) {   // poser : detacher sans lancer
    g_tkDropReq = 0; g_tkDone = true; g_tkHoldT = 0;
    Log("View: telekinesie - objet pose");
    g_tkDetach(weapon, nullptr, 1, 0);
    return;
  }
  g_inTkHold = true;
  g_origTkHold(weapon, edx);
  g_inTkHold = false;
}
static DWORD g_carryT = 0;   // dernier appel du portage a la main
bool View_Carrying() { return g_carryT && GetTickCount() - g_carryT < 200; }
static void MarkCarry() {
  if (g_inTkHold) return;
  if (!View_Carrying()) Log("View: objet pris a la main");
  g_carryT = GetTickCount();
}
static bool __fastcall Hook_Grab(void* self, void* edx, void* player, float maxErr) { MarkCarry(); return g_origGrab(self, edx, player, maxErr); }
static bool __fastcall Hook_GrabMM(void* self, void* edx, void* player, float maxErr) { MarkCarry(); return g_origGrabMM(self, edx, player, maxErr); }
static void InstallGrabHook(BYTE* base) {
  static const BYTE pG[8] = { 0x81, 0xEC, 0xB0, 0x01, 0x00, 0x00, 0x53, 0x56 };
  BYTE* t = base + 0x4688D0;
  if (memcmp(t, pG, 8) != 0) { Log("View: server.dll inattendu -> objets portes non lies a la main"); return; }
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_Grab, (void**)&g_origGrab);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook objets portes %s (%p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
  static const BYTE pM[8] = { 0x81, 0xEC, 0xA0, 0x01, 0x00, 0x00, 0x8B, 0x81 }, pH[4] = { 0x56, 0x8B, 0xF1, 0xE8 }, pD[9] = { 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x56, 0x8B, 0xF1 };
  BYTE* tm = base + 0x4C4340; BYTE* th = base + 0x4C48E0; BYTE* td = base + 0x4C2840;
  if (memcmp(tm, pM, 8) != 0 || memcmp(th, pH, 4) != 0 || memcmp(td, pD, 9) != 0) { Log("View: server.dll inattendu -> telekinesie / objets (version du jeu) non modifies"); return; }
  g_tkDetach = (void(__fastcall*)(void*, void*, int, int))td;
  s = MH_CreateHook(tm, (void*)&Hook_GrabMM, (void**)&g_origGrabMM);
  if (s == MH_OK) s = MH_EnableHook(tm);
  MH_STATUS s2 = MH_CreateHook(th, (void*)&Hook_TkHold, (void**)&g_origTkHold);
  if (s2 == MH_OK) s2 = MH_EnableHook(th);
  Log("View: hooks telekinesie %s / %s", s == MH_OK ? "installe" : MH_StatusToString(s), s2 == MH_OK ? "installe" : MH_StatusToString(s2));
}
static void InstallSpellHook() {
  static bool done = false; if (done) return;
  HMODULE m = GetModuleHandleW(L"server.dll"); if (!m) return;
  done = true;
  BYTE* base = (BYTE*)m;
  auto* nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  static const BYTE pT[8] = { 0x83, 0xEC, 0x54, 0x55, 0x57, 0x8B, 0xE9, 0xE8 }, pO[6] = { 0x85, 0xD2, 0x74, 0x45, 0x8B, 0x81 };
  BYTE* t = base + 0x47CC20; BYTE* own = base + 0x47AEF0; BYTE* loc = base + 0x145470;
  if (nt->OptionalHeader.SizeOfImage < 0x800000 || memcmp(t, pT, 8) != 0 || memcmp(own + 6, pO, 6) != 0 || loc[0] != 0xA1 || loc[5] != 0x83 || loc[6] != 0xC0) {
    Log("View: server.dll inattendu -> depart des sorts non modifie"); return; }
  if (loc[12] != 0x50 || loc[13] != 0xE8) { Log("View: server.dll inattendu -> depart des sorts non modifie"); return; }
  g_playerByIndex = (void*(__cdecl*)(int))(loc + 18 + *(int*)(loc + 14)); g_localPlayerSv = &LocalPlayerSv;
  g_spellOwner = (void*(__fastcall*)(void*, void*))own;
  MH_STATUS s = MH_CreateHook(t, (void*)&Hook_SpellOrg, (void**)&g_origSpellOrg);
  if (s == MH_OK) s = MH_EnableHook(t);
  Log("View: hook depart des sorts %s (%p)", s == MH_OK ? "installe" : MH_StatusToString(s), (void*)t);
  InstallGrabHook(base);
}

void View_Poll(int frameNo) {
  InstallPaintHook();
  InstallServerHook();
  InstallSpellHook();
  if (g_failed) return;
  if (g_installed) {
    if (frameNo == 900 && g_calls == 0) Log("View: ATTENTION OverrideView jamais appele apres 900 frames (client_sdk.dll actif ?)");
    return;
  }
  HMODULE m = GetModuleHandleW(L"client.dll");
  if (!m) return;
  BYTE* base = (BYTE*)m;
  auto* nt = (IMAGE_NT_HEADERS32*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  if (nt->FileHeader.TimeDateStamp != kClientTimestamp) {
    Log("View: client.dll inattendu (timestamp 0x%08lX) -> suivi de tete desactive", (unsigned long)nt->FileHeader.TimeDateStamp);
    g_failed = true; return;
  }
  BYTE* target = base + kOverrideViewRva;
  if (memcmp(target, kPrologue, 4) != 0) { Log("View: prologue OverrideView inattendu -> desactive"); g_failed = true; return; }
  MH_STATUS s = MH_CreateHook(target, (void*)&Hook_OverrideView, (void**)&g_orig);
  if (s == MH_OK) s = MH_EnableHook(target);
  if (s != MH_OK) { Log("View: hook OverrideView ECHEC: %s", MH_StatusToString(s)); g_failed = true; return; }
  InstallViewmodelHook(base);
  InstallHandHook(base);
  InstallBoneHook(base);
  g_installed = true;
  Log("View: hook ClientModeShared::OverrideView installe (client.dll %p, cible %p)", (void*)m, (void*)target);
}
}

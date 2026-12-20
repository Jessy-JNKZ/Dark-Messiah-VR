// Pont D3D9 -> D3D11 par readback asynchrone (le device standard du moteur ne partage pas de surface).
// Frame stereo : scene 3D (copiee avant le dessin 2D) et HUD/menus (copie au Present, sur fond transparent) separes.
#include "bridge.h"
#include "log.h"
#include "xr.h"
#include "view.h"
#include "input.h"
#include "trace.h"
#include "lens.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <vector>
#include <thread>
#include <cmath>
#include <cstdio>
#include "hudback.h"
#include "invgrid.h"

using Microsoft::WRL::ComPtr;

namespace dmvr {
static const int RING = 3;
struct Meta { bool stereo = false, split = false; int eye = 0; StereoEye se{}; };
struct Slot { IDirect3DSurface9* s[2] = {}; Meta m; };   // s[0] = scene seule (si split), s[1] = capture au Present
static Slot g_slots[RING];
static unsigned g_pos = 0, g_filled = 0;
static bool g_ready = false, g_splitDone = false, g_failed = false;
static IDirect3DDevice9* g_dev = nullptr;

static UINT g_w = 0, g_h = 0;
static D3DFORMAT g_fmt = D3DFMT_UNKNOWN;
static bool g_copyFailedLogged = false;
static unsigned g_copies = 0, g_skipped = 0;
static double g_accMs = 0; static unsigned g_accN = 0;

static ComPtr<ID3D11Device> g_d3d11;
static ComPtr<ID3D11DeviceContext> g_ctx;
static ComPtr<ID3D11Texture2D> g_rbTex, g_hudTex, g_eyeTex[2];
static bool g_hudBlank = false;   // la texture du HUD contient deja l'image vide
static bool g_hudKept = false;    // la texture du HUD contient l'inventaire compose pour la derniere image comparee
// -- FXAA (anticrenelage post-traitement applique a chaque oeil, pas au HUD) --
static bool g_fxaaCfg = true, g_fxaaOk = false, g_fxaaTried = false;
static float g_fxaaStrength = 1.0f, g_fxaaThr = 0.05f, g_fxaaSharp = 1.0f;
static ComPtr<ID3D11Texture2D> g_fxTex[2];
static ComPtr<ID3D11ShaderResourceView> g_eyeSrv[2];
static ComPtr<ID3D11RenderTargetView> g_fxRtv[2];
static ComPtr<ID3D11VertexShader> g_fxVs; static ComPtr<ID3D11PixelShader> g_fxPs;
static ComPtr<ID3D11SamplerState> g_fxSamp; static ComPtr<ID3D11Buffer> g_fxCb;
static volatile float g_heavyCharge = -1.f, g_heavyRemain = 0.f;   // etat de l'attaque lourde (halo / barre)
static bool g_heavyBar = false, g_bowGauge = true, g_heavyBow = false;   // g_heavyBow : l indicateur sert a l arc (jauge de charge, halo discret)
static inline bool HeavyBarOn() { return g_heavyBow ? false : g_heavyBar; }   // l arc a sa propre jauge (Xr_SetBowGauge)
void Bridge_SetFxaa(bool on, float strength, float threshold, float sharpen) { if (on && !g_fxaaCfg) g_fxaaTried = false; g_fxaaCfg = on; g_fxaaStrength = strength; g_fxaaThr = threshold; g_fxaaSharp = sharpen; }
// -- Upscaling FSR 1 : EASU (agrandissement adaptatif aux bords) puis RCAS (nettete adaptative) + halos, a la resolution de sortie.
//    Le jeu rend a sa resolution (reglee dans ses options video) ; le casque recoit l'image agrandie (x g_fsrScale).
static bool g_fsrCfg = true; static float g_fsrScale = 1.5f, g_fsrSharp = 0.8f;
static UINT g_ow = 0, g_oh = 0;   // taille des images d'oeil envoyees au casque (= g_w/g_h sans FSR)
static ComPtr<ID3D11Texture2D> g_upTex[2]; static ComPtr<ID3D11RenderTargetView> g_upRtv[2]; static ComPtr<ID3D11ShaderResourceView> g_upSrv[2];
static ComPtr<ID3D11PixelShader> g_psEasu, g_psRcas;
static bool FsrActive() { return g_fsrCfg && g_psEasu && g_psRcas && g_upTex[0] && g_upTex[1]; }
void Bridge_SetFsr(bool on, float scale, float sharp) {
  if (scale < 1.f) scale = 1.f; if (scale > 2.5f) scale = 2.5f;
  if (on != g_fsrCfg || fabsf(scale - g_fsrScale) > 1e-3f) { g_fxaaOk = false; g_fxaaTried = false; }   // textures a recreer
  g_fsrCfg = on; g_fsrScale = scale; g_fsrSharp = sharp < 0.f ? 0.f : (sharp > 1.f ? 1.f : sharp);
}

static const char* kFxaaHlsl = R"(
cbuffer C : register(b0) { float2 px; float strength; float thr; float sharp; float halo; float haloReady; float parry; float lowHp; float lowMana; float2 pad2; float2 inPx; float2 inSz; };
Texture2D T : register(t0); SamplerState S : register(s0);
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO VS(uint id : SV_VertexID) {
  VO o; float2 uv = float2((id << 1) & 2, id & 2);
  o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = uv; return o;
}
float3 Ring(float2 uv, float3 c, float h, float3 hc) {   // halo d'alerte (PV/mana) : plus large et plus soutenu, assombrit la scene sous le halo
  if (h <= 0.001) return c;
  float2 d = (uv - 0.5) * 2.0; d.x *= 0.85;
  float r = length(d);
  float inner = lerp(0.95, 0.35, h);
  float m = smoothstep(inner, inner + 0.5, r) * saturate(h * 1.6);
  return lerp(c * (1.0 - 0.5 * m), hc, m * 0.85) + hc * m * 0.35;
}
float3 Halo(float2 uv, float3 c) {   // halos : mana basse (bleu), PV bas (rouge), puis attaque lourde / arc / parade
  c = Ring(uv, c, lowMana, float3(0.10, 0.35, 1.0));
  c = Ring(uv, c, lowHp, float3(1.0, 0.06, 0.04));
  float h = halo; float3 hc = lerp(float3(1.0, 0.38, 0.06), float3(1.0, 0.82, 0.30), haloReady);
  if (h <= 0.001) { h = parry; hc = float3(0.45, 0.75, 1.0); }      // parade : halo bleu acier, fixe
  if (h <= 0.001) return c;
  float2 d = (uv - 0.5) * 2.0; d.x *= 0.85;
  float r = length(d);
  float inner = lerp(1.0, 0.5, h);
  float m = smoothstep(inner, inner + 0.45, r) * saturate(h * 1.4);
  return lerp(c, hc, m * 0.75) + hc * m * 0.25;
}
float4 PS(VO i) : SV_Target {
  float3 L = float3(0.299, 0.587, 0.114);
  float3 m  = T.SampleLevel(S, i.uv, 0).rgb;
  float3 nw = T.SampleLevel(S, i.uv + float2(-1, -1) * px, 0).rgb;
  float3 ne = T.SampleLevel(S, i.uv + float2( 1, -1) * px, 0).rgb;
  float3 sw = T.SampleLevel(S, i.uv + float2(-1,  1) * px, 0).rgb;
  float3 se = T.SampleLevel(S, i.uv + float2( 1,  1) * px, 0).rgb;
  float lM = dot(m, L), lNW = dot(nw, L), lNE = dot(ne, L), lSW = dot(sw, L), lSE = dot(se, L);
  float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
  float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
  float3 detail = m - 0.25 * (nw + ne + sw + se);                  // netteté : masque flou (compense le lissage)
  if (lMax - lMin < max(thr, lMax * 0.25)) return float4(saturate(Halo(i.uv, saturate(m + sharp * detail))), 1);   // pas de bord franc : pixel intact (+ nettete)
  float2 dir;
  dir.x = -((lNW + lNE) - (lSW + lSE));
  dir.y =  ((lNW + lSW) - (lNE + lSE));
  float reduce = max((lNW + lNE + lSW + lSE) * (0.25 * (1.0 / 8.0)), 1.0 / 128.0);
  float rcp = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
  dir = clamp(dir * rcp, -4.0, 4.0) * px;
  float3 a = 0.5 * (T.SampleLevel(S, i.uv + dir * (1.0 / 3.0 - 0.5), 0).rgb + T.SampleLevel(S, i.uv + dir * (2.0 / 3.0 - 0.5), 0).rgb);
  float3 b = a * 0.5 + 0.25 * (T.SampleLevel(S, i.uv + dir * -0.5, 0).rgb + T.SampleLevel(S, i.uv + dir * 0.5, 0).rgb);
  float lB = dot(b, L);
  float3 r = (lB < lMin || lB > lMax) ? a : b;
  return float4(saturate(Halo(i.uv, saturate(lerp(m, r, strength) + sharp * detail))), 1);
}
float4 PSH(VO i) : SV_Target {   // FXAA coupe : halo seul (une lecture par pixel)
  return float4(saturate(Halo(i.uv, T.SampleLevel(S, i.uv, 0).rgb)), 1);
}
// ---- FSR 1 : EASU (Edge Adaptive Spatial Upsampling), 12 lectures, noyau Lanczos-2 approche etire le long des bords ----
float EL(float3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }
float3 EP(float2 p) { return T.Load(int3(clamp(p, float2(0, 0), inSz - 1.0), 0)).rgb; }
void ESet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {
  float dc = lD - lC, cb = lC - lB, dirX = lD - lB;
  float lx = saturate(abs(dirX) / max(max(abs(dc), abs(cb)), 1e-5)); lx *= lx;
  float ec = lE - lC, ca = lC - lA, dirY = lE - lA;
  float ly = saturate(abs(dirY) / max(max(abs(ec), abs(ca)), 1e-5)); ly *= ly;
  dir += float2(dirX, dirY) * w; len += (lx + ly) * w;
}
void ETap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len2, float lob, float clp, float3 c) {
  float2 v = float2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len2;
  float d2 = min(dot(v, v), clp);
  float wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0; wB *= wB; wA *= wA;
  wB = 1.5625 * wB - 0.5625;
  float w = wB * wA; aC += c * w; aW += w;
}
float4 PSE(VO i) : SV_Target {
  float2 pp = i.uv * inSz - 0.5; float2 fp = floor(pp); pp -= fp;
  float3 b = EP(fp + float2(0, -1)), c = EP(fp + float2(1, -1));
  float3 e = EP(fp + float2(-1, 0)), f = EP(fp), g = EP(fp + float2(1, 0)), h = EP(fp + float2(2, 0));
  float3 ii = EP(fp + float2(-1, 1)), j = EP(fp + float2(0, 1)), k = EP(fp + float2(1, 1)), l = EP(fp + float2(2, 1));
  float3 n = EP(fp + float2(0, 2)), o = EP(fp + float2(1, 2));
  float bL = EL(b), cL = EL(c), eL = EL(e), fL = EL(f), gL = EL(g), hL = EL(h), iL = EL(ii), jL = EL(j), kL = EL(k), lL = EL(l), nL = EL(n), oL = EL(o);
  float2 dir = 0; float len = 0;
  ESet(dir, len, (1 - pp.x) * (1 - pp.y), bL, eL, fL, gL, jL);
  ESet(dir, len, pp.x * (1 - pp.y),       cL, fL, gL, hL, kL);
  ESet(dir, len, (1 - pp.x) * pp.y,       fL, iL, jL, kL, nL);
  ESet(dir, len, pp.x * pp.y,             gL, jL, kL, lL, oL);
  float dr = dot(dir, dir);
  dir = dr < (1.0 / 32768.0) ? float2(1, 0) : dir * rsqrt(dr);
  len = len * 0.5; len *= len;
  float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
  float2 len2 = float2(1 + (stretch - 1) * len, 1 - 0.5 * len);
  float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len; float clp = 1.0 / lob;
  float3 aC = 0; float aW = 0;
  ETap(aC, aW, float2( 0, -1) - pp, dir, len2, lob, clp, b);
  ETap(aC, aW, float2( 1, -1) - pp, dir, len2, lob, clp, c);
  ETap(aC, aW, float2(-1,  0) - pp, dir, len2, lob, clp, e);
  ETap(aC, aW, float2( 0,  0) - pp, dir, len2, lob, clp, f);
  ETap(aC, aW, float2( 1,  0) - pp, dir, len2, lob, clp, g);
  ETap(aC, aW, float2( 2,  0) - pp, dir, len2, lob, clp, h);
  ETap(aC, aW, float2(-1,  1) - pp, dir, len2, lob, clp, ii);
  ETap(aC, aW, float2( 0,  1) - pp, dir, len2, lob, clp, j);
  ETap(aC, aW, float2( 1,  1) - pp, dir, len2, lob, clp, k);
  ETap(aC, aW, float2( 2,  1) - pp, dir, len2, lob, clp, l);
  ETap(aC, aW, float2( 0,  2) - pp, dir, len2, lob, clp, n);
  ETap(aC, aW, float2( 1,  2) - pp, dir, len2, lob, clp, o);
  float3 mn = min(min(f, g), min(j, k)), mx = max(max(f, g), max(j, k));   // anti-halo : borne par les 4 pixels voisins
  return float4(clamp(aC / (abs(aW) > 1e-5 ? aW : 1.0), mn, mx), 1);
}
// ---- FSR 1 : RCAS (Robust Contrast Adaptive Sharpening), puis halos ----
float3 RL(int2 p, int2 sz) { return T.Load(int3(clamp(p, int2(0, 0), sz - 1), 0)).rgb; }
float4 PSR(VO i) : SV_Target {
  uint W, H; T.GetDimensions(W, H); int2 sz = int2(W, H); int2 p = int2(i.p.xy);
  float3 b = RL(p + int2(0, -1), sz), d = RL(p + int2(-1, 0), sz), e = RL(p, sz), f = RL(p + int2(1, 0), sz), h = RL(p + int2(0, 1), sz);
  float3 mn4 = min(min(b, d), min(f, h)), mx4 = max(max(b, d), max(f, h));
  float3 hitMin = mn4 / (4.0 * mx4 + 1e-5);
  float3 hitMax = (1.0 - mx4) / (4.0 * mn4 - 4.0 - 1e-5);
  float3 lobeRGB = max(-hitMin, hitMax);
  float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * sharp;
  float3 col = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
  return float4(saturate(Halo(i.uv, saturate(col))), 1);
}
)";
static ComPtr<ID3D11PixelShader> g_fxPsHalo;

static bool InitFxaa(UINT w, UINT h) {   // passe de post-traitement (FXAA + halo) : creee meme si le FXAA est coupe
  if (!g_fxVs) {
    ComPtr<ID3DBlob> vs, ps, err;
    HRESULT hr = D3DCompile(kFxaaHlsl, strlen(kFxaaHlsl), "fxaa", nullptr, nullptr, "VS", "vs_4_0", 0, 0, vs.GetAddressOf(), err.GetAddressOf());
    if (SUCCEEDED(hr)) hr = D3DCompile(kFxaaHlsl, strlen(kFxaaHlsl), "fxaa", nullptr, nullptr, "PS", "ps_4_0", 0, 0, ps.GetAddressOf(), err.ReleaseAndGetAddressOf());
    if (FAILED(hr)) { Log("FXAA: compilation shader ECHEC hr=0x%08lX %s", (unsigned long)hr, err ? (const char*)err->GetBufferPointer() : ""); return false; }
    g_d3d11->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, g_fxVs.GetAddressOf());
    g_d3d11->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, g_fxPs.GetAddressOf());
    ComPtr<ID3DBlob> psh;
    if (SUCCEEDED(D3DCompile(kFxaaHlsl, strlen(kFxaaHlsl), "fxaa", nullptr, nullptr, "PSH", "ps_4_0", 0, 0, psh.GetAddressOf(), err.ReleaseAndGetAddressOf())))
      g_d3d11->CreatePixelShader(psh->GetBufferPointer(), psh->GetBufferSize(), nullptr, g_fxPsHalo.GetAddressOf());
    ComPtr<ID3DBlob> pse, psr;
    HRESULT he = D3DCompile(kFxaaHlsl, strlen(kFxaaHlsl), "fsr", nullptr, nullptr, "PSE", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, pse.GetAddressOf(), err.ReleaseAndGetAddressOf());
    if (SUCCEEDED(he)) he = D3DCompile(kFxaaHlsl, strlen(kFxaaHlsl), "fsr", nullptr, nullptr, "PSR", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, psr.GetAddressOf(), err.ReleaseAndGetAddressOf());
    if (SUCCEEDED(he)) {
      g_d3d11->CreatePixelShader(pse->GetBufferPointer(), pse->GetBufferSize(), nullptr, g_psEasu.GetAddressOf());
      g_d3d11->CreatePixelShader(psr->GetBufferPointer(), psr->GetBufferSize(), nullptr, g_psRcas.GetAddressOf());
    } else Log("FSR: compilation shader ECHEC hr=0x%08lX %s", (unsigned long)he, err ? (const char*)err->GetBufferPointer() : "");
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    g_d3d11->CreateSamplerState(&sd, g_fxSamp.GetAddressOf());
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = 64; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_d3d11->CreateBuffer(&bd, nullptr, g_fxCb.GetAddressOf());
  }
  g_ow = w; g_oh = h;
  const bool fsr = g_fsrCfg && g_psEasu && g_psRcas;
  if (fsr) {   // taille de sortie : resolution du jeu x facteur (paire, <= 4096)
    g_ow = (UINT)(w * g_fsrScale + 0.5f) & ~1u; g_oh = (UINT)(h * g_fsrScale + 0.5f) & ~1u;
    if (g_ow > 4096) { g_oh = g_oh * 4096 / g_ow & ~1u; g_ow = 4096; }
    if (g_oh > 4096) { g_ow = g_ow * 4096 / g_oh & ~1u; g_oh = 4096; }
  }
  D3D11_TEXTURE2D_DESC d{};
  d.Width = g_ow; d.Height = g_oh; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  for (int e = 0; e < 2; ++e) {
    if (FAILED(g_d3d11->CreateTexture2D(&d, nullptr, g_fxTex[e].ReleaseAndGetAddressOf()))) return false;
    if (FAILED(g_d3d11->CreateRenderTargetView(g_fxTex[e].Get(), nullptr, g_fxRtv[e].ReleaseAndGetAddressOf()))) return false;
    if (FAILED(g_d3d11->CreateShaderResourceView(g_eyeTex[e].Get(), nullptr, g_eyeSrv[e].ReleaseAndGetAddressOf()))) return false;
    if (fsr) {
      if (FAILED(g_d3d11->CreateTexture2D(&d, nullptr, g_upTex[e].ReleaseAndGetAddressOf()))) return false;
      if (FAILED(g_d3d11->CreateRenderTargetView(g_upTex[e].Get(), nullptr, g_upRtv[e].ReleaseAndGetAddressOf()))) return false;
      if (FAILED(g_d3d11->CreateShaderResourceView(g_upTex[e].Get(), nullptr, g_upSrv[e].ReleaseAndGetAddressOf()))) return false;
    } else { g_upTex[e].Reset(); g_upRtv[e].Reset(); g_upSrv[e].Reset(); }
  }
  if (fsr) Log("FSR: actif, jeu %ux%u -> casque %ux%u (x%.2f, nettete %.1f)", w, h, g_ow, g_oh, g_fsrScale, g_fsrSharp);
  Log("FXAA: actif (%ux%u, force %.2f, seuil %.2f, nettete %.2f)", w, h, g_fxaaStrength, g_fxaaThr, g_fxaaSharp);
  return true;
}

static float HaloAmount(float* ready) {
  const float c = g_heavyCharge, rem = g_heavyRemain; *ready = 0.f;
  const float k = g_heavyBow ? 0.4f : 1.f;   // halo de l arc : plus discret (la jauge porte l information)
  if (c < 0.f) return 0.f;
  if (c < 1.f) return (0.15f + 0.55f * c) * k;                                  // charge : le halo grandit
  *ready = 1.f;
  float pulse = 0.85f + 0.15f * sinf((float)GetTickCount() * 0.012f);
  return (0.45f + 0.55f * (rem > 0.f ? rem : 0.f)) * pulse * k;                // prete : pulse, puis s estompe
}
static volatile bool g_parryOn = false;
void Bridge_SetParry(bool on) { g_parryOn = on; }
static volatile float g_lowHp = 0.f, g_lowMana = 0.f;
void Bridge_SetAlerts(float lowHp, float lowMana) { g_lowHp = lowHp; g_lowMana = lowMana; }
static bool PostActive() { return g_fxaaCfg || FsrActive() || g_heavyCharge >= 0.f || g_parryOn || g_lowHp > 0.f || g_lowMana > 0.f; }
static void RunFxaa(int e) {
  float ready = 0.f, halo = HaloAmount(&ready);
  const bool fsr = FsrActive();
  float sharp = fsr ? exp2f(-(1.f - g_fsrSharp) * 2.f) * (g_fsrSharp > 0.f ? 1.f : 0.f) : (g_fxaaCfg ? g_fxaaSharp : 0.f);   // RCAS : 1 = nettete max
  float cb[16] = { 1.f / g_ow, 1.f / g_oh, (g_fxaaCfg && !fsr) ? g_fxaaStrength : 0.f, (g_fxaaCfg && !fsr) ? g_fxaaThr : 10.f, sharp,
                   halo, ready, g_parryOn ? 0.35f : 0.f, g_lowHp, g_lowMana, 0.f, 0.f, 1.f / g_w, 1.f / g_h, (float)g_w, (float)g_h };
  g_ctx->UpdateSubresource(g_fxCb.Get(), 0, nullptr, cb, 0, 0);
  D3D11_VIEWPORT vp{ 0, 0, (float)g_ow, (float)g_oh, 0, 1 }; g_ctx->RSSetViewports(1, &vp);
  g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  g_ctx->IASetInputLayout(nullptr);
  g_ctx->VSSetShader(g_fxVs.Get(), nullptr, 0);
  ID3D11SamplerState* ss = g_fxSamp.Get(); g_ctx->PSSetSamplers(0, 1, &ss);
  ID3D11Buffer* cbp = g_fxCb.Get(); g_ctx->PSSetConstantBuffers(0, 1, &cbp);
  if (fsr) {   // 1) EASU : oeil (resolution du jeu) -> image agrandie
    ID3D11RenderTargetView* up = g_upRtv[e].Get(); g_ctx->OMSetRenderTargets(1, &up, nullptr);
    g_ctx->PSSetShader(g_psEasu.Get(), nullptr, 0);
    ID3D11ShaderResourceView* s0 = g_eyeSrv[e].Get(); g_ctx->PSSetShaderResources(0, 1, &s0);
    g_ctx->Draw(3, 0);
    ID3D11ShaderResourceView* nul = nullptr; g_ctx->PSSetShaderResources(0, 1, &nul);
  }
  ID3D11RenderTargetView* rtv = g_fxRtv[e].Get();
  g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
  g_ctx->PSSetShader(fsr ? g_psRcas.Get() : ((!g_fxaaCfg && g_fxPsHalo) ? g_fxPsHalo.Get() : g_fxPs.Get()), nullptr, 0);   // 2) RCAS + halos (ou FXAA + halos)
  ID3D11ShaderResourceView* srv = fsr ? g_upSrv[e].Get() : g_eyeSrv[e].Get(); g_ctx->PSSetShaderResources(0, 1, &srv);
  g_ctx->Draw(3, 0);
  ID3D11ShaderResourceView* nullSrv = nullptr; g_ctx->PSSetShaderResources(0, 1, &nullSrv);
  ID3D11RenderTargetView* nullRtv = nullptr; g_ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
}

static StereoEye g_eyeMeta[2]; static bool g_eyeValid[2] = {}, g_hudValid = false;

// -- detection de l'alpha du HUD (le moteur ecrit-il l'alpha ?) --
static int g_alphaMode = -1;            // -1 = indetermine, 0 = alpha synthetise (max RGB), 1 = alpha reel du moteur
static unsigned g_alphaFrames = 0; static unsigned long long g_nz = 0, g_nzA = 0;
static std::vector<UINT32> g_hudTmp;

static void PreloadItemImages() {
  static bool preloaded = false;
  if (!preloaded) {   // images des objets lues en arriere-plan : pas d'arret a la premiere ouverture de la roue ou de l'inventaire
    preloaded = true;
    std::thread([] { const char* n; const UINT32* px; int w, h; const DWORD t = GetTickCount(); dmvr::ItemIcon_At(0, &n, &px, &w, &h); Log("Images du jeu prechargees en %lu ms", GetTickCount() - t); }).detach();
  }
}
void Bridge_SetDevice(IDirect3DDevice9* dev) { g_dev = dev; }
IDirect3DDevice9* Bridge_Device() { return g_dev; }
void Bridge_SetHudLayout(float distance, float width) { Xr_SetHudLayout(distance, width); }

static double NowMs() {
  static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
  LARGE_INTEGER c; QueryPerformanceCounter(&c);
  return 1000.0 * (double)c.QuadPart / (double)f.QuadPart;
}

// Anticrenelage MSAA du jeu : le back buffer multi-echantillonne ne peut pas etre lu directement (GetRenderTargetData
// -> D3DERR_INVALIDCALL). On le resout d'abord (StretchRect) dans une cible normale, puis on la copie.
static IDirect3DSurface9* g_resolveRt = nullptr;
static HRESULT CopyBackbuffer(IDirect3DDevice9* dev, IDirect3DSurface9* bb, IDirect3DSurface9* dst) {
  if (!g_resolveRt) return dev->GetRenderTargetData(bb, dst);
  HRESULT hr = dev->StretchRect(bb, nullptr, g_resolveRt, nullptr, D3DTEXF_NONE);
  return SUCCEEDED(hr) ? dev->GetRenderTargetData(g_resolveRt, dst) : hr;
}
void Bridge_ReleaseD3D9() {
  g_ready = false; g_splitDone = false;
  if (g_resolveRt) { g_resolveRt->Release(); g_resolveRt = nullptr; }
  g_rbTex.Reset(); g_hudTex.Reset(); g_eyeTex[0].Reset(); g_eyeTex[1].Reset();
  for (int e = 0; e < 2; ++e) { g_fxTex[e].Reset(); g_fxRtv[e].Reset(); g_eyeSrv[e].Reset(); g_upTex[e].Reset(); g_upRtv[e].Reset(); g_upSrv[e].Reset(); }
  g_fxaaOk = false; g_fxaaTried = false;
  g_eyeValid[0] = g_eyeValid[1] = false; g_hudValid = false;
  for (auto& sl : g_slots) { for (auto& s : sl.s) if (s) { s->Release(); s = nullptr; } sl.m = Meta{}; }
  g_pos = g_filled = 0; g_w = g_h = 0; g_fmt = D3DFMT_UNKNOWN;
  Log("Bridge: ressources D3D9 liberees");
}

static bool EnsureD3D11() {
  if (g_d3d11) return true;
  ComPtr<IDXGIAdapter1> adapter;
  LUID luid{};
  bool haveLuid = Xr_QueryAdapter(&luid);
  if (haveLuid) {
    ComPtr<IDXGIFactory1> fac;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)fac.GetAddressOf()))) {
      for (UINT i = 0; fac->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 ad{}; adapter->GetDesc1(&ad);
        if (ad.AdapterLuid.LowPart == luid.LowPart && ad.AdapterLuid.HighPart == luid.HighPart) {
          Log("D3D11: adapter '%ls' selectionne par LUID", ad.Description); break; }
        adapter.Reset();
      }
    }
  }
  const D3D_FEATURE_LEVEL fl[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
  D3D_FEATURE_LEVEL got{};
  HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, fl, (UINT)_countof(fl), D3D11_SDK_VERSION, &g_d3d11, &got, &g_ctx);
  Log("D3D11CreateDevice -> hr=0x%08lX featureLevel=0x%X", (unsigned long)hr, (unsigned)got);
  if (FAILED(hr)) return false;
  if (haveLuid) Xr_CreateSession(g_d3d11.Get());
  return true;
}

static bool Init(IDirect3DDevice9* dev, const D3DSURFACE_DESC& sd) {
  for (auto& sl : g_slots) for (auto& s : sl.s) {
    HRESULT hr = dev->CreateOffscreenPlainSurface(sd.Width, sd.Height, sd.Format, D3DPOOL_SYSTEMMEM, &s, nullptr);
    if (FAILED(hr) || !s) { Log("Bridge: CreateOffscreenPlainSurface(SYSTEMMEM) ECHEC hr=0x%08lX", (unsigned long)hr); return false; }
  }
  Log("Bridge: anneau de %d x 2 surfaces SYSTEMMEM cree", RING);
  if (sd.MultiSampleType != D3DMULTISAMPLE_NONE) {
    HRESULT hm = dev->CreateRenderTarget(sd.Width, sd.Height, sd.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &g_resolveRt, nullptr);
    Log("Bridge: anticrenelage MSAA x%d du jeu -> cible de resolution %ux%u hr=0x%08lX", (int)sd.MultiSampleType, sd.Width, sd.Height, (unsigned long)hm);
    if (FAILED(hm)) g_resolveRt = nullptr;
  }
  if (!EnsureD3D11()) return false;
  D3D11_TEXTURE2D_DESC d{};
  d.Width = sd.Width; d.Height = sd.Height; d.MipLevels = 1; d.ArraySize = 1;
  d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  HRESULT hr = g_d3d11->CreateTexture2D(&d, nullptr, g_rbTex.ReleaseAndGetAddressOf());
  if (SUCCEEDED(hr)) hr = g_d3d11->CreateTexture2D(&d, nullptr, g_hudTex.ReleaseAndGetAddressOf());
  g_hudBlank = false; g_hudKept = false;
  for (int e = 0; SUCCEEDED(hr) && e < 2; ++e) hr = g_d3d11->CreateTexture2D(&d, nullptr, g_eyeTex[e].ReleaseAndGetAddressOf());
  Log("Bridge: textures D3D11 %ux%u BGRA (menu, HUD, 2 yeux) -> hr=0x%08lX", d.Width, d.Height, (unsigned long)hr);
  g_hudTmp.assign((size_t)sd.Width * sd.Height, 0);
  if (SUCCEEDED(hr) && !g_fxaaTried) { g_fxaaTried = true; g_fxaaOk = InitFxaa(sd.Width, sd.Height); }
  return SUCCEEDED(hr);
}

// Copie la scene 3D seule puis efface le backbuffer : le moteur dessine ensuite HUD/menus sur fond transparent.
bool Bridge_SplitScene() {
  if (!g_ready || !g_dev || g_splitDone) return false;
  IDirect3DSurface9 *bb = nullptr, *rt = nullptr;
  bool ok = false;
  if (SUCCEEDED(g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb &&
      SUCCEEDED(g_dev->GetRenderTarget(0, &rt)) && rt == bb) {
    HRESULT hr = CopyBackbuffer(g_dev, bb, g_slots[g_pos].s[0]);
    if (SUCCEEDED(hr)) {
      g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0, 0, 0, 0), 1.0f, 0);
      g_slots[g_pos].m.split = true; g_splitDone = true; ok = true;
    }
  }
  if (bb) bb->Release();
  if (rt) rt->Release();
  return ok;
}

// Correction du HUD pour la composition OpenXR. Le moteur dessine le HUD (melange SRCALPHA / INVSRCALPHA) sur un fond
// transparent : les couleurs sont pre-multipliees (c*a) mais l'alpha ecrit vaut a*a (l'alpha est melange comme les couleurs).
// De plus le compositeur melange en espace lineaire alors que le jeu melange en espace gamma : les zones semi-transparentes
// paraissaient bien plus sombres et plus transparentes que dans le jeu. Table [alpha][valeur] -> couleur corrigee (sRGB).
static float g_hudBright = 0.8f, g_hudOpacity = 1.f; static bool g_hudLutDirty = true, g_hudFix = true;
static BYTE g_hudLut[256][256], g_hudAlpha[256], g_alphaFix[256];
static bool g_invOpen = false, g_invBackOn = true;
static dmvr::InvCell g_invCells[dmvr::INV_CELLS];
void Bridge_SetInventoryCells(const dmvr::InvCell* cells) { memcpy(g_invCells, cells, sizeof g_invCells); }
void Bridge_SetInventoryBack(bool open) { g_invOpen = open; }
void Bridge_SetInventoryBackOn(bool on) { g_invBackOn = on; }
void Bridge_SetHudLook(float brightness, float opacity, bool fix) {
  if (fix != g_hudFix) { g_hudFix = fix; Log("HUD: correction %s", fix ? "activee" : "desactivee (HUD brut)"); }
  if (brightness != g_hudBright || opacity != g_hudOpacity) { g_hudBright = brightness; g_hudOpacity = opacity; g_hudLutDirty = true; }
}
static float SrgbToLin(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static float LinToSrgb(float l) { return l <= 0.0031308f ? l * 12.92f : 1.055f * powf(l, 1.f / 2.4f) - 0.055f; }
static void BuildHudLut(bool alphaSquared) {
  for (int A = 0; A < 256; ++A) {
    float a = A / 255.f;                                             // index = alpha deja corrige
    g_alphaFix[A] = (BYTE)((alphaSquared ? sqrtf(a) : a) * 255.f + 0.5f);   // alpha reel = racine de l'alpha ecrit
    float a2 = fminf(a * g_hudOpacity, 1.f);                          // opacite reglable
    g_hudAlpha[A] = (BYTE)(a2 * 255.f + 0.5f);
    for (int v = 0; v < 256; ++v) {
      float c = a > 1e-4f ? fminf((v / 255.f) / a, 1.f) : 0.f;       // couleur d'origine (non pre-multipliee)
      float l = fminf(SrgbToLin(c) * g_hudBright, 1.f) * a2;         // pre-multiplication en lineaire, comme le compositeur
      g_hudLut[A][v] = (BYTE)(LinToSrgb(l) * 255.f + 0.5f);
    }
  }
  g_hudLutDirty = false;
  Log("HUD: correction de rendu (luminosite %.1f, opacite %.1f, alpha %s)", g_hudBright, g_hudOpacity, alphaSquared ? "au carre corrige" : "synthetise");
}

// Envoie le HUD vers la texture D3D11 ; synthetise l'alpha (max RGB) si le moteur n'ecrit pas l'alpha.
// DIAG : capture de l'image du HUD (BMP 32 bits) a la demande, pour mesurer la barre d'objets.
static volatile LONG g_hudDumpReq = 0;
void Bridge_RequestHudDump() { InterlockedExchange(&g_hudDumpReq, 1); }
static void DumpHud(const D3DLOCKED_RECT& lr) {
  static int k = 0; k = k % 5 + 1;
  wchar_t path[MAX_PATH]; swprintf_s(path, L"%s/hud_capture_%d.bmp", ModDir().c_str(), k);
  FILE* f = nullptr; if (_wfopen_s(&f, path, L"wb") || !f) return;
  BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{}; ih.biSize = sizeof ih; ih.biWidth = (LONG)g_w; ih.biHeight = -(LONG)g_h; ih.biPlanes = 1; ih.biBitCount = 32;
  fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + g_w * 4 * g_h;
  fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
  for (UINT y = 0; y < g_h; ++y) fwrite((const BYTE*)lr.pBits + (size_t)y * lr.Pitch, 4, g_w, f);
  fclose(f);
  Log("HUD: capture %dx%d -> hud_capture_%d.bmp", g_w, g_h, k);
}
// ---- Icones de la barre d'objets, decoupees dans l'image du HUD (la barre est centree en bas ; mesures faites en 2560x1440 :
//      pas de 96.1 px entre cases, zone d'icone de 76x66 px a 109 px du bas). Mises a jour 4 fois par seconde, une case vide
//      a l'ecran (barre masquee) ne remplace pas l'icone deja connue. ----
static UINT32 g_beltIcon[9][BELT_ICON_W * BELT_ICON_H]; static bool g_beltIconOk[9], g_beltGrab = false;
void Bridge_SetBeltGrab(bool on) { g_beltGrab = on; }
static bool g_gameBars = false;
// ---- Indicateur d'attaque lourde (barre de progression + libelle, dessines dans le HUD sous le reticule) ----
void Bridge_SetHeavyBar(bool on) { g_heavyBar = on; }
void Bridge_SetBowGauge(bool on) { g_bowGauge = on; }
void Bridge_SetHeavyMode(bool bow) { g_heavyBow = bow; }
void Bridge_SetHeavy(float charge, float remain) { g_heavyCharge = charge; g_heavyRemain = remain; }
struct TextMask { int w = 0, h = 0; std::vector<BYTE> a; };
static TextMask g_txtCharge, g_txtReady, g_txtBowCharge, g_txtBowReady; static UINT g_txtH = 0;
static void MakeText(TextMask& t, const wchar_t* s, int px) {
  HDC dc = CreateCompatibleDC(nullptr); if (!dc) return;
  HFONT f = CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Georgia");
  HGDIOBJ of = SelectObject(dc, f);
  SIZE sz{}; GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
  int w = sz.cx + 8, h = sz.cy + 8;
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bm && bits) {
    HGDIOBJ ob = SelectObject(dc, bm);
    memset(bits, 0, (size_t)w * h * 4);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
    TextOutW(dc, 4, 4, s, (int)wcslen(s)); GdiFlush();
    t.w = w; t.h = h; t.a.resize((size_t)w * h);
    for (int i = 0; i < w * h; ++i) t.a[i] = ((const BYTE*)bits)[i * 4 + 1];
    SelectObject(dc, ob); DeleteObject(bm);
  }
  SelectObject(dc, of); DeleteObject(f); DeleteDC(dc);
}
static inline void PutPx(UINT32* d, int x, int y, UINT32 r, UINT32 g, UINT32 b, UINT32 a) {   // melange pre-multiplie "par-dessus"
  if (x < 0 || y < 0 || x >= (int)g_w || y >= (int)g_h || !a) return;
  UINT32& p = d[(size_t)y * g_w + x]; UINT32 ia = 255 - a;
  UINT32 pb = p & 255, pg = (p >> 8) & 255, pr = (p >> 16) & 255, pa = p >> 24;
  pb = (b * a + pb * ia) / 255; pg = (g * a + pg * ia) / 255; pr = (r * a + pr * ia) / 255; pa = a + pa * ia / 255;
  p = pb | (pg << 8) | (pr << 16) | (pa << 24);
}
static void DrawHeavy(UINT32* d) {
  const float charge = g_heavyCharge, remain = g_heavyRemain;
  if (charge < 0.f || !HeavyBarOn()) return;
  const bool ready = charge >= 1.f;
  const int bw = (int)(g_h * 0.36f), bh = (int)(g_h * 0.018f) + 2, bx = (int)g_w / 2 - bw / 2, by = (int)(g_h * 0.60f);
  if (g_txtH != g_h) { g_txtH = g_h; int px = (int)(g_h * 0.026f) + 1; MakeText(g_txtCharge, L"ATTAQUE LOURDE", px); MakeText(g_txtReady, L"PRETE - FRAPPE !", px); MakeText(g_txtBowCharge, L"TENDEZ L'ARC...", px); MakeText(g_txtBowReady, L"RELACHEZ !", px); }
  // pulsation quand elle est prete
  float pulse = ready ? 0.75f + 0.25f * sinf((float)GetTickCount() * 0.012f) : 1.f;
  UINT32 fr = ready ? 255 : 235, fg = ready ? 205 : 120, fb = ready ? 70 : 30;
  float fill = ready ? remain : charge; if (fill < 0.f) fill = 0.f; if (fill > 1.f) fill = 1.f;
  const int brd = 2;
  for (int y = by - brd; y < by + bh + brd; ++y)
    for (int x = bx - brd; x < bx + bw + brd; ++x) {
      bool edge = y < by || y >= by + bh || x < bx || x >= bx + bw;
      if (edge) { PutPx(d, x, y, 200, 160, 70, 255); continue; }
      bool in = (x - bx) < (int)(fill * bw);
      if (in) PutPx(d, x, y, (UINT32)(fr * pulse), (UINT32)(fg * pulse), (UINT32)(fb * pulse), 255);
      else PutPx(d, x, y, 20, 14, 10, 190);
    }
  const TextMask& t = g_heavyBow ? (ready ? g_txtBowReady : g_txtBowCharge) : (ready ? g_txtReady : g_txtCharge);
  if (t.w) {
    int tx = (int)g_w / 2 - t.w / 2, ty = by - brd - t.h;
    for (int y = 0; y < t.h; ++y) for (int x = 0; x < t.w; ++x) {
      UINT32 a = t.a[(size_t)y * t.w + x]; if (!a) continue;
      // contour sombre (decale) puis lettres
      PutPx(d, tx + x + 2, ty + y + 2, 0, 0, 0, a * 3 / 4);
    }
    for (int y = 0; y < t.h; ++y) for (int x = 0; x < t.w; ++x) {
      UINT32 a = t.a[(size_t)y * t.w + x]; if (!a) continue;
      PutPx(d, tx + x, ty + y, ready ? 255 : 245, ready ? 215 : 190, ready ? 90 : 150, a);
    }
  }
}
// Geometrie de la barre d'objets, mesuree dans l'image du HUD : l'echelle du HUD du jeu ne suit pas simplement la
// hauteur de l'ecran (ex. 0.80 en 1306x1354 au lieu de 0.94). On repere la ligne du haut du cadre de la barre
// (910 px de large a l'echelle 1, 159 px au-dessus du bas en 2560x1440) ; repli sur l'echelle hauteur/1440.
struct BeltGeo { float s, cx, lineY; bool measured; };
static BeltGeo g_belt = { 1.f, 0.f, 0.f, false };
static UINT g_beltGeoW = 0, g_beltGeoH = 0;
static std::wstring BeltIni() { return ModDir() + L"/dark_messiah_vr.ini"; }
static BeltGeo BeltDefault() {
  // derniere mesure connue pour cette resolution (memorisee dans le .ini), sinon estimation (mesure : 0.80 en 1306x1354 au lieu de 0.94)
  wchar_t key[32], val[96] = L""; swprintf_s(key, L"%ux%u", g_w, g_h);
  GetPrivateProfileStringW(L"BeltGeo", key, L"", val, 96, BeltIni().c_str());
  float s = 0.f, cx = 0.f, up = 0.f;
  if (swscanf_s(val, L"%f,%f,%f", &s, &cx, &up) == 3 && s > 0.2f && s < 3.f) return { s, cx, g_h - up * s, false };
  s = g_h / 1440.f * 0.85f; return { s, g_w * 0.5f, g_h - 150.f * s, false };
}
static const BeltGeo& Belt() {
  if (g_beltGeoW != g_w || g_beltGeoH != g_h) { g_beltGeoW = g_w; g_beltGeoH = g_h; g_belt = BeltDefault(); }
  return g_belt;
}
static void DetectBelt(const D3DLOCKED_RECT& lr) {
  static BeltGeo cand{}; static int candN = 0;
  if (Belt().measured) return;   // l'echelle du HUD ne change qu'avec la resolution : une fois mesuree, on la garde
                                 // (en course, une autre jauge apparait au-dessus et faussait la mesure)
  auto lit = [&](UINT x, UINT y) { UINT32 v = ((const UINT32*)((const BYTE*)lr.pBits + (size_t)y * lr.Pitch))[x];
    UINT32 m = v & 255; if (((v >> 8) & 255) > m) m = (v >> 8) & 255; if (((v >> 16) & 255) > m) m = (v >> 16) & 255; return m > 12; };
  const UINT xa = g_w / 5, xb = g_w * 4 / 5;
  for (UINT y = g_h * 7 / 10; y < g_h; ++y) {
    UINT c = 0; for (UINT x = xa; x < xb; ++x) c += lit(x, y);
    if (c * 5 <= (xb - xa)) continue;
    auto run = [&](int dir) { int x = (int)g_w / 2, last = x, gap = 0;
      while (x >= 0 && x < (int)g_w) { if (lit((UINT)x, y)) { last = x; gap = 0; } else if (++gap > 40) break; x += dir; } return last; };
    const int L = run(-1), R = run(1), W = R - L; const float cx = (L + R) * 0.5f;
    if (W < (int)(g_w * 0.3f) || W > (int)(g_w * 0.97f) || fabsf(cx - g_w * 0.5f) > g_w * 0.05f) return;   // pas la barre
    BeltGeo g = { W / 910.f, cx, (float)y, true };
    { const float s0 = g_h / 1440.f; if (g.s < s0 * 0.6f || g.s > s0 * 1.3f) return; }   // echelle invraisemblable : autre element
    { const float up = (g_h - g.lineY) / g.s; if (up < 125.f || up > 185.f) return; }      // le haut de la barre est a ~150-159 px du bas (echelle 1)
    if (candN > 0 && fabsf(g.s - cand.s) < 0.01f && fabsf(g.lineY - cand.lineY) < 2.f) ++candN; else { cand = g; candN = 1; }
    if (candN >= 4 && (!g_belt.measured || fabsf(g_belt.s - g.s) > 0.005f || fabsf(g_belt.lineY - g.lineY) > 1.5f)) {
      g_belt = g;
      { wchar_t key[32], val[96]; swprintf_s(key, L"%ux%u", g_w, g_h); swprintf_s(val, L"%.4f,%.1f,%.1f", g.s, g.cx, (g_h - g.lineY) / g.s); WritePrivateProfileStringW(L"BeltGeo", key, val, BeltIni().c_str()); }
      Log("HUD: barre d'objets detectee (%ux%u) : echelle %.3f, centre %.0f, haut a %.0f px du bas", g_w, g_h, g.s, g.cx, g_h - g.lineY);
    }
    return;
  }
}
void Bridge_SetGameBars(bool show) { if (show != g_gameBars) Log("HUD: jauges et barre du jeu %s", show ? "affichees" : "masquees"); g_gameBars = show; }
// Masque les elements remplaces en VR (mesures en 2560x1440, avec marge) : jauge PV + case d'arme en bas a gauche,
// jauge de mana + case de sort en bas a droite, barre d'objets centree en bas. La capture des icones est faite avant.
static void MaskGameBars(UINT32* d, UINT y) {
  const BeltGeo& b = Belt(); const float sc = b.s;
  if (y + 430.f * sc >= (float)g_h) {   // jauges + cases des coins (430 px du bas a l'echelle 1)
    UINT c = (UINT)(130.f * sc); if (c > g_w / 2) c = g_w / 2;
    memset(d, 0, c * 4); memset(d + g_w - c, 0, c * 4);
  }
  if ((float)y >= b.lineY - 15.f * sc) {   // barre d'objets
    int hw = (int)(486.f * sc), x0 = (int)b.cx - hw, x1 = (int)b.cx + hw;
    if (x0 < 0) x0 = 0; if (x1 > (int)g_w) x1 = (int)g_w;
    if (x1 > x0) memset(d + x0, 0, (size_t)(x1 - x0) * 4);
  }
}
bool Bridge_GetBeltIcon(int k, UINT32* out) {
  if (k < 0 || k > 8 || !g_beltIconOk[k]) return false;
  memcpy(out, g_beltIcon[k], sizeof g_beltIcon[k]); return true;
}
static void GrabBeltIcons(const D3DLOCKED_RECT& lr) {
  static DWORD next = 0; DWORD nw = GetTickCount(); if ((int)(nw - next) < 0) return; next = nw + 250;
  DetectBelt(lr);
  const BeltGeo& b = Belt();
  const float sc = b.s, pitch = 96.1f * sc, cw = 76.f * sc, ch = 66.f * sc;
  const float x0 = b.cx - 4.5f * pitch + 8.f * sc, y0 = b.lineY + 50.f * sc;   // sans le cadre de la case
  if (y0 < 0 || x0 < 0) return;
  for (int k = 0; k < 9; ++k) {
    UINT32 tmp[BELT_ICON_W * BELT_ICON_H]; unsigned lit = 0;
    for (int y = 0; y < BELT_ICON_H; ++y) {
      UINT sy = (UINT)(y0 + (y + 0.5f) * ch / BELT_ICON_H); if (sy >= g_h) sy = g_h - 1;
      const UINT32* row = (const UINT32*)((const BYTE*)lr.pBits + (size_t)sy * lr.Pitch);
      for (int x = 0; x < BELT_ICON_W; ++x) {
        UINT sx = (UINT)(x0 + k * pitch + (x + 0.5f) * cw / BELT_ICON_W); if (sx >= g_w) sx = g_w - 1;
        UINT32 v = row[sx] & 0x00FFFFFFu; tmp[y * BELT_ICON_W + x] = v;
        UINT32 m = v & 255; if (((v >> 8) & 255) > m) m = (v >> 8) & 255; if ((v >> 16) > m) m = v >> 16;
        if (m > 24) ++lit;
      }
    }
    if (lit > 40) { memcpy(g_beltIcon[k], tmp, sizeof tmp); g_beltIconOk[k] = true; }
  }
}
// Inventaire ouvert, l'image est le plus souvent immobile : tant que ni elle ni les reglages ne changent, la texture deja
// composee est gardee (comparer coute bien moins que recomposer et renvoyer).
struct HudKey { UINT w, h; float bright, opacity; int alphaMode, nTips; bool parry; int tips[8][4]; dmvr::InvCell cells[dmvr::INV_CELLS]; };
static bool SameHud(const D3DLOCKED_RECT& lr, const HudKey& key, bool kept) {
  static HudKey last; static std::vector<UINT32> prev;
  const size_t row = (size_t)g_w * 4;
  bool same = kept && prev.size() == (size_t)g_w * g_h && !memcmp(&last, &key, sizeof key);
  for (UINT y = 0; same && y < g_h; ++y) same = !memcmp(&prev[(size_t)y * g_w], (const BYTE*)lr.pBits + (size_t)y * lr.Pitch, row);
  if (!same) {
    memcpy(&last, &key, sizeof key); prev.resize((size_t)g_w * g_h);
    for (UINT y = 0; y < g_h; ++y) memcpy(&prev[(size_t)y * g_w], (const BYTE*)lr.pBits + (size_t)y * lr.Pitch, row);
  }
  static unsigned total = 0, reused = 0; ++total; if (same) ++reused;
  if (total >= 200) { Log("HUD inventaire : %u images reprises sur %u", reused, total); total = reused = 0; }
  return same;
}
// Messages du jeu a montrer quand le HUD est masque : on ne garde que ceux qui contiennent reellement du texte.
static int HintsWithText(const D3DLOCKED_RECT& lr, int (*out)[4], int max) {
  int r[2][4]; const int n = View_HintRects(r, 2); int k = 0;
  for (int i = 0; i < n && k < max; ++i) {
    int lit = 0;
    for (int y = r[i][1] > 0 ? r[i][1] : 0; y < r[i][3] && y < (int)g_h && lit < 40; y += 2) {
      const unsigned char* p = (const unsigned char*)lr.pBits + (size_t)y * lr.Pitch;
      for (int x = r[i][0] > 0 ? r[i][0] : 0; x < r[i][2] && x < (int)g_w; x += 2)
        if (p[x*4] > 110 || p[x*4+1] > 110 || p[x*4+2] > 110) ++lit;
    }
    if (lit >= 40) memcpy(out[k++], r[i], sizeof r[i]);
  }
  return k;
}
static void DrawHints(const D3DLOCKED_RECT& lr, const int (*r)[4], int n) {
  for (int i = 0; i < n; ++i) dmvr::TipDraw((const unsigned char*)lr.pBits, (int)lr.Pitch, g_hudTmp.data(), (int)g_w, (int)g_h, r[i]);
}
static void UploadHud(const D3DLOCKED_RECT& lr) {
  const bool kept = g_hudKept; g_hudKept = false;
  if (InterlockedExchange(&g_hudDumpReq, 0)) DumpHud(lr);
  {   // DIAG : une capture du HUD par resolution, 10 s apres l'arrivee en jeu (mesure de la barre d'objets)
    static UINT dumpedW = 0, dumpedH = 0; static DWORD since = 0;
    if (!g_beltGrab) since = 0;
    else if (dumpedW != g_w || dumpedH != g_h) {
      DWORD nw = GetTickCount(); if (!since) since = nw;
      if (nw - since > 10000) { DumpHud(lr); dumpedW = g_w; dumpedH = g_h; Log("DIAG: capture du HUD %ux%u enregistree", g_w, g_h); }
    }
  }
  if (g_beltGrab) GrabBeltIcons(lr);   // seulement en jeu (dans l'inventaire, la barre n'est pas au meme endroit)
  if (g_alphaMode < 0 && g_alphaFrames < 60) {          // echantillonnage (1 pixel sur 16)
    unsigned long long nz = 0, nzA = 0;
    for (UINT y = 0; y < g_h; y += 4) {
      const UINT32* p = (const UINT32*)((const BYTE*)lr.pBits + (size_t)y * lr.Pitch);
      for (UINT x = 0; x < g_w; x += 4) { UINT32 v = p[x]; if (v & 0x00FFFFFF) { ++nz; if (v >> 24) ++nzA; } }
    }
    g_nz += nz; g_nzA += nzA;
    if (++g_alphaFrames == 60) {
      if (g_nz > 200) { g_alphaMode = (g_nzA * 10 >= g_nz * 9) ? 1 : 0; g_hudLutDirty = true;
        Log("HUD: detection alpha -> %s (pixels non noirs %llu, avec alpha %llu)", g_alphaMode ? "alpha REEL du moteur" : "alpha SYNTHETISE (max RGB)", g_nz, g_nzA); }
      else g_alphaFrames = 0;                            // HUD vide : on recommence plus tard
      g_nz = g_nzA = 0;
    }
  }
  // En jeu, le HUD du jeu est entierement masque : l'image vide (7,5 Mo) n'est envoyee qu'une fois, pas a chaque paire.
  int hint[2][4];
  const int nHint = g_beltGrab && !g_gameBars ? HintsWithText(lr, hint, 2) : 0;
  if (g_beltGrab && !g_gameBars && !(HeavyBarOn() && g_heavyCharge >= 0.f)) {
    if (nHint) {   // message de quete : seul element du HUD du jeu repris, sur une fenetre opaque
      memset(g_hudTmp.data(), 0, (size_t)g_w * g_h * 4); DrawHints(lr, hint, nHint);
      g_ctx->UpdateSubresource(g_hudTex.Get(), 0, nullptr, g_hudTmp.data(), g_w * 4, 0); g_hudBlank = false; return;
    }
    if (!g_hudBlank) { memset(g_hudTmp.data(), 0, (size_t)g_w * g_h * 4); g_ctx->UpdateSubresource(g_hudTex.Get(), 0, nullptr, g_hudTmp.data(), g_w * 4, 0); g_hudBlank = true; }
    return;
  }
  g_hudBlank = false;
  const bool backing = g_invOpen && g_invBackOn;
  if (g_alphaMode == 1 && !g_hudFix && !backing) {   // HUD brut (sans correction)
    const bool hideRaw = g_beltGrab && !g_gameBars;
    if (hideRaw || (HeavyBarOn() && g_heavyCharge >= 0.f)) {   // HUD du jeu masque en jeu et/ou indicateur : copie puis retouches
      if (hideRaw) memset(g_hudTmp.data(), 0, (size_t)g_w * g_h * 4);
      else for (UINT y = 0; y < g_h; ++y) memcpy(&g_hudTmp[(size_t)y * g_w], (const BYTE*)lr.pBits + (size_t)y * lr.Pitch, g_w * 4);
      DrawHints(lr, hint, nHint);
      DrawHeavy(g_hudTmp.data());
      g_ctx->UpdateSubresource(g_hudTex.Get(), 0, nullptr, g_hudTmp.data(), g_w * 4, 0);
    } else g_ctx->UpdateSubresource(g_hudTex.Get(), 0, nullptr, lr.pBits, (UINT)lr.Pitch, 0);
    return;
  }
  const bool keepable = backing && !(g_beltGrab && !g_gameBars) && g_heavyCharge < 0.f;
  static HudKey key; memset(&key, 0, sizeof key);
  key.nTips = View_SheetFills(key.tips, 8);
  if (keepable) {
    key.w = g_w; key.h = g_h; key.bright = g_hudBright; key.opacity = g_hudOpacity; key.alphaMode = g_alphaMode; key.parry = g_parryOn;
    memcpy(key.cells, g_invCells, sizeof key.cells);
    // En combat le HUD bouge a chaque image : tout recomposer a 72 Hz coutait la moitie de la fluidite. Au plus 20 fois par seconde
    // (ni comparaison ni composition entre deux), sauf changement d'objets, d'infobulle ou de reglage.
    static HudKey shown; static DWORD composedT = 0;
    const DWORD now = GetTickCount();
    if (kept && !g_hudLutDirty && now - composedT < 50 && !memcmp(&shown, &key, sizeof key)) { g_hudKept = true; return; }
    composedT = now; memcpy(&shown, &key, sizeof key);
    if (SameHud(lr, key, kept && !g_hudLutDirty)) { g_hudKept = true; return; }
  }
  if (g_hudLutDirty) BuildHudLut(g_alphaMode == 1);
  const bool hide = g_beltGrab && !g_gameBars;   // en jeu seulement : l'inventaire et les menus restent intacts
  const int cw = (int)(g_w + HB_CELL - 1) / HB_CELL, ch = (int)(g_h + HB_CELL - 1) / HB_CELL;
  static std::vector<unsigned char> wall, inside;
  if (backing) wall.assign((size_t)cw * ch, 0);
  if (hide) memset(g_hudTmp.data(), 0, (size_t)g_w * g_h * 4);   // tout le HUD du jeu est remplace en VR (plaque, roue)
  else for (UINT y = 0; y < g_h; ++y) {
    const UINT32* s = (const UINT32*)((const BYTE*)lr.pBits + (size_t)y * lr.Pitch);
    UINT32* d = &g_hudTmp[(size_t)y * g_w];
    for (UINT x = 0; x < g_w; ++x) {
      UINT32 v = s[x];
      if (!(v & 0x00FFFFFF) && (g_alphaMode != 1 || !(v >> 24))) { d[x] = 0; continue; }   // pixel vide (le plus frequent)
      UINT32 b = v & 255, g = (v >> 8) & 255, r = (v >> 16) & 255, a;
      UINT32 m = r > g ? r : g; if (b > m) m = b;
      if (backing && m > 24) wall[(size_t)(y / HB_CELL) * cw + x / HB_CELL] = 1;
      // L'alpha du moteur n'est pas toujours fiable (texte/menus additifs : couleur sans alpha) : en couleurs
      // pre-multipliees, l'alpha vaut au moins la plus forte composante.
      a = g_alphaMode == 1 ? g_alphaFix[v >> 24] : 0;
      if (m > a) a = m;
      const BYTE* L = g_hudLut[a];
      d[x] = (UINT32)L[b] | ((UINT32)L[g] << 8) | ((UINT32)L[r] << 16) | ((UINT32)g_hudAlpha[a] << 24);
    }
  }
  if (backing && !hide) {
    static unsigned char tone[256]; static float toneFor = -1.f;
    if (toneFor != g_hudBright) { toneFor = g_hudBright;
      for (int v = 0; v < 256; ++v) tone[v] = (unsigned char)(LinToSrgb(fminf(SrgbToLin(v / 255.f) * g_hudBright, 1.f)) * 255.f + 0.5f); }
    HudBackCells(wall, cw, ch, inside);
    HudBackApply((const unsigned char*)lr.pBits, (int)lr.Pitch, g_hudTmp.data(), (int)g_w, (int)g_h, inside, cw, tone);
    dmvr::InvDraw((const unsigned char*)lr.pBits, (int)lr.Pitch, g_hudTmp.data(), (int)g_w, (int)g_h, g_invCells, tone);
    for (int i = 0; i < key.nTips; ++i) dmvr::TipDraw((const unsigned char*)lr.pBits, (int)lr.Pitch, g_hudTmp.data(), (int)g_w, (int)g_h, key.tips[i]);
  }
  if (hide) DrawHints(lr, hint, nHint);
  DrawHeavy(g_hudTmp.data());
  g_ctx->UpdateSubresource(g_hudTex.Get(), 0, nullptr, g_hudTmp.data(), g_w * 4, 0);
  g_hudKept = keepable;
}

static bool g_inStereo = false;
bool Bridge_GetSize(UINT* w, UINT* h) { if (!g_w || !g_h) return false; *w = g_w; *h = g_h; return true; }
bool Bridge_InStereo() { return g_inStereo; }
static bool g_lensOff = true;
// ---- Loupe de l'arc : un disque agrandi autour du point vise, dessine dans l'image de chaque oeil (le reste de la vue ne change pas) ----
static void DrawLens(int eye, const StereoEye& se, const D3DLOCKED_RECT& bits) {
  static float target[3] = {}; static bool haveTarget = false;
  if (eye == 0) {   // un seul point vise pour les deux yeux
    float o[3], d[3];
    haveTarget = Input_Zoom() && Xr_LensRay(o, d);
    if (haveTarget) for (int i = 0; i < 3; ++i) target[i] = o[i] + d[i] * 20.f;   // 20 m : la direction prise par la fleche au loin
  }
  if (!haveTarget) { g_lensOff = true; return; }
  // point vise dans le repere de l'oeil (rotation inverse)
  const float v[3] = { target[0]-se.pos[0], target[1]-se.pos[1], target[2]-se.pos[2] };
  const float qx = -se.quat[0], qy = -se.quat[1], qz = -se.quat[2], qw = se.quat[3];
  const float tx = 2.f*(qy*v[2] - qz*v[1]), ty = 2.f*(qz*v[0] - qx*v[2]), tz = 2.f*(qx*v[1] - qy*v[0]);
  const float cx3 = v[0] + qw*tx + qy*tz - qz*ty, cy3 = v[1] + qw*ty + qz*tx - qx*tz, cz3 = v[2] + qw*tz + qx*ty - qy*tx;
  if (cz3 > -0.5f) return;   // derriere
  const int W = (int)g_w, H = (int)g_h;
  const float cx = (0.5f + 0.5f * (cx3 / -cz3) / tanf(se.hh)) * W, cy = (0.5f - 0.5f * (cy3 / -cz3) / tanf(se.hv)) * H;
  const float kPower = Input_LensPower();                                    // grossissement
  const float R = tanf(9.5f * 0.0174533f) / tanf(se.hh) * 0.5f * W;          // rayon du verre : 9,5 degres
  static std::vector<unsigned char> frame; static int S = 0, frameP = -1; static float frameR = 0.f;   // monture, redessinee si la taille ou le zoom change
  const float zoomT = logf(kPower / LENS_MIN) / logf(LENS_MAX / LENS_MIN);   // 0..1, echelle log : suit le stick regulierement
  const int pw = (int)(kPower * 100.f + 0.5f);
  if (fabsf(R - frameR) > 0.5f || pw != frameP) { frameR = R; frameP = pw; S = lens::Frame(R, frame, zoomT * 1.5707963f); }   // un quart de tour sur toute la course, comme la bague d'une lunette
  const int left = (int)floorf(cx - S * 0.5f + 0.5f), top = (int)floorf(cy - S * 0.5f + 0.5f);
  // L'image grossie vient de l'oeil DROIT pour les deux yeux : vu de l'oeil gauche, l'arc et le bras passent devant la cible.
  // (l'oeil gauche, traite avant le droit, reprend celle de la paire precedente)
  static std::vector<unsigned char> glass; static int Gs = 0; static bool glassOk = false;
  const int need = (int)ceilf(R) * 2 + 2;
  if (need != Gs || g_lensOff) { Gs = need; glass.assign((size_t)Gs * Gs * 3, 0); glassOk = false; g_lensOff = false; }   // reouverture : pas d'ancienne image
  const unsigned char* src = (const unsigned char*)bits.pBits;
  if (eye == 1) {
    for (int gy = 0; gy < Gs; ++gy) for (int gx = 0; gx < Gs; ++gx) {
      const float sx = fminf(fmaxf(cx + (gx + 0.5f - Gs * 0.5f) / kPower - 0.5f, 0.f), (float)(W - 2));
      const float sy = fminf(fmaxf(cy + (gy + 0.5f - Gs * 0.5f) / kPower - 0.5f, 0.f), (float)(H - 2));
      const int ix = (int)sx, iy = (int)sy; const float ax = sx - ix, ay = sy - iy;
      const unsigned char* p = src + (size_t)iy * bits.Pitch + ix*4; const unsigned char* q = p + bits.Pitch;
      unsigned char* g = &glass[((size_t)gy * Gs + gx) * 3];
      for (int c = 0; c < 3; ++c) g[c] = (unsigned char)((p[c]*(1.f-ax) + p[c+4]*ax) * (1.f-ay) + (q[c]*(1.f-ax) + q[c+4]*ax) * ay + 0.5f);
    }
    glassOk = true;
  }
  if (!glassOk) return;
  const int x0 = left > 0 ? left : 0, x1 = left + S < W ? left + S : W;
  const int y0 = top > 0 ? top : 0, y1 = top + S < H ? top + S : H;
  if (x1 <= x0 || y1 <= y0) return;
  static std::vector<unsigned char> buf; buf.resize((size_t)(x1-x0) * (y1-y0) * 4);
  for (int y = y0; y < y1; ++y) {
    const unsigned char* row = src + (size_t)y * bits.Pitch;
    unsigned char* d = buf.data() + (size_t)(y-y0) * (x1-x0) * 4;
    for (int x = x0; x < x1; ++x, d += 4) {
      const float dx = x - left + 0.5f - S * 0.5f, dy = y - top + 0.5f - S * 0.5f;
      const unsigned char* o = &frame[((size_t)(y - top) * S + (x - left)) * 4];
      unsigned char under[3] = { row[x*4], row[x*4+1], row[x*4+2] };
      if (o[3] != 255 && dx*dx + dy*dy < R*R) {   // dans le verre : image grossie autour du point vise
        int gx = (int)floorf(dx + Gs * 0.5f), gy = (int)floorf(dy + Gs * 0.5f);
        gx = gx < 0 ? 0 : (gx >= Gs ? Gs - 1 : gx); gy = gy < 0 ? 0 : (gy >= Gs ? Gs - 1 : gy);
        const unsigned char* g = &glass[((size_t)gy * Gs + gx) * 3];
        under[0] = g[0]; under[1] = g[1]; under[2] = g[2];
      }
      for (int c = 0; c < 3; ++c) { const int v = o[c] + (under[c] * (255 - o[3]) + 127) / 255; d[c] = (unsigned char)(v > 255 ? 255 : v); }
      d[3] = 255;
    }
  }
  const D3D11_BOX box = { (UINT)x0, (UINT)y0, 0, (UINT)x1, (UINT)y1, 1 };
  g_ctx->UpdateSubresource(g_eyeTex[eye].Get(), 0, &box, buf.data(), (UINT)(x1-x0) * 4, 0);
  // barre de zoom a droite de la monture, centree sur la loupe
  static std::vector<unsigned char> bar; static int bw = 0, bh = 0; static float barR = 0.f; static int barP = -1;
  if (pw != barP || fabsf(R - barR) > 0.5f) {
    barP = pw; barR = R;
    lens::ZoomBar(R, zoomT, kPower, bar, bw, bh);
  }
  const int bl = (int)floorf(cx + R * 1.28f + 0.5f), bt = (int)floorf(cy - R * 0.65f - (bh - R * 1.3f - 14.f) * 0.25f - 2.f + 0.5f);
  const int u0 = bl > 0 ? bl : 0, u1 = bl + bw < W ? bl + bw : W, v0 = bt > 0 ? bt : 0, v1 = bt + bh < H ? bt + bh : H;
  if (u1 <= u0 || v1 <= v0) return;
  static std::vector<unsigned char> bb; bb.resize((size_t)(u1-u0) * (v1-v0) * 4);
  for (int y = v0; y < v1; ++y) {
    const unsigned char* row = src + (size_t)y * bits.Pitch;
    unsigned char* d = bb.data() + (size_t)(y-v0) * (u1-u0) * 4;
    for (int x = u0; x < u1; ++x, d += 4) {
      const unsigned char* o = &bar[((size_t)(y-bt) * bw + (x-bl)) * 4];
      for (int c = 0; c < 3; ++c) { const int v = o[c] + (row[x*4 + c] * (255 - o[3]) + 127) / 255; d[c] = (unsigned char)(v > 255 ? 255 : v); }
      d[3] = 255;
    }
  }
  const D3D11_BOX bbox = { (UINT)u0, (UINT)v0, 0, (UINT)u1, (UINT)v1, 1 };
  g_ctx->UpdateSubresource(g_eyeTex[eye].Get(), 0, &bbox, bb.data(), (UINT)(u1-u0) * 4, 0);
}

void Bridge_OnFrame(IDirect3DDevice9* dev, bool /*deviceIsEx*/) {
  if (g_failed) return;
  IDirect3DSurface9* bb = nullptr;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
  D3DSURFACE_DESC sd{}; bb->GetDesc(&sd);
  if (g_w && (sd.Width != g_w || sd.Height != g_h || sd.Format != g_fmt)) Bridge_ReleaseD3D9();
  if (!g_w) {
    g_dev = dev;
    PreloadItemImages();
    if (!Init(dev, sd)) { g_failed = true; bb->Release(); Log("Bridge: initialisation ECHEC -> pont desactive"); return; }
    g_w = sd.Width; g_h = sd.Height; g_fmt = sd.Format; g_ready = true;
    Log("Bridge: mode = READBACK asynchrone (scene + HUD separes en stereo)");
  }
  if (!g_fxaaOk && !g_fxaaTried && g_d3d11) { g_fxaaTried = true; g_fxaaOk = InitFxaa(g_w, g_h); }
  double t0 = NowMs();
  View_SetBackbuffer(g_w, g_h);

  // 1) capture de cette frame (au Present : tout si menu, HUD seul si la scene a ete separee)
  Slot& cur = g_slots[g_pos];
  StereoEye se{}; int eye = 0;
  cur.m.stereo = View_ConsumeFrame(&se, &eye); cur.m.eye = eye; cur.m.se = se;
  if (!cur.m.stereo) cur.m.split = false;
  g_inStereo = cur.m.stereo;
  HRESULT hr = CopyBackbuffer(dev, bb, cur.s[1]);
  if (FAILED(hr) && !g_copyFailedLogged) { Log("Bridge: GetRenderTargetData ECHEC hr=0x%08lX", (unsigned long)hr); g_copyFailedLogged = true; }
  bb->Release();
  g_splitDone = false;
  g_pos = (g_pos + 1) % RING;
  if (g_filled < RING) ++g_filled;

  // 2) traite la case la plus ancienne sans bloquer le GPU
  if (g_filled == RING) {
    Slot& sl = g_slots[g_pos];
    const Meta pm = sl.m;
    D3DLOCKED_RECT l1{}, l0{};
    bool got1 = SUCCEEDED(sl.s[1]->LockRect(&l1, nullptr, D3DLOCK_READONLY | D3DLOCK_DONOTWAIT));
    bool got0 = !pm.split;
    if (got1 && pm.split) got0 = SUCCEEDED(sl.s[0]->LockRect(&l0, nullptr, D3DLOCK_READONLY | D3DLOCK_DONOTWAIT));
    if (got1 && got0) {
      ++g_copies;
      if (!pm.stereo) {
        g_ctx->UpdateSubresource(g_rbTex.Get(), 0, nullptr, l1.pBits, (UINT)l1.Pitch, 0);
        Xr_FrameQuad(g_ctx.Get(), g_rbTex.Get(), g_w, g_h);                 // menus / chargement : ecran flottant
      } else {
        const D3DLOCKED_RECT& eyeBits = pm.split ? l0 : l1;
        g_ctx->UpdateSubresource(g_eyeTex[pm.eye].Get(), 0, nullptr, eyeBits.pBits, (UINT)eyeBits.Pitch, 0);
        DrawLens(pm.eye, pm.se, eyeBits);
        if (pm.eye == 0) Trace_Shot(eyeBits.pBits, eyeBits.Pitch, (int)g_w, (int)g_h);
        const bool fx = g_fxaaOk && PostActive();
        if (fx) RunFxaa(pm.eye);
        if (pm.eye == 0) { if (pm.split) UploadHud(l1); g_hudValid = pm.split; }
        g_eyeMeta[pm.eye] = pm.se; g_eyeValid[pm.eye] = true;
        if (pm.eye == 1 && g_eyeValid[0]) {                                  // une paire complete -> une image casque
          const bool fxOut = g_fxaaOk && PostActive();
          ID3D11Texture2D* tex[2] = { fxOut ? g_fxTex[0].Get() : g_eyeTex[0].Get(), fxOut ? g_fxTex[1].Get() : g_eyeTex[1].Get() };
          Xr_FrameStereo(g_ctx.Get(), tex, g_eyeMeta, g_hudValid ? g_hudTex.Get() : nullptr, g_w, g_h, fxOut ? g_ow : g_w, fxOut ? g_oh : g_h);
        }
      }
    } else if (got1 || got0) ++g_skipped;
    else ++g_skipped;
    if (got1) sl.s[1]->UnlockRect();
    if (got1 && pm.split && got0) sl.s[0]->UnlockRect();
    sl.m = Meta{};                              // case consommee (ou frame abandonnee si le GPU n'etait pas pret)
  }
  g_accMs += NowMs() - t0; ++g_accN;
  if (g_accN == 600) {
    Log("Bridge: readback asynchrone %.2f ms/frame, %u copies, %u sautees (GPU pas pret)", g_accMs / g_accN, g_copies, g_skipped);
    g_accMs = 0; g_accN = 0;
  }
}
}

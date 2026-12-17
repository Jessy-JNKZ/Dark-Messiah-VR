#include "rec.h"
#include "log.h"
#include "xr.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <deque>
#include <vector>
#include <cmath>
#include <cstring>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace dmvr {
namespace {
const int kWidth = 480;               // largeur du GIF
const DWORD kPeriod = 80;             // ms entre deux images (12,5 par seconde)
const DWORD kMaxMs = 10000;           // duree maximale d'un clip
const size_t kMaxQueue = 40;          // images en attente d'ecriture (memoire limitee : jeu 32 bits)
const int kMaxLayers = 32, kSeg = 48;

struct Img { std::vector<BYTE> px; int w, h; DWORD t; std::wstring path; bool last; };
struct Vtx { float p[4], uv[2]; };

std::wstring g_dir;
CRITICAL_SECTION g_cs;
HANDLE g_wake = nullptr;
std::deque<Img*> g_queue;
bool g_ready = false, g_active = false;
DWORD g_start = 0, g_next = 0;
std::wstring g_path;

ComPtr<ID3D11Device> g_dev;
ComPtr<ID3D11DeviceContext> g_imm, g_def;
ComPtr<ID3D11VertexShader> g_vs;
ComPtr<ID3D11PixelShader> g_ps, g_psOpaque;
ComPtr<ID3D11InputLayout> g_il;
ComPtr<ID3D11Buffer> g_vb;
ComPtr<ID3D11SamplerState> g_smp;
ComPtr<ID3D11RasterizerState> g_rs;
ComPtr<ID3D11BlendState> g_bsPre, g_bsStraight;
ComPtr<ID3D11Texture2D> g_rt, g_stage[2];
ComPtr<ID3D11RenderTargetView> g_rtv;
ComPtr<ID3D11ShaderResourceView> g_rtSrv;
struct Tmp { ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> srv; UINT w = 0, h = 0; } g_tmp[kMaxLayers];
int g_w = 0, g_h = 0, g_slot = 0;
DWORD g_stageT[2] = {}; bool g_stageFull[2] = {};
bool g_gpuFail = false;

const char* kHlsl =
  "Texture2D t:register(t0); SamplerState s:register(s0);\n"
  "struct V{float4 p:SV_Position; float2 u:TEXCOORD0;};\n"
  "V vs(float4 p:POSITION, float2 u:TEXCOORD0){V o; o.p=p; o.u=u; return o;}\n"
  "float4 ps(V i):SV_Target{return t.Sample(s,i.u);}\n"
  "float4 po(V i):SV_Target{return float4(t.Sample(s,i.u).rgb,1);}\n";

bool Compile(const char* entry, const char* model, ComPtr<ID3DBlob>& out) {
  ComPtr<ID3DBlob> err;
  if (SUCCEEDED(D3DCompile(kHlsl, strlen(kHlsl), "rec", nullptr, nullptr, entry, model, 0, 0, &out, &err))) return true;
  Log("Clip : shader %s refuse (%s)", entry, err ? (const char*)err->GetBufferPointer() : "?");
  return false;
}

bool InitGpu(ID3D11Texture2D* any) {
  if (g_dev) return true;
  if (g_gpuFail) return false;
  g_gpuFail = true;
  any->GetDevice(&g_dev);
  g_dev->GetImmediateContext(&g_imm);
  ComPtr<ID3DBlob> vs, ps, po;
  if (!Compile("vs", "vs_4_0", vs) || !Compile("ps", "ps_4_0", ps) || !Compile("po", "ps_4_0", po)) { g_dev.Reset(); return false; }
  const D3D11_INPUT_ELEMENT_DESC il[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                          { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
  D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(Vtx) * (kSeg + 1) * 2; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
  D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  D3D11_BLEND_DESC bl{}; bl.RenderTarget[0].BlendEnable = TRUE; bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE; bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
  bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
  bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  bool ok = SUCCEEDED(g_dev->CreateDeferredContext(0, &g_def))
    && SUCCEEDED(g_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs))
    && SUCCEEDED(g_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps))
    && SUCCEEDED(g_dev->CreatePixelShader(po->GetBufferPointer(), po->GetBufferSize(), nullptr, &g_psOpaque))
    && SUCCEEDED(g_dev->CreateInputLayout(il, 2, vs->GetBufferPointer(), vs->GetBufferSize(), &g_il))
    && SUCCEEDED(g_dev->CreateBuffer(&bd, nullptr, &g_vb))
    && SUCCEEDED(g_dev->CreateSamplerState(&sd, &g_smp))
    && SUCCEEDED(g_dev->CreateRasterizerState(&rd, &g_rs))
    && SUCCEEDED(g_dev->CreateBlendState(&bl, &g_bsPre));
  bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
  ok = ok && SUCCEEDED(g_dev->CreateBlendState(&bl, &g_bsStraight));
  if (!ok) { Log("Clip : initialisation graphique impossible"); g_dev.Reset(); return false; }
  g_gpuFail = false;
  return true;
}

// Image de travail en double resolution (reduite de moitie par mipmap : contours lisses)
bool EnsureTarget(int w, int h) {
  if (g_rt && w == g_w && h == g_h) return true;
  g_rt.Reset(); g_rtv.Reset(); g_rtSrv.Reset(); g_stage[0].Reset(); g_stage[1].Reset(); g_stageFull[0] = g_stageFull[1] = false;
  D3D11_TEXTURE2D_DESC d{}; d.Width = w * 2; d.Height = h * 2; d.MipLevels = 2; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
  d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
  if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &g_rt)) || FAILED(g_dev->CreateRenderTargetView(g_rt.Get(), nullptr, &g_rtv))
      || FAILED(g_dev->CreateShaderResourceView(g_rt.Get(), nullptr, &g_rtSrv))) return false;
  D3D11_TEXTURE2D_DESC s{}; s.Width = w; s.Height = h; s.MipLevels = 1; s.ArraySize = 1; s.Format = d.Format; s.SampleDesc.Count = 1;
  s.Usage = D3D11_USAGE_STAGING; s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  if (FAILED(g_dev->CreateTexture2D(&s, nullptr, &g_stage[0])) || FAILED(g_dev->CreateTexture2D(&s, nullptr, &g_stage[1]))) return false;
  g_w = w; g_h = h;
  return true;
}

void Rotate(const float q[4], const float v[3], float out[3]) {   // q = x y z w
  const float tx = 2.f * (q[1] * v[2] - q[2] * v[1]), ty = 2.f * (q[2] * v[0] - q[0] * v[2]), tz = 2.f * (q[0] * v[1] - q[1] * v[0]);
  out[0] = v[0] + q[3] * tx + q[1] * tz - q[2] * ty;
  out[1] = v[1] + q[3] * ty + q[2] * tx - q[0] * tz;
  out[2] = v[2] + q[3] * tz + q[0] * ty - q[1] * tx;
}

// point local de la surface -> coordonnees de decoupage de la camera
Vtx Project(const RecCam& cam, const RecLayer& L, float x, float y, float z, float u, float v, float tw, float th) {
  const float local[3] = { x, y, z }; float world[3], c[3];
  Rotate(L.quat, local, world);
  const float rel[3] = { world[0] + L.pos[0] - cam.pos[0], world[1] + L.pos[1] - cam.pos[1], world[2] + L.pos[2] - cam.pos[2] };
  const float inv[4] = { -cam.quat[0], -cam.quat[1], -cam.quat[2], cam.quat[3] };
  Rotate(inv, rel, c);
  const float w = -c[2];
  Vtx o;
  o.p[0] = c[0] / cam.tanX; o.p[1] = c[1] / cam.tanY; o.p[2] = w * 0.5f; o.p[3] = w;
  o.uv[0] = (L.rx + u * L.rw) / tw; o.uv[1] = (L.ry + v * L.rh) / th;
  return o;
}

void Draw(const RecCam& cam, const RecLayer& L, int slot) {
  D3D11_TEXTURE2D_DESC sd; L.tex->GetDesc(&sd);
  Tmp& t = g_tmp[slot];
  if (!t.tex || t.w != sd.Width || t.h != sd.Height) {
    t.tex.Reset(); t.srv.Reset();
    D3D11_TEXTURE2D_DESC d{}; d.Width = sd.Width; d.Height = sd.Height; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &t.tex)) || FAILED(g_dev->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv))) { t.tex.Reset(); return; }
    t.w = sd.Width; t.h = sd.Height;
  }
  g_def->CopySubresourceRegion(t.tex.Get(), 0, 0, 0, 0, L.tex, 0, nullptr);
  const float tw = (float)sd.Width, th = (float)sd.Height;
  D3D11_MAPPED_SUBRESOURCE m{};
  if (FAILED(g_def->Map(g_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
  Vtx* v = (Vtx*)m.pData; UINT n = 0;
  if (!L.cyl) {
    const float hw = L.w * 0.5f, hh = L.h * 0.5f;
    v[n++] = Project(cam, L, -hw,  hh, 0, 0, 0, tw, th); v[n++] = Project(cam, L, hw,  hh, 0, 1, 0, tw, th);
    v[n++] = Project(cam, L, -hw, -hh, 0, 0, 1, tw, th); v[n++] = Project(cam, L, hw, -hh, 0, 1, 1, tw, th);
  } else {
    const float hh = L.radius * L.angle / (L.aspect > 0.01f ? L.aspect : 1.f) * 0.5f;
    for (int i = 0; i <= kSeg; ++i) {
      const float u = (float)i / kSeg, a = (u - 0.5f) * L.angle, x = L.radius * sinf(a), z = -L.radius * cosf(a);
      v[n++] = Project(cam, L, x,  hh, z, u, 0, tw, th);
      v[n++] = Project(cam, L, x, -hh, z, u, 1, tw, th);
    }
  }
  g_def->Unmap(g_vb.Get(), 0);
  ID3D11ShaderResourceView* srv = t.srv.Get();
  g_def->PSSetShaderResources(0, 1, &srv);
  g_def->PSSetShader(L.blend ? g_ps.Get() : g_psOpaque.Get(), nullptr, 0);
  const float f[4] = {};
  g_def->OMSetBlendState(L.blend ? (L.straight ? g_bsStraight.Get() : g_bsPre.Get()) : nullptr, f, 0xFFFFFFFFu);
  g_def->Draw(n, 0);
}

void Push(Img* i) {
  EnterCriticalSection(&g_cs);
  if (!i->last && g_queue.size() >= kMaxQueue) { LeaveCriticalSection(&g_cs); delete i; return; }
  g_queue.push_back(i);
  LeaveCriticalSection(&g_cs);
  SetEvent(g_wake);
}

// lit une image deja copiee et la met en file d'ecriture
void Collect(int k) {
  if (!g_stageFull[k]) return;
  g_stageFull[k] = false;
  D3D11_MAPPED_SUBRESOURCE m{};
  if (FAILED(g_imm->Map(g_stage[k].Get(), 0, D3D11_MAP_READ, 0, &m))) return;
  Img* i = new Img; i->w = g_w; i->h = g_h; i->t = g_stageT[k]; i->path = g_path; i->last = false;
  i->px.resize((size_t)g_w * g_h * 4);
  for (int y = 0; y < g_h; ++y) memcpy(i->px.data() + (size_t)y * g_w * 4, (const BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)g_w * 4);
  g_imm->Unmap(g_stage[k].Get(), 0);
  Push(i);
}

void Stop(const char* why) {
  if (!g_active) return;
  g_active = false;
  if (g_imm) { Collect(g_slot ^ 1); Collect(g_slot); }   // la plus ancienne d'abord
  Img* i = new Img; i->w = i->h = 0; i->t = GetTickCount(); i->path = g_path; i->last = true;
  Push(i);
  Log("Clip : arret (%s)", why);
}

// ---- ecriture du GIF (fil a part) ----
struct Gif {
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapEncoder> enc;
  std::wstring path;
  int frames = 0;
  void Close() {
    if (!enc) return;
    const HRESULT hr = enc->Commit();
    enc.Reset(); stream.Reset();
    Log("Clip : GIF %s (%d images)", SUCCEEDED(hr) && frames ? "enregistre" : "NON enregistre", frames);
    frames = 0;
  }
  bool Open(IWICImagingFactory* f, const std::wstring& p) {
    Close();
    path = p;
    if (FAILED(f->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(p.c_str(), GENERIC_WRITE))
        || FAILED(f->CreateEncoder(GUID_ContainerFormatGif, nullptr, &enc)) || FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
      Log("Clip : impossible de creer le fichier GIF"); enc.Reset(); stream.Reset(); return false;
    }
    ComPtr<IWICMetadataQueryWriter> q;   // lecture en boucle
    if (SUCCEEDED(enc->GetMetadataQueryWriter(&q))) {
      char app[] = "NETSCAPE2.0"; BYTE loop[5] = { 3, 1, 0, 0, 0 };
      PROPVARIANT a; PropVariantInit(&a); a.vt = VT_UI1 | VT_VECTOR; a.caub.cElems = 11; a.caub.pElems = (UCHAR*)app; q->SetMetadataByName(L"/appext/Application", &a);
      PROPVARIANT b; PropVariantInit(&b); b.vt = VT_UI1 | VT_VECTOR; b.caub.cElems = 5; b.caub.pElems = loop; q->SetMetadataByName(L"/appext/Data", &b);
    }
    return true;
  }
  void Add(IWICImagingFactory* f, const Img& i, DWORD ms) {
    if (!enc) return;
    ComPtr<IWICBitmap> bmp; ComPtr<IWICPalette> pal; ComPtr<IWICFormatConverter> conv; ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(f->CreateBitmapFromMemory(i.w, i.h, GUID_WICPixelFormat32bppBGR, i.w * 4, (UINT)i.px.size(), const_cast<BYTE*>(i.px.data()), &bmp))) return;
    if (FAILED(f->CreatePalette(&pal)) || FAILED(pal->InitializeFromBitmap(bmp.Get(), 256, FALSE))) return;
    if (FAILED(f->CreateFormatConverter(&conv)) || FAILED(conv->Initialize(bmp.Get(), GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeErrorDiffusion, pal.Get(), 0.0, WICBitmapPaletteTypeCustom))) return;
    if (FAILED(enc->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))) return;
    frame->SetSize(i.w, i.h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat8bppIndexed;
    frame->SetPixelFormat(&fmt);
    frame->SetPalette(pal.Get());
    ComPtr<IWICMetadataQueryWriter> q;
    if (SUCCEEDED(frame->GetMetadataQueryWriter(&q))) {
      PROPVARIANT d; PropVariantInit(&d); d.vt = VT_UI2; d.uiVal = (USHORT)((ms + 5) / 10); q->SetMetadataByName(L"/grctlext/Delay", &d);
    }
    if (SUCCEEDED(frame->WriteSource(conv.Get(), nullptr)) && SUCCEEDED(frame->Commit())) ++frames;
  }
};

DWORD WINAPI Writer(LPVOID) {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ComPtr<IWICImagingFactory> f;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory1, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) { Log("Clip : composant d'image Windows indisponible"); return 0; }
  Gif gif; Img* held = nullptr;   // une image de retard : sa duree est connue a l'arrivee de la suivante
  for (;;) {
    WaitForSingleObject(g_wake, INFINITE);
    for (;;) {
      Img* i = nullptr;
      EnterCriticalSection(&g_cs); if (!g_queue.empty()) { i = g_queue.front(); g_queue.pop_front(); } LeaveCriticalSection(&g_cs);
      if (!i) break;
      if (held) {
        DWORD ms = i->t - held->t; if (ms < 20) ms = kPeriod; if (ms > 1000) ms = 1000;
        if (gif.path != held->path || !gif.enc) gif.Open(f.Get(), held->path);
        gif.Add(f.Get(), *held, ms);
        delete held; held = nullptr;
      }
      if (i->last) { gif.Close(); gif.path.clear(); delete i; }
      else held = i;
    }
  }
}
}  // namespace

void Rec_Init(const std::wstring& modDir) { g_dir = modDir; }

void Rec_Toggle() {
  if (g_active) { Stop("bouton"); return; }
  if (g_dir.empty()) return;
  if (!g_ready) {
    InitializeCriticalSection(&g_cs);
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE th = CreateThread(nullptr, 0, Writer, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
    g_ready = true;
  }
  SYSTEMTIME t; GetLocalTime(&t);
  wchar_t name[64]; swprintf_s(name, L"\\clip_%04u%02u%02u_%02u%02u%02u.gif", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  CreateDirectoryW((g_dir + L"\\clips").c_str(), nullptr);
  g_path = g_dir + L"\\clips" + name;
  g_start = g_next = GetTickCount();
  g_stageFull[0] = g_stageFull[1] = false;
  g_rt.Reset();   // nouvelle taille possible (menu ou vue 3D)
  g_active = true;
  Log("Clip : debut");
}

bool Rec_Due() {
  if (!g_active) return false;
  const DWORD now = GetTickCount();
  if (now - g_start >= kMaxMs) { Stop("duree maximale"); Xr_Haptic(0, 0.6f, 60); return false; }
  return (int)(now - g_next) >= 0;
}

void Rec_Frame(const RecCam& cam, const RecLayer* layers, int n) {
  if (!g_active || n <= 0 || !layers[0].tex || !InitGpu(layers[0].tex)) return;
  int w = kWidth, h = (int)(kWidth * cam.tanY / cam.tanX) & ~1;
  if (g_rt) { w = g_w; h = g_h; }   // taille fixe pendant tout le clip (un GIF n'en a qu'une)
  if (!EnsureTarget(w, h)) return;
  const DWORD now = GetTickCount();
  g_next += kPeriod; if ((int)(now - g_next) > (int)kPeriod) g_next = now + kPeriod;
  g_slot ^= 1;
  Collect(g_slot);   // copie demandee deux images plus tot : deja prete, pas d'attente
  const float bg[4] = { 0.04f, 0.04f, 0.05f, 1.f };
  g_def->ClearRenderTargetView(g_rtv.Get(), bg);
  D3D11_VIEWPORT vp{ 0.f, 0.f, (float)(g_w * 2), (float)(g_h * 2), 0.f, 1.f };
  g_def->RSSetViewports(1, &vp);
  g_def->RSSetState(g_rs.Get());
  g_def->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
  g_def->IASetInputLayout(g_il.Get());
  const UINT stride = sizeof(Vtx), off = 0;
  g_def->IASetVertexBuffers(0, 1, g_vb.GetAddressOf(), &stride, &off);
  g_def->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  g_def->VSSetShader(g_vs.Get(), nullptr, 0);
  g_def->PSSetSamplers(0, 1, g_smp.GetAddressOf());
  for (int i = 0; i < n && i < kMaxLayers; ++i) if (layers[i].tex) Draw(cam, layers[i], i);
  ID3D11RenderTargetView* none = nullptr;
  g_def->OMSetRenderTargets(1, &none, nullptr);
  g_def->GenerateMips(g_rtSrv.Get());
  g_def->CopySubresourceRegion(g_stage[g_slot].Get(), 0, 0, 0, 0, g_rt.Get(), 1, nullptr);
  ComPtr<ID3D11CommandList> list;
  if (FAILED(g_def->FinishCommandList(FALSE, &list))) return;
  g_imm->ExecuteCommandList(list.Get(), TRUE);   // etat graphique du mod restaure apres
  g_stageT[g_slot] = now; g_stageFull[g_slot] = true;
}
}  // namespace dmvr

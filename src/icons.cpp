#include "icons.h"
#include "log.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <map>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

static bool Load(const std::wstring& path, int size, std::vector<UINT32>& out) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);   // sans effet si le fil a deja initialise COM
  ComPtr<IWICImagingFactory> f; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> fr; ComPtr<IWICBitmapScaler> s; ComPtr<IWICFormatConverter> c;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
  if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &fr))) return false;
  if (FAILED(f->CreateBitmapScaler(&s)) || FAILED(s->Initialize(fr.Get(), size, size, WICBitmapInterpolationModeFant))) return false;
  if (FAILED(f->CreateFormatConverter(&c)) || FAILED(c->Initialize(s.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;
  out.resize((size_t)size * size);
  return SUCCEEDED(c->CopyPixels(nullptr, size * 4, (UINT)(out.size() * 4), (BYTE*)out.data()));
}

bool Icons_Blend(UINT32* dst, int dstW, int dstH, int x, int y, int size, const wchar_t* name) {
  static std::map<std::wstring, std::vector<UINT32>> cache;
  const std::wstring key = std::wstring(name) + L"@" + std::to_wstring(size);
  auto it = cache.find(key);
  if (it == cache.end()) {
    std::vector<UINT32> px;
    if (!Load(dmvr::ModDir() + L"\\icons\\" + name + L".png", size, px)) { px.clear(); dmvr::Log("Icones: %ls.png illisible", name); }
    it = cache.emplace(key, std::move(px)).first;
  }
  const std::vector<UINT32>& src = it->second;
  if (src.empty()) return false;
  for (int j = 0; j < size; ++j) for (int i = 0; i < size; ++i) {
    const int dx = x + i, dy = y + j; if (dx < 0 || dy < 0 || dx >= dstW || dy >= dstH) continue;
    const UINT32 s = src[(size_t)j * size + i], d = dst[(size_t)dy * dstW + dx];
    const UINT32 inv = 255 - (s >> 24); UINT32 o = 0;
    for (int sh = 0; sh < 32; sh += 8) { const UINT32 v = ((s >> sh) & 255) + (((d >> sh) & 255) * inv + 127) / 255; o |= (v > 255 ? 255 : v) << sh; }
    dst[(size_t)dy * dstW + dx] = o;
  }
  return true;
}

#include "imgdiff.h"
#include <windows.h>
#include <wincodec.h>
#include <algorithm>
#include <cstdlib>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace dgn { namespace parity {
namespace {
IWICImagingFactory* Factory() { static IWICImagingFactory* f = [] { CoInitializeEx(nullptr, COINIT_MULTITHREADED); IWICImagingFactory* p = nullptr; CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&p)); return p; }(); return f; }
}
bool LoadPng(const std::wstring& path, Img& out) {
  auto* f = Factory(); if (!f) return false; IWICBitmapDecoder* d = nullptr;
  if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d))) return false;
  IWICBitmapFrameDecode* fr = nullptr; bool ok = false; d->GetFrame(0, &fr);
  if (fr) { IWICFormatConverter* c = nullptr; f->CreateFormatConverter(&c);
    if (c && SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
      UINT w, h; c->GetSize(&w, &h); out.w = (int)w; out.h = (int)h; out.px.assign((size_t)w * h * 4, 0);
      ok = SUCCEEDED(c->CopyPixels(nullptr, w * 4, (UINT)out.px.size(), out.px.data())); }
    if (c) c->Release(); fr->Release(); }
  d->Release(); return ok;
}
bool SavePng(const std::wstring& path, const Img& img) {
  auto* f = Factory(); if (!f || img.w <= 0) return false; IWICStream* s = nullptr; IWICBitmapEncoder* e = nullptr; IWICBitmapFrameEncode* fr = nullptr; IPropertyBag2* pb = nullptr; bool ok = false;
  f->CreateStream(&s); if (!s || FAILED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) { if (s) s->Release(); return false; }
  f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e);
  if (e && SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fr, &pb)) && SUCCEEDED(fr->Initialize(pb))) {
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppRGBA; fr->SetSize(img.w, img.h); fr->SetPixelFormat(&pf);
    ok = SUCCEEDED(fr->WritePixels(img.h, img.w * 4, (UINT)img.px.size(), const_cast<BYTE*>(img.px.data()))) && SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit()); }
  if (pb) pb->Release(); if (fr) fr->Release(); if (e) e->Release(); s->Release(); return ok;
}
DiffResult Compare(const Img& a, const Img& b, Img* heat) {
  DiffResult r; int w = std::min(a.w, b.w), h = std::min(a.h, b.h); r.w = w; r.h = h; r.sizeMismatch = a.w != b.w || a.h != b.h;
  if (w <= 0 || h <= 0) { r.percent = 100; r.meanAbs = 255; return r; }
  if (heat) { heat->w = std::max(a.w, b.w); heat->h = std::max(a.h, b.h); heat->px.assign((size_t)heat->w * heat->h * 4, 0); for (size_t i = 3; i < heat->px.size(); i += 4) heat->px[i] = 255;
    // outside the common area: solid red (it exists in only one image)
    for (int y = 0; y < heat->h; y++) for (int x = 0; x < heat->w; x++) if (x >= w || y >= h) { uint8_t* p = &heat->px[((size_t)y * heat->w + x) * 4]; p[0] = 255; } }
  uint64_t sum = 0, changed = 0;
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
    const uint8_t* pa = &a.px[((size_t)y * a.w + x) * 4]; const uint8_t* pb = &b.px[((size_t)y * b.w + x) * 4]; int mx = 0;
    for (int c = 0; c < 4; c++) { int d = std::abs((int)pa[c] - (int)pb[c]); sum += d; mx = std::max(mx, d); }
    if (mx > 8) changed++;
    if (heat) { uint8_t* ph = &heat->px[((size_t)y * heat->w + x) * 4]; int g = pa[0] / 4 + pa[1] / 4 + pa[2] / 4 + 0; ph[0] = (uint8_t)std::min(255, g + mx * 4); ph[1] = (uint8_t)(g * (mx ? 0 : 1)); ph[2] = ph[1]; }
  }
  size_t n = (size_t)w * h; r.meanAbs = (double)sum / (n * 4.0); r.percent = r.meanAbs / 255.0 * 100.0; r.changedPct = 100.0 * changed / n;
  if (r.sizeMismatch) r.percent = 100;
  return r;
}
}}  // namespace

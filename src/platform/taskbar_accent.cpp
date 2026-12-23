#include "taskbar_accent.h"
#include "../core/internal.h"
#include <algorithm>
#include <cstdio>

namespace dgn {
namespace {
enum ACCENT_STATE {
  ACCENT_DISABLED = 0,
  ACCENT_ENABLE_GRADIENT = 1,
  ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
  ACCENT_ENABLE_BLURBEHIND = 3,
  ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
};
struct ACCENT_POLICY {
  int AccentState;
  int AccentFlags;
  unsigned int GradientColor;  // AABBGGRR
  int AnimationId;
};
struct WINDOWCOMPOSITIONATTRIBDATA {
  int Attrib;
  void* pvData;
  SIZE_T cbData;
};
using SetWcaFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

SetWcaFn GetSetWca() {
  static SetWcaFn fn = []() -> SetWcaFn {
    HMODULE u = GetModuleHandleW(L"user32.dll");
    return u ? reinterpret_cast<SetWcaFn>(GetProcAddress(u, "SetWindowCompositionAttribute")) : nullptr;
  }();
  return fn;
}

unsigned int MakeAbgr(const std::string& mode, const std::string& color, int alpha) {
  unsigned int r = 0x20, g = 0x20, b = 0x20;
  if (color.size() == 7 && color[0] == '#') {
    unsigned int rr = 0, gg = 0, bb = 0;
    if (sscanf_s(color.c_str() + 1, "%02x%02x%02x", &rr, &gg, &bb) == 3) { r = rr; g = gg; b = bb; }
  }
  int aPct = std::clamp(alpha, 0, 100);
  unsigned int a = mode == "clear" ? 0u : (mode == "opaque" ? 255u : (unsigned int)(aPct * 255 / 100));
  if (mode == "acrylic" && a == 0) a = 1u;  // Win11 acrylic treats alpha=0 as solid black
  return (a << 24) | (b << 16) | (g << 8) | r;
}

void ApplyTo(HWND h, const ACCENT_POLICY& pol) {
  if (!h || !IsWindow(h)) return;
  auto fn = GetSetWca();
  if (!fn) return;
  ACCENT_POLICY copy = pol;
  WINDOWCOMPOSITIONATTRIBDATA data{19 /*WCA_ACCENT_POLICY*/, &copy, sizeof(copy)};
  fn(h, &data);
}
}  // namespace

void ApplyTaskbarMode(const std::string& mode, const std::string& color, int alpha) {
  if (S().selftest) return;  // never touch the real taskbar in sandbox / self-test
  ACCENT_POLICY pol{};
  if (mode == "clear") { pol.AccentState = ACCENT_ENABLE_TRANSPARENTGRADIENT; pol.AccentFlags = 2; pol.GradientColor = 0x00000000; }
  else if (mode == "blur") { pol.AccentState = ACCENT_ENABLE_BLURBEHIND; pol.AccentFlags = 2; pol.GradientColor = MakeAbgr(mode, color, alpha); }
  else if (mode == "acrylic") { pol.AccentState = ACCENT_ENABLE_ACRYLICBLURBEHIND; pol.AccentFlags = 2; pol.GradientColor = MakeAbgr(mode, color, alpha); }
  else if (mode == "opaque") { pol.AccentState = ACCENT_ENABLE_GRADIENT; pol.AccentFlags = 2; pol.GradientColor = MakeAbgr(mode, color, 100); }
  else { pol.AccentState = ACCENT_DISABLED; }
  if (HWND t = FindWindowW(L"Shell_TrayWnd", nullptr)) ApplyTo(t, pol);
  for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;) ApplyTo(h, pol);
  Log::d("taskbar accent applied: mode=%s color=%s alpha=%d", mode.c_str(), color.c_str(), alpha);
}
}  // namespace dgn

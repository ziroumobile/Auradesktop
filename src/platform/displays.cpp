#include "../core/internal.h"
#include <shellscalingapi.h>

namespace dgn {
static Rect R(const RECT& r) { return Rect{r.left, r.top, r.right - r.left, r.bottom - r.top}; }
// ids are derived from the device name ("\\.\DISPLAY1"), positive 31-bit so they survive JSON
static int64_t IdOf(const std::wstring& name) { uint32_t h = 2166136261u; for (wchar_t c : name) { h ^= (uint32_t)c; h *= 16777619u; } return (int64_t)(h & 0x7fffffff) | 1; }

std::vector<Display> EnumerateDisplays() {
  std::vector<Display> out;
  EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
    MONITORINFOEXW mi{}; mi.cbSize = sizeof mi; if (!GetMonitorInfoW(m, &mi)) return TRUE;
    Display d; d.mon = m; d.bounds = R(mi.rcMonitor); d.workArea = R(mi.rcWork); d.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    d.id = IdOf(mi.szDevice); UINT dx = 96, dy = 96; if (SUCCEEDED(GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx) d.scale = dx / 96.0;
    reinterpret_cast<std::vector<Display>*>(lp)->push_back(d); return TRUE;
  }, reinterpret_cast<LPARAM>(&out));
  std::stable_sort(out.begin(), out.end(), [](const Display& a, const Display& b) { return a.primary > b.primary; });   // primary first
  return out;
}
}  // namespace dgn

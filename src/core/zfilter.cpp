// Pure decision logic ported from winutil.js / main.js, testable with fake input: the z-order filter, the fullscreen rules, the crash policy.
#include <algorithm>
#include <regex>
#include "internal.h"

namespace dgn {
static bool IEndsWith(const std::wstring& s, const wchar_t* suffix) {
  size_t n = wcslen(suffix); return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

// zWindowsRaw of winutil.js
std::vector<Platform::ZWin> FilterZ(const std::vector<RawWin>& raw, uint32_t selfPid, HWND keepHwnd) {
  static const std::wregex shellCls(L"^(Progman|WorkerW|Shell_TrayWnd|Shell_SecondaryTrayWnd|Windows\\.UI\\.Core\\.CoreWindow)$");
  static const std::wregex wpeCls(L"^WPE");
  std::vector<Platform::ZWin> out;
  for (const RawWin& r : raw) {
    if (!r.visible || r.iconic) continue;
    if (r.exStyle & WS_EX_TOOLWINDOW) continue;            // tool windows
    if (r.exStyle & WS_EX_TRANSPARENT) continue;           // click-through
    if (r.exStyle & WS_EX_NOACTIVATE) continue;            // never-activated overlays
    if ((r.exStyle & WS_EX_LAYERED) && r.layeredAlphaZero) continue;   // fully transparent layered window
    if (r.cloaked) continue;
    if (r.pid == selfPid && !(keepHwnd && r.h == keepHwnd)) continue;
    if (std::regex_match(r.cls, shellCls) || std::regex_search(r.cls, wpeCls)) continue;   // WPE*: Wallpaper Engine's windows are part of the desktop
    if (r.rc.w < 50 || r.rc.h < 50) continue;
    bool main = !r.owned && ((r.style & 0x00C00000) || (r.style & WS_THICKFRAME));   // title bar or sizing frame
    if (main && r.monRect.w > 0) { double ma = (double)r.monRect.w * r.monRect.h, a = (double)r.rc.w * r.rc.h; main = ma > 0 && a >= ma * 0.4; }
    out.push_back({r.h, r.rc, r.max, main, r.mon, r.cls, r.exe});
  }
  return out;
}

// SHOT_RE: a screen-clipping tool puts up a frozen, dimmed full-screen overlay (must not count as a fullscreen app)
bool IsShotToolExe(const std::wstring& exe) {
  static const wchar_t* names[] = {L"\\SnippingTool.exe", L"\\ScreenClippingHost.exe", L"\\ScreenSketch.exe", L"\\ShareX.exe", L"\\Snipaste.exe", L"\\PixPin.exe", L"\\Greenshot.exe", L"\\Lightshot.exe", L"\\FSCapture.exe"};
  for (auto n : names) if (IEndsWith(exe, n)) return true;
  return false;
}

const Display* NearestDisplay(const std::vector<Display>& d, int x, int y) {
  const Display* best = nullptr; long long bd = -1;
  for (auto& e : d) {
    int dx = x < e.bounds.x ? e.bounds.x - x : (x >= e.bounds.x + e.bounds.w ? x - (e.bounds.x + e.bounds.w - 1) : 0);
    int dy = y < e.bounds.y ? e.bounds.y - y : (y >= e.bounds.y + e.bounds.h ? y - (e.bounds.y + e.bounds.h - 1) : 0);
    long long dist = (long long)dx * dx + (long long)dy * dy;
    if (bd < 0 || dist < bd) { bd = dist; best = &e; }
  }
  return best;
}

// The fullscreen half of checkFullscreen() in main.js.
std::optional<int64_t> DecideFullscreen(const FullscreenInput& in) {
  // with the Windows taskbar hidden, a merely maximised window covers the whole screen and the shell reports it as 'fullscreen busy' too:
  // that must not pull the Dock away (only real fullscreen: games, F11, video)
  // A frameless window is the exception: some windowed-fullscreen games report 'maximised'. It still has to cover the whole display below.
  const bool maxed = in.fgMaximized && !in.fgFrameless;
  if (in.busy && in.haveFg && !maxed && in.fgRect && !IEndsWith(in.fgExe, L"\\explorer.exe")) {
    const Rect& r = *in.fgRect;
    if (auto* d = NearestDisplay(in.displays, r.x + r.w / 2, r.y + r.h / 2)) {
      const Rect& p = d->bounds;
      if (r.x <= p.x + 2 && r.y <= p.y + 2 && r.x + r.w >= p.x + p.w - 2 && r.y + r.h >= p.y + p.h - 2) return d->id;
    }
  }
  // borderless "fullscreen" windows the shell does not report: a foreground window covering a whole display, top edge included
  if (in.fgRect && in.haveFg && !IEndsWith(in.fgExe, L"\\explorer.exe") && !maxed) {
    const Rect& r = *in.fgRect;
    if (const Display* d = NearestDisplay(in.displays, r.x + r.w / 2, r.y + r.h / 2)) {
      const Rect& p = d->bounds;
      if (r.x <= p.x + 1 && r.y <= p.y + 1 && r.x + r.w >= p.x + p.w - 1 && r.y + r.h >= p.y + p.h - 1 && r.y >= p.y - 1) return d->id;
    }
  }
  return std::nullopt;
}

// Crash handling: the shared renderer going down takes every overlay with it. Rebuild once; a second crash within 60 s: give up (for good).
CrashPolicy::Action CrashPolicy::onFailure(long long now) {
  if (quitting || rebuilding || gaveUp) return Ignore;
  times.erase(std::remove_if(times.begin(), times.end(), [&](long long t) { return now - t >= 60000; }), times.end());
  times.push_back(now);
  rebuilding = true;
  if (times.size() > 1) { gaveUp = true; return GiveUp; }
  return Rebuild;
}
}  // namespace dgn

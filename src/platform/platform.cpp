// Platform: the winutil.js port. Decision logic lives in core/zfilter.cpp; raw desktop access in the PlatformBackend.
#include "../core/internal.h"

namespace dgn {
Platform::Platform() : p(new Impl) { p->be = MakeWin32Backend(); p->selfPid = GetCurrentProcessId(); }
Platform::~Platform() = default;

static std::vector<Display> Disp(Platform::Impl& i) { return i.displays ? i.displays() : (S().wm ? S().wm->displays() : EnumerateDisplays()); }

std::vector<Platform::ZWin> Platform::zWindows() {
  HWND keep = p->settingsHwnd ? p->settingsHwnd() : nullptr; long long n = p->be->nowMs();
  // several timers ask for the window list in the same moment: one enumeration serves them all for 150 ms
  if (p->zValid && p->zKeep == keep && n - p->zAt < 150) return p->zCache;
  p->zCache = FilterZ(p->be->rawWindows(), p->selfPid, keep); p->zKeep = keep; p->zAt = n; p->zValid = true;
  return p->zCache;
}
bool Platform::foregroundInfo(Fg& out) {
  FgSnapshot s = p->be->foreground(); if (!s.have || s.pid == p->selfPid || s.exe.empty()) return false;
  out.exe = s.exe; out.title = s.title; return true;
}
std::wstring Platform::foregroundExe() { Fg f; return foregroundInfo(f) ? f.exe : std::wstring(); }
bool Platform::foregroundMaximized() { FgSnapshot s = p->be->foreground(); return s.have && s.pid != p->selfPid && s.maximized; }
bool Platform::fullscreenBusy() { return p->be->fullscreenBusy(); }

bool Platform::fullscreenOn(int64_t displayId) {
  FgSnapshot s = p->be->foreground(); FullscreenInput in; in.displays = Disp(*p);
  in.busy = p->be->fullscreenBusy(); in.fgMaximized = s.have && s.pid != p->selfPid && s.maximized;
  in.fgFrameless = s.frameless;
  if (s.have && s.rc.w > 0) in.fgRect = s.rc;
  in.haveFg = s.have && s.pid != p->selfPid && !s.exe.empty(); in.fgExe = s.exe;
  auto id = DecideFullscreen(in); return id && *id == displayId;
}
bool Platform::maximisedNowOn(int64_t displayId) {
  for (auto& d : Disp(*p)) if (d.id == displayId) {
    HMONITOR mon = p->be->monitorAt(d.bounds.x + d.bounds.w / 2, d.bounds.y + d.bounds.h / 2);
    for (auto& z : zWindows()) if (z.mon == mon && z.main) return z.max;
  }
  return false;
}
bool Platform::maximisedFrontOn(int64_t displayId) {
  // the front-most program window ON that display (by monitor handle, not by rectangle overlap) decides, wherever the keyboard focus is.
  auto ds = Disp(*p); const Display* d = nullptr; for (auto& e : ds) if (e.id == displayId) d = &e; if (!d) return false;
  auto zl = zWindows();
  HMONITOR mon = p->be->monitorAt(d->bounds.x + d->bounds.w / 2, d->bounds.y + d->bounds.h / 2);
  const ZWin* top = nullptr; for (auto& z : zl) if (z.mon == mon && z.main) { top = &z; break; }
  bool raw = top && top->max; auto& hy = p->hy[displayId];
  if (raw) { hy.m = true; hy.n = 0; } else if (hy.m && ++hy.n >= 2) { hy.m = false; hy.n = 0; }   // un-tuck only after two checks in a row say not maximised
  auto lg = p->barMaxLog.find(displayId);
  if (lg == p->barMaxLog.end() || lg->second != hy.m) {
    p->barMaxLog[displayId] = hy.m;
    Log::d("menubar max on display %lld -> %d by %s", (long long)displayId, (int)hy.m, top ? (U8(top->cls) + " " + U8(top->exe.substr(top->exe.find_last_of(L'\\') + 1)) + " max=" + std::to_string(top->max)).c_str() : "no window");
  }
  return hy.m;
}
void Platform::noteForeground() { FgSnapshot s = p->be->foreground(); if (s.have && s.pid != p->selfPid) p->lastFg = s.h; }
HMONITOR Platform::monitorAt(int x, int y) { return p->be->monitorAt(x, y); }
POINT Platform::cursorPos() { return p->be->cursor(); }
bool Platform::leftDown() { return p->be->leftDown(); }
int Platform::taskbarState() { return p->be->taskbarState(); }
bool Platform::taskbarVisible() { return p->be->taskbarVisible(); }
int Platform::hideTaskbar(int prev, bool have) { return p->be->hideTaskbar(prev, have); }
void Platform::restoreTaskbar(int prev, bool have) { p->be->restoreTaskbar(prev, have); }
void Platform::sendToBottom(HWND h) { p->be->sendToBottom(h); }
void Platform::followDesktop(HWND h) { p->be->followDesktop(h); }
void Platform::reserveTop(HWND h, Rect r, int hp) { p->be->reserveTop(h, r, hp); }
void Platform::releaseBar(HWND h) { p->be->releaseBar(h); }
void Platform::excludeFromCapture(HWND h, bool on) { p->be->excludeFromCapture(h, on); }
uint32_t Platform::captureAffinity(HWND h) { return p->be->captureAffinity(h); }
void Platform::keepThroughPeek(HWND h) { p->be->keepThroughPeek(h); }
int Platform::pushBelow(Rect d, int line) { return p->be->pushBelow(p->selfPid, d, line); }
static void Key(WORD vk, bool up) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = vk; i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0; SendInput(1, &i, sizeof i); }
void Platform::pressWinKey() { Key(VK_LWIN, false); Key(VK_LWIN, true); }                       // opens the Start menu
void Platform::pressWinCombo(WORD vk) { Key(VK_LWIN, false); Key(vk, false); Key(vk, true); Key(VK_LWIN, true); }   // Win+A, Win+N ...
}  // namespace dgn

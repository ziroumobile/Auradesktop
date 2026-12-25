// Shared by the Dock and the menu bar: is there a game on this monitor, and does it hold the mouse?
#pragma once
#include <windows.h>

namespace dgn {
// A game that is maximised or full screen on this monitor: the Dock stays away while the game holds the mouse (see edgeStep).
// Judged by the engine's window class (no access to the process needed, anti-cheat games refuse that) or a game library path.
inline bool GameWindowOn(HWND h, HMONITOR mon) {
  if (!h || !IsWindowVisible(h) || IsIconic(h) || MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != mon) return false;
  MONITORINFO mi{sizeof(mi)}; RECT r{}; if (!GetMonitorInfoW(mon, &mi) || !GetWindowRect(h, &r)) return false;
  const bool covers = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
  if (!covers && !IsZoomed(h)) return false;
  wchar_t cls[64] = L""; GetClassNameW(h, cls, 64);
  for (const wchar_t* k : {L"UnrealWindow", L"UnityWndClass", L"Valve001", L"SDL_app"}) if (wcsstr(cls, k)) return true;   // e.g. VALORANTUnrealWindow
  DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
  HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!p) return false;
  wchar_t path[600]; DWORD n = 600; const BOOL ok = QueryFullProcessImageNameW(p, 0, path, &n); CloseHandle(p);
  if (!ok) return false;
  CharLowerBuffW(path, n);
  for (const wchar_t* k : {L"\\steamapps\\common\\", L"\\riot games\\valorant\\", L"\\epic games\\", L"-win64-shipping"}) if (wcsstr(path, k)) return true;
  return false;
}
// The game in front on this monitor has hidden the pointer: the mouse is steering it. A visible pointer means a menu.
inline bool GameHoldsMouse(HMONITOR mon) {
  if (!GameWindowOn(GetForegroundWindow(), mon)) return false;
  CURSORINFO ci{sizeof(ci)};
  return GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
}
}  // namespace dgn

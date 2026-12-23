// Tray icon + native popup menu built from the Shell's menu model (Chinese labels, same entries as buildTray in main.js).
#include "../core/shell.h"

namespace dgn {
std::vector<std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)>>& MsgHooks();
static const UINT kTrayMsg = WM_APP + 1;
static std::vector<std::string> g_ids;   // command id by menu id

static HMENU BuildMenu(const std::vector<TrayItem>& items, UINT& next) {
  HMENU m = CreatePopupMenu();
  for (auto& it : items) {
    if (it.type == TrayItem::Sep) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); continue; }
    std::wstring l = W(it.label);
    if (it.type == TrayItem::Sub) { AppendMenuW(m, MF_POPUP | MF_STRING, (UINT_PTR)BuildMenu(it.sub, next), l.c_str()); continue; }
    UINT id = next++; g_ids.resize(id + 1); g_ids[id] = it.id;
    AppendMenuW(m, MF_STRING | ((it.type == TrayItem::Check || it.type == TrayItem::Radio) && it.checked ? MF_CHECKED : 0), id, l.c_str());
    if (it.type == TrayItem::Radio && it.checked) CheckMenuRadioItem(m, id, id, id, MF_BYCOMMAND);
  }
  return m;
}
HMENU BuildTrayMenu(const std::vector<TrayItem>& items) { g_ids.clear(); g_ids.resize(1000); UINT next = 1000; g_ids.clear(); next = 1; return BuildMenu(items, next); }
std::string TrayCommandFor(UINT id) { return id < g_ids.size() ? g_ids[id] : std::string(); }

static NOTIFYICONDATAW g_nid{}; static bool g_added = false;
void TrayAdd(Shell& sh) {
  g_nid = {}; g_nid.cbSize = sizeof g_nid; g_nid.hWnd = MsgHwnd(); g_nid.uID = 1; g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; g_nid.uCallbackMessage = kTrayMsg;
  g_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(g_nid.szTip, L"Auradesktop");
  g_added = Shell_NotifyIconW(NIM_ADD, &g_nid) != 0;
  Shell* s = &sh;
  MsgHooks().push_back([s](UINT m, WPARAM wp, LPARAM lp, LRESULT& r) -> bool {
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbarCreated) { Shell_NotifyIconW(NIM_ADD, &g_nid); return true; }                       // explorer restarted
    if (m == kTrayMsg) {
      if (LOWORD(lp) == WM_LBUTTONUP) s->onTrayCommand("settings");                                      // left click opens the settings window
      else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
        HMENU menu = BuildTrayMenu(s->trayModel()); POINT p; GetCursorPos(&p);
        SetForegroundWindow(MsgHwnd());
        UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, MsgHwnd(), nullptr);
        PostMessageW(MsgHwnd(), WM_NULL, 0, 0); DestroyMenu(menu);
        if (cmd) s->onTrayCommand(TrayCommandFor(cmd));
      }
      r = 0; return true;
    }
    return false; });
}
void TrayRemove() { if (g_added) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_added = false; } }
}  // namespace dgn

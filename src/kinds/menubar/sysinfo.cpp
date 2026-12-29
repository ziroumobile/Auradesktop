#include "sysinfo.h"
#include "util.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wlanapi.h>
#include <wbemidl.h>
#include <comdef.h>
#include <objbase.h>
#include <UIAutomation.h>
#include <tlhelp32.h>
#include <imm.h>
#include <dwmapi.h>
#include <winioctl.h>
#include <bluetoothapis.h>
#include <bthioctl.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <ks.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Rfcomm.h>
#include <thread>
#include <set>
#include <map>
#include <regex>
#include <algorithm>
#include <wrl/client.h>
#pragma comment(lib, "wlanapi.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "oleaut32.lib")

using Microsoft::WRL::ComPtr;
namespace dgn::s3 {
namespace {
std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
std::wstring ExeOfPid(DWORD pid) {
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return L"";
  wchar_t b[1040]; DWORD n = 520; std::wstring r; if (QueryFullProcessImageNameW(h, 0, b, &n)) r.assign(b, n); CloseHandle(h); return r;
}
std::wstring Base(const std::wstring& p) { size_t s = p.find_last_of(L"\\/"); return p.substr(s == std::wstring::npos ? 0 : s + 1); }
std::wstring LnkTarget(const std::wstring& lnk) {
  ComPtr<IShellLinkW> sl; if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return L"";
  ComPtr<IPersistFile> pf; if (FAILED(sl.As(&pf)) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) return L"";
  wchar_t t[MAX_PATH]{}; sl->GetPath(t, MAX_PATH, nullptr, SLGP_RAWPATH); return t;
}
std::wstring ExpandEnv(const std::wstring& s) { wchar_t b[2048]; DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 2048); return n && n < 2048 ? std::wstring(b) : s; }
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

struct VisWin { HWND h; DWORD pid; std::wstring title; };
std::vector<VisWin> VisibleWindows() {
  std::vector<VisWin> v;
  EnumWindows([](HWND h, LPARAM lp) -> BOOL {
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    wchar_t t[512]; int n = GetWindowTextW(h, t, 512); if (!n) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    ((std::vector<VisWin>*)lp)->push_back({h, pid, std::wstring(t, n)}); return TRUE; }, (LPARAM)&v);
  return v;
}
void Activate(HWND h) {
  if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
  DWORD ft = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId();
  if (ft && ft != me) AttachThreadInput(me, ft, TRUE);
  BringWindowToTop(h); SetForegroundWindow(h); SwitchToThisWindow(h, TRUE);
  if (ft && ft != me) AttachThreadInput(me, ft, FALSE);
}

struct Sys : ISys {
  std::map<std::wstring, std::wstring> lnkCache;
  HWND lastFgHwnd_ = nullptr;
  std::optional<FgInfo> foreground() override {
    HWND h = GetForegroundWindow(); if (!h) return std::nullopt;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == GetCurrentProcessId()) return std::nullopt;
    lastFgHwnd_ = h;
    std::wstring exe = ExeOfPid(pid); if (exe.empty()) return std::nullopt;
    wchar_t t[512]; int n = GetWindowTextW(h, t, 512); return FgInfo{exe, std::wstring(t, n)};
  }
  HWND targetFg() const {
    HWND h = GetForegroundWindow();
    if (h) {
      DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
      if (pid != GetCurrentProcessId()) return h;
    }
    return (lastFgHwnd_ && IsWindow(lastFgHwnd_)) ? lastFgHwnd_ : nullptr;
  }
  std::optional<ImeState> inputMethod() override {
    HWND h = targetFg(); if (!h) return std::nullopt;
    DWORD tid = GetWindowThreadProcessId(h, nullptr); ImeState s; s.lang = (int)((UINT_PTR)GetKeyboardLayout(tid) & 0xffff);
    HWND iw = ImmGetDefaultIMEWnd(h);
    if (iw) { DWORD_PTR r = 0; if (SendMessageTimeoutW(iw, 0x283, 1, 0, SMTO_ABORTIFHUNG, 100, &r)) s.native = (r & 1) == 1; }
    return s;
  }
  static std::string ImeBadge(int lang) {
    switch (lang) {
      case 0x0404: case 0x0c04: case 0x1404: return "\xe6\xb3\xa8"; // 注
      case 0x0804: case 0x1004: return "\xe6\x8b\xbc";              // 拼
      case 0x0411: return "\xe3\x81\x82";                           // あ
      case 0x0412: return "\xed\x95\x9c";                           // 한
      case 0x0409: case 0x0809: case 0x0c09: case 0x1009: return "A";
      default: {
        wchar_t iso[16]{};
        if (GetLocaleInfoW((LCID)lang, LOCALE_SISO639LANGNAME, iso, 16) > 0) {
          std::wstring s(iso);
          for (auto& c : s) c = (wchar_t)towupper(c);
          if (s.size() > 2) s.resize(2);
          return U8(s);
        }
        return "A";
      }
    }
  }
  static std::string ImeDisplayName(int lang) {
    switch (lang) {
      case 0x0404: return "\xe6\xb3\xa8\xe9\x9f\xb3 \xe2\x80\x94 \xe7\xb9\x81\xe9\xab\x94"; // 注音 — 繁體
      case 0x0c04: return "\xe4\xb8\xad\xe6\x96\x87 \xe2\x80\x94 \xe9\xa6\x99\xe6\xb8\xaf"; // 中文 — 香港
      case 0x0804: return "\xe6\x8b\xbc\xe9\x9f\xb3 \xe2\x80\x94 \xe7\xb0\xa1\xe9\xab\x94"; // 拼音 — 簡體
      case 0x0409: case 0x0809: case 0x0c09: case 0x1009: return "ABC";
      case 0x0411: return "\xe6\x97\xa5\xe6\x96\x87";                                         // 日文
      case 0x0412: return "\xe9\x9f\x93\xe6\x96\x87";                                         // 韓文
      default: {
        wchar_t nm[128]{};
        if (GetLocaleInfoW((LCID)lang, LOCALE_SLOCALIZEDDISPLAYNAME, nm, 128) > 0 && nm[0]) return U8(nm);
        return "ABC";
      }
    }
  }
  Json imeList() override {
    Json arr = Json::array();
    int cnt = GetKeyboardLayoutList(0, nullptr);
    if (cnt <= 0) return arr;
    std::vector<HKL> hkls((size_t)cnt);
    cnt = GetKeyboardLayoutList(cnt, hkls.data());
    HWND fg = targetFg();
    HKL curHkl = fg ? GetKeyboardLayout(GetWindowThreadProcessId(fg, nullptr)) : GetKeyboardLayout(0);
    auto st = inputMethod();
    bool curNative = st ? st->native : false;
    bool hasEn = false;
    for (int i = 0; i < cnt; i++) if (((int)((UINT_PTR)hkls[i] & 0xffff) & 0x3ff) == 0x09) hasEn = true;
    for (int i = 0; i < cnt; i++) {
      HKL h = hkls[i];
      int lang = (int)((UINT_PTR)h & 0xffff);
      wchar_t hex[24]{};
      wsprintfW(hex, L"%I64x", (unsigned long long)(uintptr_t)h);
      bool isCur = (h == curHkl) || (lang == (int)((UINT_PTR)curHkl & 0xffff));
      bool isCjk = (lang == 0x0404 || lang == 0x0804 || lang == 0x0c04 || lang == 0x0411 || lang == 0x0412);
      if (cnt == 1 && isCjk && !hasEn) {
        // Single CJK layout installed: present both Native (注/拼/あ) and ABC (English mode) cleanly
        arr.push_back({{"hkl", U8(hex)}, {"lang", lang}, {"badge", ImeBadge(lang)}, {"name", ImeDisplayName(lang)}, {"active", isCur && curNative}, {"wantNative", 1}});
        arr.push_back({{"hkl", U8(hex)}, {"lang", lang}, {"badge", "A"}, {"name", "ABC"}, {"active", isCur && !curNative}, {"wantNative", 0}});
      } else {
        arr.push_back({{"hkl", U8(hex)}, {"lang", lang}, {"badge", ImeBadge(lang)}, {"name", ImeDisplayName(lang)}, {"active", isCur}, {"wantNative", isCjk ? 1 : -1}});
      }
    }
    return arr;
  }
  void imeSelect(const std::string& hklHex, int wantNative) override {
    HWND fg = targetFg(); if (!fg) return;
    unsigned long long raw = 0;
    if (!hklHex.empty()) raw = strtoull(hklHex.c_str(), nullptr, 16);
    HKL target = (HKL)(uintptr_t)raw;
    DWORD tid = GetWindowThreadProcessId(fg, nullptr);
    HKL cur = GetKeyboardLayout(tid);
    if (target && target != cur) {
      PostMessageW(fg, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)target);
      Sleep(40);
    }
    if (wantNative == 0 || wantNative == 1) {
      auto st = inputMethod();
      if (st && st->native != (wantNative == 1)) toggleImeMode();
    }
  }
  std::string userName() override {
    using GetNameExFn = BOOLEAN(WINAPI*)(int, LPWSTR, PULONG);
    HMODULE m = LoadLibraryW(L"secur32.dll");
    if (m) {
      if (auto fn = (GetNameExFn)GetProcAddress(m, "GetUserNameExW")) {
        wchar_t buf[256]{}; ULONG sz = 256;
        if (fn(3 /*NameDisplay*/, buf, &sz) && buf[0]) { FreeLibrary(m); return U8(buf); }
      }
      FreeLibrary(m);
    }
    wchar_t u[256]{}; DWORD sz = 256;
    if (GetUserNameW(u, &sz) && u[0]) return U8(u);
    return {};
  }
  void openOsk() override {
    std::wstring tabTip = L"C:\\Program Files\\Common Files\\microsoft shared\\ink\\TabTip.exe";
    if (Exists(tabTip)) {
      ShellExecuteW(nullptr, L"open", tabTip.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      return;
    }
    ShellExecuteW(nullptr, L"open", L"osk.exe", nullptr, nullptr, SW_SHOWNORMAL);
  }
  void toggleImeMode() override {
    HWND h = targetFg(); if (!h) return;
    DWORD tid = GetWindowThreadProcessId(h, nullptr);
    int lang = (int)((UINT_PTR)GetKeyboardLayout(tid) & 0xffff);
    HWND iw = ImmGetDefaultIMEWnd(h);
    auto tapShift = [] {
      INPUT in[2]{};
      WORD sc = (WORD)MapVirtualKeyW(VK_LSHIFT, MAPVK_VK_TO_VSC);
      in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_LSHIFT; in[0].ki.wScan = sc;
      in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_LSHIFT; in[1].ki.wScan = sc; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
      SendInput(2, in, sizeof(INPUT));
    };
    if (!iw) { tapShift(); return; }
    DWORD_PTR r = 0;
    if (!SendMessageTimeoutW(iw, 0x283, 1, 0, SMTO_ABORTIFHUNG, 100, &r)) { tapShift(); return; }
    DWORD_PTR r2 = 0;
    SendMessageTimeoutW(iw, 0x283, 2, (LPARAM)(r ^ 1), SMTO_ABORTIFHUNG, 100, &r2);
    DWORD_PTR rAfter = r;
    SendMessageTimeoutW(iw, 0x283, 1, 0, SMTO_ABORTIFHUNG, 100, &rAfter);
    // Win11 TSF / Chromium apps often ignore WM_IME_CONTROL; fall back to native Shift tap for Chinese IMEs.
    if (rAfter == r && (lang == 0x0404 || lang == 0x0804 || lang == 0x0c04)) tapShift();
  }
  void pressWinCombo(int vk) override {
    // Only one keyboard layout installed (e.g. only 繁體中文注音): toggle 中/A instead of dead Win+Space.
    if (vk == VK_SPACE && GetKeyboardLayoutList(0, nullptr) <= 1) { toggleImeMode(); return; }
    INPUT in[4]{};
    WORD scWin = (WORD)MapVirtualKeyW(VK_LWIN, MAPVK_VK_TO_VSC);
    WORD scKey = (WORD)MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_LWIN; in[0].ki.wScan = scWin; in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = (WORD)vk; in[1].ki.wScan = scKey;
    in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = (WORD)vk; in[2].ki.wScan = scKey; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_LWIN; in[3].ki.wScan = scWin; in[3].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
  }
  void pressWinKey() override {
    INPUT in[2]{};
    WORD scWin = (WORD)MapVirtualKeyW(VK_LWIN, MAPVK_VK_TO_VSC);
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_LWIN; in[0].ki.wScan = scWin; in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_LWIN; in[1].ki.wScan = scWin; in[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
  }
  void openUrl(const std::wstring& u) override { ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

  Json netInfo() override {
    Json o = {{"ssid", nullptr}, {"signal", nullptr}};
    HANDLE c = nullptr; DWORD ver = 0; if (WlanOpenHandle(2, nullptr, &ver, &c) != ERROR_SUCCESS) return o;
    PWLAN_INTERFACE_INFO_LIST l = nullptr;
    if (WlanEnumInterfaces(c, nullptr, &l) == ERROR_SUCCESS && l) {
      for (DWORD i = 0; i < l->dwNumberOfItems; i++) {
        if (l->InterfaceInfo[i].isState != wlan_interface_state_connected) continue;
        PWLAN_CONNECTION_ATTRIBUTES a = nullptr; DWORD sz = 0;
        if (WlanQueryInterface(c, &l->InterfaceInfo[i].InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz, (PVOID*)&a, nullptr) == ERROR_SUCCESS && a) {
          auto& ss = a->wlanAssociationAttributes.dot11Ssid;
          o["ssid"] = std::string((const char*)ss.ucSSID, ss.uSSIDLength);
          o["signal"] = (int)a->wlanAssociationAttributes.wlanSignalQuality;
          WlanFreeMemory(a); break;
        }
      }
      WlanFreeMemory(l);
    }
    WlanCloseHandle(c, nullptr); return o;
  }

  // A WLAN profile for a personal (pre-shared key) network. The key goes straight to Windows, which stores it encrypted;
  // this app neither keeps nor logs it.
  static std::wstring wifiProfile(const std::string& ssid, DOT11_AUTH_ALGORITHM alg, const std::string& key) {
    auto esc = [](const std::string& in) {
      std::string o;
      for (char ch : in) { if (ch == '&') o += "&amp;"; else if (ch == '<') o += "&lt;"; else if (ch == '>') o += "&gt;"; else if (ch == '"') o += "&quot;"; else if (ch == '\'') o += "&apos;"; else o += ch; }
      return o;
    };
    std::string hex; for (unsigned char ch : ssid) { hex += "0123456789ABCDEF"[ch >> 4]; hex += "0123456789ABCDEF"[ch & 15]; }
    const char* auth = alg == DOT11_AUTH_ALGO_WPA3_SAE ? "WPA3SAE" : alg == DOT11_AUTH_ALGO_WPA_PSK ? "WPAPSK" : alg == DOT11_AUTH_ALGO_80211_OPEN ? "open" : "WPA2PSK";
    const bool open = alg == DOT11_AUTH_ALGO_80211_OPEN;
    std::string x = "<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + esc(ssid)
      + "</name><SSIDConfig><SSID><hex>" + hex + "</hex><name>" + esc(ssid) + "</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode>"
      + "<MSM><security><authEncryption><authentication>" + auth + "</authentication><encryption>" + (open ? "none" : "AES") + "</encryption><useOneX>false</useOneX></authEncryption>";
    if (!open) x += "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>" + esc(key) + "</keyMaterial></sharedKey>";
    x += "</security></MSM></WLANProfile>";
    return W(x);
  }

  // Wi-Fi networks in range, like the Windows flyout: connect, disconnect, and join with a typed password.
  Json wifi(const Json& req) override {
    const std::string act = req.is_object() ? req.value("act", std::string("list")) : "list";
    const std::string want = req.is_object() ? req.value("ssid", std::string()) : std::string();
    Json out = {{"err", nullptr}, {"list", Json::array()}, {"ok", false}, {"needKey", false}, {"hasWifi", false}, {"radioOn", false}};
    HANDLE c = nullptr; DWORD ver = 0; if (WlanOpenHandle(2, nullptr, &ver, &c) != ERROR_SUCCESS) { out["err"] = "none"; return out; }
    PWLAN_INTERFACE_INFO_LIST ifs = nullptr;
    if (WlanEnumInterfaces(c, nullptr, &ifs) != ERROR_SUCCESS || !ifs || !ifs->dwNumberOfItems) { out["err"] = "none"; if (ifs) WlanFreeMemory(ifs); WlanCloseHandle(c, nullptr); return out; }
    out["hasWifi"] = true;
    auto queryRadio = [&](const GUID& id) -> bool {
      PWLAN_RADIO_STATE rs = nullptr; DWORD sz = 0;
      bool on = true;
      if (WlanQueryInterface(c, &id, wlan_intf_opcode_radio_state, nullptr, &sz, (PVOID*)&rs, nullptr) == ERROR_SUCCESS && rs) {
        on = false;
        for (DWORD p = 0; p < rs->dwNumberOfPhys; p++) {
          if (rs->PhyRadioState[p].dot11SoftwareRadioState == dot11_radio_state_on &&
              rs->PhyRadioState[p].dot11HardwareRadioState == dot11_radio_state_on) { on = true; break; }
        }
        WlanFreeMemory(rs);
      }
      return on;
    };
    if (act == "radio") {
      bool wantOn = req.is_object() && req.value("on", true);
      bool anyOk = false;
      for (DWORD i = 0; i < ifs->dwNumberOfItems; i++) {
        const GUID id = ifs->InterfaceInfo[i].InterfaceGuid;
        PWLAN_RADIO_STATE rs = nullptr; DWORD sz = 0;
        DWORD phys = 1;
        if (WlanQueryInterface(c, &id, wlan_intf_opcode_radio_state, nullptr, &sz, (PVOID*)&rs, nullptr) == ERROR_SUCCESS && rs) {
          phys = std::max<DWORD>(1, rs->dwNumberOfPhys);
          WlanFreeMemory(rs);
        }
        for (DWORD p = 0; p < phys; p++) {
          WLAN_PHY_RADIO_STATE prs{};
          prs.dwPhyIndex = p;
          prs.dot11SoftwareRadioState = wantOn ? dot11_radio_state_on : dot11_radio_state_off;
          if (WlanSetInterface(c, &id, wlan_intf_opcode_radio_state, sizeof(prs), &prs, nullptr) == ERROR_SUCCESS) anyOk = true;
        }
      }
      out["ok"] = anyOk;
      out["radioOn"] = queryRadio(ifs->InterfaceInfo[0].InterfaceGuid);
      WlanFreeMemory(ifs); WlanCloseHandle(c, nullptr);
      return out;
    }
    bool anyRadioOn = false;
    for (DWORD i = 0; i < ifs->dwNumberOfItems; i++) if (queryRadio(ifs->InterfaceInfo[i].InterfaceGuid)) anyRadioOn = true;
    out["radioOn"] = anyRadioOn;
    struct Net { int signal; bool secure, saved, connected; GUID itf; DOT11_BSS_TYPE bss; std::wstring profile; DOT11_AUTH_ALGORITHM alg; };
    std::map<std::string, Net> nets; bool denied = false;
    for (DWORD i = 0; i < ifs->dwNumberOfItems; i++) {
      const GUID id = ifs->InterfaceInfo[i].InterfaceGuid;
      if (act == "list") WlanScan(c, &id, nullptr, nullptr, nullptr);      // refreshes the list for the next call
      PWLAN_AVAILABLE_NETWORK_LIST al = nullptr;
      DWORD rc = WlanGetAvailableNetworkList(c, &id, 0, nullptr, &al);
      if (rc == ERROR_ACCESS_DENIED) denied = true;                         // Windows 11: location services are off
      if (rc != ERROR_SUCCESS || !al) continue;
      for (DWORD k = 0; k < al->dwNumberOfItems; k++) {
        const WLAN_AVAILABLE_NETWORK& n = al->Network[k];
        if (!n.dot11Ssid.uSSIDLength) continue;                             // hidden network
        std::string ssid((const char*)n.dot11Ssid.ucSSID, n.dot11Ssid.uSSIDLength);
        Net v{(int)n.wlanSignalQuality, n.bSecurityEnabled != FALSE, (n.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0, (n.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0, id, n.dot11BssType, n.strProfileName, n.dot11DefaultAuthAlgorithm};
        auto it = nets.find(ssid);
        if (it == nets.end()) { nets.emplace(ssid, v); continue; }
        Net& o = it->second;
        const bool better = (v.connected && !o.connected) || (v.connected == o.connected && v.saved && !o.saved);
        const bool saved = o.saved || v.saved; const std::wstring prof = o.profile.empty() ? v.profile : o.profile; const int sig = std::max(o.signal, v.signal);
        if (better) o = v;
        o.saved = saved; if (o.profile.empty()) o.profile = prof; o.signal = sig;
      }
      WlanFreeMemory(al);
    }
    if (nets.empty() && denied) out["err"] = "location";
    if (act == "disconnect") {
      auto it = nets.find(want);
      if (it != nets.end() && it->second.connected) out["ok"] = WlanDisconnect(c, &it->second.itf, nullptr) == ERROR_SUCCESS;
    } else if (act == "forget") {                                           // a profile we just made with a wrong password
      auto it = nets.find(want);
      if (it != nets.end()) out["ok"] = WlanDeleteProfile(c, &it->second.itf, W(want).c_str(), nullptr) == ERROR_SUCCESS;
    } else if (act == "connect") {
      auto it = nets.find(want);
      if (it != nets.end()) {
        Net& n = it->second;
        const std::string key = req.value("key", std::string());
        const bool open = !n.secure, personal = n.alg == DOT11_AUTH_ALGO_RSNA_PSK || n.alg == DOT11_AUTH_ALGO_WPA3_SAE || n.alg == DOT11_AUTH_ALGO_WPA_PSK;
        std::wstring profile = n.profile;
        if (!key.empty() || (open && profile.empty())) {
          if (!open && !personal) { out["needKey"] = true; out["windows"] = true; }   // company (802.1X) networks: Windows' own dialog
          else {
            const std::wstring xml = wifiProfile(want, open ? DOT11_AUTH_ALGO_80211_OPEN : n.alg, key);
            DWORD reason = 0;
            DWORD rc = WlanSetProfile(c, &n.itf, 0, xml.c_str(), nullptr, TRUE, nullptr, &reason);
            if (rc == ERROR_ACCESS_DENIED) rc = WlanSetProfile(c, &n.itf, WLAN_PROFILE_USER, xml.c_str(), nullptr, TRUE, nullptr, &reason);
            if (rc == ERROR_SUCCESS) profile = W(want); else { profile.clear(); out["badKey"] = true; }
          }
        }
        if (!profile.empty()) {
          WLAN_CONNECTION_PARAMETERS p{}; p.wlanConnectionMode = wlan_connection_mode_profile; p.strProfile = profile.c_str(); p.dot11BssType = n.bss;
          out["ok"] = WlanConnect(c, &n.itf, &p, nullptr) == ERROR_SUCCESS;
        } else if (key.empty()) out["needKey"] = true;
      }
    } else {
      std::vector<std::pair<std::string, Net>> v(nets.begin(), nets.end());
      std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.connected != b.second.connected ? a.second.connected : a.second.signal > b.second.signal; });
      for (auto& [ssid, n] : v) out["list"].push_back({{"ssid", ssid}, {"signal", n.signal}, {"secure", n.secure}, {"saved", n.saved}, {"connected", n.connected}});
    }
    WlanFreeMemory(ifs); WlanCloseHandle(c, nullptr);
    return out;
  }

  static std::string BtKindFromCod(ULONG cod) {
    ULONG major = (cod >> 8) & 0x1F;
    ULONG minor = (cod >> 2) & 0x3F;
    if (major == 4) { // Audio/Video
      if (minor == 5 || minor == 8 || minor == 10) return "speaker";
      return "headphone";
    }
    if (major == 5) { // Peripheral
      ULONG low = minor & 0x0F, hi = minor & 0x30;
      if (low == 1 || low == 2) return "gamepad";
      if (hi == 0x20) return "mouse";
      if (hi == 0x10 || hi == 0x30) return "keyboard";
      return "bt";
    }
    if (major == 2) return "phone";
    if (major == 1) return "computer";
    return "bt";
  }
  static void QueryBtRadio(bool& hasBt, bool& radioOn) {
    hasBt = false; radioOn = false;
    std::thread([&] {
      try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto radios = winrt::Windows::Devices::Radios::Radio::GetRadiosAsync().get();
        for (auto const& r : radios) {
          if (r.Kind() == winrt::Windows::Devices::Radios::RadioKind::Bluetooth) {
            hasBt = true;
            if (r.State() == winrt::Windows::Devices::Radios::RadioState::On) radioOn = true;
          }
        }
      } catch (...) {}
    }).join();
  }
  static bool SetBtRadio(bool on, bool& curOn) {
    bool ok = false; curOn = on;
    std::thread([&] {
      try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto radios = winrt::Windows::Devices::Radios::Radio::GetRadiosAsync().get();
        for (auto const& r : radios) {
          if (r.Kind() == winrt::Windows::Devices::Radios::RadioKind::Bluetooth) {
            auto res = r.SetStateAsync(on ? winrt::Windows::Devices::Radios::RadioState::On
                                          : winrt::Windows::Devices::Radios::RadioState::Off).get();
            if (res == winrt::Windows::Devices::Radios::RadioAccessStatus::Allowed) ok = true;
            curOn = (r.State() == winrt::Windows::Devices::Radios::RadioState::On);
          }
        }
      } catch (...) {}
    }).join();
    return ok;
  }
  static bool ToggleBtAudioKs(const std::wstring& addrLower, bool wantConn) {
    static const GUID kBtAudioPropSet = {0x7FA06C40, 0xB8F6, 0x4C7E, {0x85, 0x56, 0xE8, 0xC3, 0x3A, 0x12, 0xE5, 0x4D}};
    bool anyOk = false;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &col)) || !col) return false;
    UINT cnt = 0; col->GetCount(&cnt);
    std::set<std::wstring> tried;
    for (UINT i = 0; i < cnt; ++i) {
      ComPtr<IMMDevice> dev;
      if (FAILED(col->Item(i, &dev)) || !dev) continue;
      ComPtr<IDeviceTopology> topo;
      if (FAILED(dev->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, &topo)) || !topo) continue;
      ComPtr<IConnector> conn, conTo;
      if (FAILED(topo->GetConnector(0, &conn)) || !conn) continue;
      if (FAILED(conn->GetConnectedTo(&conTo)) || !conTo) continue;
      ComPtr<IPart> part;
      if (FAILED(conTo.As(&part)) || !part) continue;
      ComPtr<IDeviceTopology> btTopo;
      if (FAILED(part->GetTopologyObject(&btTopo)) || !btTopo) continue;
      LPWSTR btDevId = nullptr;
      if (FAILED(btTopo->GetDeviceId(&btDevId)) || !btDevId) continue;
      std::wstring idW(btDevId);
      CoTaskMemFree(btDevId);
      std::wstring idLow = Lower(idW);
      if (idLow.find(addrLower) == std::wstring::npos) continue;
      if (!tried.insert(idLow).second) continue;
      ComPtr<IMMDevice> btDev;
      if (FAILED(en->GetDevice(idW.c_str(), &btDev)) || !btDev) continue;
      ComPtr<IKsControl> ks;
      if (FAILED(btDev->Activate(__uuidof(IKsControl), CLSCTX_ALL, nullptr, &ks)) || !ks) continue;
      KSPROPERTY prop{};
      prop.Set = kBtAudioPropSet;
      prop.Id = wantConn ? 0u : 1u;  // KSPROPERTY_ONESHOT_RECONNECT / KSPROPERTY_ONESHOT_DISCONNECT
      prop.Flags = KSPROPERTY_TYPE_GET;
      ULONG bytes = 0;
      if (SUCCEEDED(ks->KsProperty(&prop, sizeof(prop), nullptr, 0, &bytes))) anyOk = true;
    }
    return anyOk;
  }
  static void ToggleBtDeviceAsync(ULONGLONG ullAddr, std::wstring addrLower, BLUETOOTH_DEVICE_INFO di, bool wantConn) {
    std::thread([ullAddr, addrLower = std::move(addrLower), di, wantConn]() mutable {
      try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
      } catch (...) {}

      // 1. Primary path for Bluetooth Audio (A2DP/HFP headsets, AirPods, speakers): Windows native KSPROPSETID_BtAudio
      bool audioOk = ToggleBtAudioKs(addrLower, wantConn);

      using FindFirstRadioFn = HBLUETOOTH_RADIO_FIND(WINAPI*)(const BLUETOOTH_FIND_RADIO_PARAMS*, HANDLE*);
      using FindCloseRadioFn = BOOL(WINAPI*)(HBLUETOOTH_RADIO_FIND);
      using EnumSvcFn = DWORD(WINAPI*)(HANDLE, const BLUETOOTH_DEVICE_INFO*, DWORD*, GUID*);
      using SetSvcFn = DWORD(WINAPI*)(HANDLE, const BLUETOOTH_DEVICE_INFO*, const GUID*, DWORD);
      HMODULE btm = LoadLibraryW(L"BluetoothApis.dll");
      auto fnFirstRadio = btm ? (FindFirstRadioFn)GetProcAddress(btm, "BluetoothFindFirstRadio") : nullptr;
      auto fnCloseRadio = btm ? (FindCloseRadioFn)GetProcAddress(btm, "BluetoothFindRadioClose") : nullptr;
      auto fnEnumSvc = btm ? (EnumSvcFn)GetProcAddress(btm, "BluetoothEnumerateInstalledServices") : nullptr;
      auto fnSetSvc = btm ? (SetSvcFn)GetProcAddress(btm, "BluetoothSetServiceState") : nullptr;

      HANDLE hRadio = nullptr;
      if (fnFirstRadio && fnCloseRadio) {
        BLUETOOTH_FIND_RADIO_PARAMS rp{sizeof(rp)};
        if (HBLUETOOTH_RADIO_FIND rf = fnFirstRadio(&rp, &hRadio)) fnCloseRadio(rf);
      }

      if (!wantConn) {
        // 2a. Disconnect fallback for any Classic BT device (phone, controller, HID, or stubborn headset): HCI ACL disconnect
        if (hRadio) {
          BTH_ADDR ba = ullAddr;
          DWORD bytes = 0;
          DeviceIoControl(hRadio, IOCTL_BTH_DISCONNECT_DEVICE, &ba, sizeof(ba), nullptr, 0, &bytes, nullptr);
        }
      } else if (!audioOk) {
        // 2b. Connect fallback for non-audio Classic BT devices (controllers, phones, HID, RFCOMM)
        bool svcTried = false;
        if (fnEnumSvc && fnSetSvc) {
          DWORD n = 32;
          std::vector<GUID> guids(n);
          if (fnEnumSvc(hRadio, &di, &n, guids.data()) == ERROR_SUCCESS && n > 0) {
            svcTried = true;
            for (DWORD i = 0; i < n; ++i) fnSetSvc(hRadio, &di, &guids[i], BLUETOOTH_SERVICE_ENABLE);
          }
        }
        if (!svcTried && fnSetSvc) {
          static const GUID kAudioSink = {0x0000110B, 0x0000, 0x1000, {0x80,0x00,0x00,0x80,0x5F,0x9B,0x34,0xFB}};
          static const GUID kHandsfree = {0x0000111E, 0x0000, 0x1000, {0x80,0x00,0x00,0x80,0x5F,0x9B,0x34,0xFB}};
          static const GUID kHid = {0x00001124, 0x0000, 0x1000, {0x80,0x00,0x00,0x80,0x5F,0x9B,0x34,0xFB}};
          fnSetSvc(hRadio, &di, &kAudioSink, BLUETOOTH_SERVICE_ENABLE);
          fnSetSvc(hRadio, &di, &kHandsfree, BLUETOOTH_SERVICE_ENABLE);
          fnSetSvc(hRadio, &di, &kHid, BLUETOOTH_SERVICE_ENABLE);
        }
        try {
          auto dev = winrt::Windows::Devices::Bluetooth::BluetoothDevice::FromBluetoothAddressAsync(ullAddr).get();
          if (dev) dev.GetRfcommServicesAsync(winrt::Windows::Devices::Bluetooth::BluetoothCacheMode::Uncached).get();
        } catch (...) {}
      }

      if (hRadio) CloseHandle(hRadio);
    }).detach();
  }
  Json bluetooth(const Json& req) override {
    const std::string act = req.is_object() ? req.value("act", std::string("list")) : "list";
    Json out = {{"hasBt", false}, {"radioOn", false}, {"ok", false}, {"list", Json::array()}};
    bool hasBt = false, radioOn = false;
    if (act == "radio") {
      bool wantOn = req.is_object() && req.value("on", true);
      bool curOn = false;
      bool ok = SetBtRadio(wantOn, curOn);
      out["hasBt"] = true;
      out["radioOn"] = curOn;
      out["ok"] = ok;
      return out;
    }
    QueryBtRadio(hasBt, radioOn);
    out["hasBt"] = hasBt;
    out["radioOn"] = radioOn;

    using FindFirstDevFn = HBLUETOOTH_DEVICE_FIND(WINAPI*)(const BLUETOOTH_DEVICE_SEARCH_PARAMS*, BLUETOOTH_DEVICE_INFO*);
    using FindNextDevFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO*);
    using FindCloseDevFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND);
    static HMODULE btm = LoadLibraryW(L"BluetoothApis.dll");
    static auto fnFirst = btm ? (FindFirstDevFn)GetProcAddress(btm, "BluetoothFindFirstDevice") : nullptr;
    static auto fnNext = btm ? (FindNextDevFn)GetProcAddress(btm, "BluetoothFindNextDevice") : nullptr;
    static auto fnClose = btm ? (FindCloseDevFn)GetProcAddress(btm, "BluetoothFindDeviceClose") : nullptr;
    if (!fnFirst || !fnNext || !fnClose) return out;

    BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
    sp.dwSize = sizeof(sp);
    sp.fReturnAuthenticated = TRUE;
    sp.fReturnRemembered = TRUE;
    sp.fReturnConnected = TRUE;
    sp.fReturnUnknown = FALSE;
    sp.fIssueInquiry = FALSE;
    sp.cTimeoutMultiplier = 0;

    BLUETOOTH_DEVICE_INFO di{};
    di.dwSize = sizeof(di);
    HBLUETOOTH_DEVICE_FIND h = fnFirst(&sp, &di);
    if (!h) return out;

    if (act == "toggle") {
      std::string wantAddr = req.is_object() ? req.value("addr", std::string()) : std::string();
      bool wantConn = req.is_object() ? req.value("connect", true) : true;
      bool found = false;
      do {
        wchar_t ab[32]{};
        wsprintfW(ab, L"%012I64x", di.Address.ullLong);
        if (U8(ab) == wantAddr) {
          ToggleBtDeviceAsync(di.Address.ullLong, Lower(ab), di, wantConn);
          found = true;
          break;
        }
      } while (fnNext(h, &di));
      fnClose(h);
      out["ok"] = found;
      return out;
    }

    struct BtItem { std::string name, addr, kind; bool connected; };
    std::vector<BtItem> items;
    do {
      std::string nm = U8(di.szName);
      if (nm.empty()) continue;
      wchar_t ab[32]{};
      wsprintfW(ab, L"%012I64x", di.Address.ullLong);
      items.push_back({nm, U8(ab), BtKindFromCod(di.ulClassofDevice), di.fConnected != FALSE});
    } while (fnNext(h, &di));
    fnClose(h);
    std::sort(items.begin(), items.end(), [](const BtItem& a, const BtItem& b) {
      if (a.connected != b.connected) return a.connected;
      return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    for (auto& it : items) {
      out["list"].push_back({{"name", it.name}, {"addr", it.addr}, {"kind", it.kind}, {"connected", it.connected}});
    }
    out["ok"] = true;
    return out;
  }

  static bool HasIcon(const std::wstring& exe) {
    UINT n = ExtractIconExW(exe.c_str(), -1, nullptr, nullptr, 0);
    return n > 0;
  }
  static std::wstring ResolveStartupExe(const std::wstring& exe, const std::wstring& fullCmd) {
    size_t sl = exe.find_last_of(L"\\/");
    if (sl == std::wstring::npos) return exe;
    std::wstring dir = exe.substr(0, sl), base = Lower(exe.substr(sl + 1));
    // Squirrel apps (Discord, Slack, Postman, etc.): "Update.exe" --processStart App.exe
    if (base == L"update.exe") {
      static const std::wregex ps(L"--processStart\\s+(?:\"([^\"]+)\"|(\\S+))", std::regex::icase);
      std::wsmatch m;
      if (std::regex_search(fullCmd, m, ps)) {
        std::wstring target = m[1].matched ? m[1].str() : m[2].str();
        std::wstring best; std::wstring bestVer;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((dir + L"\\app-*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
          do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            std::wstring cand = dir + L"\\" + fd.cFileName + L"\\" + target;
            if (Exists(cand)) {
              std::wstring ver = fd.cFileName;
              if (best.empty() || ver > bestVer) { best = cand; bestVer = ver; }
            }
          } while (FindNextFileW(h, &fd));
          FindClose(h);
        }
        if (!best.empty()) return best;
        std::wstring direct = dir + L"\\" + target;
        if (Exists(direct)) return direct;
      }
    }
    return exe;
  }
  static std::wstring ResolveIconExe(const std::wstring& exe) {
    size_t sl = exe.find_last_of(L"\\/");
    if (sl == std::wstring::npos) return exe;
    std::wstring dir = exe.substr(0, sl), base = Lower(exe.substr(sl + 1));
    std::wstring stem = base.size() > 4 ? base.substr(0, base.size() - 4) : base;
    // Strip common launcher/daemon/helper suffixes to find the real branded executable right next to it
    static const wchar_t* kSuffixes[] = { L"_launcher", L" launcher", L"launcher", L"daemon", L"_daemon", L"helper", L"_helper" };
    for (const wchar_t* suf : kSuffixes) {
      size_t sn = wcslen(suf);
      if (stem.size() > sn && stem.compare(stem.size() - sn, sn, suf) == 0) {
        std::wstring alt = dir + L"\\" + stem.substr(0, stem.size() - sn) + L".exe";
        if (Exists(alt) && HasIcon(alt)) return alt;
      }
    }
    if (HasIcon(exe)) return exe;
    // Squirrel / folder app.ico fallback
    std::wstring ico = dir + L"\\app.ico";
    if (Exists(ico)) return ico;
    // Fallback for updater/stub exes without embedded icons (e.g. updatechecker.exe -> partitionwizard.exe)
    static const std::wregex skip(L"^(unins|uninstall|update|updater|setup|7z|dism|bootsect|oscdimg|crashpad|vc_redist)", std::regex::icase);
    std::wstring bestExe; ULONGLONG bestSize = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.exe").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring fn = fd.cFileName;
        if (Lower(fn) == base || std::regex_search(fn, skip)) continue;
        std::wstring cand = dir + L"\\" + fn;
        ULONGLONG sz = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (sz > bestSize && HasIcon(cand)) { bestSize = sz; bestExe = cand; }
      } while (FindNextFileW(h, &fd));
      FindClose(h);
    }
    return bestExe.empty() ? exe : bestExe;
  }
  Json startupList() override {
    struct E { std::wstring name, cmd, scope; bool on; }; std::vector<E> list;
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
      const wchar_t* run = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
      const wchar_t* appr = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
      std::wstring sc = root == HKEY_CURRENT_USER ? L"hkcu" : L"hklm";
      HKEY k, a = nullptr; if (RegOpenKeyExW(root, run, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
      RegOpenKeyExW(root, appr, 0, KEY_READ, &a);
      for (DWORD i = 0;; i++) {
        wchar_t nm[512]; DWORD nn = 512, t = 0, ds = 0; if (RegEnumValueW(k, i, nm, &nn, nullptr, &t, nullptr, &ds) != ERROR_SUCCESS) break;
        std::vector<wchar_t> d(ds / 2 + 2, 0); DWORD ds2 = ds; nn = 512; RegEnumValueW(k, i, nm, &nn, nullptr, &t, (LPBYTE)d.data(), &ds2);
        bool on = true;
        if (a) { BYTE b[16]; DWORD bs = sizeof b, bt = 0; if (RegQueryValueExW(a, nm, nullptr, &bt, b, &bs) == ERROR_SUCCESS && bs > 0 && (b[0] & 1)) on = false; }
        list.push_back({nm, std::wstring(d.data()), sc, on});
      }
      RegCloseKey(k); if (a) RegCloseKey(a);
    }
    wchar_t ap[MAX_PATH]; if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, ap))) {
      WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((std::wstring(ap) + L"\\*.lnk").c_str(), &fd);
      if (f != INVALID_HANDLE_VALUE) { do { std::wstring nm = fd.cFileName; nm.resize(nm.size() - 4); list.push_back({nm, LnkTarget(std::wstring(ap) + L"\\" + fd.cFileName), L"folder", true}); } while (FindNextFileW(f, &fd)); FindClose(f); }
    }
    std::set<std::wstring> run; for (auto& w : VisibleWindows()) run.insert(Lower(ExeOfPid(w.pid)));
    Json out = Json::array(); std::set<std::wstring> seen;
    static const std::wregex q1(L"^\"([^\"]+)\""), q2(L"^(.+?\\.(?:exe|bat|cmd|lnk))", std::regex::icase);
    for (auto& e : list) {
      std::wstring c = e.cmd; size_t a = c.find_first_not_of(L" \t"), b = c.find_last_not_of(L" \t"); c = a == std::wstring::npos ? L"" : c.substr(a, b - a + 1);
      std::wsmatch m; std::wstring exe;
      if (std::regex_search(c, m, q1) || std::regex_search(c, m, q2)) exe = ExpandEnv(m[1].str());
      if (exe.empty() || !Exists(exe) || Lower(exe).find(L"deskglass") != std::wstring::npos || Lower(exe).find(L"auradesktop") != std::wstring::npos) continue;
      exe = ResolveStartupExe(exe, c);
      if (seen.count(Lower(exe))) continue;
      seen.insert(Lower(exe));
      std::wstring iconExe = ResolveIconExe(exe);
      Json item = {{"name", U8(e.name)}, {"exe", U8(exe)}, {"on", e.on}, {"running", run.count(Lower(exe)) > 0}, {"scope", U8(e.scope)}, {"valName", U8(e.name)}};
      if (!iconExe.empty() && Lower(iconExe) != Lower(exe)) item["iconExe"] = U8(iconExe);
      out.push_back(std::move(item));
    }
    return out;
  }
  void startupOpen(const std::wstring& exe) override {
    if (exe.empty()) return;
    std::wstring low = Lower(exe);
    if (low.rfind(L"shell:appsfolder\\", 0) == 0) {
      // Launch UWP / Microsoft Store apps reliably via explorer.exe shell:AppsFolder\<AUMID>
      size_t bang = low.find(L'!');
      std::wstring appName = bang != std::wstring::npos ? low.substr(bang + 1) : L"";
      if (!appName.empty()) {
        std::wstring wantExe = appName + L".exe";
        for (auto& w : VisibleWindows()) {
          std::wstring p = Lower(ExeOfPid(w.pid));
          if (p.size() >= wantExe.size() && p.compare(p.size() - wantExe.size(), wantExe.size(), wantExe) == 0) {
            Activate(w.h);
            return;
          }
        }
      }
      ShellExecuteW(nullptr, L"open", L"explorer.exe", exe.c_str(), nullptr, SW_SHOWNORMAL);
      return;
    }
    for (auto& w : VisibleWindows()) if (Lower(ExeOfPid(w.pid)) == low) { Activate(w.h); return; }
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
  bool startupAction(const Json& req) override {
    if (!req.is_object()) return false;
    std::string act = req.value("act", std::string());
    std::wstring exe = W(req.value("exe", std::string()));
    if (act == "open") { startupOpen(exe); return true; }
    if (act == "admin") {
      if (exe.empty()) return false;
      ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      return true;
    }
    if (act == "locate") {
      if (exe.empty()) return false;
      std::wstring param = L"/select,\"" + exe + L"\"";
      ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
      return true;
    }
    if (act == "close" || act == "force") {
      if (exe.empty()) return false;
      std::wstring le = Lower(exe);
      bool any = false;
      DWORD self = GetCurrentProcessId();
      if (act == "force") {
        std::set<DWORD> pids;
        for (auto& w : VisibleWindows()) if (Lower(ExeOfPid(w.pid)) == le && w.pid && w.pid != self) pids.insert(w.pid);
        for (DWORD pid : pids) {
          if (HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) { TerminateProcess(p, 1); CloseHandle(p); any = true; }
        }
      } else {
        for (auto& w : VisibleWindows()) if (Lower(ExeOfPid(w.pid)) == le) {
          if (!PostMessageW(w.h, WM_SYSCOMMAND, SC_CLOSE, 0)) PostMessageW(w.h, WM_CLOSE, 0, 0);
          any = true;
        }
      }
      return any;
    }
    if (act == "toggle") {
      std::string sc = req.value("scope", std::string());
      std::wstring vn = W(req.value("valName", std::string()));
      bool enable = req.value("on", false);
      if ((sc != "hkcu" && sc != "hklm") || vn.empty()) { openUrl(L"ms-settings:startupapps"); return false; }
      HKEY root = sc == "hkcu" ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
      HKEY a = nullptr;
      if (RegCreateKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &a, nullptr) != ERROR_SUCCESS) return false;
      BYTE buf[12]{}; buf[0] = enable ? 0x02 : 0x03;
      LSTATUS st = RegSetValueExW(a, vn.c_str(), 0, REG_BINARY, buf, sizeof buf);
      RegCloseKey(a);
      return st == ERROR_SUCCESS;
    }
    if (act == "settings") { openUrl(L"ms-settings:startupapps"); return true; }
    if (act == "taskmgr") { ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL); return true; }
    return false;
  }

  // ---- brightness (laptop panels only; WMI, root\WMI)
  ComPtr<IWbemServices> wmi;
  bool wmiOpen() {
    if (wmi) return true;
    ComPtr<IWbemLocator> loc; if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc)))) return false;
    if (FAILED(loc->ConnectServer(_bstr_t(L"ROOT\\WMI"), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &wmi))) return false;
    CoSetProxyBlanket(wmi.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return true;
  }
  Json brightGet() override {
    if (!wmiOpen()) return nullptr;
    ComPtr<IEnumWbemClassObject> en; if (FAILED(wmi->ExecQuery(_bstr_t(L"WQL"), _bstr_t(L"SELECT CurrentBrightness FROM WmiMonitorBrightness"), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) return nullptr;
    ComPtr<IWbemClassObject> o; ULONG n = 0; if (FAILED(en->Next(5000, 1, &o, &n)) || !n) return nullptr;
    VARIANT v; VariantInit(&v); Json r = nullptr; if (SUCCEEDED(o->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr)) && v.vt != VT_NULL && v.vt != VT_EMPTY) { VARIANT i; VariantInit(&i); if (SUCCEEDED(VariantChangeType(&i, &v, 0, VT_I4))) r = (int)i.lVal; }
    VariantClear(&v); return r;
  }
  void brightSet(int v) override {
    v = std::max(0, std::min(100, v)); if (!wmiOpen()) return;
    ComPtr<IEnumWbemClassObject> en; if (FAILED(wmi->ExecQuery(_bstr_t(L"WQL"), _bstr_t(L"SELECT * FROM WmiMonitorBrightnessMethods"), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) return;
    ComPtr<IWbemClassObject> o; ULONG n = 0; if (FAILED(en->Next(5000, 1, &o, &n)) || !n) return;
    VARIANT path; VariantInit(&path); if (FAILED(o->Get(L"__PATH", 0, &path, nullptr, nullptr))) return;
    ComPtr<IWbemClassObject> cls; wmi->GetObject(_bstr_t(L"WmiMonitorBrightnessMethods"), 0, nullptr, &cls, nullptr);
    ComPtr<IWbemClassObject> sig, in; if (!cls || FAILED(cls->GetMethod(L"WmiSetBrightness", 0, &sig, nullptr)) || !sig || FAILED(sig->SpawnInstance(0, &in))) { VariantClear(&path); return; }
    VARIANT a; VariantInit(&a); a.vt = VT_I4; a.lVal = 1; in->Put(L"Timeout", 0, &a, 0);
    VARIANT b; VariantInit(&b); b.vt = VT_I4; b.lVal = v; in->Put(L"Brightness", 0, &b, 0);
    wmi->ExecMethod(path.bstrVal, _bstr_t(L"WmiSetBrightness"), 0, nullptr, in.Get(), nullptr, nullptr); VariantClear(&path);
  }

  int pushBelow(Rect d, int line) override {
    struct Ctx { Rect d; int line, n; DWORD self; } c{d, line, 0, GetCurrentProcessId()};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
      Ctx& c = *(Ctx*)lp;
      if (!IsWindowVisible(h) || IsIconic(h) || IsZoomed(h) || GetWindow(h, GW_OWNER)) return TRUE;
      if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
      if ((GetWindowLongW(h, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) return TRUE;  // only windows with a title bar
      DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, 4); if (cl) return TRUE;
      DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == c.self) return TRUE;
      RECT r; if (!GetWindowRect(h, &r)) return TRUE;
      int cx = (r.left + r.right) / 2; if (cx < c.d.x || cx >= c.d.x + c.d.w) return TRUE;
      if (r.top >= c.line - 1 || r.bottom <= c.d.y + 40) return TRUE;  // already clear, or on a display above
      if (r.bottom - r.top >= c.d.h - 2 && r.right - r.left >= c.d.w - 2) return TRUE;  // covers the whole display
      SetWindowPos(h, nullptr, r.left, c.line, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); c.n++;
      return TRUE; }, (LPARAM)&c);
    return c.n;
  }
  std::wstring resolveTarget(const std::wstring& p) override {
    auto it = lnkCache.find(p); if (it != lnkCache.end()) return it->second;
    std::wstring r = p;
    if (p.size() > 4 && _wcsicmp(p.c_str() + p.size() - 4, L".lnk") == 0) { std::wstring t = LnkTarget(p); if (!t.empty()) r = t; }
    r = Lower(r); lnkCache[p] = r; return r;
  }
  static std::wstring NormTitle(const std::wstring& s) {
    std::wstring o; o.reserve(s.size());
    for (wchar_t c : Lower(s)) {
      if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'…' || c == L'-' || c == L'–' || c == L'|') continue;
      o += c;
    }
    return o;
  }
  static bool TrySelectBrowserTab(HWND hwnd, const std::wstring& needleNorm) {
    if (needleNorm.size() < 2) return false;
    ComPtr<IUIAutomation> uia;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) || !uia) return false;
    ComPtr<IUIAutomationElement> root;
    if (FAILED(uia->ElementFromHandle(hwnd, &root)) || !root) return false;
    VARIANT v; VariantInit(&v); v.vt = VT_I4; v.lVal = UIA_TabItemControlTypeId;
    ComPtr<IUIAutomationCondition> cond;
    if (FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) || !cond) return false;
    ComPtr<IUIAutomationElementArray> tabs;
    if (FAILED(root->FindAll(TreeScope_Descendants, cond.Get(), &tabs)) || !tabs) return false;
    int cnt = 0; tabs->get_Length(&cnt);
    std::wstring pref = needleNorm.size() > 10 ? needleNorm.substr(0, 10) : needleNorm;
    for (int i = 0; i < cnt && i < 120; ++i) {
      ComPtr<IUIAutomationElement> el;
      if (FAILED(tabs->GetElement(i, &el)) || !el) continue;
      BSTR name = nullptr;
      if (FAILED(el->get_CurrentName(&name)) || !name) continue;
      std::wstring nn = NormTitle(name);
      SysFreeString(name);
      if (nn.find(needleNorm) != std::wstring::npos || (pref.size() >= 4 && nn.find(pref) != std::wstring::npos)) {
        Activate(hwnd);
        ComPtr<IUIAutomationSelectionItemPattern> sip;
        if (SUCCEEDED(el->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(&sip))) && sip) sip->Select();
        return true;
      }
    }
    return false;
  }
  void openMedia(const std::string& title, const std::string& app) override {
    std::wstring t = Lower(W(title)), id = Lower(W(app));
    { size_t a = t.find_first_not_of(L" \t"), b = t.find_last_not_of(L" \t"); t = a == std::wstring::npos ? L"" : t.substr(a, b - a + 1); }
    if (id.size() > 4 && id.substr(id.size() - 4) == L".exe") id.resize(id.size() - 4);
    std::wstring head = id.substr(0, id.find(L'!')); head = head.substr(0, head.find(L'_'));
    std::wstring base = head.substr(head.find_last_of(L'.') == std::wstring::npos ? 0 : head.find_last_of(L'.') + 1);
    std::wstring tNorm = NormTitle(t);
    std::wstring tPref = tNorm.size() > 12 ? tNorm.substr(0, 12) : tNorm;
    auto wins = VisibleWindows();

    // Score each window for exact app match (exact exe stem beats substring; avoid matching tiny names or unrelated Chrome apps)
    auto appMatch = [&](const std::wstring& exeName) -> int {
      std::wstring kb = Lower(Base(exeName));
      if (kb.size() > 4 && kb.substr(kb.size() - 4) == L".exe") kb.resize(kb.size() - 4);
      if (kb.empty() || id.empty()) return 0;
      if (kb == id || (!base.empty() && kb == base)) return 3;
      if (kb.size() >= 4 && id.find(kb) != std::wstring::npos) return 2;
      if (base.size() >= 4 && kb.find(base) != std::wstring::npos) return 1;
      return 0;
    };

    // Collect matching app windows sorted by match quality (keeping z-order within same score)
    std::vector<std::pair<int, VisWin>> sameApp;
    for (auto& w : wins) { int sc = appMatch(ExeOfPid(w.pid)); if (sc > 0) sameApp.push_back({sc, w}); }
    std::stable_sort(sameApp.begin(), sameApp.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    // 1. Exact/normalized title match within the media's OWN app windows first!
    if (!tNorm.empty()) {
      for (auto& [sc, w] : sameApp) {
        std::wstring wn = NormTitle(w.title);
        if (wn.find(tNorm) != std::wstring::npos || (tPref.size() >= 6 && wn.find(tPref) != std::wstring::npos)) { Activate(w.h); return; }
      }
      // 2. If browser (e.g. Chrome/Edge/Brave/Firefox) has YouTube in a background tab, locate & select that EXACT tab!
      if (!sameApp.empty()) {
        for (auto& [sc, w] : sameApp) {
          std::wstring kb = Lower(Base(ExeOfPid(w.pid)));
          if (kb == L"chrome.exe" || kb == L"msedge.exe" || kb == L"brave.exe" || kb == L"firefox.exe" || kb == L"opera.exe" || kb == L"vivaldi.exe") {
            if (TrySelectBrowserTab(w.h, tNorm)) return;
          }
        }
      }
      // 3. Fallback: title match across all windows (only when title is reasonably specific)
      if (tNorm.size() >= 4) {
        for (auto& w : wins) {
          std::wstring wn = NormTitle(w.title);
          if (wn.find(tNorm) != std::wstring::npos) { Activate(w.h); return; }
        }
      }
    }
    // 4. Within matching app windows, prefer obvious media tabs (YouTube / Music / Bilibili / Twitch / Netflix / Spotify)
    if (!sameApp.empty()) {
      static const wchar_t* kMediaHints[] = { L"youtube", L"spotify", L"music", L"bilibili", L"twitch", L"netflix", L"soundcloud" };
      for (auto& [sc, w] : sameApp) {
        std::wstring wl = Lower(w.title);
        for (const wchar_t* h : kMediaHints) if (wl.find(h) != std::wstring::npos) { Activate(w.h); return; }
      }
      Activate(sameApp[0].second.h);
      return;
    }
    if (id.find(L'!') != std::wstring::npos) { launchPackaged(W(app)); return; }
    std::wstring rawW = W(app);
    if (!rawW.empty() && GetFileAttributesW(rawW.c_str()) != INVALID_FILE_ATTRIBUTES) {
      ShellExecuteW(nullptr, L"open", rawW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
  }
  void launchPackaged(const std::wstring& aumid) override { ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"shell:AppsFolder\\" + aumid).c_str(), nullptr, SW_SHOWNORMAL); }
};
}
ISys& RealSys() { static Sys s; return s; }
}

// The real Windows side of the Dock (port of the dock parts of D:\deskglass\src\winutil.js and main.js helpers).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "dock_os.h"
#include "dock_logic.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <appmodel.h>
#include <ole2.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
namespace dgn::dock {
namespace {
std::wstring W(const std::string& s) { if (s.empty()) return {}; int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring r(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n); return r; }
std::string U8(const std::wstring& s) { if (s.empty()) return {}; int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string r(n, 0); WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr); return r; }
std::string B64(const unsigned char* d, size_t n) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; o.reserve((n + 2) / 3 * 4); size_t i = 0;
  for (; i + 2 < n; i += 3) { unsigned v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2]; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63]; }
  if (i + 1 == n) { unsigned v = d[i] << 16; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "=="; }
  else if (i + 2 == n) { unsigned v = (d[i] << 16) | (d[i + 1] << 8); o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '='; }
  return o;
}
struct ComInit { bool ok; ComInit() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); } ~ComInit() { if (ok) CoUninitialize(); } };

// BGRA -> data URL (PNG or JPEG) with WIC
std::string EncodeDataUrl(const unsigned char* bgra, int w, int h, bool jpeg) {
  ComPtr<IWICImagingFactory> fac; if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return {};
  ComPtr<IStream> st; if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st))) return {};
  ComPtr<IWICBitmapEncoder> enc; if (FAILED(fac->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &enc))) return {};
  if (FAILED(enc->Initialize(st.Get(), WICBitmapEncoderNoCache))) return {};
  ComPtr<IWICBitmapFrameEncode> fr; ComPtr<IPropertyBag2> bag; if (FAILED(enc->CreateNewFrame(&fr, &bag))) return {};
  if (jpeg && bag) { PROPBAG2 o{}; o.pstrName = const_cast<LPOLESTR>(L"ImageQuality"); VARIANT v; VariantInit(&v); v.vt = VT_R4; v.fltVal = 0.82f; bag->Write(1, &o, &v); }
  if (FAILED(fr->Initialize(bag.Get())) || FAILED(fr->SetSize(w, h))) return {};
  WICPixelFormatGUID pf = jpeg ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA; fr->SetPixelFormat(&pf);
  if (jpeg) {   // 32 -> 24 bit rows
    std::vector<unsigned char> rgb((size_t)w * h * 3); for (int i = 0; i < w * h; i++) { rgb[i * 3] = bgra[i * 4]; rgb[i * 3 + 1] = bgra[i * 4 + 1]; rgb[i * 3 + 2] = bgra[i * 4 + 2]; }
    if (FAILED(fr->WritePixels(h, w * 3, (UINT)rgb.size(), rgb.data()))) return {};
  } else if (FAILED(fr->WritePixels(h, w * 4, (UINT)((size_t)w * h * 4), const_cast<BYTE*>(bgra)))) return {};
  if (FAILED(fr->Commit()) || FAILED(enc->Commit())) return {};
  HGLOBAL hg = nullptr; if (FAILED(GetHGlobalFromStream(st.Get(), &hg))) return {};
  SIZE_T n = GlobalSize(hg); void* p = GlobalLock(hg); if (!p) return {};
  std::string url = std::string(jpeg ? "data:image/jpeg;base64," : "data:image/png;base64,") + B64((const unsigned char*)p, n); GlobalUnlock(hg);
  return url;
}

bool HiconToBgra(HICON hicon, std::vector<unsigned char>& out, int& w, int& h) {
  ICONINFO ii{}; if (!hicon || !GetIconInfo(hicon, &ii) || !ii.hbmColor) return false;
  BITMAP bm{}; GetObjectW(ii.hbmColor, sizeof bm, &bm); w = bm.bmWidth; h = bm.bmHeight; bool ok = false;
  if (w > 0 && h > 0) {
    out.assign((size_t)w * h * 4, 0); BITMAPINFOHEADER bi{sizeof bi, w, -h, 1, 32, BI_RGB};
    HDC dc = GetDC(nullptr); ok = GetDIBits(dc, ii.hbmColor, 0, h, out.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS) != 0; ReleaseDC(nullptr, dc);
    if (ok) { bool any = false; for (size_t i = 3; i < out.size(); i += 4) if (out[i]) { any = true; break; } if (!any) for (size_t i = 3; i < out.size(); i += 4) out[i] = 255; }   // old icon without an alpha channel
  }
  if (ii.hbmMask) DeleteObject(ii.hbmMask); DeleteObject(ii.hbmColor); return ok;
}

struct MainQ {
  std::mutex m; std::vector<std::function<void()>> q;
  void post(std::function<void()> f) { std::lock_guard<std::mutex> l(m); q.push_back(std::move(f)); }
  void drain() { std::vector<std::function<void()>> t; { std::lock_guard<std::mutex> l(m); t.swap(q); } for (auto& f : t) try { f(); } catch (...) {} }
};

std::string RunPowerShell(const std::wstring& script, DWORD timeoutMs) {   // -EncodedCommand: no quoting problems
  std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand ";
  { std::string raw((const char*)script.data(), script.size() * 2); std::string b = B64((const unsigned char*)raw.data(), raw.size()); cmd += W(b); }
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; HANDLE rd = nullptr, wr = nullptr; if (!CreatePipe(&rd, &wr, &sa, 0)) return {};
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = nullptr; si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{}; std::string out;
  if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) {
    CloseHandle(wr); wr = nullptr; ULONGLONG end = GetTickCount64() + timeoutMs; char buf[8192];
    for (;;) {
      DWORD avail = 0; if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;
      if (avail) { DWORD n = 0; if (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) out.append(buf, n); continue; }
      if (WaitForSingleObject(pi.hProcess, 20) == WAIT_OBJECT_0) { DWORD n = 0; while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail && ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) out.append(buf, n); break; }
      if (GetTickCount64() > end) { TerminateProcess(pi.hProcess, 1); break; }
    }
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
  }
  if (wr) CloseHandle(wr); CloseHandle(rd);
  return out;
}

const char* kStoreScript = "$ProgressPreference='SilentlyContinue'; [Console]::OutputEncoding=[Text.Encoding]::UTF8; $ids=@(%IDS%); $pk=Get-AppxPackage; $sa=Get-StartApps; $r=@(); foreach($id in $ids){ $f,$a=$id.Split('!'); $p=$pk|?{$_.PackageFamilyName -eq $f}|select -First 1; if(-not $p){continue}; try{ $m=[xml](Get-Content -LiteralPath \"$($p.InstallLocation)\\AppxManifest.xml\" -Raw); $app=$m.Package.Applications.Application|?{$_.Id -eq $a}|select -First 1; $logo=$app.VisualElements.Square44x44Logo; $dir=Split-Path \"$($p.InstallLocation)\\$logo\"; $base=[IO.Path]::GetFileNameWithoutExtension($logo); $c=Get-ChildItem -LiteralPath $dir -Filter \"$base*.png\" -ErrorAction SilentlyContinue; $best=($c|?{$_.Name -match 'targetsize-256' -and $_.Name -notmatch 'contrast'}|sort {$_.Name -match 'unplated'} -Descending|select -First 1); if(-not $best){$best=$c|?{$_.Name -match 'scale-400'}|select -First 1}; if(-not $best){$best=$c|sort Length -Descending|select -First 1}; $r+=[pscustomobject]@{id=$id;name=($sa|?{$_.AppID -eq $id}|select -First 1).Name;icon=$best.FullName;exe=\"$($p.InstallLocation)\\$($app.Executable)\"} }catch{} }; ConvertTo-Json -Compress -InputObject @($r)";

// The Dock's OLE drop target. The pages are composition hosted, so WebView2 never registers one for them.
class DockDropTarget : public IDropTarget {
 public:
  explicit DockDropTarget(std::function<void(std::vector<DropItem>)> cb) : cb_(std::move(cb)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (id == IID_IUnknown || id == IID_IDropTarget) { *out = static_cast<IDropTarget*>(this); AddRef(); return S_OK; }
    *out = nullptr; return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override { ULONG r = --refs_; if (!r) delete this; return r; }
  HRESULT STDMETHODCALLTYPE DragEnter(::IDataObject* d, DWORD, POINTL, DWORD* effect) override { ok_ = !DropItemsFrom(d).empty(); *effect = Pick(*effect); return S_OK; }
  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override { *effect = Pick(*effect); return S_OK; }
  HRESULT STDMETHODCALLTYPE DragLeave() override { ok_ = false; return S_OK; }
  HRESULT STDMETHODCALLTYPE Drop(::IDataObject* d, DWORD, POINTL, DWORD* effect) override {
    auto items = DropItemsFrom(d); ok_ = !items.empty(); *effect = Pick(*effect); ok_ = false;
    if (*effect != DROPEFFECT_NONE) try { cb_(items); } catch (...) {}
    return S_OK;
  }
 private:
  DWORD Pick(DWORD allowed) const { if (!ok_) return DROPEFFECT_NONE; if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK; return allowed & DROPEFFECT_COPY ? DROPEFFECT_COPY : DROPEFFECT_NONE; }   // never MOVE: the source would delete the file
  std::function<void(std::vector<DropItem>)> cb_; ULONG refs_ = 1; bool ok_ = false;
};

class WinDockOs : public DockOs {
 public:
  WinDockOs() : q_(std::make_shared<MainQ>()) {}
  uint32_t selfPid() override { return GetCurrentProcessId(); }

  // ---- window list (winutil.listApps)
  std::wstring ExeOfPid(DWORD pid) {
    auto it = exeCache_.find(pid); if (it != exeCache_.end()) return it->second;
    std::wstring out; HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { wchar_t buf[1040]; DWORD n = 1040; if (QueryFullProcessImageNameW(h, 0, buf, &n)) out.assign(buf, n); CloseHandle(h); }
    exeCache_[pid] = out; return out;
  }
  const std::map<std::wstring, DWORD>& CoreWindows() {
    ULONGLONG n = GetTickCount64(); if (n - coreAt_ < 1000) return core_;
    core_.clear(); coreAt_ = n;
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
      wchar_t cls[64]; int c = GetClassNameW(h, cls, 64); if (std::wstring(cls, c) != L"Windows.UI.Core.CoreWindow") return TRUE;
      wchar_t tb[256]; int k = GetWindowTextW(h, tb, 256); if (!k) return TRUE;
      DWORD pid = 0; GetWindowThreadProcessId(h, &pid); (*(std::map<std::wstring, DWORD>*)l)[std::wstring(tb, k)] = pid; return TRUE; }, (LPARAM)&core_);
    return core_;
  }
  std::vector<RawWin> enumWindows() override {
    if (exeCache_.size() > 300) exeCache_.clear();   // pids get reused
    std::vector<HWND> hs; EnumWindows([](HWND h, LPARAM l) -> BOOL { ((std::vector<HWND>*)l)->push_back(h); return TRUE; }, (LPARAM)&hs);
    std::vector<RawWin> out; DWORD self = GetCurrentProcessId();
    for (HWND h : hs) {
      if (!IsWindowVisible(h)) continue;
      if (GetWindow(h, GW_OWNER)) continue;                                  // has an owner
      if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) continue;      // tool window
      DWORD cloaked = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, 4); if (cloaked) continue;   // hidden UWP / other desktop
      wchar_t tb[256]; int n = GetWindowTextW(h, tb, 256); if (!n) continue;
      DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == self) continue;
      std::wstring exe = ExeOfPid(pid); if (exe.empty()) continue;
      std::wstring title(tb, n); bool afh = false;
      std::wstring le = exe; for (auto& c : le) c = (wchar_t)towlower(c);
      static const std::wstring kAfhSuffix = L"\\applicationframehost.exe";
      if (le.size() >= kAfhSuffix.size() && le.compare(le.size() - kAfhSuffix.size(), kAfhSuffix.size(), kAfhSuffix) == 0) {   // a Store app's frame: the program that really owns it is behind the child CoreWindow
        afh = true;
        struct ChildFind { DWORD afhPid; DWORD foundPid; } cf{pid, 0};
        EnumChildWindows(h, [](HWND ch, LPARAM l) -> BOOL {
          auto* f = (ChildFind*)l;
          wchar_t cls[64]; int c = GetClassNameW(ch, cls, 64);
          if (std::wstring(cls, c) == L"Windows.UI.Core.CoreWindow") {
            DWORD cp = 0; GetWindowThreadProcessId(ch, &cp);
            if (cp && cp != f->afhPid) { f->foundPid = cp; return FALSE; }
          }
          return TRUE;
        }, (LPARAM)&cf);
        if (cf.foundPid) {
          std::wstring e2 = ExeOfPid(cf.foundPid); if (!e2.empty()) exe = e2;
        } else {
          auto& cw = CoreWindows(); auto f = cw.find(title);
          if (f != cw.end() && f->second != pid) { std::wstring e2 = ExeOfPid(f->second); if (!e2.empty()) exe = e2; }
        }
      }
      out.push_back({(int64_t)(intptr_t)h, U8(exe), afh, U8(title), !IsIconic(h)});
    }
    return out;
  }

  // ---- activate / close (winutil.activate, closeWindows)
  HWND FrontOf(const std::vector<int64_t>& hw) {
    HWND fg = GetForegroundWindow(); DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId() || !fg) fg = lastFg_;
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return nullptr;
    auto has = [&](HWND h) { return std::find(hw.begin(), hw.end(), (int64_t)(intptr_t)h) != hw.end(); };
    if (has(fg)) return fg;
    HWND gaRoot = GetAncestor(fg, GA_ROOT); if (has(gaRoot)) return gaRoot;        // UWP CoreWindow / child focus -> parent ApplicationFrameWindow
    HWND root = GetAncestor(fg, GA_ROOTOWNER); if (has(root)) return root;           // a dialog / owned window of the program
    DWORD p = 0; GetWindowThreadProcessId(fg, &p);
    for (auto v : hw) { DWORD q = 0; GetWindowThreadProcessId((HWND)(intptr_t)v, &q); if (q == p) return (HWND)(intptr_t)v; }
    return nullptr;
  }
  void activate(const std::vector<int64_t>& hw, bool toggle) override {
    if (hw.empty()) return;
    HWND front = FrontOf(hw);
    if (toggle && front) {
      ShowWindow(front, SW_MINIMIZE);
      lastFg_ = nullptr;
      pending_.push_back({GetTickCount64() + 70, [front] {
        if (IsWindow(front) && IsWindowVisible(front) && !IsIconic(front))
          PostMessageW(front, WM_SYSCOMMAND, SC_MINIMIZE, 0);
      }});
      return;
    }
    HWND fg = GetForegroundWindow();
    HWND cur = front ? front : fg; int i = -1; for (size_t k = 0; k < hw.size(); k++) if ((HWND)(intptr_t)hw[k] == cur) i = (int)k;
    HWND h = (HWND)(intptr_t)hw[(i + 1) % hw.size()];
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    // like Alt+Tab: borrow both foreground and target threads' input state so Windows reliably grants foreground
    DWORD ft = GetWindowThreadProcessId(fg, nullptr), ht = GetWindowThreadProcessId(h, nullptr), me = GetCurrentThreadId();
    bool attF = ft && ft != me && AttachThreadInput(me, ft, TRUE);
    bool attH = ht && ht != me && ht != ft && AttachThreadInput(me, ht, TRUE);
    AllowSetForegroundWindow(ASFW_ANY);
    BringWindowToTop(h); SetForegroundWindow(h); SwitchToThisWindow(h, TRUE);
    if (attH) AttachThreadInput(me, ht, FALSE);
    if (attF) AttachThreadInput(me, ft, FALSE);
    lastFg_ = h;
    pending_.push_back({GetTickCount64() + 200, [this, h] { if (GetForegroundWindow() != h) { if (IsIconic(h)) ShowWindow(h, SW_RESTORE); SwitchToThisWindow(h, TRUE); } lastFg_ = h; }});
  }
  void closeWindows(const std::vector<int64_t>& hw) override {
    for (auto v : hw) {
      HWND h = (HWND)(intptr_t)v;
      if (!IsWindow(h)) continue;
      // UWP / ApplicationFrameHost: close using SC_CLOSE (exact same message as clicking X) and also nudge CoreWindow if needed
      if (!PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0)) PostMessageW(h, WM_CLOSE, 0, 0);
      // Fallback: if still visible/open after 250ms, try direct WM_CLOSE
      pending_.push_back({GetTickCount64() + 250, [h] {
        if (!IsWindow(h) || !IsWindowVisible(h)) return;
        PostMessageW(h, WM_CLOSE, 0, 0);
      }});
    }
  }
  void forceClose(const std::vector<int64_t>& hw) override {
    DWORD self = GetCurrentProcessId();
    std::vector<DWORD> pids;
    for (auto v : hw) {
      HWND h = (HWND)(intptr_t)v;
      if (!IsWindow(h)) continue;
      DWORD pid = 0;
      GetWindowThreadProcessId(h, &pid);
      // For Store apps wrapped by ApplicationFrameHost, kill the real child CoreWindow process instead of explorer/AFH
      wchar_t cls[64]{};
      if (GetClassNameW(h, cls, 64) && wcscmp(cls, L"ApplicationFrameWindow") == 0) {
        HWND cw = FindWindowExW(h, nullptr, L"Windows.UI.Core.CoreWindow", nullptr);
        if (cw) { DWORD cpid = 0; GetWindowThreadProcessId(cw, &cpid); if (cpid && cpid != self) pid = cpid; }
      }
      if (pid && pid != self && std::find(pids.begin(), pids.end(), pid) == pids.end()) pids.push_back(pid);
    }
    for (DWORD pid : pids) {
      if (HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
        TerminateProcess(p, 1);
        CloseHandle(p);
      }
    }
  }
  void noteForeground() override { HWND h = GetForegroundWindow(); if (!h) return; DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid != GetCurrentProcessId()) lastFg_ = h; }

  // ---- names / shortcuts / icons
  void descriptions(const std::vector<std::string>& exes, std::function<void(std::map<std::string, std::string>)> cb) override {
    auto q = q_; auto list = exes;
    std::thread([q, list, cb] {
      std::map<std::string, std::string> r; ComInit ci;
      for (auto& e : list) {
        std::wstring p = W(e); DWORD z = 0, n = GetFileVersionInfoSizeW(p.c_str(), &z); std::string d;
        if (n) { std::vector<char> buf(n); if (GetFileVersionInfoW(p.c_str(), 0, n, buf.data())) {
          struct LC { WORD l, c; }* tr = nullptr; UINT tl = 0; std::vector<std::wstring> keys;
          if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (LPVOID*)&tr, &tl) && tr && tl >= 4) { wchar_t k[64]; swprintf_s(k, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr[0].l, tr[0].c); keys.push_back(k); }
          keys.push_back(L"\\StringFileInfo\\040904b0\\FileDescription"); keys.push_back(L"\\StringFileInfo\\040904E4\\FileDescription");
          for (auto& k : keys) { wchar_t* s = nullptr; UINT sl = 0; if (VerQueryValueW(buf.data(), k.c_str(), (LPVOID*)&s, &sl) && s && sl) { d = U8(std::wstring(s)); break; } } } }
        r[e] = d;
      }
      q->post([cb, r] { cb(r); });
    }).detach();
  }
  ShortcutInfo readShortcut(const std::string& lnk) override {
    ShortcutInfo si; ComPtr<IShellLinkW> sl; if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return si;
    ComPtr<IPersistFile> pf; if (FAILED(sl.As(&pf)) || FAILED(pf->Load(W(lnk).c_str(), STGM_READ))) return si;
    wchar_t buf[MAX_PATH * 2]; si.ok = true;
    if (SUCCEEDED(sl->GetPath(buf, MAX_PATH * 2, nullptr, 0)) && buf[0]) si.target = U8(buf);
    if (SUCCEEDED(sl->GetArguments(buf, MAX_PATH * 2)) && buf[0]) si.args = U8(buf);
    int idx = 0; if (SUCCEEDED(sl->GetIconLocation(buf, MAX_PATH * 2, &idx)) && buf[0]) { wchar_t ex[MAX_PATH * 2]; DWORD n = ExpandEnvironmentStringsW(buf, ex, MAX_PATH * 2); si.icon = U8(n ? ex : buf); si.iconIndex = idx; }
    ComPtr<IPropertyStore> ps;
    if (SUCCEEDED(sl.As(&ps))) { static const PROPERTYKEY k = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5}; PROPVARIANT v; PropVariantInit(&v); if (SUCCEEDED(ps->GetValue(k, &v)) && v.vt == VT_LPWSTR && v.pwszVal) si.aumid = U8(v.pwszVal); PropVariantClear(&v); }
    return si;
  }
  bool fileExists(const std::string& p) override { return GetFileAttributesW(W(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
  std::string iconDataUrl(const std::string& src, int index) override {
    std::wstring f = W(src); std::vector<unsigned char> px; int w = 0, h = 0;
    // Windows Settings (SystemSettings.exe) embeds a generic placeholder icon; use its real UWP gear PNG instead.
    std::wstring low = f; std::transform(low.begin(), low.end(), low.begin(), ::towlower);
    if (low.find(L"immersivecontrolpanel") != std::wstring::npos || (low.size() >= 19 && low.compare(low.size() - 19, 19, L"\\systemsettings.exe") == 0)) {
      size_t sl = f.find_last_of(L"\\/");
      if (sl != std::wstring::npos) {
        std::wstring dir = f.substr(0, sl);
        for (const wchar_t* name : {L"\\images\\logo.targetsize-256_altform-unplated.png", L"\\images\\logo.targetsize-256.png", L"\\images\\logo.scale-400.png"}) {
          std::wstring p = dir + name;
          if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::string u = pngFileDataUrl(U8(p));
            if (!u.empty()) return u;
          }
        }
      }
    }
    if (low.rfind(L"shell:appsfolder\\", 0) == 0) {
      ComPtr<IShellItemImageFactory> fac;
      if (SUCCEEDED(SHCreateItemFromParsingName(f.c_str(), nullptr, IID_PPV_ARGS(&fac)))) {
        HBITMAP hb = nullptr;
        if (SUCCEEDED(fac->GetImage(SIZE{128, 128}, SIIGBF_BIGGERSIZEOK | SIIGBF_RESIZETOFIT, &hb)) && hb) {
          BITMAP bm{}; GetObjectW(hb, sizeof bm, &bm); w = bm.bmWidth; h = bm.bmHeight; px.assign((size_t)w * h * 4, 0); BITMAPINFOHEADER bi{sizeof bi, w, -h, 1, 32, BI_RGB};
          HDC dc = GetDC(nullptr); bool ok = GetDIBits(dc, hb, 0, h, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS) != 0; ReleaseDC(nullptr, dc); DeleteObject(hb);
          if (ok && w > 0) return EncodeDataUrl(px.data(), w, h, false);
        }
      }
    }
    if (low.find(L"\\windowsapps\\") != std::wstring::npos) {
      size_t sl = f.find_last_of(L"\\/");
      if (sl != std::wstring::npos) {
        std::wstring dir = f.substr(0, sl);
        for (const wchar_t* name : {L"\\SmallLogo.altform-unplated_targetsize-256.png", L"\\SmallLogo.altform-lightunplated_targetsize-256.png", L"\\SmallLogo.scale-400.png", L"\\SmallLogo.scale-200.png", L"\\SmallLogo.png"}) {
          std::wstring p = dir + name;
          if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::string u = pngFileDataUrl(U8(p));
            if (!u.empty()) return u;
          }
        }
      }
    }
    HICON large = nullptr, small_ = nullptr;
    if (SUCCEEDED(SHDefExtractIconW(f.c_str(), index, 0, &large, &small_, 256 | (32 << 16))) && large) { bool ok = HiconToBgra(large, px, w, h); DestroyIcon(large); if (small_) DestroyIcon(small_); if (ok) return EncodeDataUrl(px.data(), w, h, false); }
    else { if (large) DestroyIcon(large); if (small_) DestroyIcon(small_); }
    ComPtr<IShellItemImageFactory> fac;   // the shell's own thumbnail / icon for the file (what Electron's createThumbnailFromPath does)
    if (SUCCEEDED(SHCreateItemFromParsingName(f.c_str(), nullptr, IID_PPV_ARGS(&fac)))) {
      HBITMAP hb = nullptr; if (SUCCEEDED(fac->GetImage(SIZE{128, 128}, SIIGBF_ICONONLY, &hb)) && hb) {
        BITMAP bm{}; GetObjectW(hb, sizeof bm, &bm); w = bm.bmWidth; h = bm.bmHeight; px.assign((size_t)w * h * 4, 0); BITMAPINFOHEADER bi{sizeof bi, w, -h, 1, 32, BI_RGB};
        HDC dc = GetDC(nullptr); bool ok = GetDIBits(dc, hb, 0, h, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS) != 0; ReleaseDC(nullptr, dc); DeleteObject(hb);
        if (ok && w > 0) return EncodeDataUrl(px.data(), w, h, false);
      }
    }
    SHFILEINFOW fi{}; if (SHGetFileInfoW(f.c_str(), 0, &fi, sizeof fi, SHGFI_ICON | SHGFI_LARGEICON) && fi.hIcon) { bool ok = HiconToBgra(fi.hIcon, px, w, h); DestroyIcon(fi.hIcon); if (ok) return EncodeDataUrl(px.data(), w, h, false); }
    return {};
  }
  std::string pngFileDataUrl(const std::string& path) override {
    std::ifstream f(W(path), std::ios::binary); if (!f) return {};
    std::string d((std::istreambuf_iterator<char>(f)), {}); if (d.empty()) return {};
    return "data:image/png;base64," + B64((const unsigned char*)d.data(), d.size());
  }

  // ---- taskbar pins
  std::optional<std::vector<std::string>> taskbarPinFiles() override {
    wchar_t ad[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH); if (!n || n >= MAX_PATH) return std::nullopt;
    std::wstring dir = std::wstring(ad) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar"; WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.lnk").c_str(), &fd); std::vector<std::string> out;
    if (h == INVALID_HANDLE_VALUE) return GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES ? std::nullopt : std::optional<std::vector<std::string>>(out);
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(U8(dir + L"\\" + fd.cFileName)); } while (FindNextFileW(h, &fd));
    FindClose(h); return out;
  }
  std::vector<uint8_t> taskbandBlob() override {
    DWORD sz = 0; if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband", L"Favorites", RRF_RT_REG_BINARY, nullptr, nullptr, &sz) != ERROR_SUCCESS || !sz) return {};
    std::vector<uint8_t> b(sz); if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband", L"Favorites", RRF_RT_REG_BINARY, nullptr, b.data(), &sz) != ERROR_SUCCESS) return {};
    b.resize(sz); return b;
  }
  void queryStoreApps(const std::vector<std::string>& ids, std::function<void(std::vector<StoreApp>)> cb) override {
    auto q = q_; auto list = ids;
    std::thread([q, list, cb] {
      std::string idl; for (size_t i = 0; i < list.size(); i++) idl += (i ? ",'" : "'") + list[i] + "'";
      std::string s = kStoreScript; size_t p = s.find("%IDS%"); s.replace(p, 5, idl);
      std::string o = RunPowerShell(W(s), 8000); std::vector<StoreApp> r;
      try {
        size_t a = o.find_first_of("[{"); if (a != std::string::npos) {
          Json j = Json::parse(o.substr(a, o.find_first_of("\r\n", a) - a)); if (j.is_object()) j = Json::array({j});
          for (auto& e : j) if (e.is_object()) { auto g = [&](const char* k) { return e.contains(k) && e[k].is_string() ? e[k].get<std::string>() : std::string(); }; r.push_back({g("id"), g("name"), g("icon"), g("exe")}); } }
      } catch (...) {}
      q->post([cb, r] { cb(r); });
    }).detach();
  }

  static bool IsExeRunning(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
      do {
        if (_wcsicmp(pe.szExeFile, exeName) == 0) { found = true; break; }
      } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
  }
  static std::wstring ParentDirOf(const std::wstring& path) {
    size_t sl = path.find_last_of(L"\\/");
    if (sl == std::wstring::npos || sl < 2) return L"";
    return path.substr(0, sl);
  }
  static std::wstring ResolveLnkPath(const std::wstring& lnk) {
    if (lnk.size() < 4 || _wcsicmp(lnk.c_str() + lnk.size() - 4, L".lnk") != 0) return L"";
    ComPtr<IShellLinkW> sl;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return L"";
    ComPtr<IPersistFile> pf;
    if (FAILED(sl.As(&pf)) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) return L"";
    wchar_t out[MAX_PATH]{};
    if (FAILED(sl->GetPath(out, MAX_PATH, nullptr, SLGP_RAWPATH))) return L"";
    return out;
  }
  // ---- launching (with foreground permission, working dir, and tray-wake support)
  void launch(const std::string& t) override {
    if (t.empty()) return;
    AllowSetForegroundWindow(ASFW_ANY);
    std::wstring wt = W(t);
    if (t.rfind("shell:AppsFolder\\", 0) == 0) {
      ShellExecuteW(nullptr, L"open", L"explorer.exe", wt.c_str(), nullptr, SW_SHOWNORMAL);
      return;
    }
    // Check if target (or .lnk target) is Steam already running in the system tray with no visible window
    std::wstring resolved = ResolveLnkPath(wt);
    std::wstring checkPath = !resolved.empty() ? resolved : wt;
    std::wstring base = checkPath.substr(checkPath.find_last_of(L"\\/") == std::wstring::npos ? 0 : checkPath.find_last_of(L"\\/") + 1);
    if (_wcsicmp(base.c_str(), L"steam.exe") == 0 && IsExeRunning(L"steam.exe")) {
      HINSTANCE sr = ShellExecuteW(nullptr, L"open", L"steam://open/main", nullptr, nullptr, SW_SHOWNORMAL);
      if ((intptr_t)sr > 32) return;
    }
    bool isFile = (wt.size() >= 3 && iswalpha(wt[0]) && wt[1] == L':' && wt[2] == L'\\');
    std::wstring dir = isFile ? ParentDirOf(wt) : L"";
    HINSTANCE r = ShellExecuteW(nullptr, L"open", wt.c_str(), nullptr, dir.empty() ? nullptr : dir.c_str(), SW_SHOWNORMAL);
    if ((intptr_t)r <= 32 && isFile) {
      // Fallback: broker via explorer.exe for shortcuts/apps that refuse direct ShellExecute
      std::wstring arg = L"\"" + wt + L"\"";
      ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    }
  }
  void openRecycleBin() override {
    HWND existing = nullptr;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
      if (!IsWindowVisible(h)) return TRUE;
      wchar_t cls[64] = L"";
      GetClassNameW(h, cls, 64);
      if (wcscmp(cls, L"CabinetWClass") != 0) return TRUE;
      wchar_t title[256] = L"";
      GetWindowTextW(h, title, 256);
      if (wcsstr(title, L"資源回收筒") || wcsstr(title, L"Recycle Bin") || wcsstr(title, L"回收站") || wcsstr(title, L"ゴミ箱") || wcsstr(title, L"휴지통")) {
        *reinterpret_cast<HWND*>(lp) = h;
        return FALSE;
      }
      return TRUE;
    }, (LPARAM)&existing);
    if (existing) {
      if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
      SetForegroundWindow(existing);
      return;
    }
    ShellExecuteW(nullptr, L"open", L"explorer.exe", L"shell:RecycleBinFolder", nullptr, SW_SHOWNORMAL);
  }
  void emptyRecycleBin() override {
    std::thread([] { SHEmptyRecycleBinW(nullptr, nullptr, 0); }).detach();
  }
  bool unpinFromTaskbar(const std::string& target) override {
    if (target.empty()) return false;
    auto files = taskbarPinFiles(); if (!files) return false;
    std::string tl = LowerAscii(target);
    bool removed = false;
    for (auto& f : *files) {
      bool match = (LowerAscii(f) == tl);
      if (!match) {
        auto sc = readShortcut(f);
        if (sc.ok && !sc.target.empty() && LowerAscii(sc.target) == tl) match = true;
      }
      if (match) {
        if (DeleteFileW(W(f).c_str())) removed = true;
      }
    }
    return removed;
  }
  std::string aumidOfWindow(int64_t id) override {
    HWND hw = (HWND)(intptr_t)id; if (!IsWindow(hw)) return {};
    DWORD pid = 0; GetWindowThreadProcessId(hw, &pid);
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
      wchar_t b[512]; UINT32 n = 512; LONG rc = GetApplicationUserModelId(h, &n, b); CloseHandle(h);
      if (rc == ERROR_SUCCESS) return U8(b);
    }
    std::string out; ComPtr<IPropertyStore> ps;   // UWP frames: the window itself carries the id
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hw, IID_PPV_ARGS(&ps)))) {
      PROPVARIANT v; PropVariantInit(&v);
      if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR && v.pwszVal) out = U8(v.pwszVal);
      PropVariantClear(&v);
    }
    return out.find('!') == std::string::npos ? std::string() : out;
  }
  void acceptDrops(HWND h, std::function<void(std::vector<DropItem>)> cb) override {
    OleInitialize(nullptr);   // the UI thread is already STA; OLE drag and drop needs this on top
    auto* t = new DockDropTarget(std::move(cb));
    HRESULT hr = RegisterDragDrop(h, t); t->Release();
    if (FAILED(hr)) Log::d("[dock] RegisterDragDrop failed 0x%08x", (unsigned)hr);
  }
  void stopDrops(HWND h) override { RevokeDragDrop(h); }
  void openDownloads() override { PWSTR p = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) { ShellExecuteW(nullptr, L"open", p, nullptr, nullptr, SW_SHOWNORMAL); CoTaskMemFree(p); } }

  // ---- Aero Peek: the taskbar's own hover preview call (dwmapi ordinal 113)
  bool peekLive(bool on, int64_t target, int64_t keep) override {
    using Fn = int(__stdcall*)(int, HWND, HWND, UINT, INT_PTR);
    if (!peekFn_) { HMODULE m = LoadLibraryW(L"dwmapi.dll"); if (!m) return false; peekFn_ = (void*)GetProcAddress(m, MAKEINTRESOURCEA(113)); if (!peekFn_) return false; }
    return ((Fn)peekFn_)(on ? 1 : 0, on ? (HWND)(intptr_t)target : nullptr, on ? (HWND)(intptr_t)keep : nullptr, 3, 0) == 0;
  }

  // ---- window thumbnails: PrintWindow(PW_RENDERFULLCONTENT) on a worker thread (works for GPU windows and for windows covered by others;
  //      minimised windows are skipped, the controller keeps their last picture)
  void captureThumbs(const std::vector<int64_t>& hwnds, std::function<void(ThumbResult)> cb) override {
    auto q = q_; auto list = hwnds;
    std::thread([q, list, cb] {
      ComInit ci; ThumbResult r;
      for (int64_t v : list) {
        HWND h = (HWND)(intptr_t)v; r.listed++;
        if (!IsWindow(h) || IsIconic(h)) continue;
        RECT wr{}, fr{}; if (!GetWindowRect(h, &wr)) continue;
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof fr))) fr = wr;
        int ww = wr.right - wr.left, wh = wr.bottom - wr.top; if (ww < 8 || wh < 8) continue;
        HDC sd = GetDC(nullptr), md = CreateCompatibleDC(sd); HBITMAP bm = CreateCompatibleBitmap(sd, ww, wh); HGDIOBJ old = SelectObject(md, bm);
        BOOL ok = PrintWindow(h, md, 2 /*PW_RENDERFULLCONTENT*/);
        int cx = fr.left - wr.left, cy = fr.top - wr.top, cw = std::min<int>(ww - cx, fr.right - fr.left), ch = std::min<int>(wh - cy, fr.bottom - fr.top);
        if (ok && cw > 8 && ch > 8) {
          int tw = std::min(360, cw), th = std::max(1, (int)((double)ch * tw / cw));
          HDC td = CreateCompatibleDC(sd); HBITMAP tb = CreateCompatibleBitmap(sd, tw, th); HGDIOBJ o2 = SelectObject(td, tb);
          SetStretchBltMode(td, HALFTONE); SetBrushOrgEx(td, 0, 0, nullptr); StretchBlt(td, 0, 0, tw, th, md, cx, cy, cw, ch, SRCCOPY);
          std::vector<unsigned char> px((size_t)tw * th * 4); BITMAPINFOHEADER bi{sizeof bi, tw, -th, 1, 32, BI_RGB};
          GetDIBits(td, tb, 0, th, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
          bool any = false; for (size_t i = 0; i < px.size(); i += 4 * 7) if ((px[i] | px[i + 1] | px[i + 2]) > 6) { any = true; break; }   // an all-black frame is a failed capture
          if (any) { for (size_t i = 3; i < px.size(); i += 4) px[i] = 255; std::string u = EncodeDataUrl(px.data(), tw, th, true); if (!u.empty()) r.thumbs[v] = u; }
          SelectObject(td, o2); DeleteObject(tb); DeleteDC(td);
        }
        SelectObject(md, old); DeleteObject(bm); DeleteDC(md); ReleaseDC(nullptr, sd);
      }
      q->post([cb, r] { cb(r); });
    }).detach();
  }

  POINT cursor() override { POINT p{0, 0}; GetCursorPos(&p); return p; }
  bool leftDown() override { return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0; }
  std::string sysRoot() override { wchar_t b[MAX_PATH]; UINT n = GetSystemWindowsDirectoryW(b, MAX_PATH); return U8(std::wstring(b, n)); }
  void pump() override {
    q_->drain();
    ULONGLONG n = GetTickCount64();
    for (size_t i = 0; i < pending_.size();) if (pending_[i].first <= n) { auto f = std::move(pending_[i].second); pending_.erase(pending_.begin() + i); f(); } else i++;
  }

 private:
  std::shared_ptr<MainQ> q_;
  std::map<DWORD, std::wstring> exeCache_; std::map<std::wstring, DWORD> core_; ULONGLONG coreAt_ = 0;
  HWND lastFg_ = nullptr; void* peekFn_ = nullptr;
  std::vector<std::pair<ULONGLONG, std::function<void()>>> pending_;
};
}
std::vector<DropItem> DropItemsFrom(::IDataObject* data) {
  std::vector<DropItem> out; ComPtr<IShellItemArray> arr;
  if (!data || FAILED(SHCreateShellItemArrayFromDataObject(data, IID_PPV_ARGS(&arr)))) return out;
  ComPtr<IShellItem> appsFolder; SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&appsFolder));
  auto nameOf = [](IShellItem* it, SIGDN kind) { PWSTR p = nullptr; std::string r; if (SUCCEEDED(it->GetDisplayName(kind, &p)) && p) { r = U8(p); CoTaskMemFree(p); } return r; };
  DWORD n = 0; arr->GetCount(&n);
  for (DWORD i = 0; i < n && i < 32; i++) {
    ComPtr<IShellItem> it, parent; if (FAILED(arr->GetItemAt(i, &it))) continue;
    int order = 1;
    bool app = appsFolder && SUCCEEDED(it->GetParent(&parent)) && SUCCEEDED(parent->Compare(appsFolder.Get(), SICHINT_CANONICAL, &order)) && order == 0;
    if (app) {
      std::string id = nameOf(it.Get(), SIGDN_PARENTRELATIVEPARSING); if (id.empty()) continue;
      std::string target = "shell:AppsFolder\\" + id;
      ComPtr<IShellItem2> it2; PWSTR exe = nullptr;   // an ordinary program listed there: pin its exe, so the running dot matches
      if (id.find('!') == std::string::npos && SUCCEEDED(it.As(&it2)) && SUCCEEDED(it2->GetString(PKEY_Link_TargetParsingPath, &exe)) && exe) {
        std::string e = U8(exe); CoTaskMemFree(exe);
        if (e.size() > 4 && LowerAscii(e.substr(e.size() - 4)) == ".exe" && GetFileAttributesW(W(e).c_str()) != INVALID_FILE_ATTRIBUTES) target = e;
      }
      out.push_back({nameOf(it.Get(), SIGDN_NORMALDISPLAY), target});
    } else {
      std::string path = nameOf(it.Get(), SIGDN_FILESYSPATH); if (path.empty()) continue;
      std::string name = BaseName(path);
      if (name.size() > 4) { std::string ext = LowerAscii(name.substr(name.size() - 4)); if (ext == ".lnk" || ext == ".exe") name.resize(name.size() - 4); }
      out.push_back({name, path});
    }
  }
  return out;
}
std::unique_ptr<DockOs> MakeWindowsDockOs() { return std::make_unique<WinDockOs>(); }
}

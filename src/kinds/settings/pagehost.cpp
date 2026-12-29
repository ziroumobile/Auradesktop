#include "pagehost.h"
#include <shlwapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <chrono>
#ifdef DGN_INTEGRATED
#include "platform/comp.h"
#endif
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace dgn {
#include "shim.inc"

struct PageHost::CompState {
#ifdef DGN_INTEGRATED
  winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
  winrt::Windows::UI::Composition::ContainerVisual root{nullptr};
  winrt::Windows::UI::Composition::SpriteVisual back{nullptr};
  winrt::Windows::UI::Composition::ContainerVisual webHost{nullptr};
#endif
};

#ifndef DGN_INTEGRATED
std::wstring W(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
std::string U8(const std::wstring& s) {
  if (s.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string o(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), o.data(), n, nullptr, nullptr); return o;
}
void PumpFor(int ms) {
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
  }
}
bool PumpUntil(const std::function<bool()>& p, int ms) {
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (!p()) { if (std::chrono::steady_clock::now() > end) return false; PumpFor(10); }
  return true;
}
#endif

// ---------------- channel table
void Channels::on(const std::string& ch, LocalHandler h, bool inv, bool tb) { m_[ch] = E{std::move(h), inv, tb, false}; }
void Channels::dispatch(PageHost* from, const std::string& ch, const Json& args, Reply reply) {
  auto it = m_.find(ch);
  if (it != m_.end()) { it->second.h(from, args, std::move(reply)); return; }
  if (fallback && fallback(from, ch, args, reply)) return;
  if (reply) reply(Json());
}
void Channels::exportTo(Bridge& b) {
  for (auto& [ch, e] : m_) {
    if (!e.toBridge || e.exported) continue; e.exported = true;
    LocalHandler h = e.h;
    if (e.invoke) b.on(ch, [h](Window&, const Json& a, Reply r) { h(nullptr, a, std::move(r)); });
    else b.onSend(ch, [h](Window&, const Json& a) { h(nullptr, a, nullptr); });
  }
}

// ---------------- environment
static std::function<ComPtr<ICoreWebView2Environment>()> g_envProvider;
static ComPtr<ICoreWebView2Environment> g_env; static bool g_envBusy = false; static std::vector<std::function<void(ICoreWebView2Environment*)>> g_envWait;
static std::wstring g_uiDir;
void PageHost::SetEnvProvider(std::function<ComPtr<ICoreWebView2Environment>()> p) { g_envProvider = std::move(p); }
void PageHost::SetUiDir(const std::wstring& d) { g_uiDir = d; }
std::wstring PageHost::UiDir() {
  if (!g_uiDir.empty()) return g_uiDir;
  wchar_t e[MAX_PATH]; if (GetEnvironmentVariableW(L"DGN_UI_DIR", e, MAX_PATH)) return e;
  wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); PathRemoveFileSpecW(p); return std::wstring(p) + L"\\ui";
}
void PageHost::ShutdownEnv() { g_env.Reset(); }
void PageHost::EnsureEnv(std::function<void(ICoreWebView2Environment*)> cb) {
  if (g_envProvider) { auto e = g_envProvider(); if (e) { cb(e.Get()); return; } }
  if (g_env) { cb(g_env.Get()); return; }
  g_envWait.push_back(std::move(cb)); if (g_envBusy) return; g_envBusy = true;
  wchar_t d[MAX_PATH]; std::wstring base;
  if (GetEnvironmentVariableW(L"DGN_DATA_DIR", d, MAX_PATH)) base = d; else { wchar_t a[MAX_PATH]; GetEnvironmentVariableW(L"LOCALAPPDATA", a, MAX_PATH); base = std::wstring(a) + L"\\Auradesktop"; }
  std::wstring ud = base + L"\\webview2-pages"; SHCreateDirectoryExW(nullptr, ud.c_str(), nullptr);
  auto opt = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
  opt->put_AdditionalBrowserArguments(L"--disable-features=CalculateNativeWinOcclusion");
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, ud.c_str(), opt.Get(), Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
    [](HRESULT hr, ICoreWebView2Environment* e) -> HRESULT {
      g_envBusy = false; if (SUCCEEDED(hr)) g_env = e;
      auto w = std::move(g_envWait); g_envWait.clear(); if (g_env) for (auto& f : w) f(g_env.Get()); return S_OK; }).Get());
  if (FAILED(hr)) { g_envBusy = false; Log::d("settings/launchpad: WebView2 environment failed 0x%08x", hr); }
}

// ---------------- window
const wchar_t* PageHost::ClassName() { return L"AuradesktopPageHost"; }

PageHost::PageHost(HostOpts o, Channels& ch) : o_(std::move(o)), ch_(ch) {
  static bool reg = false;
  if (!reg) {
    reg = true; WNDCLASSEXW c{sizeof(c)}; c.lpfnWndProc = &PageHost::Proc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = ClassName();
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.hbrBackground = nullptr;
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    c.hIcon = ic ? ic : LoadIconW(nullptr, IDI_APPLICATION); c.hIconSm = c.hIcon;
    RegisterClassExW(&c);
  }
  RECT r{0, 0, o_.px.w, o_.px.h};
  hwnd_ = CreateWindowExW(o_.exStyle | (o_.topmost ? WS_EX_TOPMOST : 0), ClassName(), o_.title.c_str(), o_.style, o_.px.x, o_.px.y, o_.px.w, o_.px.h, nullptr, nullptr, GetModuleHandleW(nullptr), this);
  (void)r;
  if (hwnd_ && (o_.exStyle & WS_EX_LAYERED)) {
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
  }
  if (o_.composition) initCompTarget();
  auto alive = alive_;
  EnsureEnv([this, alive](ICoreWebView2Environment* env) {
    if (!*alive || !hwnd_) return;
#ifdef DGN_INTEGRATED
    if (o_.composition) {
      ComPtr<ICoreWebView2Environment3> e3;
      if (SUCCEEDED(env->QueryInterface(IID_PPV_ARGS(&e3))) && e3) {
        e3->CreateCoreWebView2CompositionController(hwnd_, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
          [this, alive](HRESULT hr, ICoreWebView2CompositionController* cc) -> HRESULT {
            if (!*alive || !hwnd_) { if (cc) { ComPtr<ICoreWebView2Controller> c; cc->QueryInterface(IID_PPV_ARGS(&c)); if (c) c->Close(); } return S_OK; }
            if (FAILED(hr) || !cc) { Log::d("[%s] composition controller failed 0x%08x", o_.name.c_str(), hr); return S_OK; }
            Log::d("[%s] composition controller ok", o_.name.c_str());
            attachComp(cc); return S_OK; }).Get());
        return;
      } else {
        Log::d("[%s] ICoreWebView2Environment3 unavailable", o_.name.c_str());
      }
    }
#endif
    env->CreateCoreWebView2Controller(hwnd_, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
      [this, alive](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
        if (!*alive || !hwnd_) { if (c) c->Close(); return S_OK; }
        if (FAILED(hr) || !c) { Log::d("[%s] controller failed 0x%08x", o_.name.c_str(), hr); return S_OK; }
        attach(c); return S_OK; }).Get());
  });
}
PageHost::~PageHost() { destroy(); }
void PageHost::destroy() {
  *alive_ = false;
  cc_.Reset();
  if (ctl_) { ctl_->Close(); ctl_.Reset(); } web_.Reset();
#ifdef DGN_INTEGRATED
  if (comp_) {
    try { if (comp_->target) { comp_->target.Root(nullptr); comp_->target.Close(); } } catch (...) {}
    comp_.reset();
  }
#endif
  if (hwnd_) { HWND h = hwnd_; hwnd_ = nullptr; SetWindowLongPtrW(h, GWLP_USERDATA, 0); DestroyWindow(h); }
}
void PageHost::initCompTarget() {
#ifdef DGN_INTEGRATED
  if (!hwnd_) return;
  try {
    CompInit();
    int one = 1;
    DwmSetWindowAttribute(hwnd_, 17 /*DWMWA_USE_HOSTBACKDROPBRUSH*/, &one, sizeof one);
    int roundPref = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &roundPref, sizeof roundPref);
    comp_ = std::make_unique<CompState>();
    comp_->target = MakeTarget(hwnd_);
    comp_->root = g_comp.CreateContainerVisual();
    comp_->back = g_comp.CreateSpriteVisual();
    comp_->back.Brush(g_comp.CreateHostBackdropBrush());
    comp_->back.IsVisible(backdropMode_ == 2 || backdropMode_ == 3);
    comp_->back.Opacity(backdropMode_ == 3 ? 0.32f : 1.0f);
    comp_->webHost = g_comp.CreateContainerVisual();
    comp_->root.Children().InsertAtTop(comp_->back);
    comp_->root.Children().InsertAtTop(comp_->webHost);
    comp_->target.Root(comp_->root);
    resize();
    Log::d("[%s] initCompTarget ok ex=0x%08x", o_.name.c_str(), (unsigned)GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
  } catch (const winrt::hresult_error& e) {
    Log::d("[%s] initCompTarget hresult 0x%08x", o_.name.c_str(), (unsigned)e.code());
    comp_.reset();
    o_.composition = false;
  } catch (...) {
    Log::d("[%s] initCompTarget failed", o_.name.c_str());
    comp_.reset();
    o_.composition = false;
  }
#endif
}
void PageHost::setBackdrop(int mode) {
  backdropMode_ = mode;
#ifdef DGN_INTEGRATED
  if (comp_ && comp_->back) {
    try { comp_->back.IsVisible(mode == 2 || mode == 3); comp_->back.Opacity(mode == 3 ? 0.32f : 1.0f); } catch (...) {}
  }
#endif
  if (hwnd_) {
    Log::d("[%s] setBackdrop mode=%d comp=%d", o_.name.c_str(), mode, comp_ ? 1 : 0);
    InvalidateRect(hwnd_, nullptr, FALSE);
  }
}
void PageHost::resize() {
  if (!hwnd_) return;
  RECT rc; GetClientRect(hwnd_, &rc);
  if (ctl_) ctl_->put_Bounds(rc);
#ifdef DGN_INTEGRATED
  if (comp_ && comp_->root) {
    float w = (float)std::max(1L, rc.right - rc.left), h = (float)std::max(1L, rc.bottom - rc.top);
    winrt::Windows::Foundation::Numerics::float2 sz{w, h};
    comp_->root.Size(sz); comp_->back.Size(sz); comp_->webHost.Size(sz);
  }
#endif
}
void PageHost::focusPage() { if (ctl_) ctl_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }

void PageHost::attachComp(ICoreWebView2CompositionController* cc) {
#ifdef DGN_INTEGRATED
  cc_ = cc;
  ComPtr<ICoreWebView2Controller> c;
  if (SUCCEEDED(cc_->QueryInterface(IID_PPV_ARGS(&c))) && c) {
    if (comp_ && comp_->webHost) cc_->put_RootVisualTarget(winrt::get_unknown(comp_->webHost));
    attach(c.Get());
  }
#else
  (void)cc;
#endif
}

void PageHost::attach(ICoreWebView2Controller* c) {
  ctl_ = c; ctl_->get_CoreWebView2(&web_);
  if (o_.transparentPage) {
    ComPtr<ICoreWebView2Controller2> c2;
    HRESULT hr = ctl_.As(&c2);
    if (SUCCEEDED(hr) && c2) hr = c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{0, 0, 0, 0});
    Log::d("[%s] put_DefaultBackgroundColor hr=0x%08x", o_.name.c_str(), (unsigned)hr);
  }
  resize(); ctl_->put_IsVisible(IsWindowVisible(hwnd_) && !IsIconic(hwnd_) ? TRUE : FALSE);
  ComPtr<ICoreWebView2Settings> st; web_->get_Settings(&st);
  st->put_AreDefaultContextMenusEnabled(FALSE); st->put_IsStatusBarEnabled(FALSE); st->put_IsZoomControlEnabled(FALSE);
  st->put_AreDevToolsEnabled(TRUE); st->put_IsBuiltInErrorPageEnabled(FALSE);
  ComPtr<ICoreWebView2Settings3> s3; if (SUCCEEDED(st.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
  EventRegistrationToken t; auto alive = alive_;
  web_->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([this, alive](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
    if (!*alive) return S_OK;
    LPWSTR s = nullptr; if (FAILED(a->TryGetWebMessageAsString(&s)) || !s) return S_OK;
    std::string m = U8(s); CoTaskMemFree(s); msgCount++;
    if (m == "dg:drop") {
      Json paths = Json::array();
      ComPtr<ICoreWebView2WebMessageReceivedEventArgs2> a2;
      if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&a2))) && a2) {
        ComPtr<ICoreWebView2ObjectCollectionView> objs;
        if (SUCCEEDED(a2->get_AdditionalObjects(&objs)) && objs) {
          UINT32 cnt = 0; objs->get_Count(&cnt);
          for (UINT32 idx = 0; idx < cnt; idx++) {
            ComPtr<IUnknown> u; if (FAILED(objs->GetValueAtIndex(idx, &u)) || !u) continue;
            ComPtr<ICoreWebView2File> f; if (FAILED(u.As(&f)) || !f) continue;
            LPWSTR fp = nullptr; if (SUCCEEDED(f->get_Path(&fp)) && fp) { paths.push_back(U8(fp)); CoTaskMemFree(fp); }
          }
        }
      }
      if (web_) web_->PostWebMessageAsJson(W(std::string("{\"t\":\"drop\",\"paths\":") + paths.dump() + "}").c_str());
      return S_OK;
    }
    size_t p1 = m.find('\n'), p2 = p1 == std::string::npos ? p1 : m.find('\n', p1 + 1); if (p2 == std::string::npos) return S_OK;
    std::string chn = m.substr(0, p1); long id = atol(m.substr(p1 + 1, p2 - p1 - 1).c_str());
    Json args = Json::parse(m.substr(p2 + 1), nullptr, false); if (args.is_discarded() || !args.is_array()) args = Json::array();
    Reply rep = nullptr;
    if (id > 0) rep = [this, alive, id](const Json& v) { if (!*alive || !web_) return; web_->PostWebMessageAsJson(W("{\"t\":\"r\",\"id\":" + std::to_string(id) + ",\"v\":" + (v.is_null() ? std::string("null") : v.dump()) + "}").c_str()); };
    ch_.dispatch(this, chn, args, rep);
    return S_OK; }).Get(), &t);
  web_->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([this, alive](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
    if (!*alive) return S_OK;
    BOOL ok = FALSE; a->get_IsSuccess(&ok); navOk_ = ok; loaded_ = true; if (onLoaded_) { auto f = std::move(onLoaded_); onLoaded_ = nullptr; f(); } return S_OK; }).Get(), &t);
  web_->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
    COREWEBVIEW2_PROCESS_FAILED_KIND k; a->get_ProcessFailedKind(&k); Log::d("[%s] process failed kind=%d", o_.name.c_str(), (int)k); return S_OK; }).Get(), &t);
  web_->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT { a->put_Handled(TRUE); return S_OK; }).Get(), &t);
  web_->AddScriptToExecuteOnDocumentCreated(W(kShimJs).c_str(), nullptr);
  ComPtr<ICoreWebView2_3> w3; if (SUCCEEDED(web_.As(&w3))) w3->SetVirtualHostNameToFolderMapping(L"dg.local", UiDir().c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
  web_->Navigate(W("https://dg.local/" + o_.page).c_str());
  for (auto& j : pendingEval_) web_->ExecuteScript(j.c_str(), nullptr); pendingEval_.clear();
}

void PageHost::send(const std::string& chn, const Json& args) {
  if (!web_) return;
  Json m = {{"t", "e"}, {"ch", chn}, {"a", args.is_array() ? args : Json::array({args})}};
  web_->PostWebMessageAsJson(W(m.dump()).c_str());
}
void PageHost::eval(const std::wstring& js, std::function<void(const std::string&)> cb) {
  if (!web_) { if (!cb) pendingEval_.push_back(js); return; }
  web_->ExecuteScript(js.c_str(), Callback<ICoreWebView2ExecuteScriptCompletedHandler>([cb](HRESULT, LPCWSTR r) -> HRESULT { if (cb) cb(r ? U8(r) : std::string()); return S_OK; }).Get());
}
void PageHost::capturePng(const std::wstring& path, std::function<void(bool)> done) {
  if (!web_) { done(false); return; }
  ComPtr<IStream> s; SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &s);
  web_->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, s.Get(), Callback<ICoreWebView2CapturePreviewCompletedHandler>([s, done](HRESULT hr) -> HRESULT { done(SUCCEEDED(hr)); return S_OK; }).Get());
}
static BOOL CALLBACK FindRender(HWND h, LPARAM lp) {
  wchar_t c[64]; GetClassNameW(h, c, 64);
  if (!wcscmp(c, L"Chrome_RenderWidgetHostHWND")) { *(HWND*)lp = h; return FALSE; }
  EnumChildWindows(h, FindRender, lp); return *(HWND*)lp ? FALSE : TRUE;
}
HWND PageHost::renderChild() const { HWND r = nullptr; if (hwnd_) EnumChildWindows(hwnd_, FindRender, (LPARAM)&r); return r; }

LRESULT CALLBACK PageHost::Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
  auto* self = (PageHost*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (self) {
    // WebView2 keeps its own helper window on screen (and clickable) while "visible", even when this host is hidden: follow the host
    if (m == WM_WINDOWPOSCHANGED && self->ctl_) self->ctl_->put_IsVisible(IsWindowVisible(h) && !IsIconic(h) ? TRUE : FALSE);
    LRESULT r = 0; if (self->hook_ && self->hook_(*self, m, wp, lp, r)) return r;
    switch (m) {
      case WM_SIZE: self->resize(); break;
      case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
      case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if (self->cc_) {
          POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; UINT32 data = 0;
          if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) { ScreenToClient(h, &pt); data = (UINT32)(short)HIWORD(wp); }
          else if (m == WM_XBUTTONDOWN || m == WM_XBUTTONUP) data = HIWORD(wp);
          if (m == WM_MOUSEMOVE && !self->tracking_) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); self->tracking_ = true; }
          if (m == WM_LBUTTONDOWN) SetFocus(h);
          self->cc_->SendMouseInput((COREWEBVIEW2_MOUSE_EVENT_KIND)m, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)(wp & 0xFFFF), data, pt);
          return 0;
        }
        break;
      case WM_MOUSELEAVE:
        self->tracking_ = false;
        if (self->cc_) { self->cc_->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE, COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, POINT{0, 0}); return 0; }
        break;
      case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && self->cc_) { HCURSOR c = nullptr; if (SUCCEEDED(self->cc_->get_Cursor(&c)) && c) { SetCursor(c); return TRUE; } }
        break;
      case WM_SETFOCUS: self->focusPage(); return 0;
      case WM_ERASEBKGND:
        if (self->o_.transparentPage && !self->comp_) { RECT rc; GetClientRect(h, &rc); FillRect((HDC)wp, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH)); }
        return 1;
      case WM_DPICHANGED: { auto* rc = (RECT*)lp; SetWindowPos(h, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}
}
namespace dgn {
static std::map<UINT_PTR, std::pair<bool, std::function<void()>>> g_timers;
static void CALLBACK TimerProc(HWND, UINT, UINT_PTR id, DWORD) {
  auto it = g_timers.find(id); if (it == g_timers.end()) return;
  auto fn = it->second.second; if (!it->second.first) { KillTimer(nullptr, id); g_timers.erase(it); }
  fn();
}
static int AddTimer(int ms, bool rep, std::function<void()> fn) { UINT_PTR id = SetTimer(nullptr, 0, (UINT)std::max(1, ms), TimerProc); g_timers[id] = {rep, std::move(fn)}; return (int)id; }
int After(int ms, std::function<void()> fn) { return AddTimer(ms, false, std::move(fn)); }
int Every(int ms, std::function<void()> fn) { return AddTimer(ms, true, std::move(fn)); }
void Cancel(int id) { if (id) { KillTimer(nullptr, (UINT_PTR)id); g_timers.erase((UINT_PTR)id); } }
}

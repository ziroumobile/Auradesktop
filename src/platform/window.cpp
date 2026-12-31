// Window: one HWND hosting one WebView2. Overlays are layered, transparent, composition (visual) hosted controls whose mouse
// input is forwarded by hand; "normal" windows use the windowed controller, where keyboard and IME work natively.
#include <wrl.h>
#include <shlwapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include "window_impl.h"
using Microsoft::WRL::Callback;

namespace dgn {
static ComPtr<ICoreWebView2Environment> g_env;
static std::function<void(Window&, int)> g_onFail;
static const wchar_t* kOverlayClass = L"DGNativeOverlay";
static const wchar_t* kNormalClass = L"DGNativeWindow";


// ---------------------------------------------------------------- environment
void CreateEnvironment(const std::wstring& userData, std::function<void(bool)> done) {
  auto opt = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
  opt->put_AdditionalBrowserArguments(L"--disable-features=CalculateNativeWinOcclusion --process-per-site");
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, userData.c_str(), opt.Get(), Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
    [done](HRESULT hr, ICoreWebView2Environment* e) -> HRESULT { if (SUCCEEDED(hr) && e) g_env = e; else Log::d("webview2 environment failed 0x%08x", (unsigned)hr); done(SUCCEEDED(hr) && e); return S_OK; }).Get());
  if (FAILED(hr)) { Log::d("CreateCoreWebView2EnvironmentWithOptions 0x%08x", (unsigned)hr); done(false); }
}
bool EnvReady() { return g_env != nullptr; }
void ShutdownEnvironment() { g_env.Reset(); }
void SetWindowProcessFailedHandler(std::function<void(Window&, int)> f) { g_onFail = std::move(f); }
void* EnvPtr() { return g_env.Get(); }

// ---------------------------------------------------------------- helpers
static Window::Impl* I(Window* w) { return w->p.get(); }
void WindowPost(Window& w, const std::string& json) { auto* i = w.p.get(); if (i->web && !i->destroyed) i->web->PostWebMessageAsJson(W(json).c_str()); }
std::weak_ptr<void> WindowLife(Window& w) { return w.p->life; }

static void ApplyScale(Window::Impl& i) {
  ComPtr<ICoreWebView2Controller3> c3; if (i.ctl && SUCCEEDED(i.ctl.As(&c3))) { c3->put_ShouldDetectMonitorScaleChanges(i.o.normal ? TRUE : FALSE); if (!i.o.normal) c3->put_RasterizationScale(i.scale); }
}
static void ApplyBounds(Window::Impl& i) {
  if (!i.ctl) return;
  RECT b{0, 0, i.px.w, i.px.h};
  if (i.o.normal) GetClientRect(i.hwnd, &b);
  i.ctl->put_Bounds(b);
  if (i.root) { winrt::Windows::Foundation::Numerics::float2 sz{(float)i.px.w, (float)i.px.h}; i.root.Size(sz); i.webHost.Size(sz); }
}
static void PlaceHwnd(Window::Impl& i, bool zOrder) {
  if (zOrder && i.level == WinLevel::Bottom && !i.o.normal && S().plat) {
    SetWindowPos(i.hwnd, nullptr, i.px.x + S().shift.x, i.px.y + S().shift.y, i.px.w, i.px.h, SWP_NOACTIVATE | SWP_NOZORDER);
    S().plat->sendToBottom(i.hwnd);
    return;
  }
  HWND after = i.level == WinLevel::Topmost ? HWND_TOPMOST : (i.level == WinLevel::Bottom ? HWND_BOTTOM : HWND_NOTOPMOST);
  UINT f = SWP_NOACTIVATE | (zOrder ? 0 : SWP_NOZORDER);
  if (i.o.normal && !i.o.topmost && i.level == WinLevel::Topmost) after = HWND_NOTOPMOST;
  SetWindowPos(i.hwnd, after, i.px.x + S().shift.x, i.px.y + S().shift.y, i.px.w, i.px.h, f);
}

static void MakeWvHostTransparent(const std::string& page) {
  if (page.empty() || page == "settings.html") return;
  std::wstring want = L"dg.local/" + W(page);
  EnumWindows([](HWND h, LPARAM lp) -> BOOL {
    const auto* w = reinterpret_cast<const std::wstring*>(lp);
    wchar_t cls[32]{};
    if (!GetClassNameW(h, cls, 32) || wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;
    wchar_t tb[128]{};
    if (!GetWindowTextW(h, tb, 128) || wcsncmp(tb, w->c_str(), w->size()) != 0) return TRUE;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_TRANSPARENT) == 0) {
      SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
      SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
      Log::d("[wv] made %ls click-through (hwnd=%p)", tb, (void*)h);
    }
    return TRUE;
  }, reinterpret_cast<LPARAM>(&want));
}
static void WireWebView(Window::Impl& i) {
  ComPtr<ICoreWebView2Settings> st; i.web->get_Settings(&st);
  st->put_AreDefaultContextMenusEnabled(FALSE); st->put_IsStatusBarEnabled(FALSE); st->put_IsZoomControlEnabled(FALSE);
  st->put_AreDevToolsEnabled(GetEnvironmentVariableW(L"DGN_DEVTOOLS", nullptr, 0) ? TRUE : FALSE);
  ComPtr<ICoreWebView2Settings3> s3; if (SUCCEEDED(st.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
  ComPtr<ICoreWebView2Settings6> s6; if (SUCCEEDED(st.As(&s6))) s6->put_IsSwipeNavigationEnabled(FALSE);
  st->put_IsBuiltInErrorPageEnabled(FALSE);
  std::weak_ptr<int> life = i.life; Window::Impl* ip = &i; EventRegistrationToken t;
  i.web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([ip, life](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
    if (life.expired()) return S_OK; LPWSTR s = nullptr;
    if (SUCCEEDED(a->TryGetWebMessageAsString(&s)) && s) {
      ip->msgCount++; std::string m = U8(s); CoTaskMemFree(s);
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
        WindowPost(*ip->self, std::string("{\"t\":\"drop\",\"paths\":") + paths.dump() + "}");
        return S_OK;
      }
      BridgeReceive(*ip->self, m);
    }
    return S_OK; }).Get(), &t);
  i.web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
    LPWSTR u = nullptr; a->get_Uri(&u); std::wstring s = u ? u : L""; CoTaskMemFree(u);
    if (s.rfind(L"https://dg.local/", 0) != 0 && s != L"about:blank") a->put_Cancel(TRUE);   // pages never navigate away from the ui folder
    return S_OK; }).Get(), &t);
  i.web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT { a->put_Handled(TRUE); return S_OK; }).Get(), &t);
  i.web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([ip, life](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
    if (life.expired()) return S_OK; BOOL ok = FALSE; a->get_IsSuccess(&ok); ip->navOk = ok; bool first = !ip->ready; ip->ready = true;
    if (!ip->o.normal) MakeWvHostTransparent(ip->page);
    if (!first) return S_OK;
    Log::d("[boot] page ready hwnd=%p", (void*)ip->hwnd);
    if (ip->onReady) { auto f = ip->onReady; f(); } return S_OK; }).Get(), &t);
  i.web->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([ip, life](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
    if (life.expired()) return S_OK; COREWEBVIEW2_PROCESS_FAILED_KIND k; a->get_ProcessFailedKind(&k);
    Log::d("[%s] webview process failed kind=%d", ip->kind.c_str(), (int)k); if (g_onFail) g_onFail(*ip->self, (int)k); return S_OK; }).Get(), &t);
  i.web->AddScriptToExecuteOnDocumentCreated(W(ShimJs()).c_str(), nullptr);
  ComPtr<ICoreWebView2_3> w3; if (SUCCEEDED(i.web.As(&w3))) w3->SetVirtualHostNameToFolderMapping(L"dg.local", S().uiDir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
  ComPtr<ICoreWebView2Controller2> c2; if (SUCCEEDED(i.ctl.As(&c2))) c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{0, 0, 0, 0});
  ApplyScale(i); ApplyBounds(i); i.ctl->put_IsVisible(TRUE);
  i.web->Navigate(W("https://dg.local/" + i.page).c_str());
}

static void CreateController(Window::Impl& i) {
  if (!g_env) { Log::d("[%s] no webview2 environment", i.kind.c_str()); return; }
  std::weak_ptr<int> life = i.life; Window::Impl* ip = &i;
  if (i.o.normal) {
    g_env->CreateCoreWebView2Controller(i.hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([ip, life](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
      if (life.expired()) return S_OK; if (FAILED(hr) || !c) { Log::d("[%s] controller failed 0x%08x", ip->kind.c_str(), (unsigned)hr); return S_OK; }
      ip->ctl = c; c->get_CoreWebView2(&ip->web); WireWebView(*ip); return S_OK; }).Get());
    return;
  }
  ComPtr<ICoreWebView2Environment3> e3; g_env.As(&e3);
  e3->CreateCoreWebView2CompositionController(i.hwnd, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>([ip, life](HRESULT hr, ICoreWebView2CompositionController* c) -> HRESULT {
    if (life.expired()) return S_OK; if (FAILED(hr) || !c) { Log::d("[%s] composition controller failed 0x%08x", ip->kind.c_str(), (unsigned)hr); return S_OK; }
    ip->cc = c; ip->cc.As(&ip->ctl); ip->ctl->get_CoreWebView2(&ip->web);
    ip->cc->put_RootVisualTarget(winrt::get_unknown(ip->webHost)); WireWebView(*ip); return S_OK; }).Get());
}

// ---------------------------------------------------------------- window procedures
static void ApplyWidgetRgn(HWND h, const std::vector<Rect>& hit, double scale) {
  if (!h || !IsWindow(h)) return;
  if (hit.empty()) {
    HRGN empty = CreateRectRgn(0, 0, 0, 0);
    if (!SetWindowRgn(h, empty, TRUE)) DeleteObject(empty);
    return;
  }
  double s = scale > 0 ? scale : 1.0;
  int rad = std::max(0, (int)std::lround(44 * s));
  int pad = std::max(1, (int)std::lround(2 * s));
  HRGN total = CreateRectRgn(0, 0, 0, 0);
  for (const auto& rc : hit) {
    int l = (int)std::lround(rc.x * s) - pad;
    int t = (int)std::lround(rc.y * s) - pad;
    int r = (int)std::lround((rc.x + rc.w) * s) + pad;
    int b = (int)std::lround((rc.y + rc.h) * s) + pad;
    if (r <= l || b <= t) continue;
    HRGN part = CreateRoundRectRgn(l, t, r, b, rad, rad);
    if (part) {
      CombineRgn(total, total, part, RGN_OR);
      DeleteObject(part);
    }
  }
  if (!SetWindowRgn(h, total, TRUE)) DeleteObject(total);
}

static Window* Of(HWND h) { return reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA)); }
static LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Window* w = Of(h);
  if (w && w->p) {
    Window::Impl& i = *w->p;
    switch (m) {
      case WM_MOUSEACTIVATE: return i.o.focusable ? MA_ACTIVATE : MA_NOACTIVATE;
      case WM_NCHITTEST:
        if (i.kind == "widgets") {
          POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
          double s = i.scale > 0 ? i.scale : 1.0;
          double x = (pt.x - i.px.x) / s, y = (pt.y - i.px.y) / s;
          for (auto& r : i.hit) if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) return HTCLIENT;
          return HTTRANSPARENT;
        }
        break;
      case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
      case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        if (!i.cc) return 0;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; UINT32 data = 0;
        if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) { ScreenToClient(h, &pt); data = (UINT32)(short)HIWORD(wp); }
        else if (m == WM_XBUTTONDOWN || m == WM_XBUTTONUP) data = HIWORD(wp);
        if (m == WM_MOUSEMOVE && !i.tracking) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); i.tracking = true; }
        if (m == WM_LBUTTONDOWN && i.kind == "widgets") {
          Log::d("[widgets] WM_LBUTTONDOWN (%d,%d) ign=%d hits=%zu", pt.x, pt.y, i.ign ? 1 : 0, i.hit.size());
          SetWindowRgn(h, nullptr, TRUE);  // allow smooth card drag across full desktop
          SetCapture(h);
        }
        if (m == WM_LBUTTONUP && i.kind == "widgets" && GetCapture() == h) {
          ReleaseCapture();
          ApplyWidgetRgn(h, i.hit, i.scale);
        }
        // only when the keyboard is elsewhere: taking it back from the web content on every click breaks the input method
        if (m == WM_LBUTTONDOWN && i.o.focusable) { HWND f = GetFocus(); if (!f || (f != h && !IsChild(h, f))) SetFocus(h); }
        i.cc->SendMouseInput((COREWEBVIEW2_MOUSE_EVENT_KIND)m, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)(wp & 0xFFFF), data, pt);
        return 0;
      }
      case WM_CAPTURECHANGED:
        if (i.kind == "widgets" && (HWND)lp != h) ApplyWidgetRgn(h, i.hit, i.scale);
        return 0;
      case WM_DROPFILES: {
        HDROP drop = (HDROP)wp; POINT pt{}; DragQueryPoint(drop, &pt);
        const double s = i.scale > 0 ? i.scale : 1.0;
        Json paths = Json::array(); const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT k = 0; k < n && k < 32; k++) { wchar_t p[1024]; if (DragQueryFileW(drop, k, p, 1024)) paths.push_back(U8(p)); }
        DragFinish(drop);
        w->send("wd:drop", Json{{"paths", paths}, {"x", pt.x / s}, {"y", pt.y / s}});
        return 0;
      }
      case WM_MOUSELEAVE: i.tracking = false; if (i.cc) i.cc->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE, COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, POINT{0, 0}); return 0;
      case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT && i.cc) { HCURSOR c = nullptr; if (SUCCEEDED(i.cc->get_Cursor(&c)) && c) { SetCursor(c); return TRUE; } } break;
      case WM_SETFOCUS: if (i.ctl) i.ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); if (i.onFocus) i.onFocus(true); return 0;
      case WM_KILLFOCUS: if (i.onFocus) i.onFocus(false); return 0;
      case WM_WINDOWPOSCHANGED:
        if (i.ctl && !i.o.normal) { i.ctl->NotifyParentWindowPositionChanged(); MakeWvHostTransparent(i.page); }
        break;
      case WM_DPICHANGED: return 0;                       // the window manager owns bounds and scale
      case WM_ERASEBKGND: return 1;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}
static LRESULT CALLBACK NormalProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Window* w = Of(h);
  if (w && w->p) {
    Window::Impl& i = *w->p;
    switch (m) {
      case WM_SIZE: if (i.ctl) { RECT b; GetClientRect(h, &b); i.ctl->put_Bounds(b); } return 0;
      case WM_GETMINMAXINFO: if (i.o.minW || i.o.minH) { auto* mm = reinterpret_cast<MINMAXINFO*>(lp); UINT dpi = GetDpiForWindow(h); mm->ptMinTrackSize = POINT{MulDiv(i.o.minW, dpi, 96), MulDiv(i.o.minH, dpi, 96)}; return 0; } break;
      case WM_DPICHANGED: { auto* r = reinterpret_cast<RECT*>(lp); SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); i.scale = HIWORD(wp) / 96.0; return 0; }
      case WM_SETFOCUS: if (i.ctl) i.ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); if (i.onFocus) i.onFocus(true); return 0;
      case WM_ACTIVATE: if (i.onFocus && LOWORD(wp) == WA_INACTIVE) i.onFocus(false); break;
      case WM_CLOSE: if (i.onClosed) i.onClosed(); else { ShowWindow(h, SW_HIDE); i.visible = false; if (i.onHidden) i.onHidden(); } return 0;
      case WM_ERASEBKGND: return 1;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}
void RegisterWindowClasses() {
  static bool done = false; if (done) return; done = true;
  WNDCLASSEXW wc{sizeof wc}; wc.hInstance = GetModuleHandleW(nullptr); wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpfnWndProc = OverlayProc; wc.lpszClassName = kOverlayClass; RegisterClassExW(&wc);
  wc.lpfnWndProc = NormalProc; wc.lpszClassName = kNormalClass; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hIconSm = wc.hIcon; wc.style = CS_DBLCLKS; RegisterClassExW(&wc);
}

// ---------------------------------------------------------------- creation
Window* NewWindow(const std::string& kind, int64_t displayId, Rect px, const std::string& page, const WindowOpts& o, double scale) {
  RegisterWindowClasses(); CompInit();
  auto impl = std::make_unique<Window::Impl>();
  Window::Impl& i = *impl; i.kind = kind; i.page = page; i.displayId = displayId; i.px = px; i.scale = scale; i.o = o; i.ign = o.clickThrough && !o.normal;
  i.level = o.normal ? (o.topmost ? WinLevel::Topmost : WinLevel::Normal) : (o.topmost ? WinLevel::Topmost : WinLevel::Normal);
  std::wstring title = o.title.empty() ? W("Auradesktop " + kind) : o.title;
  if (o.normal) {
    DWORD ex = o.taskbarEntry ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW;
    i.hwnd = CreateWindowExW(ex, kNormalClass, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, px.x + S().shift.x, px.y + S().shift.y, px.w, px.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  } else {
    DWORD ex = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | (o.taskbarEntry ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW) | (o.focusable ? 0 : WS_EX_NOACTIVATE) | (o.topmost ? WS_EX_TOPMOST : 0) | (i.ign ? WS_EX_TRANSPARENT : 0);
    i.hwnd = CreateWindowExW(ex, kOverlayClass, title.c_str(), WS_POPUP, px.x + S().shift.x, px.y + S().shift.y, px.w, px.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    // our overlays cover whole monitors: without this Windows reports "a full screen app is running" and programs
    // (Discord and others) hold back their notifications and taskbar flashing
    SetPropW(i.hwnd, L"NonRudeHWND", (HANDLE)TRUE);
    if (i.hwnd) {
      SetLayeredWindowAttributes(i.hwnd, 0, 255, LWA_ALPHA);
      int one = 1; DwmSetWindowAttribute(i.hwnd, 33, &one, 4); DwmSetWindowAttribute(i.hwnd, 20, &one, 4);
      i.target = MakeTarget(i.hwnd); i.root = g_comp.CreateContainerVisual(); i.webHost = g_comp.CreateContainerVisual();
      winrt::Windows::Foundation::Numerics::float2 sz{(float)px.w, (float)px.h}; i.root.Size(sz); i.webHost.Size(sz); i.root.Children().InsertAtTop(i.webHost); i.target.Root(i.root);
    }
  }
  if (!i.hwnd) { Log::d("CreateWindowEx failed for %s: %lu", kind.c_str(), GetLastError()); return nullptr; }
  Window* w = new Window(std::move(impl)); w->p->self = w; SetWindowLongPtrW(w->p->hwnd, GWLP_USERDATA, (LONG_PTR)w);
  PlaceHwnd(*w->p, true);
  CreateController(*w->p);
  return w;
}
void DestroyWindowObj(Window* w) { delete w; }

Window::Window(std::unique_ptr<Impl> i) : p(std::move(i)) {}
Window::~Window() {
  if (!p) return;
  p->destroyed = true; p->life.reset();
  if (p->ctl) p->ctl->Close();
  try { if (p->target) { p->target.Root(nullptr); p->target.Close(); } } catch (...) {}
  if (p->hwnd) { SetWindowLongPtrW(p->hwnd, GWLP_USERDATA, 0); DestroyWindow(p->hwnd); }
}

// ---------------------------------------------------------------- Window API
const std::string& Window::kind() const { return p->kind; }
int64_t Window::displayId() const { return p->displayId; }
void Window::setDisplayId(int64_t id) { p->displayId = id; }
HWND Window::hwnd() const { return p->hwnd; }
Rect Window::boundsPx() const { return p->px; }
double Window::scale() const { return p->scale; }
void Window::setBoundsPx(Rect r) {
  for (auto& d : S().wm->displays()) if (d.id == p->displayId && d.scale != p->scale) { p->scale = d.scale; ApplyScale(*p); break; }   // moved to another display: its scale
  bool sizeChanged = r.w != p->px.w || r.h != p->px.h; p->px = r;
  PlaceHwnd(*p, false);
  if (sizeChanged) ApplyBounds(*p);
}
void Window::show(bool noActivate) {
  if (p->ctl) p->ctl->put_IsVisible(TRUE);
  PlaceHwnd(*p, true);
  ShowWindow(p->hwnd, noActivate ? SW_SHOWNOACTIVATE : SW_SHOW); p->visible = true;
  if (p->level == WinLevel::Topmost) SetWindowPos(p->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
void Window::hide() { ShowWindow(p->hwnd, SW_HIDE); p->visible = false; if (p->ctl && !p->o.normal) p->ctl->put_IsVisible(FALSE); if (p->onHidden) p->onHidden(); }
bool Window::visible() const { return p->visible; }
bool Window::ready() const { return p->ready; }
bool Window::alive() const { return p && !p->destroyed && p->hwnd && IsWindow(p->hwnd); }
void Window::setLevel(WinLevel l) { p->level = l; PlaceHwnd(*p, true); }
void Window::setTitle(const std::wstring& t) { SetWindowTextW(p->hwnd, t.c_str()); }
void Window::focus() { SetForegroundWindow(p->hwnd); SetFocus(p->hwnd); if (p->ctl) p->ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }
void Window::close() { if (S().wm) S().wm->destroy(this); }
void Window::setIgnoreMouse(bool ign) {
  if (p->o.normal || p->ign == ign) return; p->ign = ign;
  LONG_PTR ex = GetWindowLongPtrW(p->hwnd, GWL_EXSTYLE); ex = ign ? (ex | WS_EX_TRANSPARENT) : (ex & ~(LONG_PTR)WS_EX_TRANSPARENT);
  SetWindowLongPtrW(p->hwnd, GWL_EXSTYLE, ex);
  if (p->kind == "widgets") {
    SetWindowPos(p->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    Log::d("[widgets] ign=%d hits=%zu", ign ? 1 : 0, p->hit.size());
  }
}
bool Window::ignoreMouse() const { return p->ign; }
void Window::setHitRects(const std::vector<Rect>& r) {
  p->hit = r;
  if (p->kind == "widgets" && p->hwnd && GetCapture() != p->hwnd) {
    ApplyWidgetRgn(p->hwnd, p->hit, p->scale);
  }
}
const std::vector<Rect>& Window::hitRects() const { return p->hit; }
void Window::send(const std::string& ch, const Json& payload) { sendArgs(ch, {payload}); }
void Window::sendArgs(const std::string& ch, const std::vector<Json>& a) { if (p->web && !p->destroyed) p->web->PostWebMessageAsJson(W(MakeEvent(ch, a)).c_str()); }
void Window::eval(const std::wstring& js) { if (p->web) p->web->ExecuteScript(js.c_str(), nullptr); }
void Window::setOnReady(std::function<void()> f) { p->onReady = std::move(f); if (p->ready && p->onReady) p->onReady(); }
void Window::setOnFocus(std::function<void(bool)> f) { p->onFocus = std::move(f); }
void Window::setOnClosed(std::function<void()> f) { p->onClosed = std::move(f); }
void Window::setOnHidden(std::function<void()> f) { p->onHidden = std::move(f); }
void Window::setUserData(void* u) { p->user = u; }
void* Window::userData() const { return p->user; }
void Window::capturePng(const std::wstring& path, std::function<void(bool)> done) {
  if (!p->web) { done(false); return; }
  ComPtr<IStream> s; SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &s);
  p->web->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, s.Get(), Callback<ICoreWebView2CapturePreviewCompletedHandler>([s, done](HRESULT hr) -> HRESULT { done(SUCCEEDED(hr)); return S_OK; }).Get());
}
}  // namespace dgn


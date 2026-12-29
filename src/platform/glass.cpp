// Native live blur: a HostBackdropBrush sprite clipped by a rounded-rectangle geometry, in its own tiny window directly
// under the overlay that owns it (the glasshost layout of the Electron app, but in-process: no helper exe).
#include "comp.h"
using namespace winrt::Windows::UI::Composition;
using namespace winrt::Windows::Foundation::Numerics;

namespace dgn {
Compositor g_comp{nullptr};
static winrt::Windows::System::DispatcherQueueController g_dq{nullptr};
void CompInit() {
  if (g_comp) return;
  winrt::init_apartment(winrt::apartment_type::single_threaded);
  DispatcherQueueOptions o{sizeof(o), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
  winrt::check_hresult(CreateDispatcherQueueController(o, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(g_dq))));
  g_comp = Compositor();
}
winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget MakeTarget(HWND h) {
  auto interop = g_comp.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
  winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget t{nullptr};
  winrt::check_hresult(interop->CreateDesktopWindowTarget(h, true, reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(t))));
  return t;
}

namespace {
const wchar_t* kBackerClass = L"DGNativeBacker";
LRESULT CALLBACK BackerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_NCHITTEST) return HTTRANSPARENT;
  if (m == WM_ERASEBKGND) return 1;
  return DefWindowProcW(h, m, w, l);
}
struct Backer {
  std::string kind; HWND hwnd{}; bool shown = false;
  Rect lastPx{}; double lastRadius = -1; bool hasGeo = false;
  winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
  ContainerVisual root{nullptr}; SpriteVisual back{nullptr}; CompositionRoundedRectangleGeometry geo{nullptr};
  Backer(const std::string& k) : kind(k) {
    static bool reg = false;
    if (!reg) { WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = BackerProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kBackerClass; RegisterClassExW(&wc); reg = true; }
    hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOPMOST, kBackerClass, L"", WS_POPUP, 0, 0, 100, 60, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    int one = 1;
    DwmSetWindowAttribute(hwnd, 17 /*USE_HOSTBACKDROPBRUSH*/, &one, 4);
    DwmSetWindowAttribute(hwnd, 33 /*CORNER_PREFERENCE: do not round*/, &one, 4);
    DwmSetWindowAttribute(hwnd, 20 /*IMMERSIVE_DARK_MODE*/, &one, 4);
    DwmSetWindowAttribute(hwnd, 12 /*EXCLUDED_FROM_PEEK*/, &one, 4);
    DwmSetWindowAttribute(hwnd, 11 /*DISALLOW_PEEK*/, &one, 4);
    target = MakeTarget(hwnd);
    root = g_comp.CreateContainerVisual(); back = g_comp.CreateSpriteVisual(); back.Brush(g_comp.CreateHostBackdropBrush());
    geo = g_comp.CreateRoundedRectangleGeometry(); root.Clip(g_comp.CreateGeometricClip(geo)); root.Children().InsertAtTop(back); target.Root(root);
  }
  ~Backer() { try { target.Root(nullptr); target.Close(); } catch (...) {} DestroyWindow(hwnd); }
};
}  // namespace

struct Glass::Impl { std::map<int, std::unique_ptr<Backer>> m; int next = 1; };
Glass::Glass() : p(new Impl) {}
Glass::~Glass() = default;

int Glass::create(const std::string& kind) { CompInit(); int id = p->next++; p->m[id] = std::make_unique<Backer>(kind); return id; }
void Glass::place(int id, Rect px, double radius, HWND under) {
  auto it = p->m.find(id); if (it == p->m.end()) return; Backer& b = *it->second;
  auto& sh = S().shift;
  int sx = px.x + sh.x, sy = px.y + sh.y;
  bool sizeChanged = !b.hasGeo || b.lastPx.w != px.w || b.lastPx.h != px.h || std::abs(b.lastRadius - radius) > 0.25;
  bool posChanged = !b.hasGeo || b.lastPx.x != sx || b.lastPx.y != sy || b.lastPx.w != px.w || b.lastPx.h != px.h;
  if (sizeChanged) {
    float w = (float)std::max(1, px.w), h = (float)std::max(1, px.h); float2 sz{w, h};
    b.root.Size(sz); b.back.Size(sz); b.geo.Size(sz);
    float r = (float)std::min(radius, (double)std::min(w, h) / 2.0); b.geo.CornerRadius({r, r});
    b.lastRadius = radius;
  }
  b.lastPx = {sx, sy, px.w, px.h};
  b.hasGeo = true;
  bool wantTop = !under || ((GetWindowLongPtrW(under, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
  bool isTop = (GetWindowLongPtrW(b.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  bool zOk = false;
  if (under && isTop == wantTop) {
    // Check if b.hwnd is already directly below `under` (skipping other DGNativeBacker siblings)
    for (HWND cur = GetWindow(b.hwnd, GW_HWNDPREV); cur; cur = GetWindow(cur, GW_HWNDPREV)) {
      if (cur == under) { zOk = true; break; }
      wchar_t cls[32]{};
      if (GetClassNameW(cur, cls, 32) && wcscmp(cls, kBackerClass) == 0) continue;
      break;
    }
  }
  if (!posChanged && isTop == wantTop && zOk) return;
  if (isTop && !wantTop) SetWindowPos(b.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  UINT flags = SWP_NOACTIVATE | (posChanged ? 0 : (SWP_NOMOVE | SWP_NOSIZE)) | (zOk ? SWP_NOZORDER : 0);
  SetWindowPos(b.hwnd, zOk ? nullptr : (under ? under : HWND_TOPMOST), sx, sy, px.w, px.h, flags);
}
void Glass::show(int id, bool on) {
  auto it = p->m.find(id);
  if (it == p->m.end()) return;
  Backer& b = *it->second;
  const bool wasShown = b.shown;
  b.shown = on;
  if (on) {
    if (!wasShown) {
      int one = 1;
      DwmSetWindowAttribute(b.hwnd, 17 /*USE_HOSTBACKDROPBRUSH*/, &one, 4);
      try {
        b.back.Brush(g_comp.CreateHostBackdropBrush());
        b.root.IsVisible(true);
        b.back.IsVisible(true);
      } catch (...) {}
    }
    ShowWindow(b.hwnd, SW_SHOWNOACTIVATE);
  } else {
    try { b.root.IsVisible(false); } catch (...) {}
    ShowWindow(b.hwnd, SW_HIDE);
  }
}
void Glass::destroy(int id) { p->m.erase(id); }
void Glass::below(int id, HWND under) {
  auto it = p->m.find(id); if (it == p->m.end() || !under) return;
  bool wantTop = (GetWindowLongPtrW(under, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  bool isTop = (GetWindowLongPtrW(it->second->hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  if (isTop && !wantTop) SetWindowPos(it->second->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  SetWindowPos(it->second->hwnd, under, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
void Glass::setCapture(int id, bool ex) { auto it = p->m.find(id); if (it != p->m.end()) SetWindowDisplayAffinity(it->second->hwnd, ex ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE); }
HWND Glass::hwnd(int id) const { auto it = p->m.find(id); return it == p->m.end() ? nullptr : it->second->hwnd; }
}  // namespace dgn

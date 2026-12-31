#include <dwmapi.h>
#include "liquid.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
using Microsoft::WRL::ComPtr;

namespace dgn {
namespace {
constexpr int kMax = 48;
const char* kShader = R"(
cbuffer C : register(b0) { float4 pane[48]; float4 rad[48]; float4 opt[48]; float4 win; float4 src; float4 info; float4 veil; };
Texture2D tex : register(t0); SamplerState smp : register(s0);
float4 vs(uint id : SV_VertexID) : SV_Position { float2 v = float2((id << 1) & 2, id & 2); return float4(v * float2(2, -2) + float2(-1, 1), 0, 1); }
float box(float2 p, float2 size, float r) { float2 h = size * .5, d = abs(p - h) - h + r; return length(max(d, 0)) + min(max(d.x, d.y), 0) - r; }
// css px inside the window -> the captured screen (win.xy: window origin on the output in px, info.x: scale)
float3 bg(float2 q, float blur) {
  float2 uv = (win.xy + q * info.x) / src.xy;
  if (blur <= 0) return tex.SampleLevel(smp, uv, 0).rgb;
  float2 d = blur * info.x / src.xy;   // a soft look from the small mips: five taps
  return (tex.SampleLevel(smp, uv, 2).rgb * 2 + tex.SampleLevel(smp, uv + d, 2).rgb + tex.SampleLevel(smp, uv - d, 2).rgb
        + tex.SampleLevel(smp, uv + float2(d.x, -d.y), 2).rgb + tex.SampleLevel(smp, uv - float2(d.x, -d.y), 2).rgb) / 6;
}
float4 look(float2 q) {
  for (int i = 0; i < (int)info.y; i++) {
    float2 p = q - pane[i].xy, size = pane[i].zw;
    float r = rad[i].x, turn = rad[i].y, B = rad[i].z, A = rad[i].w;
    float d = box(p, size, r); if (d > 0) continue;
    float2 e = float2(.5, 0);
    float2 nr = normalize(float2(box(p + e.xy, size, turn) - box(p - e.xy, size, turn), box(p + e.yx, size, turn) - box(p - e.yx, size, turn)) + 1e-6);
    float depth = -d, t = saturate(depth / B);
    float2 sp = q - nr * A * pow(1 - t, 4);
    float blur = opt[i].y;
    float3 c = bg(sp, blur);
    float light = info.z;
    if (light < .5) { float b = .8; c = (c * 2 + bg(sp + float2(b, b), blur) + bg(sp - float2(b, b), blur) + bg(sp + float2(b, -b), blur) + bg(sp - float2(b, -b), blur)) / 6; }
    c = saturate(lerp(dot(c, float3(.2126, .7152, .0722)).xxx, c, light > .5 ? 1.75 : 1.45));
    c = light > .5 ? c * .62 + .37 : c * .76 + .09;
    c = lerp(c, veil.rgb, opt[i].x);
    if (r > 0) {   // a square pane runs off the screen (the menu bar): no lit edge on it
      float side = abs(dot(nr, normalize(float2(-.35, -.94)))), px = depth * 1.5;
      c += (1 - smoothstep(.6, 2.4, px)) * (.08 + .34 * side * side);
      if (px < 1.2) c *= .72 + .28 * side;
      c += .07 * pow(1 - t, 3) * side;
      c *= 1 - .12 * (1 - smoothstep(.5, 2., px)) * (1 - side);
    }
    return float4(saturate(c), 1);
  }
  return 0;
}
float4 ps(float4 at : SV_Position) : SV_Target {
  float2 p = at.xy / info.x, q = .25 / info.x;
  return (look(p - q) + look(p + q) + look(p + float2(q.x, -q.y)) + look(p + float2(-q.x, q.y))) * .25;
}
)";
struct Constants { float pane[kMax][4], rad[kMax][4], opt[kMax][4], win[4], src[4], info[4], veil[4]; };

// one per display: DXGI allows a single duplication of an output in a process, so every surface on it shares this
struct Capture {
  ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
  ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11Buffer> cb; ComPtr<ID3D11SamplerState> smp;
  ComPtr<IDXGIOutputDuplication> dup; ComPtr<ID3D11Texture2D> screen; ComPtr<ID3D11ShaderResourceView> screenView;
  RECT out{}; int sw = 0, sh = 0; bool fresh = false;

  bool device(IDXGIAdapter* adapter) {
    if (FAILED(D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return false;
    ComPtr<ID3DBlob> v, p, err;
    if (FAILED(D3DCompile(kShader, strlen(kShader), nullptr, nullptr, nullptr, "vs", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &v, &err))) return false;
    if (FAILED(D3DCompile(kShader, strlen(kShader), nullptr, nullptr, nullptr, "ps", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &err))) return false;
    dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
    dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps);
    D3D11_BUFFER_DESC b{sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    dev->CreateBuffer(&b, nullptr, &cb);
    D3D11_SAMPLER_DESC s{}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR; s.MaxLOD = D3D11_FLOAT32_MAX;
    dev->CreateSamplerState(&s, &smp);
    return vs && ps && cb && smp;
  }
  bool open(HMONITOR mon) {
    ComPtr<IDXGIFactory1> f; if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return false;
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++, a.Reset()) {
      ComPtr<IDXGIOutput> o;
      for (UINT j = 0; a->EnumOutputs(j, &o) == S_OK; j++, o.Reset()) {
        DXGI_OUTPUT_DESC d{}; o->GetDesc(&d); if (d.Monitor != mon) continue;
        out = d.DesktopCoordinates;
        if (!dev && !device(a.Get())) return false;
        ComPtr<IDXGIOutput1> o1; if (FAILED(o.As(&o1))) return false;
        dup.Reset(); return SUCCEEDED(o1->DuplicateOutput(dev.Get(), &dup));
      }
    }
    return false;
  }
  // the whole picture, with mips for the soft look
  bool texture(int w, int h, DXGI_FORMAT format) {
    screen.Reset(); screenView.Reset();
    D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = 0; d.ArraySize = 1; d.Format = format; d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &screen)) || FAILED(dev->CreateShaderResourceView(screen.Get(), nullptr, &screenView))) return false;
    sw = w; sh = h; return true;
  }
  void grab(HMONITOR mon) {   // the newest desktop frame into our own texture
    fresh = false;
    if (!dup && !open(mon)) return;
    DXGI_OUTDUPL_FRAME_INFO info{}; ComPtr<IDXGIResource> res;
    const HRESULT hr = dup->AcquireNextFrame(0, &info, &res);
    if (hr == DXGI_ERROR_ACCESS_LOST) { dup.Reset(); return; }   // mode change, secure desktop: opened anew next tick
    if (FAILED(hr)) return;
    ComPtr<ID3D11Texture2D> t;
    if ((info.LastPresentTime.QuadPart || !screen) && SUCCEEDED(res.As(&t))) {
      D3D11_TEXTURE2D_DESC d{}; t->GetDesc(&d);
      if ((screen && sw == (int)d.Width && sh == (int)d.Height) || texture(d.Width, d.Height, d.Format)) {
        ctx->CopySubresourceRegion(screen.Get(), 0, 0, 0, 0, t.Get(), 0, nullptr);
        ctx->GenerateMips(screenView.Get()); fresh = true;
      }
    }
    dup->ReleaseFrame();
  }
  void release() { dup.Reset(); screen.Reset(); screenView.Reset(); }   // nothing of the screen is kept while unused
};

Constants constantsFor(const std::vector<LiquidRect>& panes, bool light, float scale, const RECT& at, float sw, float sh, float wx, float wy) {
  Constants c{};
  const int n = std::min<int>((int)panes.size(), kMax);
  const float dark[4] = {.09f, .10f, .13f, .40f}, white[4] = {1, 1, 1, .34f};
  memcpy(c.veil, light ? white : dark, sizeof c.veil);
  for (int i = 0; i < n; i++) {
    const LiquidRect& p = panes[i];
    const float r = std::min({p.r, p.w / 2, p.h / 2}), base = std::min({46.f, p.w / 2, p.h / 2});
    c.pane[i][0] = p.l - at.left / scale; c.pane[i][1] = p.t - at.top / scale; c.pane[i][2] = p.w; c.pane[i][3] = p.h;
    c.rad[i][0] = r; c.rad[i][1] = std::max(r, std::min({base * .7f, p.w / 2, p.h / 2})); c.rad[i][2] = base * .7f; c.rad[i][3] = base * .8f;
    c.opt[i][0] = p.veil < 0 ? c.veil[3] : p.veil; c.opt[i][1] = p.blur;
  }
  c.win[0] = wx; c.win[1] = wy; c.src[0] = sw; c.src[1] = sh;
  c.info[0] = scale; c.info[1] = (float)n; c.info[2] = light ? 1.f : 0.f;
  return c;
}
void draw(Capture& g, ID3D11RenderTargetView* rt, ID3D11ShaderResourceView* from, const Constants& c, int w, int h) {
  auto* ctx = g.ctx.Get();
  ctx->UpdateSubresource(g.cb.Get(), 0, nullptr, &c, 0, 0);
  D3D11_VIEWPORT vp{0, 0, (float)w, (float)h, 0, 1};
  ctx->OMSetRenderTargets(1, &rt, nullptr); ctx->RSSetViewports(1, &vp);
  ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx->VSSetShader(g.vs.Get(), nullptr, 0); ctx->PSSetShader(g.ps.Get(), nullptr, 0);
  ctx->PSSetConstantBuffers(0, 1, g.cb.GetAddressOf()); ctx->PSSetShaderResources(0, 1, &from); ctx->PSSetSamplers(0, 1, g.smp.GetAddressOf());
  ctx->Draw(3, 0);
  ID3D11ShaderResourceView* none = nullptr; ctx->PSSetShaderResources(0, 1, &none);
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_NCHITTEST) return HTTRANSPARENT;
  if (m == WM_ERASEBKGND) return 1;
  return DefWindowProcW(h, m, w, l);
}

// one per owner window: its glass window, directly underneath
struct Surface {
  HWND owner{}, hwnd{}; DWORD ownerAffinity = WDA_NONE;
  ComPtr<IDXGISwapChain1> chain; ComPtr<IDCompositionDevice> comp; ComPtr<IDCompositionTarget> target; ComPtr<IDCompositionVisual> visual;
  ID3D11Device* madeBy = nullptr;
  std::vector<LiquidRect> panes; bool light = false, dirty = true, shown = false; float scale = 1;
  RECT at{}; POINT origin{-32000, -32000}; int cw = 0, ch = 0;

  explicit Surface(HWND o) : owner(o) {
    static bool reg = false;
    WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"DGLiquidGlass";
    if (!reg) { RegisterClassExW(&wc); reg = true; }
    hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    if (hwnd) { SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA); SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE); }
    if (!GetWindowDisplayAffinity(owner, &ownerAffinity)) ownerAffinity = WDA_NONE;
    SetWindowDisplayAffinity(owner, WDA_EXCLUDEFROMCAPTURE);
  }
  ~Surface() {
    if (IsWindow(owner)) SetWindowDisplayAffinity(owner, ownerAffinity);
    if (hwnd) DestroyWindow(hwnd);
  }
  void hide() { if (shown) { ShowWindow(hwnd, SW_HIDE); shown = false; } dirty = true; }
  // hidden from capture to keep the glass from seeing itself; given back while a screenshot is being taken
  void exclude(bool on) {
    SetWindowDisplayAffinity(hwnd, on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    SetWindowDisplayAffinity(owner, on ? WDA_EXCLUDEFROMCAPTURE : ownerAffinity);
  }
  // keeps the glass directly under its owner, whatever else moves in the z-order
  void place() {
    // stays through Aero Peek only if its owner does
    { BOOL keep = GetPropW(owner, L"dg.keepPeek") != nullptr; DwmSetWindowAttribute(hwnd, DWMWA_EXCLUDED_FROM_PEEK, &keep, sizeof keep); }
    const bool wantTop = (GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0, isTop = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (isTop && !wantTop) SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(hwnd, owner, origin.x + at.left, origin.y + at.top, at.right - at.left, at.bottom - at.top, SWP_NOACTIVATE | (shown ? SWP_SHOWWINDOW : 0));
  }
  bool surface(Capture& g, int w, int h) {
    if (chain && madeBy == g.dev.Get() && w == cw && h == ch) return true;
    if (chain && madeBy == g.dev.Get()) { g.ctx->ClearState(); if (FAILED(chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) return false; cw = w; ch = h; return true; }
    chain.Reset(); target.Reset(); visual.Reset(); comp.Reset();
    ComPtr<IDXGIDevice> dx; ComPtr<IDXGIAdapter> a; ComPtr<IDXGIFactory2> f;
    if (FAILED(g.dev.As(&dx)) || FAILED(dx->GetAdapter(&a)) || FAILED(a->GetParent(IID_PPV_ARGS(&f)))) return false;
    DXGI_SWAP_CHAIN_DESC1 d{}; d.Width = w; d.Height = h; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 2; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(f->CreateSwapChainForComposition(g.dev.Get(), &d, nullptr, &chain))) return false;
    if (FAILED(DCompositionCreateDevice(dx.Get(), IID_PPV_ARGS(&comp))) || FAILED(comp->CreateTargetForHwnd(hwnd, TRUE, &target)) || FAILED(comp->CreateVisual(&visual))) return false;
    visual->SetContent(chain.Get()); target->SetRoot(visual.Get()); comp->Commit(); madeBy = g.dev.Get(); cw = w; ch = h; return true;
  }
  void frame(Capture& g) {
    POINT o{0, 0}; ClientToScreen(owner, &o);
    const bool moved = o.x != origin.x || o.y != origin.y; origin = o;
    if (shown && (moved || GetWindow(owner, GW_HWNDNEXT) != hwnd)) place();
    if ((!g.fresh && !dirty && !moved) || !g.screenView) return;
    const int w = at.right - at.left, h = at.bottom - at.top;
    if (w <= 0 || h <= 0 || !surface(g, w, h)) return;
    ComPtr<ID3D11Texture2D> back; ComPtr<ID3D11RenderTargetView> rt;
    if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&back))) || FAILED(g.dev->CreateRenderTargetView(back.Get(), nullptr, &rt))) return;
    draw(g, rt.Get(), g.screenView.Get(), constantsFor(panes, light, scale, at, (float)g.sw, (float)g.sh, (float)(o.x + at.left - g.out.left), (float)(o.y + at.top - g.out.top)), w, h);
    chain->Present(0, 0); dirty = false;
    if (!shown) { shown = true; place(); }   // only once there is a picture in it
  }
};

struct State { std::map<HMONITOR, Capture> captures; std::map<HWND, std::unique_ptr<Surface>> surfaces; UINT_PTR timer = 0; ULONGLONG holdUntil = 0; bool held = false; };

// Win+Shift (before the S lands), PrintScreen, or the snipping overlay in front
bool screenshotting() {
  const auto down = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
  if (down(VK_SNAPSHOT) || ((down(VK_LWIN) || down(VK_RWIN)) && down(VK_SHIFT))) return true;
  static HWND last{}; static bool snip = false;
  const HWND fg = GetForegroundWindow();
  if (fg != last) {
    last = fg; snip = false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
      wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
      if (QueryFullProcessImageNameW(p, 0, path, &n)) {
        const wchar_t* name = wcsrchr(path, L'\\'); name = name ? name + 1 : path;
        snip = !_wcsicmp(name, L"SnippingTool.exe") || !_wcsicmp(name, L"ScreenClippingHost.exe");
      }
      CloseHandle(p);
    }
  }
  return snip;
}
State& S_() { static State* s = new State(); return *s; }   // lives as long as the process: no COM teardown at exit

// a maximised or fullscreen window of someone else over a background surface: nothing of it shows, so spend nothing on it
bool buried(const Surface& s) {
  if (GetWindowLongPtrW(s.owner, GWL_EXSTYLE) & WS_EX_TOPMOST) return false;
  const HWND fg = GetForegroundWindow(); if (!fg) return false;
  DWORD pid = 0; GetWindowThreadProcessId(fg, &pid); if (pid == GetCurrentProcessId()) return false;   // our own popups cover nothing
  wchar_t cls[32]{}; GetClassNameW(fg, cls, 32);
  if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return false;
  MONITORINFO m{sizeof m}; RECT r{};
  if (!GetMonitorInfoW(MonitorFromWindow(s.owner, MONITOR_DEFAULTTONEAREST), &m) || !GetWindowRect(fg, &r)) return false;
  return r.left <= m.rcWork.left && r.top <= m.rcWork.top && r.right >= m.rcWork.right && r.bottom >= m.rcWork.bottom;
}

void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
  State& st = S_();
  // frozen on the last picture while a screenshot is taken, or the glass would sample itself
  if (screenshotting()) st.holdUntil = GetTickCount64() + 1500;
  const bool hold = GetTickCount64() < st.holdUntil;
  if (hold != st.held) { st.held = hold; for (auto& [o, s] : st.surfaces) s->exclude(!hold); if (!hold) return; }   // a tick for DWM to apply it
  if (hold) return;
  std::map<HMONITOR, std::vector<Surface*>> live;
  for (auto it = st.surfaces.begin(); it != st.surfaces.end();) {
    Surface& s = *it->second;
    if (!IsWindow(s.owner)) { it = st.surfaces.erase(it); continue; }
    if (!IsWindowVisible(s.owner) || IsIconic(s.owner) || buried(s)) s.hide();
    else live[MonitorFromWindow(s.owner, MONITOR_DEFAULTTONEAREST)].push_back(&s);
    ++it;
  }
  for (auto& [mon, c] : st.captures) if (!live.count(mon)) c.release();
  for (auto& [mon, list] : live) { Capture& c = st.captures[mon]; c.grab(mon); for (Surface* s : list) s->frame(c); }
  if (st.surfaces.empty()) { KillTimer(nullptr, st.timer); st.timer = 0; }
}
}  // namespace

void LiquidPanes(HWND owner, const std::vector<LiquidRect>& panes, bool light) {
  State& st = S_();
  if (!owner) return;
  if (panes.empty()) { st.surfaces.erase(owner); if (st.surfaces.empty()) for (auto& [m, c] : st.captures) c.release(); return; }
  auto& slot = st.surfaces[owner];
  if (!slot) slot = std::make_unique<Surface>(owner);
  Surface& s = *slot;
  if (!s.hwnd) { st.surfaces.erase(owner); return; }
  s.scale = GetDpiForWindow(owner) / 96.f; if (s.scale <= 0) s.scale = 1;
  float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
  for (const LiquidRect& p : panes) { l = std::min(l, p.l); t = std::min(t, p.t); r = std::max(r, p.l + p.w); b = std::max(b, p.t + p.h); }
  // what hangs outside the owner (a card scrolled half away) is not drawn
  RECT cr{}; GetClientRect(owner, &cr);
  s.at = {std::max(0L, (LONG)std::floor(l * s.scale)), std::max(0L, (LONG)std::floor(t * s.scale)), std::min(cr.right, (LONG)std::ceil(r * s.scale)), std::min(cr.bottom, (LONG)std::ceil(b * s.scale))};
  s.panes = panes; s.light = light; s.dirty = true;
  if (s.shown) s.place();
  if (!st.timer) st.timer = SetTimer(nullptr, 0, 15, Tick);
}

#ifdef LG_TEST
// offscreen check: the shader over a given picture, and whether duplication can be opened (no screen content is read)
bool LiquidTest(const void* bgra, int sw, int sh, const std::vector<LiquidRect>& panes, bool light, void* outBgra, int w, int h, bool* dupOk) {
  Capture g; if (!g.device(nullptr) || !g.texture(sw, sh, DXGI_FORMAT_B8G8R8A8_UNORM)) return false;
  g.ctx->UpdateSubresource(g.screen.Get(), 0, nullptr, bgra, sw * 4, 0); g.ctx->GenerateMips(g.screenView.Get());
  D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_RENDER_TARGET;
  ComPtr<ID3D11Texture2D> dst, staging; ComPtr<ID3D11RenderTargetView> rt;
  if (FAILED(g.dev->CreateTexture2D(&d, nullptr, &dst)) || FAILED(g.dev->CreateRenderTargetView(dst.Get(), nullptr, &rt))) return false;
  const RECT at{0, 0, w, h};
  draw(g, rt.Get(), g.screenView.Get(), constantsFor(panes, light, 1, at, (float)sw, (float)sh, 0, 0), w, h);
  d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  if (FAILED(g.dev->CreateTexture2D(&d, nullptr, &staging))) return false;
  g.ctx->CopyResource(staging.Get(), dst.Get());
  D3D11_MAPPED_SUBRESOURCE m{}; if (FAILED(g.ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
  for (int y = 0; y < h; y++) memcpy((char*)outBgra + (size_t)y * w * 4, (const char*)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4);
  g.ctx->Unmap(staging.Get(), 0);
  *dupOk = g.open(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)); g.release();
  return true;
}
#endif
}  // namespace dgn

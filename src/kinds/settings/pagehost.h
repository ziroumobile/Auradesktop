// PageHost: one top-level Win32 window carrying one WebView2 page through a WINDOWED controller (keyboard, IME, select popups,
// scrolling and drag-drop are handled by WebView2 itself, no input forwarding). Used by the settings window and the launchpad.
// The page talks to the shell through the same dg shim protocol as the overlays: "channel\nid\npayload" in, {t:'r'|'e'} out.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include "core/api.h"

namespace dgn {
class PageHost;
using LocalHandler = std::function<void(PageHost* from, const Json& args, Reply reply)>;

// Channel table of the pages this step owns. Also exported into the shared Bridge (so the bridge's own windows can use the same channels).
class Channels {
 public:
  void on(const std::string& ch, LocalHandler h, bool isInvoke = true, bool toBridge = true);   // toBridge false: only this step's own pages see it
  bool has(const std::string& ch) const { return m_.count(ch) != 0; }
  void dispatch(PageHost* from, const std::string& ch, const Json& args, Reply reply);
  void exportTo(Bridge& b);
  // channels owned by other steps (icon, pin, unpin ...): the integrator forwards them to the shared Bridge's handler table
  std::function<bool(PageHost*, const std::string& ch, const Json& args, Reply reply)> fallback;
 private:
  struct E { LocalHandler h; bool invoke, toBridge, exported; };
  std::map<std::string, E> m_;
};

struct HostOpts {
  std::wstring title;
  DWORD style = WS_OVERLAPPEDWINDOW, exStyle = 0;
  Rect px{0, 0, 960, 680};
  bool transparentPage = false;   // WebView2 background alpha 0 (launchpad over acrylic)
  bool composition = false;       // Visual-hosted CompositionController for true live DWM transparency/blur
  bool topmost = false;
  std::string page;               // file below the ui folder, e.g. "settings.html"
  std::string name;               // for log lines
};

class PageHost {
 public:
  using WndHook = std::function<bool(PageHost&, UINT, WPARAM, LPARAM, LRESULT&)>; // true = handled
  PageHost(HostOpts o, Channels& ch);
  ~PageHost();
  HWND hwnd() const { return hwnd_; }
  bool loaded() const { return loaded_; }
  bool navOk() const { return navOk_; }
  bool destroyed() const { return hwnd_ == nullptr; }
  void setHook(WndHook h) { hook_ = std::move(h); }
  void onLoaded(std::function<void()> f) { if (loaded_) f(); else onLoaded_ = std::move(f); }
  void send(const std::string& ch, const Json& args);      // event push: dg.on...(...args)
  void eval(const std::wstring& js, std::function<void(const std::string& jsonResult)> cb = nullptr);
  void capturePng(const std::wstring& path, std::function<void(bool)> done);
  void destroy();                                           // idempotent
  void focusPage();                                         // WebView2 MoveFocus(programmatic)
  int backdrop() const { return backdropMode_; }
  void setBackdrop(int mode);                               // 0=off (dark), 1=clear glass, 2=live HostBackdropBrush blur
  HWND renderChild() const;                                 // Chrome_RenderWidgetHostHWND, for input tests
  int msgCount = 0;

  // environment: shared with the rest of the app when a provider is set, otherwise created here (own user data folder)
  static void SetEnvProvider(std::function<Microsoft::WRL::ComPtr<ICoreWebView2Environment>()> p);
  static void EnsureEnv(std::function<void(ICoreWebView2Environment*)> cb);
  static void SetUiDir(const std::wstring& dir);
  static std::wstring UiDir();
  static void ShutdownEnv();
  static const wchar_t* ClassName();
 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  void attach(ICoreWebView2Controller* c);
  void attachComp(ICoreWebView2CompositionController* cc);
  void initCompTarget();
  void resize();
  HostOpts o_; Channels& ch_; HWND hwnd_ = nullptr; bool loaded_ = false, navOk_ = false;
  bool tracking_ = false;
  int backdropMode_ = 0;
  Microsoft::WRL::ComPtr<ICoreWebView2Controller> ctl_;
  Microsoft::WRL::ComPtr<ICoreWebView2CompositionController> cc_;
  Microsoft::WRL::ComPtr<ICoreWebView2> web_;
  struct CompState;
  std::unique_ptr<CompState> comp_;
  WndHook hook_; std::function<void()> onLoaded_; std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  std::vector<std::wstring> pendingEval_;
};
std::wstring W(const std::string& s);
std::string U8(const std::wstring& s);
extern const char* kShimJs;
void PumpFor(int ms);                               // test / startup helper: run messages for a while
bool PumpUntil(const std::function<bool()>& p, int ms);
}
namespace dgn {
int After(int ms, std::function<void()> fn);        // one-shot main-thread timer (needs the message loop)
int Every(int ms, std::function<void()> fn);
void Cancel(int id);
}

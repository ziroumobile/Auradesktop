// The private state of a Window (shared by window.cpp and wm.cpp).
#pragma once
#include <wrl.h>
#include "WebView2.h"
#include "comp.h"

namespace dgn {
using Microsoft::WRL::ComPtr;
using namespace winrt::Windows::UI::Composition;
struct Window::Impl {
  Window* self = nullptr;
  std::string kind, page; int64_t displayId = 0; Rect px; double scale = 1; WindowOpts o;
  HWND hwnd = nullptr; std::shared_ptr<int> life = std::make_shared<int>(0);
  bool ready = false, visible = false, ign = false, destroyed = false, tracking = false, navOk = false; WinLevel level = WinLevel::Topmost;
  std::vector<Rect> hit;
  ComPtr<ICoreWebView2Controller> ctl; ComPtr<ICoreWebView2CompositionController> cc; ComPtr<ICoreWebView2> web;
  winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr}; ContainerVisual root{nullptr}, webHost{nullptr};
  std::function<void()> onReady, onClosed, onHidden; std::function<void(bool)> onFocus; void* user = nullptr;
  int msgCount = 0;
};
}  // namespace dgn

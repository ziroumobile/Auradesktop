#include "widgets.h"
#include "extras.h"
#include "../../core/registry.h"
#include <cstdarg>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <algorithm>
#include <vector>
#include <wrl/client.h>
#include "../../core/internal.h"
#include "../../wallpaper/wallpaper.h"
#include "../../platform/liquid.h"

namespace dgn {
namespace wd {
namespace {
Controller* g_ctl = nullptr;
struct ConfigKv : IKv {                      // the widget data lives in the shared Config (same keys as Electron's config.json)
  Config& c; explicit ConfigKv(Config& cc) : c(cc) {}
  J get(const std::string& k) override { return c.get(k); }
  void set(const std::string& k, const J& v) override { c.set(k, v); }
};
const Json& First(const Json& a) { static const Json nul; if (a.is_array()) return a.size() ? a.at(0) : nul; return a; }
}  // namespace
Controller* Active() { return g_ctl; }

Controller::Controller(App& app, Deps d) : app_(app), d_(std::move(d)) {
  wall_ = d_.wall ? d_.wall : &WallpaperService::Instance();
  if (!d_.live) d_.live = [this] { return wall_->Live(); };
  if (!d_.now) d_.now = [] { return (int64_t)GetTickCount64(); };
}
bool Controller::Cfg(const char* k, bool def) const { Json v = app_.cfg.get(k); return v.is_boolean() ? v.get<bool>() : def; }
std::string Controller::CfgS(const char* k, const char* def) const { Json v = app_.cfg.get(k); return v.is_string() ? v.get<std::string>() : def; }
Display Controller::Target() const { return app_.wm.targetDisplay(); }

PxRect Controller::FullWinRect() const {
  Display d = Target(); double sc = d.scale > 0 ? d.scale : 1.0;
  const Rect& w = d.workArea;
  int topPad = (Cfg("showMenubar", true) && Cfg("menubarHideMax", true)) ? Rnd(28 * sc) : 0;
  int y = std::max(w.y, d.bounds.y + topPad);
  return PxRect{w.x, y, std::max(200, w.w), std::max(200, w.y + w.h - y)};
}

PxRect Controller::WinRect() const {
  return FullWinRect();
}

void Controller::Start() {
  g_ctl = this;
  { ConfigKv kv(app_.cfg); WidgetStore(kv).SeedDefaults(); }
  // the wallpaper service asks us which display is which
  wall_->SetDisplayLookup([this](int64_t id, DisplayGeom& g) {
    auto ds = app_.wm.displays();
    for (size_t i = 0; i < ds.size(); i++) if (ds[i].id == id) {
      g.id = id; g.index = (int)i;
      if (ds[i].mon) {
        MONITORINFOEXW mi{}; mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(ds[i].mon, &mi)) {
          const wchar_t* p = wcsstr(mi.szDevice, L"DISPLAY");
          if (p) { int num = _wtoi(p + 7); if (num >= 1) g.index = num - 1; }
        }
      }
      g.l = ds[i].bounds.x; g.t = ds[i].bounds.y; g.r = ds[i].bounds.x + ds[i].bounds.w; g.b = ds[i].bounds.y + ds[i].bounds.h;
      return true;
    }
    return false; });
  Handlers();
  PxRect r = WinRect(); Display d = Target();
  win_ = app_.wm.create("widgets", d.id, Rect{r.x, r.y, r.w, r.h}, "widgets.html");
  if (win_) {   // shortcuts dragged onto a folder card; the filters let Explorer (not elevated) reach us
    HWND h = win_->hwnd();
    for (UINT msg : {(UINT)WM_DROPFILES, (UINT)WM_COPYDATA, 0x0049u}) ChangeWindowMessageFilterEx(h, msg, MSGFLT_ALLOW, nullptr);
    DragAcceptFiles(h, TRUE);
  }
  if (win_) {
    win_->setLevel(WinLevel::Bottom);
    win_->setIgnoreMouse(true);    // full workArea window: click-through everywhere except over [data-hit] widget blocks
    if (Cfg("showWidgets", false)) { win_->show(true); visible_ = true; app_.plat.sendToBottom(win_->hwnd()); }
  }
  layoutSig_ = std::to_string(d.id) + "|" + std::to_string(d.bounds.x) + "," + std::to_string(d.bounds.y) + "," + std::to_string(d.bounds.w) + "," + std::to_string(d.bounds.h) + "|" + std::to_string(d.workArea.x) + "," + std::to_string(d.workArea.y) + "," + std::to_string(d.workArea.w) + "," + std::to_string(d.workArea.h) + "|" + std::to_string(d.scale);
  RefreshMode("start");
  app_.cfg.onChange([this](const std::string& k, const Json& v) { OnCfg(k, v); });
  app_.wm.onTick(1500, [this] { UpdateActive(); });
  app_.wm.onTick(30000, [this] { OnWatch(); });
  app_.wm.onTick(50, [this] { Tick(d_.now()); });
  app_.wm.onDisplaysChanged([this] { Layout(); });
  wall_->OnChanged([this] {
    if (win_ && win_->alive() && visible_ && active_ && mode_ == "file") win_->send("wall:changed", Json());
    app_.bridge.broadcast("settings", "wall:changed", Json());
  });
  wall_->Poll();                              // primes the signature: the first poll never reports a change
  if (d_.startWatch) wall_->StartMessageWatch();
}

void Controller::Handlers() {
  app_.bridge.onSend("wd:size", [this](Window& from, const Json&) {
    if (&from != win_) return;
    Hello();
  });
  app_.bridge.onSend("glass-rects", [this](Window& from, const Json& a) {
    if (&from != win_) return;                // the other kinds' rectangles belong to their own steps
    const Json& o = First(a); cards_.clear();
    if (o.is_object() && o.contains("cards") && o.at("cards").is_array())
      for (auto& c : o.at("cards")) { Card k; k.l = c.value("l", 0.0); k.t = c.value("t", 0.0); k.w = c.value("w", 0.0); k.h = c.value("h", 0.0); k.r = c.value("r", 0.0); cards_.push_back(k); }
    SyncBackers();
  });
  // liquid glass popups: a native live pane under the rectangles the page reports (see platform/liquid.h)
  app_.bridge.onSend("lg:panes", [this](Window& from, const Json& a) {
    std::vector<LiquidRect> panes;
    if (a.is_array() && !a.empty() && a[0].is_array())
      for (auto& p : a[0]) panes.push_back({p.value("l", 0.f), p.value("t", 0.f), p.value("w", 0.f), p.value("h", 0.f), p.value("r", 0.f), p.value("v", -1.f), p.value("b", 0.f)});
    // the dock's window grows to the whole screen while dragging or moving: nothing of the dock's is that big
    if (from.kind() == "dock") panes.erase(std::remove_if(panes.begin(), panes.end(), [](const LiquidRect& p) { return std::min(p.w, p.h) > 300.f; }), panes.end());
    if (&from == win_ && liquid_ == panes.empty()) { liquid_ = !panes.empty(); SyncBackers(); }   // the live glass stands in for the blur backers
    LiquidPanes(from.hwnd(), panes, a.is_array() && a.size() > 1 && a[1].is_boolean() && a[1].get<bool>());
  });
  app_.bridge.on("wall:get", [this](Window& from, const Json&, Reply reply) {
    Rect wb = from.boundsPx(); auto ds = app_.wm.displays(); Display best{}; long long ba = -1; bool any = false;
    for (auto& d : ds) {
      long long a = (long long)std::max(0, std::min(wb.x + wb.w, d.bounds.x + d.bounds.w) - std::max(wb.x, d.bounds.x)) * std::max(0, std::min(wb.y + wb.h, d.bounds.y + d.bounds.h) - std::max(wb.y, d.bounds.y));
      if (a > ba) { ba = a; best = d; any = true; }
    }
    if (!any) best = app_.wm.primaryDisplay();
    double s = best.scale > 0 ? best.scale : 1.0; bool settings = from.kind() == "settings";
    Json r = Json::object();
    // the widgets may draw the picture itself (glass refraction), so it must be the one really on screen: our own photo
    // wallpaper comes before the Windows one; "still" is false when neither can be trusted (something is moving there)
    std::string url; bool still = true;
    if (from.kind() == "widgets") {
      const std::wstring ph = GetHooks().livePhotoPath ? GetHooks().livePhotoPath() : std::wstring();
      if (!ph.empty() && ph != L"*") url = WallpaperService::DataUrlOfFile(ph);
      if (url.empty()) still = ph.empty() && !WallpaperService::Instance().LiveWallpaperActive();
      Log::d("[widgets] wall:get photo=%d still=%d bytes=%zu", url.empty() ? 0 : 1, still ? 1 : 0, url.size());
    }
    r["still"] = still;
    r["url"] = url.empty() ? wall_->GetPictureDataUrl(best.id, settings ? 0 : 1920, settings) : url;
    Rect ref = (from.kind() == "widgets") ? Rect{FullWinRect().x, FullWinRect().y, FullWinRect().w, FullWinRect().h} : wb;
    r["pw"] = best.bounds.w; r["dx"] = Rnd(best.bounds.x / s); r["dy"] = Rnd(best.bounds.y / s); r["dw"] = Rnd(best.bounds.w / s); r["dh"] = Rnd(best.bounds.h / s);
    r["wx"] = Rnd(ref.x / s); r["wy"] = Rnd(ref.y / s);
    reply(r);
  });
  app_.bridge.onSend("wd:bounds", [this](Window& from, const Json& a) {
    if (&from != win_) return;
    const Json& o = First(a); if (!o.is_object()) return;
    if (o.value("full", false)) {
      if (!cropped_) return;
      cropped_ = false;
      Layout();
    } else if (o.contains("x") && o.contains("y") && o.contains("w") && o.contains("h")) {
      PxRect nr{o.value("x", 0), o.value("y", 0), o.value("w", 0), o.value("h", 0)};
      if (nr.w < 40 || nr.h < 40) return;
      if (cropped_ && std::abs(cropDip_.x - nr.x) <= 1 && std::abs(cropDip_.y - nr.y) <= 1 && std::abs(cropDip_.w - nr.w) <= 1 && std::abs(cropDip_.h - nr.h) <= 1) return;
      cropped_ = true; cropDip_ = nr;
      Layout();
    }
    PxRect cur = WinRect();
    Log::d("[widgets] bounds cropped=%d (%d,%d,%d,%d)", cropped_ ? 1 : 0, cur.x, cur.y, cur.w, cur.h);
  });
  // the folder card: a file chooser
  app_.bridge.on("wd:pick", [](Window& from, const Json&, Reply reply) {
    Json out = Json::array();
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
      DWORD o = 0; dlg->GetOptions(&o); dlg->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_NODEREFERENCELINKS);
      Microsoft::WRL::ComPtr<IShellItemArray> items; DWORD n = 0;
      if (SUCCEEDED(dlg->Show(from.hwnd())) && SUCCEEDED(dlg->GetResults(&items)) && items && SUCCEEDED(items->GetCount(&n))) {
        for (DWORD i = 0; i < n; i++) {
          Microsoft::WRL::ComPtr<IShellItem> it; PWSTR p = nullptr, d = nullptr;
          if (FAILED(items->GetItemAt(i, &it)) || FAILED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) continue;
          if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &d)) && d) out.push_back({{"name", U8(d)}, {"target", U8(p)}});
          CoTaskMemFree(p); CoTaskMemFree(d);
        }
      }
    }
    reply(out);
  });
  // the photo card: one picture, chosen by the user, read back as a data: URL
  app_.bridge.on("wd:photoPick", [](Window& from, const Json&, Reply reply) {
    Json out = Json::array();
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
      COMDLG_FILTERSPEC f[] = {{L"照片", L"*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.gif"}};
      dlg->SetFileTypes(1, f);
      DWORD o = 0; dlg->GetOptions(&o); dlg->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT);
      Microsoft::WRL::ComPtr<IShellItemArray> items; DWORD n = 0;
      if (SUCCEEDED(dlg->Show(from.hwnd())) && SUCCEEDED(dlg->GetResults(&items)) && items && SUCCEEDED(items->GetCount(&n))) {
        for (DWORD i = 0; i < n && out.size() < 10; i++) {
          Microsoft::WRL::ComPtr<IShellItem> it; PWSTR p = nullptr;
          if (SUCCEEDED(items->GetItemAt(i, &it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) { out.push_back(U8(p)); CoTaskMemFree(p); }
        }
      }
    }
    reply(out);
  });
  app_.bridge.on("wd:photo", [](Window&, const Json& a, Reply reply) {
    if (!a.is_array() || a.empty() || !a[0].is_string()) { reply(""); return; }
    const std::wstring path = W(a[0].get<std::string>());
    const size_t dot = path.rfind(L'.');
    bool ok = false;
    for (const wchar_t* x : {L".jpg", L".jpeg", L".png", L".bmp", L".webp", L".gif"}) if (dot != std::wstring::npos && _wcsicmp(path.c_str() + dot, x) == 0) ok = true;
    WIN32_FILE_ATTRIBUTE_DATA d{};
    ok = ok && GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) && !d.nFileSizeHigh && d.nFileSizeLow < 40u * 1024 * 1024;
    reply(ok ? WallpaperService::DataUrlOfFile(path) : std::string());
  });
  // the power card: the page asks twice before restart / shut down
  app_.bridge.onSend("wd:power", [this](Window& from, const Json& a) {
    if (&from != win_ || !a.is_array() || a.empty() || !a[0].is_string()) return;
    const std::string what = a[0].get<std::string>();
    if (what == "lock") LockWorkStation();
    else if (what == "restart") ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
    else if (what == "shutdown") ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
  });
  // a "path" entry on the folder card: pick a real folder, then list it (read only) as the user walks into it
  app_.bridge.on("wd:dirPick", [](Window& from, const Json&, Reply reply) {
    std::string out;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
      DWORD o = 0; dlg->GetOptions(&o); dlg->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
      Microsoft::WRL::ComPtr<IShellItem> it; PWSTR p = nullptr;
      if (SUCCEEDED(dlg->Show(from.hwnd())) && SUCCEEDED(dlg->GetResult(&it)) && it && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) { out = U8(p); CoTaskMemFree(p); }
    }
    reply(out);
  });
  app_.bridge.on("wd:dirList", [](Window&, const Json& a, Reply reply) {
    if (!a.is_array() || a.empty() || !a[0].is_string()) { reply(Json{{"ok", false}}); return; }
    std::wstring dir = W(a[0].get<std::string>());
    if (dir.empty()) { reply(Json{{"ok", false}}); return; }
    if (dir.back() != L'\\') dir += L'\\';
    struct E { std::wstring name; bool dir; };
    std::vector<E> list;
    WIN32_FIND_DATAW d{};
    HANDLE h = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) { reply(Json{{"ok", false}}); return; }
    do {
      if (d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
      if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
      list.push_back({d.cFileName, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (list.size() < 2000 && FindNextFileW(h, &d));
    FindClose(h);
    std::sort(list.begin(), list.end(), [](const E& x, const E& y) { return x.dir != y.dir ? x.dir : StrCmpLogicalW(x.name.c_str(), y.name.c_str()) < 0; });
    const size_t total = list.size();
    if (list.size() > 100) list.resize(100);
    Json out = Json::array();
    for (const E& e : list) {
      std::wstring shown = e.name;
      if (!e.dir && shown.size() > 4 && (!_wcsicmp(shown.c_str() + shown.size() - 4, L".lnk") || !_wcsicmp(shown.c_str() + shown.size() - 4, L".url"))) shown.resize(shown.size() - 4);
      out.push_back({{"name", U8(shown)}, {"target", U8(dir + e.name)}, {"dir", e.dir}});
    }
    reply(Json{{"ok", true}, {"items", out}, {"more", total - out.size()}});
  });
  app_.bridge.on("wd:perf", [](Window&, const Json&, Reply reply) { reply(SamplePerf()); });
  app_.bridge.on("wd:weather", [this](Window&, const Json& a, Reply reply) {
    bool force = a.is_array() && !a.empty() && a[0].is_boolean() && a[0].get<bool>();
    SetWeatherCity(app_.cfg.getStr("widgetWeatherCity", ""));
    reply(GetWeather(force));
  });
  app_.bridge.onSend("wd:drag", [this](Window& from, const Json& a) {
    if (&from != win_ || Cfg("widgetsLocked", false)) return;
    const Json& act = First(a); if (!act.is_string()) return;
    std::string s = act.get<std::string>();
    if (s == "start") { dragging_ = true; dragCur0_ = app_.plat.cursorPos(); dragWin0_ = win_->boundsPx(); }
    else if (s == "move") StepDrag();
    else if (s == "end") EndDrag();
  });
}

void Controller::StepDrag() {
  if (!dragging_ || !win_ || !win_->alive()) return;
  POINT cur = app_.plat.cursorPos();
  Display d = Target();
  const Rect& wa = d.workArea;
  int nx = dragWin0_.x + (cur.x - dragCur0_.x);
  int ny = dragWin0_.y + (cur.y - dragCur0_.y);
  nx = std::max(wa.x, std::min(std::max(wa.x, wa.x + wa.w - dragWin0_.w), nx));
  ny = std::max(wa.y, std::min(std::max(wa.y, wa.y + wa.h - dragWin0_.h), ny));
  Rect wb = win_->boundsPx();
  if (wb.x != nx || wb.y != ny) {
    win_->setBoundsPx(Rect{nx, ny, dragWin0_.w, dragWin0_.h});
    if (visible_) app_.plat.sendToBottom(win_->hwnd());
    SyncBackers();
  }
}

void Controller::EndDrag() {
  if (!dragging_) return;
  StepDrag();
  dragging_ = false;
  if (!win_ || !win_->alive()) return;
  Display d = Target(); double sc = d.scale > 0 ? d.scale : 1.0;
  Rect wb = win_->boundsPx();
  int rx = Rnd((wb.x - d.workArea.x) / sc);
  int ry = Rnd((wb.y - d.workArea.y) / sc);
  app_.cfg.setQuiet("widgetsSide", "custom");
  app_.cfg.set("widgetsPos", Json{{"x", rx}, {"y", ry}});
  app_.cfg.set("widgetsSide", "custom");
}

void Controller::Hello() {
  if (!win_ || !win_->alive()) return;
  Display d = Target(); double sc = d.scale > 0 ? d.scale : 1.0; PxRect full = FullWinRect();
  win_->send("widgets:fullsize", Json{{"w", Rnd(full.w / sc)}, {"h", Rnd(full.h / sc)}});
  win_->send("widgets:active", Json(active_)); win_->send("widgets:mode", Json(mode_));
}

void Controller::OnCfg(const std::string& k, const Json&) {
  if (k == "uiTheme" || k == "showWidgets") modeDue_ = d_.now() + 60;     // 60 ms later: the pages have switched look by then
  if (k == "showWidgets" && win_) {
    bool on = Cfg("showWidgets", false);
    if (on && !visible_) { win_->show(true); visible_ = true; app_.plat.sendToBottom(win_->hwnd()); }
    else if (!on && visible_) { win_->hide(); visible_ = false; }
    SyncBackers();
  }
  if (k == "widgetsSide" || k == "widgetsPos" || k == "display" || k == "showMenubar" || k == "menubarHideMax") Layout();
}

void Controller::Tick(int64_t now) {
  if (modeDue_ && now >= modeDue_) { modeDue_ = 0; RefreshMode("cfg"); SyncBackers(); }
  if (visible_ && win_ && win_->alive() && win_->hwnd()) {
    HWND wh = win_->hwnd();
    if (IsIconic(wh) || !IsWindowVisible(wh)) {
      ShowWindow(wh, IsIconic(wh) ? SW_SHOWNOACTIVATE : SW_SHOWNA);
      app_.plat.sendToBottom(wh);
      active_ = true;
      SyncBackers();
    }
    app_.plat.followDesktop(wh);
  }
  if (dragging_) {
    if (!app_.plat.leftDown()) EndDrag();
    else StepDrag();
  }
}

void Controller::Layout() {
  if (!win_) return;
  PxRect r = WinRect(); Rect cur = win_->boundsPx();
  if (cur.x != r.x || cur.y != r.y || cur.w != r.w || cur.h != r.h) win_->setBoundsPx(Rect{r.x, r.y, r.w, r.h});
  if (visible_) app_.plat.sendToBottom(win_->hwnd());
  SyncBackers();
}

void Controller::RefreshMode(const char* why) {
  auto live = d_.live(); std::string m = ModeFor(live.has_value(), CfgS("uiTheme", "dark")); if (m == mode_) return;
  mode_ = m;
  Log::d("widgets glass mode: %s reason=%s", m == "backers" ? "LIVE backers (live wallpaper)" : "wallpaper file", why);
  if (win_ && win_->alive()) win_->send("widgets:mode", Json(mode_));
  SyncBackers();
}

void Controller::UpdateActive() {
  if (!win_ || !win_->alive() || dragging_) return;
  Display d = Target();
  std::string sig = std::to_string(d.id) + "|" + std::to_string(d.bounds.x) + "," + std::to_string(d.bounds.y) + "," + std::to_string(d.bounds.w) + "," + std::to_string(d.bounds.h) + "|" + std::to_string(d.workArea.x) + "," + std::to_string(d.workArea.y) + "," + std::to_string(d.workArea.w) + "," + std::to_string(d.workArea.h) + "|" + std::to_string(d.scale);
  if (sig != layoutSig_) { layoutSig_ = sig; Layout(); }     // taskbar size / auto-hide changes do not always raise an event
  std::vector<Cover> zs; for (auto& z : app_.plat.zWindows()) zs.push_back({PxRect{z.r.x, z.r.y, z.r.w, z.r.h}, z.max, z.main});
  Rect b = win_->boundsPx(); PxRect w{b.x, b.y, b.w, b.h};
  bool act = !Covered(zs, w, app_.plat.fullscreenOn(d.id), visible_);
  if (act != active_) {
    active_ = act; flips_++; Log::d("widgets %s flips=%d", act ? "active" : "inactive", flips_);
    win_->send("widgets:active", Json(act));
    if (act) RefreshMode("active");
    SyncBackers();                             // active: made again, inactive: destroyed
  }
  if (visible_) BackersBelow();     // keep the window and its backers at the bottom of the z-order
}

void Controller::OnWatch() {
  RefreshMode("watch");
  wall_->Poll();
}

std::vector<Backer> Controller::plan() const {
  if (!win_) return {}; Rect b = win_->boundsPx(); Display d = Target();
  return BackerPlan(cards_, PxRect{b.x, b.y, b.w, b.h}, d.scale > 0 ? d.scale : 1.0);
}

void Controller::SyncBackers() {
  bool winVis = win_ && win_->hwnd() && IsWindowVisible(win_->hwnd()) && !IsIconic(win_->hwnd());
  bool want = win_ && win_->alive() && mode_ == "backers" && !liquid_ && visible_ && winVis;
  std::vector<Backer> p = want ? plan() : std::vector<Backer>{};
  while (ids_.size() > p.size()) { app_.glass.destroy(ids_.back()); ids_.pop_back(); }
  for (size_t i = 0; i < p.size(); i++) {
    if (i >= ids_.size()) ids_.push_back(app_.glass.create(p[i].kind));
    app_.glass.place(ids_[i], Rect{p[i].rect.x, p[i].rect.y, p[i].rect.w, p[i].rect.h}, p[i].radius, win_->hwnd());
    app_.glass.show(ids_[i], true);
  }
}

void Controller::BackersBelow() {
  if (!win_ || !win_->hwnd() || !IsWindowVisible(win_->hwnd()) || IsIconic(win_->hwnd())) { SyncBackers(); return; }
  HWND wh = win_->hwnd();
  // Check whether any normal visible window sits below `wh` (avoid calling sendToBottom every 1.5s when already at the bottom!)
  bool needLower = (GetWindowLongPtrW(wh, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  if (!needLower) {
    for (HWND cur = GetWindow(wh, GW_HWNDNEXT); cur; cur = GetWindow(cur, GW_HWNDNEXT)) {
      if (!IsWindowVisible(cur)) continue;
      wchar_t cls[64]{};
      if (!GetClassNameW(cur, cls, 64)) continue;
      if (wcscmp(cls, L"DGNativeBacker") == 0 || wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0) continue;
      RECT r{};
      if (GetWindowRect(cur, &r) && (r.right - r.left) >= 60 && (r.bottom - r.top) >= 60) {
        if ((GetWindowLongPtrW(cur, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) == 0) { needLower = true; break; }
      }
    }
  }
  if (!needLower) {
    // Only verify backers are right beneath `wh` (Glass::place is a no-op when already positioned & ordered)
    if (!ids_.empty()) { auto p = plan(); for (size_t i = 0; i < ids_.size() && i < p.size(); i++) app_.glass.place(ids_[i], Rect{p[i].rect.x, p[i].rect.y, p[i].rect.w, p[i].rect.h}, p[i].radius, wh); }
    return;
  }
  // Atomically drop the widgets window and its backers together so the widgets never flash behind their own glass blur
  app_.plat.sendToBottom(wh);
  if (!ids_.empty()) {
    auto p = plan();
    for (size_t i = 0; i < ids_.size() && i < p.size(); i++) app_.glass.place(ids_[i], Rect{p[i].rect.x, p[i].rect.y, p[i].rect.w, p[i].rect.h}, p[i].radius, wh);
  }
}
}  // namespace wd

void RegisterWidgets(App& app) {
  static wd::Controller* c = new wd::Controller(app);
  auto& hk = GetHooks();
  hk.syncWidgetBackers = [] { if (wd::Active()) wd::Active()->SyncBackers(); };
  hk.refreshWidgetsMode = [](const char* why) { if (wd::Active()) wd::Active()->RefreshMode(why); };
  c->Start();
}
DGN_REGISTER(widgets, RegisterWidgets);
}  // namespace dgn

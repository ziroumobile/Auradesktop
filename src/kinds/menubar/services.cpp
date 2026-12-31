#include "services.h"
#include "../dock/dock_os.h"
#include <map>
#include "util.h"
#include <regex>
#include <algorithm>

namespace dgn::s3 {
static Json arg0(const Json& a) { return a.is_array() && !a.empty() ? a[0] : Json(nullptr); }
static Json argN(const Json& a, size_t i) { return a.is_array() && a.size() > i ? a[i] : Json(nullptr); }
static double num(const Json& j) { return j.is_number() ? j.get<double>() : (j.is_boolean() ? (j.get<bool>() ? 1 : 0) : 0); }

Services::Services(IEnv& e, IBus& b, ISys& s, IAudio& a, IMediaBackend& m, PrivacyDetector& p, Hooks h) : env_(e), bus_(b), sys_(s), audio_(a), media_(m), priv_(p), hooks_(std::move(h)) {}
Services::~Services() { for (int t : timers_) env_.cancel(t); if (levelTimer_) env_.cancel(levelTimer_); }

Json Services::fgInfo() {
  auto i = sys_.foreground(); if (!i) return nullptr;
  std::wstring exeL = i->exe; for (auto& c : exeL) c = (wchar_t)towlower(c);
  std::wstring base = i->exe.substr(i->exe.find_last_of(L"\\/") == std::wstring::npos ? 0 : i->exe.find_last_of(L"\\/") + 1);
  if (base.size() > 4 && _wcsicmp(base.c_str() + base.size() - 4, L".exe") == 0) base.resize(base.size() - 4);
  std::string name;
  Json pins = env_.cfg("pinned"); bool found = false;
  if (pins.is_array()) for (auto& p : pins) {
    if (!p.is_object() || !p.contains("target") || !p["target"].is_string()) continue;
    if (sys_.resolveTarget(W(p["target"].get<std::string>())) == exeL) { name = p.value("name", std::string()); found = true; break; }
  }
  if (!found) { std::wstring b2 = base; if (!b2.empty()) b2[0] = (wchar_t)towupper(b2[0]); name = U8(b2); }
  if (_wcsicmp(base.c_str(), L"explorer") == 0 && i->title.empty()) name = U8(L"\u684c\u9762");  // 桌面
  return Json{{"name", name}, {"title", U8(i->title)}, {"exe", U8(i->exe)}};
}

void Services::pollForeground() {
  if (!hooks_.barVisible()) return;
  Json i = fgInfo(); if (i.is_null()) return;
  std::string n = i["name"].get<std::string>(); if (n == lastFg_) return;
  lastFg_ = n; bus_.broadcast("menubar", "fg", i);
}
void Services::pollIme() {
  if (!hooks_.barVisible()) return;
  auto v = sys_.inputMethod(); if (!v) return;
  std::string k = std::to_string(v->lang) + ":" + (v->native ? "true" : "false");
  if (k != lastIme_) { lastIme_ = k; bus_.broadcast("menubar", "ime", Json{{"lang", v->lang}, {"native", v->native}}); }
}
void Services::pollVolume() {
  double v; bool m; if (!audio_.vol(v, m)) return;
  Json nv = {{"v", v}, {"m", m}};
  if (nv != sysVol_) { sysVol_ = nv; bus_.broadcast("menubar", "vol", nv); }
}
void Services::pollSessions() {
  Json s = audio_.sessions();
  if (s != sessions_) { sessions_ = s; bus_.broadcast("menubar", "sessions", s); }
}
void Services::pollPrivacy() {
  privApps_ = priv_.snapshot(NowMs(), UptimeSec());
  Json np = {
    {"mic", !privApps_.mic.empty()},
    {"cam", !privApps_.cam.empty()},
    {"scr", !privApps_.scr.empty()},
    {"share", !privApps_.share.empty()},
    {"rec", !privApps_.rec.empty()}
  };
  if (np != privacy_) { privacy_ = np; bus_.broadcast("menubar", "privacy", np); bus_.broadcast("island", "privacy", np); }
}
Json Services::privApps() {
  pollPrivacy();
  Json o = Json::array();
  auto add = [&](const char* kind, const std::vector<PrivApp>& l) { for (auto& a : l) o.push_back({{"kind", kind}, {"name", U8(a.name)}, {"exe", a.exe.empty() ? Json(nullptr) : Json(U8(a.exe))}}); };
  add("share", privApps_.share); add("rec", privApps_.rec); add("cam", privApps_.cam); add("mic", privApps_.mic);
  return o;
}
void Services::pollMedia() {
  Json j; while (media_.pop(j)) { lastMedia_ = j; bus_.broadcastAll("media", j); }
}
void Services::pollLevel() {
  if (!islandOn_) return;
  double p = audio_.peak();
  if (p != lastPeak_ || p > 0) { lastPeak_ = p; bus_.broadcast("island", "level", p); }
}
void Services::setIslandVisible(bool on) {
  if (on == islandOn_) return; islandOn_ = on;
  if (on && !levelTimer_) levelTimer_ = env_.every(50, [this] { pollLevel(); });
  else if (!on && levelTimer_) { env_.cancel(levelTimer_); levelTimer_ = 0; lastPeak_ = -1; }
}
void Services::pollSafeArea() {
  Json sm = env_.cfg("showMenubar"), safe = env_.cfg("menubarSafe");
  if (!(sm.is_boolean() && sm.get<bool>()) || (safe.is_boolean() && !safe.get<bool>()) || hooks_.barTucked() || env_.leftDown()) return;
  Display d = env_.target();
  if (env_.fullscreenOn(d.id)) return;
  sys_.pushBelow(d.bounds, d.bounds.y + PxOf(MB_H, d.scale));
}
void Services::fastTick() {
  fastN_++;
  pollMedia();
  if (imeDue_ >= 0 && fastN_ >= imeDue_) { imeDue_ = -1; lastIme_.clear(); pollIme(); }
  if (brightDue_ >= 0 && fastN_ >= brightDue_) { brightDue_ = -1; sys_.brightSet(brightVal_); }
}

void Services::start() {
  handlers();
  media_.start();
  pollVolume(); pollSessions(); pollPrivacy();
  timers_.push_back(env_.every(60, [this] { fastTick(); }));
  timers_.push_back(env_.every(500, [this] { pollForeground(); }));
  timers_.push_back(env_.every(400, [this] { pollIme(); }));
  timers_.push_back(env_.every(450, [this] { pollVolume(); }));
  timers_.push_back(env_.every(900, [this] { pollSessions(); }));
  timers_.push_back(env_.every(2000, [this] { pollPrivacy(); }));
  timers_.push_back(env_.every(350, [this] { pollSafeArea(); }));
}

namespace {
std::string XmlUnesc(std::string s) {
  auto rep = [&](const char* a, const char* b) {
    size_t p = 0, al = strlen(a), bl = strlen(b);
    while ((p = s.find(a, p)) != std::string::npos) { s.replace(p, al, b); p += bl; }
  };
  rep("&lt;", "<"); rep("&gt;", ">"); rep("&quot;", "\""); rep("&apos;", "'"); rep("&amp;", "&");
  return s;
}
std::vector<std::string> ExtractXmlTexts(const std::string& xml) {
  std::vector<std::string> out;
  size_t p = 0;
  while (out.size() < 4 && (p = xml.find("<text", p)) != std::string::npos) {
    size_t gt = xml.find('>', p); if (gt == std::string::npos) break;
    if (gt > p && xml[gt - 1] == '/') { p = gt + 1; continue; }
    size_t end = xml.find("</text>", gt + 1); if (end == std::string::npos) break;
    std::string t = XmlUnesc(xml.substr(gt + 1, end - gt - 1));
    if (!t.empty()) out.push_back(std::move(t));
    p = end + 7;
  }
  return out;
}
Json ReadWpnToasts() {
  Json arr = Json::array();
  using OpenV2Fn = int(__cdecl*)(const char*, void**, int, const char*);
  using CloseFn = int(__cdecl*)(void*);
  using PrepFn = int(__cdecl*)(void*, const char*, int, void**, const char**);
  using StepFn = int(__cdecl*)(void*);
  using FinFn = int(__cdecl*)(void*);
  using ColInt64Fn = long long(__cdecl*)(void*, int);
  using ColTextFn = const unsigned char*(__cdecl*)(void*, int);
  static bool tried = false; static HMODULE mod = nullptr;
  static OpenV2Fn fnOpen = nullptr; static CloseFn fnClose = nullptr;
  static PrepFn fnPrep = nullptr; static StepFn fnStep = nullptr;
  static FinFn fnFin = nullptr; static ColInt64Fn fnInt64 = nullptr; static ColTextFn fnText = nullptr;
  if (!tried) {
    tried = true;
    mod = LoadLibraryW(L"winsqlite3.dll");
    if (mod) {
      fnOpen = (OpenV2Fn)GetProcAddress(mod, "sqlite3_open_v2");
      fnClose = (CloseFn)GetProcAddress(mod, "sqlite3_close");
      fnPrep = (PrepFn)GetProcAddress(mod, "sqlite3_prepare_v2");
      fnStep = (StepFn)GetProcAddress(mod, "sqlite3_step");
      fnFin = (FinFn)GetProcAddress(mod, "sqlite3_finalize");
      fnInt64 = (ColInt64Fn)GetProcAddress(mod, "sqlite3_column_int64");
      fnText = (ColTextFn)GetProcAddress(mod, "sqlite3_column_text");
    }
  }
  if (!fnOpen || !fnClose || !fnPrep || !fnStep || !fnFin || !fnInt64 || !fnText) return arr;
  wchar_t la[MAX_PATH]{}; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
  if (!n || n >= MAX_PATH) return arr;
  std::wstring wp = std::wstring(la) + L"\\Microsoft\\Windows\\Notifications\\wpndatabase.db";
  if (GetFileAttributesW(wp.c_str()) == INVALID_FILE_ATTRIBUTES) return arr;
  int u8n = WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (u8n <= 1) return arr;
  std::string u8p(u8n - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, u8p.data(), u8n, nullptr, nullptr);
  void* db = nullptr;
  if (fnOpen(u8p.c_str(), &db, 1 /*SQLITE_OPEN_READONLY*/, nullptr) != 0 || !db) {
    if (db) fnClose(db);
    return arr;
  }
  FILETIME nft{}; GetSystemTimeAsFileTime(&nft);
  long long nowFt = ((long long)nft.dwHighDateTime << 32) | (long long)nft.dwLowDateTime;
  const char* sql =
    "SELECT n.Id, h.PrimaryId, CAST(n.Payload AS TEXT), n.ArrivalTime, n.ExpiryTime "
    "FROM Notification n JOIN NotificationHandler h ON n.HandlerId = h.RecordId "
    "WHERE n.Type = 'toast' ORDER BY n.ArrivalTime DESC LIMIT 40";
  void* stmt = nullptr;
  if (fnPrep(db, sql, -1, &stmt, nullptr) == 0 && stmt) {
    while (fnStep(stmt) == 100 && arr.size() < 25) {
      long long id = fnInt64(stmt, 0);
      long long arrFt = fnInt64(stmt, 3);
      long long expFt = fnInt64(stmt, 4);
      if (expFt > 0 && expFt <= nowFt) continue;
      const char* appRaw = (const char*)fnText(stmt, 1);
      const char* xmlRaw = (const char*)fnText(stmt, 2);
      if (!appRaw || !xmlRaw) continue;
      auto texts = ExtractXmlTexts(xmlRaw);
      if (texts.empty()) continue;
      std::string appId = appRaw;
      std::string app = appRaw;
      size_t bang = app.find('!'); if (bang != std::string::npos) app = app.substr(0, bang);
      size_t under = app.rfind('_');
      if (under != std::string::npos && under > 0 && app.size() - under >= 10) app = app.substr(0, under);
      size_t dot = app.rfind('.'); if (dot != std::string::npos && app.size() - dot > 2) app = app.substr(dot + 1);
      long long timeMs = arrFt > 116444736000000000LL ? (arrFt - 116444736000000000LL) / 10000LL : 0;
      std::string title = texts[0];
      std::string body;
      for (size_t i = 1; i < texts.size(); i++) { if (!body.empty()) body += " "; body += texts[i]; }
      arr.push_back(Json{{"id", id}, {"app", app}, {"appId", appId}, {"title", title}, {"body", body}, {"timeMs", timeMs}});
    }
    fnFin(stmt);
  }
  fnClose(db);
  return arr;
}
}  // namespace

void Services::handlers() {
  bus_.on("notif:list", [](IWin&, const Json&, Reply r) { r(ReadWpnToasts()); });
  // the program's own icon for the banner, asked for once per program
  bus_.on("notif:icon", [](IWin&, const Json& a, Reply r) {
    Json v = a.is_array() && !a.empty() ? a[0] : a;
    static std::map<std::string, std::string> cache; static std::unique_ptr<dgn::dock::DockOs> os = dgn::dock::MakeWindowsDockOs();
    if (!v.is_string()) { r(""); return; }
    const std::string id = v.get<std::string>();
    auto it = cache.find(id);
    if (it == cache.end()) it = cache.emplace(id, os->iconDataUrl("shell:AppsFolder\\" + id, 0)).first;
    r(it->second);
  });
  bus_.on("ime:list", [this](IWin&, const Json&, Reply r) { r(sys_.imeList()); });
  bus_.on("sys:user", [this](IWin&, const Json&, Reply r) { r(sys_.userName()); });
  bus_.on("fg:get", [this](IWin& w, const Json&, Reply r) { if (hooks_.pageAsked) hooks_.pageAsked(w); r(fgInfo()); });
  bus_.on("media:last", [this](IWin&, const Json&, Reply r) { r(lastMedia_); });
  bus_.on("priv:get", [this](IWin&, const Json&, Reply r) { r(privacy_); });
  bus_.on("priv:apps", [this](IWin&, const Json&, Reply r) { r(privApps()); });
  bus_.on("vol:get", [this](IWin&, const Json&, Reply r) { r(sysVol_); });
  bus_.on("sessions:get", [this](IWin&, const Json&, Reply r) { r(sessions_); });
  bus_.on("out:list", [this](IWin&, const Json&, Reply r) { r(audio_.devices()); });
  bus_.on("out:set", [this](IWin&, const Json& a, Reply r) {
    Json id = arg0(a); static const std::regex ok("^\\{[0-9.]+\\}\\.\\{[0-9a-fA-F-]+\\}$");
    r(id.is_string() && std::regex_match(id.get<std::string>(), ok) ? audio_.setDevice(id.get<std::string>()) : Json::array());
  });
  bus_.on("bright:get", [this](IWin&, const Json&, Reply r) { r(sys_.brightGet()); });
  bus_.on("net:info", [this](IWin&, const Json&, Reply r) { r(sys_.netInfo()); });
  bus_.on("net:wifi", [this](IWin&, const Json& a, Reply r) { r(sys_.wifi(arg0(a))); });
  bus_.on("net:bt", [this](IWin&, const Json& a, Reply r) { r(sys_.bluetooth(arg0(a))); });
  bus_.on("startup:list", [this](IWin&, const Json&, Reply r) { r(sys_.startupList()); });
  bus_.on("startup:action", [this](IWin&, const Json& a, Reply r) { r(sys_.startupAction(arg0(a))); });

  bus_.onSend("media:cmd", [this](IWin&, const Json& a) { Json c = arg0(a); if (c.is_string()) { auto s = c.get<std::string>(); if (s == "playpause" || s == "next" || s == "prev" || (s.size() < 24 && s.rfind("seek:", 0) == 0)) media_.command(s); } });
  bus_.onSend("media:open", [this](IWin&, const Json& a) {
    Json i = arg0(a); if (!i.is_object()) return;
    sys_.openMedia(i.value("title", std::string()), i.value("app", std::string()));
  });
  bus_.onSend("vol:set", [this](IWin&, const Json& a) { audio_.setVol(std::max(0.0, std::min(1.0, num(arg0(a))))); });
  bus_.onSend("mute:set", [this](IWin&, const Json& a) { audio_.setMute(num(arg0(a)) != 0); });
  bus_.onSend("appvol:set", [this](IWin&, const Json& a) { Json k = arg0(a); if (k.is_string()) audio_.setAppVol(k.get<std::string>(), std::max(0.0, std::min(1.0, num(argN(a, 1))))); });
  bus_.onSend("appmute:set", [this](IWin&, const Json& a) { Json k = arg0(a); if (k.is_string()) audio_.setAppMute(k.get<std::string>(), num(argN(a, 1)) != 0); });
  bus_.onSend("bright:set", [this](IWin&, const Json& a) { brightVal_ = std::max(0, std::min(100, (int)std::lround(num(arg0(a))))); brightDue_ = fastN_ + 3; });  // debounced 150 ms
  bus_.onSend("startup:open", [this](IWin&, const Json& a) { Json e = arg0(a); if (e.is_string()) sys_.startupOpen(W(e.get<std::string>())); });
  bus_.onSend("sys:open", [this](IWin&, const Json& a) {
    Json w = arg0(a); if (!w.is_string()) return; std::string s = w.get<std::string>();
    static const std::regex ms("^ms-settings:[a-z-]*$");
    if (s == "quick") sys_.pressWinCombo(0x41); else if (s == "notify") sys_.pressWinCombo(0x4E); else if (s == "start") sys_.pressWinKey();
    else if (s == "desktop") sys_.pressWinCombo(0x44);   // Win+D: show the desktop, again to bring the windows back
    else if (s == "snip") sys_.openUrl(L"ms-screenclip:");
    else if (s == "wififlyout") sys_.openUrl(L"ms-availablenetworks:");
    else if (s == "emoji") sys_.pressWinCombo(VK_OEM_PERIOD);
    else if (s == "osk") sys_.openOsk();
    else if (s == "keyboard") sys_.openUrl(L"ms-settings:typing");
    else if (std::regex_match(s, ms)) sys_.openUrl(W(s));
  });
  bus_.onSend("ime:toggle", [this](IWin&, const Json& a) {
    Json w = arg0(a); if (w.is_string() && w.get<std::string>() == "lang") sys_.pressWinCombo(0x20); else sys_.toggleImeMode();  // Win+Space cycles the layouts
    imeDue_ = fastN_ + 3;
  });
  bus_.onSend("ime:select", [this](IWin&, const Json& a) {
    Json h = arg0(a); Json n = argN(a, 1);
    sys_.imeSelect(h.is_string() ? h.get<std::string>() : std::string(), n.is_number() ? (int)n.get<double>() : -1);
    imeDue_ = fastN_ + 3;
  });
  bus_.onSend("menubar:menu", [this](IWin& w, const Json&) { if (hooks_.showBarMenu) hooks_.showBarMenu(w.hwnd()); });
  bus_.onSend("menubar:menu:do", [this](IWin&, const Json& a) {
    Json v = arg0(a);
    if (v.is_string() && hooks_.barMenuDo) hooks_.barMenuDo(v.get<std::string>());
  });
}
}  // namespace dgn::s3

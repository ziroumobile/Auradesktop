// Fakes for selftest_step3: a fake desktop (displays, z-order, cursor, timers with virtual time), fake windows / bus / glass, fake system data.
#pragma once
#include "../../src/kinds/menubar/env.h"
#include "../../src/kinds/menubar/services.h"
#include <map>
#include <set>
#include <deque>

namespace fk {
using namespace dgn;
using namespace dgn::s3;

struct FakeWin : IWin {
  int64_t disp = 0; HWND h = nullptr; Rect b{}; bool shown_ = false, alive_ = true; std::vector<Rect> hits;
  std::vector<std::pair<std::string, Json>> sent; std::string kind;
  std::function<void(Rect)> onBounds; std::function<void(const std::string&, const Json&)> sink;
  std::vector<Rect> boundsHistory;
  int64_t displayId() const override { return disp; }
  HWND hwnd() const override { return h; }
  void setBoundsPx(Rect r) override { b = r; boundsHistory.push_back(r); if (onBounds) onBounds(r); }
  Rect boundsPx() const override { return b; }
  void show() override { shown_ = true; }
  void hide() override { shown_ = false; }
  bool shown() const override { return shown_; }
  void send(const std::string& ch, const Json& p) override { sent.emplace_back(ch, p); if (sink) sink(ch, p); }
  std::vector<Rect> hitRectsDip() const override { return hits; }
  bool alive() const override { return alive_; }
  int count(const std::string& ch) const { int n = 0; for (auto& s : sent) if (s.first == ch) n++; return n; }
  const Json* last(const std::string& ch) const { for (auto it = sent.rbegin(); it != sent.rend(); ++it) if (it->first == ch) return &it->second; return nullptr; }
};

struct FakeGlass : IGlass {
  struct B { std::string kind; Rect px{}; double rad = 0; HWND under = nullptr; bool shown = false, destroyed = false; int places = 0; };
  std::map<int, B> m; int next = 1; std::vector<std::string> log;
  int create(const std::string& k) override { int id = next++; m[id].kind = k; log.push_back("create " + k); return id; }
  void place(int id, Rect px, double r, HWND u) override { auto& b = m[id]; b.px = px; b.rad = r; b.under = u; b.places++; log.push_back("place " + b.kind); }
  void show(int id, bool on) override { m[id].shown = on; log.push_back(std::string(on ? "show " : "hide ") + m[id].kind); }
  void destroy(int id) override { m[id].destroyed = true; m[id].shown = false; log.push_back("destroy " + m[id].kind); }
  int live(const std::string& kind) const { int n = 0; for (auto& [i, b] : m) if (b.kind == kind && !b.destroyed) n++; return n; }
  int shownCount(const std::string& kind) const { int n = 0; for (auto& [i, b] : m) if (b.kind == kind && b.shown && !b.destroyed) n++; return n; }
  const B* find(const std::string& kind) const { for (auto& [i, b] : m) if (b.kind == kind && !b.destroyed) return &b; return nullptr; }
};

struct FakeEnv : IEnv {
  std::vector<Display> disp; int64_t targetId = 1; std::vector<Platform::ZWin> z; SettingsWin st; std::set<int64_t> fs; POINT cur{500, 500}; bool down = false;
  std::map<std::string, Json> cfgm; FakeGlass fg; std::vector<std::shared_ptr<FakeWin>> wins; std::vector<std::string> logs;
  std::vector<std::string> reserved; int nextH = 0x1000;
  struct Timer { int id, ms; std::function<void()> fn; long long due; bool dead; };
  std::vector<Timer> timers; int nextT = 1; long long now = 0;
  std::function<std::shared_ptr<FakeWin>(const std::string&, int64_t, Rect, const std::string&)> factory;
  std::vector<Display> displays() override { return disp; }
  Display target() override { for (auto& d : disp) if (d.id == targetId) return d; return disp.front(); }
  std::shared_ptr<IWin> createWindow(const std::string& kind, int64_t id, Rect px, const std::string& page) override {
    std::shared_ptr<FakeWin> w = factory ? factory(kind, id, px, page) : std::make_shared<FakeWin>();
    w->kind = kind; w->disp = id; w->b = px; w->h = (HWND)(uintptr_t)(nextH++); wins.push_back(w); return w;
  }
  void destroyWindow(const std::shared_ptr<IWin>& w) override { static_cast<FakeWin*>(w.get())->alive_ = false; }
  std::vector<Platform::ZWin> zWindows() override { return z; }
  SettingsWin settings() override { return st; }
  bool fullscreenOn(int64_t id) override { return fs.count(id) > 0; }
  void reserveTop(HWND h, Rect rc, int hp) override { reserved.push_back("reserve " + std::to_string((uintptr_t)h) + " h=" + std::to_string(hp) + " y=" + std::to_string(rc.y) + " w=" + std::to_string(rc.w)); }
  void releaseBar(HWND h) override { reserved.push_back("release " + std::to_string((uintptr_t)h)); }
  POINT cursor() override { return cur; }
  bool leftDown() override { return down; }
  Json cfg(const std::string& k) override { auto it = cfgm.find(k); return it == cfgm.end() ? Json(nullptr) : it->second; }
  int every(int ms, std::function<void()> fn) override { int id = nextT++; timers.push_back({id, ms, std::move(fn), now + ms, false}); return id; }
  void cancel(int id) override { for (auto& t : timers) if (t.id == id) t.dead = true; }
  IGlass& glass() override { return fg; }
  void log(const std::string& s) override { logs.push_back(s); }
  int activeTimers(int ms = -1) const { int n = 0; for (auto& t : timers) if (!t.dead && (ms < 0 || t.ms == ms)) n++; return n; }
  void advance(int ms) {  // virtual time: fire every due timer in order
    long long end = now + ms;
    while (true) {
      Timer* best = nullptr; for (auto& t : timers) if (!t.dead && t.due <= end && (!best || t.due < best->due)) best = &t;
      if (!best) break; now = best->due; best->due += best->ms; auto fn = best->fn; fn();
    }
    now = end;
  }
};

inline Display MakeDisplay(int64_t id, int x, int y, int w, int h, double scale, bool primary, int mon) {
  Display d{}; d.id = id; d.bounds = Rect{x, y, w, h}; d.workArea = Rect{x, y, w, h - 40}; d.scale = scale; d.primary = primary; d.mon = (HMONITOR)(uintptr_t)mon; return d;
}
inline Platform::ZWin MakeZ(int h, int mon, bool max, bool main, const wchar_t* exe = L"c:\\app\\a.exe") {
  Platform::ZWin z{}; z.h = (HWND)(uintptr_t)h; z.mon = (HMONITOR)(uintptr_t)mon; z.max = max; z.main = main; z.exe = exe; z.cls = L"X"; return z;
}

struct FakeBus : IBus {
  std::map<std::string, Fn> inv; std::map<std::string, SendFn> snd;
  struct Ev { std::string kind, ch; Json p; }; std::vector<Ev> events; std::function<void(const Ev&)> sink;
  std::vector<FakeWin*> wins;
  void on(const std::string& ch, Fn f) override { inv[ch] = std::move(f); }
  void onSend(const std::string& ch, SendFn f) override { snd[ch] = std::move(f); }
  void broadcast(const std::string& kind, const std::string& ch, const Json& p) override { events.push_back({kind, ch, p}); if (sink) sink(events.back()); }
  void broadcastAll(const std::string& ch, const Json& p) override { events.push_back({"*", ch, p}); if (sink) sink(events.back()); }
  Json call(const std::string& ch, IWin& w, const Json& args) { Json out; bool got = false; auto it = inv.find(ch); if (it == inv.end()) return Json("NOHANDLER"); it->second(w, args, [&](const Json& r) { out = r; got = true; }); return got ? out : Json("NOREPLY"); }
  void send(const std::string& ch, IWin& w, const Json& args) { auto it = snd.find(ch); if (it != snd.end()) it->second(w, args); }
  int count(const std::string& ch) const { int n = 0; for (auto& e : events) if (e.ch == ch) n++; return n; }
  const Ev* last(const std::string& ch) const { for (auto it = events.rbegin(); it != events.rend(); ++it) if (it->ch == ch) return &*it; return nullptr; }
};

struct FakeSys : ISys {
  std::optional<FgInfo> fgv; std::optional<ImeState> ime; std::vector<std::string> calls; Json net = Json{{"ssid", "Home"}, {"signal", 80}}, startup = Json::array(), bright = nullptr;
  std::map<std::wstring, std::wstring> targets; int pushed = 0; Rect lastPush{}; int lastLine = 0;
  std::optional<FgInfo> foreground() override { return fgv; }
  std::optional<ImeState> inputMethod() override { return ime; }
  void toggleImeMode() override { calls.push_back("toggleIme"); }
  void pressWinCombo(int vk) override { calls.push_back("combo " + std::to_string(vk)); }
  void pressWinKey() override { calls.push_back("winkey"); }
  void openUrl(const std::wstring& u) override { calls.push_back("url " + U8x(u)); }
  Json netInfo() override { return net; }
  Json startupList() override { return startup; }
  void startupOpen(const std::wstring& e) override { calls.push_back("startupOpen " + U8x(e)); }
  bool startupAction(const Json& req) override { calls.push_back("startupAction " + req.dump()); return true; }
  Json brightGet() override { return bright; }
  void brightSet(int v) override { calls.push_back("bright " + std::to_string(v)); }
  int pushBelow(Rect d, int line) override { pushed++; lastPush = d; lastLine = line; return 0; }
  std::wstring resolveTarget(const std::wstring& p) override { auto it = targets.find(p); if (it != targets.end()) return it->second; std::wstring r = p; for (auto& c : r) c = (wchar_t)towlower(c); return r; }
  void openMedia(const std::string& t, const std::string& a) override { calls.push_back("openMedia " + t + "|" + a); }
  void launchPackaged(const std::wstring& a) override { calls.push_back("launch " + U8x(a)); }
  static std::string U8x(const std::wstring& s) { std::string r; for (wchar_t c : s) r += c < 128 ? (char)c : '?'; return r; }
};

struct FakeAudio : IAudio {
  double v = 0.4; bool m = false; double pk = 0; Json sess = Json::array(); Json devs = Json::array(); std::vector<std::string> calls; bool has = true;
  bool vol(double& vv, bool& mm) override { if (!has) return false; vv = v; mm = m; return true; }
  void setVol(double x) override { v = x; calls.push_back("vol " + std::to_string(x)); }
  void setMute(bool x) override { m = x; calls.push_back(std::string("mute ") + (x ? "1" : "0")); }
  Json sessions() override { return sess; }
  void setAppVol(const std::string& k, double x) override { calls.push_back("appvol " + k + " " + std::to_string(x)); }
  void setAppMute(const std::string& k, bool x) override { calls.push_back("appmute " + k + (x ? " 1" : " 0")); }
  double peak() override { return pk; }
  Json devices() override { return devs; }
  Json setDevice(const std::string& id) override { calls.push_back("setdev " + id); return devs; }
};

struct FakeMedia : IMediaBackend {
  std::deque<Json> q; std::vector<std::string> cmds; bool started = false;
  void start() override { started = true; } void stop() override {}
  bool pop(Json& o) override { if (q.empty()) return false; o = q.front(); q.pop_front(); return true; }
  void command(const std::string& c) override { cmds.push_back(c); }
};

// ---- privacy: a fake registry tree, process table and names
struct FakeReg : IRegReader {
  std::map<std::wstring, std::vector<std::wstring>> kids; std::map<std::wstring, std::pair<uint64_t, uint64_t>> times;  // path -> (start, stop) FILETIME
  std::vector<std::wstring> subKeys(const std::wstring& p) override { auto it = kids.find(p); return it == kids.end() ? std::vector<std::wstring>{} : it->second; }
  std::optional<uint64_t> qword(const std::wstring& p, const std::wstring& n) override {
    auto it = times.find(p); if (it == times.end()) return std::nullopt; return n == L"LastUsedTimeStart" ? it->second.first : (n == L"LastUsedTimeStop" ? it->second.second : std::optional<uint64_t>());
  }
  static const std::wstring& base() { static std::wstring b = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\"; return b; }
  void add(const std::wstring& cap, const std::wstring& id, bool np, uint64_t start, uint64_t stop) {
    std::wstring root = base() + cap;
    if (np) { auto& k = kids[root]; if (std::find(k.begin(), k.end(), L"NonPackaged") == k.end()) k.push_back(L"NonPackaged"); kids[root + L"\\NonPackaged"].push_back(id); times[root + L"\\NonPackaged\\" + id] = {start, stop}; }
    else { kids[root].push_back(id); times[root + L"\\" + id] = {start, stop}; }
  }
};
struct FakeProcs : IProcs { std::map<std::wstring, std::vector<int64_t>> p; std::vector<int64_t> startsOf(const std::wstring& e) override { auto it = p.find(e); return it == p.end() ? std::vector<int64_t>{} : it->second; } };
struct FakeNames : INames { std::map<std::wstring, std::wstring> d; std::wstring fileDescription(const std::wstring& e) override { auto it = d.find(e); return it == d.end() ? L"" : it->second; } };
inline uint64_t MsToFt(int64_t ms) { return (uint64_t)(ms + 11644473600000LL) * 10000ULL; }
}  // namespace fk

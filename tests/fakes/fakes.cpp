#include "fakes.h"
#include "../../src/core/registry.h"
#include <cstdarg>
namespace fk {
static std::map<const Window*, FWin> g_w;
FWin& F(const Window* w) { return g_w[w]; }
std::map<std::string, Json> g_cfg; std::vector<std::function<void(const std::string&, const Json&)>> g_cfgCbs; std::vector<Display> g_displays; std::vector<Platform::ZWin> g_z; bool g_fullscreen = false; int g_toBottom = 0;
std::map<int, FGlass> g_glass; int g_glassNext = 1; std::map<std::string, Handler> g_inv; std::map<std::string, std::function<void(Window&, const Json&)>> g_snd; std::vector<std::string> g_log;
std::vector<std::tuple<std::string, std::string, Json>> g_bcast; std::vector<std::pair<int, std::function<void()>>> g_ticks; static std::vector<Window*> g_list;
void RunTicks(int ms) { auto t = g_ticks; for (auto& p : t) if (p.first == ms) p.second(); }
void Reset() { g_cfg.clear(); g_cfgCbs.clear(); g_z.clear(); g_fullscreen = false; g_toBottom = 0; g_glass.clear(); g_glassNext = 1; g_inv.clear(); g_snd.clear(); g_log.clear(); g_bcast.clear(); g_ticks.clear(); g_list.clear(); g_w.clear(); }
int Alive() { int n = 0; for (auto& kv : g_glass) if (kv.second.alive) n++; return n; }
}
using namespace fk;
namespace dgn {
std::vector<RegEntry>& Registry() { static std::vector<RegEntry> r; return r; }
struct Config::Impl {}; Config::Config() = default; Config::~Config() = default;
struct Window::Impl {}; Window::Window(std::unique_ptr<Impl> i) : p(std::move(i)) {} Window::~Window() = default;
struct Bridge::Impl {}; Bridge::Bridge() = default; Bridge::~Bridge() = default;
struct WindowManager::Impl {}; WindowManager::WindowManager() = default; WindowManager::~WindowManager() = default;
struct Platform::Impl {}; Platform::Platform() = default; Platform::~Platform() = default;
struct Glass::Impl {}; Glass::Glass() = default; Glass::~Glass() = default;
// ---- Config
Json Config::get(const std::string& k) const { auto it = g_cfg.find(k); return it == g_cfg.end() ? Json() : it->second; }
void Config::set(const std::string& k, const Json& v) { g_cfg[k] = v; auto cb = g_cfgCbs; for (auto& f : cb) f(k, v); }
int Config::onChange(std::function<void(const std::string&, const Json&)> f) { g_cfgCbs.push_back(std::move(f)); return (int)g_cfgCbs.size(); }
// ---- Window
const std::string& Window::kind() const { return F(this).kind; }
int64_t Window::displayId() const { return F(this).display; }
HWND Window::hwnd() const { return F(this).hwnd; }
void Window::setBoundsPx(Rect r) { auto& f = F(this); f.b = r; f.setBounds++; }
Rect Window::boundsPx() const { return F(this).b; }
void Window::show(bool) { F(this).shown = true; }
void Window::hide() { F(this).shown = false; }
void Window::setIgnoreMouse(bool b) { F(this).ign = b; }
void Window::setHitRects(const std::vector<Rect>&) {}
void Window::send(const std::string& ch, const Json& p) { auto& f = F(this); f.events.push_back({ch, p}); if (f.sink) f.sink(ch, p); }
void Window::eval(const std::wstring&) {}
bool Window::alive() const { return F(this).alive; }
// ---- Bridge
void Bridge::on(const std::string& ch, Handler h) { g_inv[ch] = std::move(h); }
void Bridge::onSend(const std::string& ch, std::function<void(Window&, const Json&)> h) { g_snd[ch] = std::move(h); }
void Bridge::broadcast(const std::string& kind, const std::string& ch, const Json& p) { g_bcast.push_back({kind, ch, p}); }
void Bridge::broadcastAll(const std::string& ch, const Json& p) { g_bcast.push_back({"*", ch, p}); }
// ---- WindowManager
Window* WindowManager::create(const std::string& kind, int64_t d, Rect b, const std::string&) { Window* w = new Window(nullptr); auto& f = F(w); f.kind = kind; f.display = d; f.b = b; g_list.push_back(w); return w; }
void WindowManager::destroy(Window* w) { F(w).alive = false; }
std::vector<Window*> WindowManager::all(const std::string& k) { std::vector<Window*> r; for (auto* w : g_list) if (F(w).kind == k) r.push_back(w); return r; }
Window* WindowManager::get(const std::string& k, int64_t) { auto a = all(k); return a.empty() ? nullptr : a[0]; }
std::vector<Display> WindowManager::displays() const { return g_displays; }
Display WindowManager::primaryDisplay() const { for (auto& d : g_displays) if (d.primary) return d; return g_displays[0]; }
Display WindowManager::targetDisplay() const {
  Json c = g_cfg.count("display") ? g_cfg["display"] : Json();
  if (c.is_number()) for (auto& d : g_displays) if (d.id == (int64_t)c.get<double>()) return d;
  return primaryDisplay();
}
int WindowManager::onDisplaysChanged(std::function<void()> f) { g_ticks.push_back({-1, std::move(f)}); return (int)g_ticks.size(); }
int WindowManager::onTick(int ms, std::function<void()> f) { g_ticks.push_back({ms, std::move(f)}); return (int)g_ticks.size(); }
// ---- Platform
std::vector<Platform::ZWin> Platform::zWindows() { return g_z; }
bool Platform::fullscreenOn(int64_t) { return g_fullscreen; }
bool Platform::maximisedFrontOn(int64_t) { return false; }
std::wstring Platform::foregroundExe() { return L""; }
void Platform::sendToBottom(HWND) { g_toBottom++; }
void Platform::reserveTop(HWND, Rect, int) {}
void Platform::releaseBar(HWND) {}
void Platform::excludeFromCapture(HWND, bool) {}
// ---- Glass
int Glass::create(const std::string& kind) { int id = g_glassNext++; g_glass[id].kind = kind; return id; }
void Glass::place(int id, Rect px, double radius, HWND under) { auto& g = g_glass[id]; g.r = px; g.radius = radius; g.under = under; g.places++; }
void Glass::show(int id, bool on) { g_glass[id].shown = on; }
void Glass::destroy(int id) { g_glass[id].alive = false; }
// ---- Log
void Log::d(const char* fmt, ...) { char b[512]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); g_log.push_back(b); }
}

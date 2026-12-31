#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "internal.h"

namespace fs = std::filesystem;
namespace dgn {
struct Config::Impl {
  std::string path, sysRoot; Json cfg; std::vector<std::pair<int, std::function<void(const std::string&, const Json&)>>> ls; int next = 1;
};
Config::Config() : p(new Impl) {}
Config::~Config() = default;

namespace {
Json Pin(const char* n, const std::string& t) { return Json{{"name", n}, {"target", t}}; }
}  // namespace

// Same keys and defaults as DEFAULTS in the Electron main.js.
Json ConfigDefaults(const std::string& sys) {
  Json d = Json::object();
  d["pinned"] = Json::array({Pin("File Explorer", sys + "\\explorer.exe"), Pin("Notepad", sys + "\\System32\\notepad.exe"), Pin("Calculator", sys + "\\System32\\calc.exe")});
  d["todos"] = Json::array(); d["countdowns"] = Json::array();
  d["taskbar"] = "off"; d["taskbarColor"] = "#202020"; d["taskbarAlpha"] = 60;
  d["dockSize"] = 52; d["dockMagnify"] = true; d["dockRunning"] = true; d["dockPreview"] = true;
  d["widgetCards"] = Json{{"clock", true}, {"calendar", true}, {"todo", true}, {"countdown", true}}; d["widgetsSide"] = "right";
  d["islandPeek"] = true; d["islandClock"] = false; d["islandPrivacy"] = true;
  d["display"] = "primary";
  d["hideTaskbar"] = true; d["tbPrev"] = nullptr;
  d["dockBottom"] = 6; d["dockExtras"] = true; d["dockFromTaskbar"] = true; d["dockAll"] = true; d["dockDisplay"] = "follow"; d["dockAutoHide"] = false;
  d["dockShowFs"] = false; d["dockShowMax"] = true;
  d["uiTheme"] = "gaussian"; d["showMenubar"] = true; d["hideFromCapture"] = false; d["menubarHideMax"] = true; d["menubarSafe"] = true; d["menubarClear"] = true;
  d["showWidgets"] = false; d["showDock"] = true; d["showIsland"] = true;
  d["dockGap"] = 8; d["dockPos"] = "bottom"; d["dockAlign"] = "center";
  d["dockReflect"] = false; d["dockReflectScale"] = 50; d["dockReflectOpacity"] = 50;
  d["dockMaterial"] = "glass"; d["dockRadius"] = 22;
  d["glassThickness"] = 20; d["glassDist"] = 0.05; d["glassIor"] = 1.4; d["glassDispersion"] = 7;
  d["glassTint"] = "#ffffff"; d["glassTintAlpha"] = 0; d["glassBlur"] = 1; d["glassBlurEdge"] = true;
  d["glassLightIntensity"] = 35; d["glassLightAngle"] = 135;
  d["glassReflect"] = 20; d["glassReflectSharp"] = 50;
  d["glassBorderWidth"] = 1; d["glassBorderAlpha"] = 24;
  d["glassShadow"] = 28; d["glassShadowSpread"] = 16;
  d["dockGenie"] = false; d["dockStartBtn"] = true; d["dockBadges"] = true;
  d["startPanel"] = false;
  d["launchpadEnabled"] = false; d["launchpadShowInDock"] = false; d["launchpadScale"] = 100; d["launchpadIconScale"] = 100;
  d["dblClickHideIcons"] = false;
  d["islandSize"] = "md"; d["islandWidth"] = 100; d["islandDisplay"] = "follow"; d["islandExpandMode"] = "click"; d["islandHideMax"] = true; d["islandShowFs"] = false; d["islandShowMax"] = false;
  d["islandHoverDelay"] = 0.3; d["islandSpeed"] = "normal"; d["islandBounce"] = "normal";
  d["widgetsLocked"] = false; d["widgetsPos"] = nullptr;
  d["menubarItems"] = Json{{"logo", true}, {"app", true}, {"weather", true}, {"bt", true}, {"bat", true}, {"ime", true}, {"media", true}, {"tray", true}, {"vol", true}, {"net", true}, {"search", true}, {"dnd", true}, {"cc", true}};
  d["menubarImeShowName"] = false;
  d["menubarClockFmt"] = "default";
  d["menubarPos"] = "top";
  d["menubarPins"] = Json::array();
  d["dockNotifAlert"] = true;
  d["dnd"] = false;
  d["dockNotifColor"] = "orange";
  d["dockStartAura"] = false;
  d["islandVolSlider"] = false;
  d["islandDarkBorder"] = true;
  d["wpEnabled"] = false;
  d["wpActiveId"] = "";
  d["wpPaused"] = false;
  d["wpDisplay"] = "all";
  d["wpFit"] = "cover";
  d["wpVolume"] = 0;
  d["wpMuted"] = true;
  d["wpSpeed"] = 1.0;
  d["wpPauseFs"] = true;
  d["wpPauseMax"] = true;
  d["wpMouse"] = true;
  d["wpLibrary"] = Json::array();
  d["language"] = "en";
  return d;
}

static bool ReadAll(const std::string& p, std::string& out) { std::ifstream f(fs::u8path(p), std::ios::binary); if (!f) return false; std::ostringstream s; s << f.rdbuf(); out = s.str(); return true; }
static bool Save(Config::Impl& c) {
  try {
    fs::path p = fs::u8path(c.path); fs::create_directories(p.parent_path()); fs::path tmp = p; tmp += L".tmp";
    { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f) return false; std::string s = c.cfg.dump(2); f.write(s.data(), (std::streamsize)s.size()); f.flush(); if (!f) return false; }
    return MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
  } catch (...) { return false; }
}
static void Normalize(Config::Impl& c, bool persist) {
  int ds = c.cfg.value("dockSize", 0); if (!c.cfg["dockSize"].is_number() || ds == 0) ds = 52;
  c.cfg["dockSize"] = std::max(36, std::min(54, ds));                    // 54 px is the largest size offered
  if (!c.cfg.value("capturableV1", false)) { c.cfg["hideFromCapture"] = false; c.cfg["capturableV1"] = true; if (persist) Save(c); }   // the UI shows up in screenshots by default
}

// ---- used by main / selftest (not part of the contract)
void ConfigInit(Config& c, const std::string& path, const std::string& sysRoot) { c.p->path = path; c.p->sysRoot = sysRoot; c.p->cfg = ConfigDefaults(sysRoot); Normalize(*c.p, false); }
bool ConfigFileExists(Config& c) { std::error_code ec; return fs::exists(fs::u8path(c.p->path), ec); }
bool ConfigLoad(Config& c) {
  std::string t; if (!ReadAll(c.p->path, t)) return false;
  Json j = Json::parse(t, nullptr, false); if (j.is_discarded() || !j.is_object()) { Log::d("config unreadable, using defaults: " + c.p->path); return false; }
  c.p->cfg = ConfigDefaults(c.p->sysRoot); for (auto it = j.begin(); it != j.end(); ++it) c.p->cfg[it.key()] = it.value();
  Normalize(*c.p, true); return true;
}
// One-time import of the Electron app's config.json: the file is only READ. Returns the number of keys copied.
int ConfigImport(Config& c, const std::string& electronPath) {
  std::string t; if (!ReadAll(electronPath, t)) return 0;
  if (t.compare(0, 3, "\xEF\xBB\xBF") == 0) t = t.substr(3);
  Json j = Json::parse(t, nullptr, false); if (j.is_discarded() || !j.is_object()) { Log::d("electron config unreadable: " + electronPath); return 0; }
  c.p->cfg = ConfigDefaults(c.p->sysRoot); int n = 0;
  for (auto it = j.begin(); it != j.end(); ++it, ++n) c.p->cfg[it.key()] = it.value();
  Normalize(*c.p, false); Save(*c.p); return n;
}

Json Config::get(const std::string& k) const { auto it = p->cfg.find(k); return it == p->cfg.end() ? Json(nullptr) : *it; }
Json Config::all() const { return p->cfg; }
bool Config::getBool(const std::string& k, bool def) const { auto it = p->cfg.find(k); if (it == p->cfg.end() || it->is_null()) return def; return it->is_boolean() ? it->get<bool>() : (it->is_number() ? it->get<double>() != 0 : def); }
int Config::getInt(const std::string& k, int def) const { auto it = p->cfg.find(k); return it != p->cfg.end() && it->is_number() ? (int)it->get<double>() : def; }
std::string Config::getStr(const std::string& k, const std::string& def) const { auto it = p->cfg.find(k); return it != p->cfg.end() && it->is_string() ? it->get<std::string>() : def; }
std::string Config::path() const { return p->path; }
void Config::setQuiet(const std::string& k, const Json& v) { p->cfg[k] = v; Save(*p); }
void Config::set(const std::string& k, const Json& v) {
  p->cfg[k] = v; Save(*p);
  auto copy = p->ls; const Json val = p->cfg[k];
  for (auto& l : copy) { try { l.second(k, val); } catch (const std::exception& e) { Log::d("config listener threw for %s: %s", k.c_str(), e.what()); } catch (...) { Log::d("config listener threw for " + k); } }
}
int Config::onChange(std::function<void(const std::string&, const Json&)> f) { int id = p->next++; p->ls.emplace_back(id, std::move(f)); return id; }
void Config::removeListener(int id) { p->ls.erase(std::remove_if(p->ls.begin(), p->ls.end(), [&](auto& e) { return e.first == id; }), p->ls.end()); }
}  // namespace dgn

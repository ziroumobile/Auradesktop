#include "store.h"
#include <windows.h>
#include <fstream>
#include <sstream>

namespace dgn::wd {
namespace {
bool IsDate(const std::string& s) { if (s.size() != 10) return false; for (int i = 0; i < 10; i++) { if (i == 4 || i == 7) { if (s[i] != '-') return false; } else if (!isdigit((unsigned char)s[i])) return false; } return true; }
}
FileKv::FileKv(std::wstring p) : path_(std::move(p)) {}
void FileKv::load() {
  if (loaded_) return; loaded_ = true; doc_ = J::object();
  std::ifstream f(path_, std::ios::binary); if (!f) return; std::stringstream ss; ss << f.rdbuf(); std::string t = ss.str();
  if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB) t.erase(0, 3);
  try { J d = J::parse(t); if (d.is_object()) doc_ = d; } catch (...) {}
}
void FileKv::save() {
  std::wstring tmp = path_ + L".tmp"; size_t p = path_.find_last_of(L"\\/"); if (p != std::wstring::npos) CreateDirectoryW(path_.substr(0, p).c_str(), nullptr);
  { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f) return; f << doc_.dump(2); }
  MoveFileExW(tmp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
J FileKv::get(const std::string& k) { load(); return doc_.contains(k) ? doc_[k] : J(); }
void FileKv::set(const std::string& k, const J& v) { load(); doc_[k] = v; save(); }

J DefaultCards() { J c = J::object(); c["clock"] = true; c["calendar"] = true; c["weather"] = true; c["perf"] = true; c["music"] = true; c["todo"] = true; c["countdown"] = true; return c; }
J NormaliseTodos(const J& v) {
  J out = J::array(); if (!v.is_array()) return out;
  for (auto& e : v) if (e.is_object() && At(e,"text").is_string()) { J t = J::object(); t["text"] = At(e,"text").get<std::string>(); t["done"] = At(e,"done").is_boolean() && At(e,"done").get<bool>(); out.push_back(t); }
  return out;
}
J NormaliseCountdowns(const J& v) {
  J out = J::array(); if (!v.is_array()) return out;
  for (auto& e : v) if (e.is_object() && At(e,"name").is_string() && At(e,"date").is_string() && IsDate(At(e,"date").get<std::string>())) { J c = J::object(); c["name"] = At(e,"name").get<std::string>(); c["date"] = At(e,"date").get<std::string>(); out.push_back(c); }
  return out;
}
J NormaliseCards(const J& v) {
  J out = DefaultCards(); if (!v.is_object()) return out;
  for (const char* k : {"clock", "calendar", "weather", "perf", "music", "todo", "countdown"}) if (At(v,k).is_boolean()) out[k] = At(v,k).get<bool>();   // the page treats only `false` as hidden
  return out;
}
int WidgetStore::ImportElectron(const std::string& text) {
  J d; try { std::string t = text; if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB) t.erase(0, 3); d = J::parse(t); } catch (...) { return 0; }
  if (!d.is_object()) return 0; int n = 0;
  if (At(d,"todos").is_array()) { setTodos(At(d,"todos")); n++; }
  if (At(d,"countdowns").is_array()) { setCountdowns(At(d,"countdowns")); n++; }
  if (At(d,"widgetCards").is_object()) { setCards(At(d,"widgetCards")); n++; }
  if (At(d,"widgetsSide").is_string()) { kv_.set("widgetsSide", At(d,"widgetsSide").get<std::string>() == "left" ? "left" : "right"); n++; }
  return n;
}
void WidgetStore::SeedDefaults() {
  if (!kv_.get("todos").is_array()) kv_.set("todos", J::array());
  if (!kv_.get("countdowns").is_array()) kv_.set("countdowns", J::array());
  if (!kv_.get("widgetCards").is_object()) kv_.set("widgetCards", DefaultCards());
}
}  // namespace dgn::wd

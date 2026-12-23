// The widget data (todo list, countdowns, which cards are shown): the same JSON shape as the Electron app's config.json, so it can be imported.
//   "todos": [{"text": "...", "done": false}], "countdowns": [{"name": "...", "date": "YYYY-MM-DD"}], "widgetCards": {"clock": true, ...}, "widgetsSide": "right"
// The store sits on a tiny key/value seam: in the app the seam is the shared Config (the pages read/write these keys through cfg:get / cfg:set),
// in the self-test (and as a stand-alone file) it is a JSON file in the data dir.
#pragma once
#include <functional>
#include <string>
#include <nlohmann/json.hpp>

namespace dgn::wd {
using J = nlohmann::json;
// read-only member access that is safe on the real nlohmann (const operator[] on a missing key is undefined there)
inline const J& At(const J& o, const char* k) { static const J nul; return o.is_object() && o.contains(k) ? o.at(k) : nul; }
struct IKv { virtual ~IKv() = default; virtual J get(const std::string& k) = 0; virtual void set(const std::string& k, const J& v) = 0; };

class FileKv : public IKv {            // widgets.json in the data dir, written atomically (temp file + rename)
 public:
  explicit FileKv(std::wstring path);
  J get(const std::string& k) override;
  void set(const std::string& k, const J& v) override;
  const std::wstring& path() const { return path_; }
 private:
  void load(); void save();
  std::wstring path_; J doc_ = J::object(); bool loaded_ = false;
};

J DefaultCards();                      // all four cards on
J NormaliseTodos(const J& v);          // keeps {text:string, done:bool}, drops the rest
J NormaliseCountdowns(const J& v);     // keeps {name:string, date:YYYY-MM-DD}
J NormaliseCards(const J& v);          // the four known keys, each defaulting to true

class WidgetStore {
 public:
  explicit WidgetStore(IKv& kv) : kv_(kv) {}
  J todos() { return NormaliseTodos(kv_.get("todos")); }
  J countdowns() { return NormaliseCountdowns(kv_.get("countdowns")); }
  J cards() { return NormaliseCards(kv_.get("widgetCards")); }
  std::string side() { auto s = kv_.get("widgetsSide"); return s.is_string() && s.get<std::string>() == "left" ? "left" : "right"; }
  void setTodos(const J& v) { kv_.set("todos", NormaliseTodos(v)); }
  void setCountdowns(const J& v) { kv_.set("countdowns", NormaliseCountdowns(v)); }
  void setCards(const J& v) { kv_.set("widgetCards", NormaliseCards(v)); }
  // Import from an Electron config.json text (todos, countdowns, widgetCards, widgetsSide); keys that are missing are left alone. Returns the number of keys taken.
  int ImportElectron(const std::string& configJson);
  // make sure the keys exist (an empty list is a value, null is not): so cfg:get never answers null for them
  void SeedDefaults();
 private:
  IKv& kv_;
};
}  // namespace dgn::wd

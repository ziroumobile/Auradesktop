// MINIMAL STAND-IN for nlohmann/json (only the subset the widgets/wallpaper code uses). The build puts the real package first on the include path
// when it exists, so this file is only used when the NuGet package is not installed. Test-only: never shipped.
#pragma once
#include <cstdint>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
namespace nlohmann {
class json {
 public:
  enum class T { null, boolean, number, string, array, object };
  json() = default;
  json(std::nullptr_t) {}
  json(bool v) : t_(T::boolean), b_(v) {}
  json(int v) : t_(T::number), n_(v) {}
  json(long v) : t_(T::number), n_((double)v) {}
  json(long long v) : t_(T::number), n_((double)v) {}
  json(unsigned v) : t_(T::number), n_(v) {}
  json(double v) : t_(T::number), n_(v) {}
  json(const char* v) : t_(T::string), s_(v) {}
  json(const std::string& v) : t_(T::string), s_(v) {}
  static json object() { json j; j.t_ = T::object; return j; }
  static json array() { json j; j.t_ = T::array; return j; }
  bool is_null() const { return t_ == T::null; }
  bool is_boolean() const { return t_ == T::boolean; }
  bool is_number() const { return t_ == T::number; }
  bool is_string() const { return t_ == T::string; }
  bool is_array() const { return t_ == T::array; }
  bool is_object() const { return t_ == T::object; }
  size_t size() const { return t_ == T::array ? a_.size() : t_ == T::object ? o_.size() : 0; }
  bool empty() const { return size() == 0; }
  bool contains(const std::string& k) const { return t_ == T::object && o_.count(k); }
  json& operator[](const std::string& k) { if (t_ == T::null) t_ = T::object; return o_[k]; }
  json& operator[](const char* k) { return (*this)[std::string(k)]; }
  const json& operator[](const std::string& k) const { static json n; auto it = o_.find(k); return it == o_.end() ? n : it->second; }
  const json& operator[](const char* k) const { return (*this)[std::string(k)]; }
  json& operator[](size_t i) { return a_.at(i); }
  const json& operator[](size_t i) const { return a_.at(i); }
  const json& at(const std::string& k) const { auto it = o_.find(k); if (it == o_.end()) throw std::out_of_range("json: key"); return it->second; }
  json& at(size_t i) { return a_.at(i); }
  const json& at(size_t i) const { return a_.at(i); }
  void push_back(const json& v) { if (t_ == T::null) t_ = T::array; a_.push_back(v); }
  void erase(const std::string& k) { o_.erase(k); }
  void erase(size_t i) { a_.erase(a_.begin() + i); }
  template <class V> V value(const std::string& k, const V& def) const { auto it = o_.find(k); if (t_ != T::object || it == o_.end() || it->second.is_null()) return def; try { return it->second.template get<V>(); } catch (...) { return def; } }
  std::string value(const std::string& k, const char* def) const { return value<std::string>(k, def); }
  template <class V> V get() const;
  std::vector<json>::iterator begin() { return a_.begin(); }
  std::vector<json>::iterator end() { return a_.end(); }
  std::vector<json>::const_iterator begin() const { return a_.begin(); }
  std::vector<json>::const_iterator end() const { return a_.end(); }
  struct Item { const std::string& k; json& v; const std::string& key() const { return k; } json& value() const { return v; } };
  std::vector<Item> items() { std::vector<Item> r; for (auto& kv : o_) r.push_back({kv.first, kv.second}); return r; }
  bool operator==(const json& o) const { return dump() == o.dump(); }
  bool operator!=(const json& o) const { return !(*this == o); }
  std::string dump(int indent = -1) const { std::string s; dumpTo(s, indent, 0); return s; }
  static json parse(const std::string& s) { size_t i = 0; json v = pv(s, i); ws(s, i); if (i != s.size()) throw std::runtime_error("json: trailing"); return v; }
 private:
  T t_ = T::null; bool b_ = false; double n_ = 0; std::string s_; std::vector<json> a_; std::map<std::string, json> o_;
  static void ws(const std::string& s, size_t& i) { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++; }
  static void esc(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) { switch (c) { case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
      default: if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c; } }
    o += '"';
  }
  void dumpTo(std::string& o, int ind, int d) const {
    auto nl = [&](int dd) { if (ind >= 0) { o += '\n'; o.append((size_t)(ind * dd), ' '); } };
    switch (t_) {
      case T::null: o += "null"; break; case T::boolean: o += b_ ? "true" : "false"; break;
      case T::number: { char b[40]; if (n_ == (long long)n_ && n_ < 1e15 && n_ > -1e15) snprintf(b, sizeof b, "%lld", (long long)n_); else snprintf(b, sizeof b, "%.15g", n_); o += b; break; }
      case T::string: esc(o, s_); break;
      case T::array: o += '['; for (size_t i = 0; i < a_.size(); i++) { if (i) o += ','; nl(d + 1); a_[i].dumpTo(o, ind, d + 1); } if (!a_.empty()) nl(d); o += ']'; break;
      case T::object: { o += '{'; bool f = true; for (auto& kv : o_) { if (!f) o += ','; f = false; nl(d + 1); esc(o, kv.first); o += ind >= 0 ? ": " : ":"; kv.second.dumpTo(o, ind, d + 1); } if (!o_.empty()) nl(d); o += '}'; break; }
    }
  }
  static void utf8(std::string& o, unsigned c) { if (c < 0x80) o += (char)c; else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); } else { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); } }
  static json pv(const std::string& s, size_t& i) {
    ws(s, i); if (i >= s.size()) throw std::runtime_error("json: eof");
    char c = s[i];
    if (c == '{') { json j = object(); i++; ws(s, i); if (s[i] == '}') { i++; return j; } for (;;) { ws(s, i); json k = pv(s, i); ws(s, i); if (s[i++] != ':') throw std::runtime_error("json: ':'"); j.o_[k.s_] = pv(s, i); ws(s, i); if (s[i] == ',') { i++; continue; } if (s[i] == '}') { i++; break; } throw std::runtime_error("json: obj"); } return j; }
    if (c == '[') { json j = array(); i++; ws(s, i); if (s[i] == ']') { i++; return j; } for (;;) { j.a_.push_back(pv(s, i)); ws(s, i); if (s[i] == ',') { i++; continue; } if (s[i] == ']') { i++; break; } throw std::runtime_error("json: arr"); } return j; }
    if (c == '"') { json j; j.t_ = T::string; i++; while (i < s.size() && s[i] != '"') { if (s[i] == '\\') { i++; char e = s[i++]; switch (e) { case 'n': j.s_ += '\n'; break; case 't': j.s_ += '\t'; break; case 'r': j.s_ += '\r'; break; case 'b': j.s_ += '\b'; break; case 'f': j.s_ += '\f'; break;
        case 'u': { unsigned u = (unsigned)std::stoul(s.substr(i, 4), nullptr, 16); i += 4; if (u >= 0xD800 && u < 0xDC00 && s[i] == '\\' && s[i + 1] == 'u') { unsigned lo = (unsigned)std::stoul(s.substr(i + 2, 4), nullptr, 16); i += 6; u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); } if (u >= 0x10000) { j.s_ += (char)(0xF0 | u >> 18); j.s_ += (char)(0x80 | ((u >> 12) & 63)); j.s_ += (char)(0x80 | ((u >> 6) & 63)); j.s_ += (char)(0x80 | (u & 63)); } else utf8(j.s_, u); break; }
        default: j.s_ += e; } } else j.s_ += s[i++]; } if (i >= s.size()) throw std::runtime_error("json: str"); i++; return j; }
    if (s.compare(i, 4, "true") == 0) { i += 4; return json(true); }
    if (s.compare(i, 5, "false") == 0) { i += 5; return json(false); }
    if (s.compare(i, 4, "null") == 0) { i += 4; return json(); }
    size_t e = i; while (e < s.size() && (isdigit((unsigned char)s[e]) || s[e] == '-' || s[e] == '+' || s[e] == '.' || s[e] == 'e' || s[e] == 'E')) e++;
    if (e == i) throw std::runtime_error("json: value"); double v = std::stod(s.substr(i, e - i)); i = e; return json(v);
  }
};
template <> inline bool json::get<bool>() const { if (t_ != T::boolean) throw std::runtime_error("json: not bool"); return b_; }
template <> inline int json::get<int>() const { if (t_ != T::number) throw std::runtime_error("json: not number"); return (int)n_; }
template <> inline long long json::get<long long>() const { if (t_ != T::number) throw std::runtime_error("json: not number"); return (long long)n_; }
template <> inline double json::get<double>() const { if (t_ != T::number) throw std::runtime_error("json: not number"); return n_; }
template <> inline std::string json::get<std::string>() const { if (t_ != T::string) throw std::runtime_error("json: not string"); return s_; }
}  // namespace nlohmann

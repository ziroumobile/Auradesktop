// The dg bridge: table-driven message routing between pages and handlers.
// Page -> shell: "channel \n id \n json-args"  (id 0 = fire and forget, id > 0 = request answered with {"t":"r","id":N,"v":..}).
// Shell -> page: {"t":"e","ch":"name","a":[args...]}.
#include <map>
#include <set>
#include "internal.h"
#include "../platform/window_impl.h"

namespace dgn {
struct Bridge::Impl {
  std::map<std::string, Handler> table;
  std::map<std::string, std::vector<std::function<void(Window&, const Json&)>>> sendTable;
  std::map<std::string, Json> stubs; std::set<std::string> unhandled; std::map<std::string, int> counts;
};
Bridge::Bridge() : p(new Impl) {}
Bridge::~Bridge() = default;

std::string MakeReply(int id, const Json& v) { return "{\"t\":\"r\",\"id\":" + std::to_string(id) + ",\"v\":" + v.dump(-1, ' ', false, Json::error_handler_t::replace) + "}"; }
std::string MakeEvent(const std::string& ch, const std::vector<Json>& args) {
  Json a = Json::array(); for (auto& x : args) a.push_back(x);
  return "{\"t\":\"e\",\"ch\":" + Json(ch).dump() + ",\"a\":" + a.dump(-1, ' ', false, Json::error_handler_t::replace) + "}";
}

void Bridge::on(const std::string& ch, Handler h) { p->table[ch] = std::move(h); }
void Bridge::onSend(const std::string& ch, std::function<void(Window&, const Json&)> f) {
  p->sendTable[ch].push_back(std::move(f));
}
void Bridge::stub(const std::string& ch, const Json& v) { p->stubs[ch] = v; }
bool Bridge::has(const std::string& ch) const { return p->table.count(ch) > 0 || p->sendTable.count(ch) > 0; }
void Bridge::broadcast(const std::string& kind, const std::string& ch, const Json& payload) {
  for (Window* w : S().wm->all(kind)) if (w->ready()) w->send(ch, payload);
}
void Bridge::broadcastAll(const std::string& ch, const Json& payload) { for (Window* w : S().wm->allWindows()) if (w->ready()) w->send(ch, payload); }
void Bridge::broadcastArgs(const std::string& ch, const std::vector<Json>& args) { for (Window* w : S().wm->allWindows()) if (w->ready()) w->sendArgs(ch, args); }

void BridgeReceive(Window& from, const std::string& raw) {
  Bridge& br = *S().bridge;
  size_t a = raw.find('\n'); if (a == std::string::npos) return;
  size_t b = raw.find('\n', a + 1); if (b == std::string::npos) return;
  std::string ch = raw.substr(0, a); int id = atoi(raw.substr(a + 1, b - a - 1).c_str());
  Json args = Json::parse(raw.substr(b + 1), nullptr, false); if (args.is_discarded() || !args.is_array()) args = Json::array();
  bool isReq = id > 0; br.p->counts[ch]++;
  auto done = std::make_shared<bool>(false); Window* wp = &from; std::weak_ptr<void> life = WindowLife(from);
  Reply reply = [wp, life, id, isReq, done](const Json& v) {
    if (!isReq || *done) return; *done = true; if (life.expired()) return; WindowPost(*wp, MakeReply(id, v));
  };
  auto sit = br.p->sendTable.find(ch);
  auto it = br.p->table.find(ch);
  if (sit != br.p->sendTable.end()) {
    for (auto& fn : sit->second) {
      try { fn(from, args); }
      catch (const std::exception& e) { Log::d("[%s] send handler %s threw: %s", from.kind().c_str(), ch.c_str(), e.what()); }
      catch (...) { Log::d("[%s] send handler %s threw", from.kind().c_str(), ch.c_str()); }
    }
    if (it == br.p->table.end()) { reply(Json(nullptr)); return; }
  }
  if (it == br.p->table.end()) {
    auto st = br.p->stubs.find(ch);
    if (st != br.p->stubs.end()) { reply(st->second); return; }
    if (br.p->unhandled.insert(ch).second) Log::d("[%s] unhandled dg channel %s%s", from.kind().c_str(), ch.c_str(), isReq ? " (request, answered null)" : "");
    reply(Json(nullptr)); return;
  }
  try { it->second(from, args, reply); }
  catch (const std::exception& e) { Log::d("[%s] handler %s threw: %s", from.kind().c_str(), ch.c_str(), e.what()); reply(Json(nullptr)); }
  catch (...) { Log::d("[%s] handler %s threw", from.kind().c_str(), ch.c_str()); reply(Json(nullptr)); }
}

bool BridgeCall(Bridge& br, const std::string& ch, const Json& args, Reply reply) {
  static Window dummy(nullptr);
  auto it = br.p->table.find(ch);
  if (it == br.p->table.end()) {
    // only the sends that do not care which window they came from
    if (ch != "media:cmd" && ch != "vol:set" && ch != "mute:set") return false;
    auto sit = br.p->sendTable.find(ch);
    if (sit == br.p->sendTable.end()) return false;
    for (auto& fn : sit->second) {
      try { fn(dummy, args); }
      catch (const std::exception& e) { Log::d("[fallback] send handler %s threw: %s", ch.c_str(), e.what()); }
      catch (...) { Log::d("[fallback] send handler %s threw", ch.c_str()); }
    }
    if (reply) reply(Json(nullptr));
    return true;
  }
  try { it->second(dummy, args, reply ? std::move(reply) : Reply([](const Json&) {})); }
  catch (const std::exception& e) { Log::d("[fallback] handler %s threw: %s", ch.c_str(), e.what()); if (reply) reply(Json(nullptr)); }
  catch (...) { Log::d("[fallback] handler %s threw", ch.c_str()); if (reply) reply(Json(nullptr)); }
  return true;
}
}  // namespace dgn

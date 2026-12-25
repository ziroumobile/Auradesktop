// Bridge channels of the self update: update:info / update:check / update:download (+ event update:progress) / update:apply
#include "updater.h"
#include "../kinds/settings/ui_service.h"
#include "core/internal.h"
#include "core/registry.h"
#include <atomic>
#include <mutex>
#include <thread>
namespace dgn {
namespace {
struct Job {
  std::mutex m; bool done = false; Json result; uint64_t d = 0, t = 0; std::atomic<bool> cancel{false};
};
update::Info g_info; std::wstring g_staged; bool g_busy = false;
std::wstring DataDir() {
#ifdef DGN_INTEGRATED
  return S().dataDir;
#else
  wchar_t b[MAX_PATH]; GetTempPathW(MAX_PATH, b); return b;
#endif
}

Json InfoJson(const update::Info& i) { return Json{{"ok", i.ok}, {"newer", i.newer}, {"version", i.version}, {"notes", i.notes}, {"size", i.size}, {"error", i.error}}; }

// runs `work` on a thread; a main-thread timer polls it, pushes progress, and answers
void RunAsync(Reply r, std::function<Json(Job&)> work, bool progress) {
  auto job = std::make_shared<Job>(); g_busy = true;
  std::thread([job, work] { Json out = work(*job); std::lock_guard<std::mutex> l(job->m); job->result = std::move(out); job->done = true; }).detach();
  auto id = std::make_shared<int>(0);
  *id = Every(100, [job, r, id, progress] {
    uint64_t d, t; bool done; Json res; { std::lock_guard<std::mutex> l(job->m); d = job->d; t = job->t; done = job->done; res = job->result; }
    if (progress) UiService::I().pushAll("update:progress", Json::array({Json{{"done", d}, {"total", t}}}));
    if (done) { Cancel(*id); g_busy = false; if (r) r(res); }
  });
}
}  // namespace

void RegisterUpdateChannels(Channels& C) {
  C.on("update:info", [](PageHost*, const Json&, Reply r) { R(r, Json{{"version", update::CurrentVersion()}, {"canUpdate", update::CanUpdate()}}); });
  C.on("update:check", [](PageHost*, const Json&, Reply r) {
    if (g_busy) { R(r, Json{{"ok", false}, {"newer", false}, {"error", "正在處理中，請稍候。"}}); return; }
    RunAsync(r, [](Job&) { auto i = update::Check(); g_info = i; return InfoJson(i); }, false); });
  C.on("update:download", [](PageHost*, const Json&, Reply r) {
    if (g_busy) { R(r, Json{{"ok", false}, {"error", "正在處理中，請稍候。"}}); return; }
    if (!g_info.ok || !g_info.newer) { R(r, Json{{"ok", false}, {"error", "請先檢查更新。"}}); return; }
    update::Info inf = g_info; std::wstring data = DataDir();
    RunAsync(r, [inf, data](Job& j) {
      j.t = inf.size;
      auto res = update::Download(inf, data, [&j](uint64_t d, uint64_t t) { std::lock_guard<std::mutex> l(j.m); j.d = d; j.t = t; }, [&j] { return j.cancel.load(); });
      if (res.ok) g_staged = res.staged;
      return Json{{"ok", res.ok}, {"error", res.error}}; }, true); });
  C.on("update:apply", [](PageHost*, const Json&, Reply r) {
    if (g_staged.empty()) { R(r, Json{{"ok", false}, {"error", "尚未下載更新。"}}); return; }
    std::string err; std::wstring data = DataDir();
    update::LogLine(data, "apply: restoring taskbar before handing over");
    bool vis = true; try { auto& hk = GetHooks(); if (hk.prepareHandover) vis = hk.prepareHandover(); } catch (...) { vis = false; }
    update::LogLine(data, std::string("apply: taskbar restore done, visible=") + (vis ? "yes" : "NO"));
    if (!update::ApplyAndRestartSelf(g_staged, data, err)) { update::LogLine(data, "apply: could not start apply.cmd: " + err); R(r, Json{{"ok", false}, {"error", err}}); return; }
    update::LogLine(data, "apply: apply.cmd started, quitting old process");
    R(r, Json{{"ok", true}});
    After(300, [data] { update::LogLine(data, "apply: quit requested"); auto& hk = GetHooks(); if (hk.quit) hk.quit(); else PostQuitMessage(0); });
    // if the shutdown hangs the new build can never replace the exe and the old process stays: end it hard (the taskbar watchdog restores the bar)
    std::thread([data] { Sleep(15000); update::LogLine(data, "apply: old process still alive after 15 s, terminating it"); TerminateProcess(GetCurrentProcess(), 0); }).detach(); });
}
// Once per start: tell the user a newer release exists (the window has "don't show again";
// the manual check in Settings keeps working either way).
void StartUpdateNotice(std::function<void(const std::string&)> show) {
  Json off = S().cfg->get("updateNotice");
  if ((off.is_boolean() && !off.get<bool>()) || !update::CanUpdate()) return;
  struct State { std::atomic<bool> done{false}; std::mutex m; std::string version; };
  auto st = std::make_shared<State>();
  std::thread([st] {
    Sleep(8000);                                   // let the desktop come up first
    const update::Info inf = update::Check();
    if (inf.ok && inf.newer) { std::lock_guard<std::mutex> l(st->m); st->version = inf.version; }
    st->done = true;
  }).detach();
  auto id = std::make_shared<int>(0);
  *id = Every(500, [st, id, show] {                // windows belong to the main thread
    if (!st->done) return;
    Cancel(*id);
    std::string v; { std::lock_guard<std::mutex> l(st->m); v = st->version; }
    if (!v.empty()) show(v);
  });
}
}  // namespace dgn

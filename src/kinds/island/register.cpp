#include "island.h"
#include "../menubar/adapter.h"
#include "../../core/registry.h"

namespace dgn {
void RegisterIsland(App& app) {
  auto& s = s3::GetShared(app);
  s.ensureServices();
  if (s.isl) return;
  s.isl = std::make_unique<s3::IslandController>(s.env(), s.bus(), *s.svc);
  s.isl->start();
  // Notch mode overlaps the menu bar (also topmost): put the island back on top whenever the bar has been raised above it.
  s.env().every(250, [&app] {
    Json on = app.cfg.get("islandNotch"); if (!on.is_boolean() || !on.get<bool>()) return;
    for (auto& d : app.wm.displays()) {
      Window* isl = app.wm.get("island", d.id); Window* bar = app.wm.get("menubar", d.id);
      if (!isl || !bar || !isl->alive() || !bar->alive()) continue;
      HWND ih = isl->hwnd(), bh = bar->hwnd(); if (!ih || !bh || !IsWindowVisible(ih) || !IsWindowVisible(bh)) continue;
      for (HWND h = GetWindow(ih, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
        if (h == bh) { SetWindowPos(ih, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); break; }
    }
  });
  app.cfg.onChange([&s](const std::string& k, const Json&) { if (s.isl) s.isl->onCfg(k); });
  app.wm.onDisplaysChanged([&s] { if (s.isl) s.isl->layout(); });
}
}
DGN_REGISTER(Island, dgn::RegisterIsland);

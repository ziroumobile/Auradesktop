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
  app.cfg.onChange([&s](const std::string& k, const Json&) { if (s.isl) s.isl->onCfg(k); });
  app.wm.onDisplaysChanged([&s] { if (s.isl) s.isl->layout(); });
}
}
DGN_REGISTER(Island, dgn::RegisterIsland);

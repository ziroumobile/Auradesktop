#include "menubar.h"
#include "adapter.h"
#include "../../core/registry.h"

namespace dgn {
void RegisterMenubar(App& app) {
  auto& s = s3::GetShared(app);
  s.ensureServices();
  if (s.mb) return;
  s.mb = std::make_unique<s3::MenubarController>(s.env(), s.bus());
  s.mb->start();
  app.cfg.onChange([&s](const std::string& k, const Json&) { if (s.mb) s.mb->onCfg(k); });
  app.wm.onDisplaysChanged([&s] { if (s.mb) { s.mb->layout(); s.mb->checkTuck(); } });
}
}
DGN_REGISTER(Menubar, dgn::RegisterMenubar);

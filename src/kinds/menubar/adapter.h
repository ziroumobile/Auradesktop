// Adapts the contract classes (Window, Bridge, WindowManager, Platform, Glass, Config) to the step 3 seams, and owns the shared services.
#pragma once
#include "env.h"
#include "services.h"
#include "mbctl.h"
#include "../island/islandctl.h"
#include "integration.h"

namespace dgn::s3 {
struct Shared {
  explicit Shared(App& a);
  void ensureServices();
  struct Impl; std::unique_ptr<Impl> impl;
  IEnv& env(); IBus& bus();
  Services* svc = nullptr;
  std::unique_ptr<MenubarController> mb; std::unique_ptr<IslandController> isl;
};
Shared& GetShared(App& a);
}

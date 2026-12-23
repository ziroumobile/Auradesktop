// Actions the menu bar needs from other steps (launchpad, control panel, quit). The integration step sets them; the defaults only log.
#pragma once
#include <functional>
namespace dgn::s3 {
struct Integration { std::function<void()> openLaunchpad, openSettings, quit; };
Integration& GlobalIntegration();
}

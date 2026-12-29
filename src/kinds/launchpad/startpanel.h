// Start panel: Auradesktop's own panel on a bare Win key press (off by default, cfg "startPanel"). Native Start is not modified.
#pragma once
#include "core/api.h"
namespace dgn {
void RegisterStartPanel(App& app);   // channels: start:close, start:power (own page only)
void ToggleStartPanel();             // open/close Auradesktop Start panel directly (e.g. from Dock Start button)
}

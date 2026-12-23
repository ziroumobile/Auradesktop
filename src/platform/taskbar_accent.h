#pragma once
#include <string>

namespace dgn {
// Applies Windows taskbar accent policy directly via SetWindowCompositionAttribute (WCA_ACCENT_POLICY).
// mode: off | clear | blur | acrylic | opaque; color: #RRGGBB; alpha: 0..100.
void ApplyTaskbarMode(const std::string& mode, const std::string& color, int alpha);
}  // namespace dgn

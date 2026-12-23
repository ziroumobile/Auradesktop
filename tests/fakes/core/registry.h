// TEST FAKE of step 1's src/core/registry.h: DGN_REGISTER adds a registration function to a list that the test runs.
#pragma once
#include <vector>
#include "core/api.h"
namespace dgn {
using RegFn = void (*)(App&);
inline std::vector<RegFn>& registry() { static std::vector<RegFn> r; return r; }
}
#define DGN_REGISTER(name, fn) static const bool dgn_reg_##name = (dgn::registry().push_back(fn), true)

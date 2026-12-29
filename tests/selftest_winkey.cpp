// selftest_winkey.exe: the Win key state machine of the Start panel, fed with fake key events (no hook, no real input).
//   cl /nologo /std:c++20 /EHsc /utf-8 /I src tests\selftest_winkey.cpp /Fe<out>\selftest_winkey.exe
#include <cstdio>
#include <vector>
#include "kinds/launchpad/winkey_logic.h"
using namespace dgn::winkey;

static int fails = 0, total = 0;
struct K { uint32_t vk; bool down; uint64_t ms; bool injected = false; bool ours = false; };
struct Run { int masks = 0, toggles = 0, asked = 0; };
static Run Feed(State& s, const std::vector<K>& keys, bool held = false, bool allow = true) {
  Run r;
  for (auto& k : keys) {
    const Act a = Step(s, Event{k.vk, k.down, k.injected, k.ours, k.ms}, [&] { return held; }, [&] { r.asked++; return allow; });
    r.masks += a == Act::Mask; r.toggles += a == Act::Toggle;
  }
  return r;
}
static void Check(const char* name, const std::vector<K>& keys, int masks, int toggles, bool held = false, bool allow = true) {
  State s; const Run r = Feed(s, keys, held, allow); total++;
  const bool ok = r.masks == masks && r.toggles == toggles; if (!ok) fails++;
  printf("%s  %s  (mask %d, toggle %d)\n", ok ? "PASS" : "FAIL", name, r.masks, r.toggles);
}

int main() {
  const uint32_t L = kLWin, R = kRWin, SHIFT = 0xA0, CTRL = 0xA2, ESC = 0x1B, E = 'E', S = 'S';
  Check("bare left Win", {{L, true, 0}, {L, false, 80}}, 1, 1);
  Check("bare right Win", {{R, true, 0}, {R, false, 80}}, 1, 1);
  Check("our dummy key between press and release does not count", {{L, true, 0}, {kMaskVk, true, 1, true, true}, {kMaskVk, false, 1, true, true}, {L, false, 80}}, 1, 1);
  Check("auto repeat of a held Win", {{L, true, 0}, {L, true, 500}, {L, true, 530}, {L, true, 3000 - 1500}, {L, false, 1600}}, 1, 1);
  Check("long hold with continuous repeat", {{L, true, 0}, {L, true, 1000}, {L, true, 2000}, {L, true, 3000}, {L, false, 3010}}, 1, 1);
  Check("Win+E", {{L, true, 0}, {E, true, 50}, {E, false, 90}, {L, false, 120}}, 1, 0);
  Check("Win+E, Win released first", {{L, true, 0}, {E, true, 50}, {L, false, 90}, {E, false, 120}}, 1, 0);
  Check("Win+Shift+S", {{L, true, 0}, {SHIFT, true, 20}, {S, true, 40}, {S, false, 60}, {SHIFT, false, 70}, {L, false, 90}}, 1, 0);
  Check("Shift already down, then Win", {{SHIFT, true, 0}, {L, true, 20}, {L, false, 90}}, 0, 0, true);
  Check("injected combo key while Win held", {{L, true, 0}, {S, true, 20, true}, {L, false, 90}}, 1, 0);
  Check("both Win keys", {{L, true, 0}, {R, true, 20}, {R, false, 60}, {L, false, 90}}, 1, 0);
  Check("Ctrl+Esc is left alone", {{CTRL, true, 0}, {ESC, true, 10}, {ESC, false, 20}, {CTRL, false, 30}}, 0, 0);
  Check("injected Win (our Start button) stays native", {{L, true, 0, true}, {L, false, 1, true}}, 0, 0);
  Check("game / fullscreen in front: nothing injected, nothing opened", {{L, true, 0}, {L, false, 80}}, 0, 0, false, false);
  Check("release without a press (hook installed while held)", {{L, false, 0}}, 0, 0);
  Check("lost release (Win+L), next press works", {{L, true, 0}, {'L', true, 40}, {L, true, 60000}, {L, false, 60080}}, 2, 1);
  Check("lost release without another key, next press works", {{L, true, 0}, {L, true, 5000}, {L, false, 5080}}, 2, 1);
  Check("lost left release, then right Win", {{L, true, 0}, {R, true, 5000}, {R, false, 5080}}, 2, 1);
  Check("release lost to an elevated window, no toggle on a later stray release", {{L, true, 0}, {E, true, 10}, {L, false, 9000}}, 1, 0);
  Check("two presses in a row toggle twice", {{L, true, 0}, {L, false, 50}, {L, true, 200}, {L, false, 250}}, 2, 2);
  {
    State s; total++;
    const Run r = Feed(s, {{L, true, 0}, {L, true, 500}, {L, true, 530}, {L, false, 600}, {E, true, 700}});
    const bool ok = r.asked == 1 && !s.left && !s.right && !s.armed; if (!ok) fails++;
    printf("%s  the foreground is only inspected once per press, state is clean afterwards\n", ok ? "PASS" : "FAIL");
  }
  printf("%d / %d passed\n", total - fails, total);
  return fails ? 1 : 0;
}

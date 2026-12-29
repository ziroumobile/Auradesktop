// Pure state machine for "a bare Win key press opens our Start panel". No Win32 calls, tested by tests\selftest_winkey.cpp.
// Nothing is ever swallowed, so a Win key can never get stuck. Instead, right after a Win press that may become ours the caller
// injects a dummy key: Windows then sees "Win + something" and does not open its own Start menu when Win is released.
#pragma once
#include <cstdint>

namespace dgn::winkey {
constexpr uint32_t kLWin = 0x5B, kRWin = 0x5C;
constexpr uint32_t kMaskVk = 0xE8;                  // unassigned virtual key
constexpr uint64_t kStaleMs = 1500;                 // longer than the slowest key repeat delay: the release was lost (Win+L, UAC, elevated window)
struct Event { uint32_t vk = 0; bool down = false; bool injected = false; bool ours = false; uint64_t ms = 0; };
enum class Act { None, Mask, Toggle };
struct State { bool left = false, right = false, armed = false; uint64_t lastWinDown = 0; };

// otherHeld: a modifier or the other Win key is already down. mayIntercept: no game / fullscreen app / native Start in front.
// Both are only asked on a fresh Win press.
template <class Held, class May>
Act Step(State& s, const Event& e, Held otherHeld, May mayIntercept) {
  if (e.ours) return Act::None;                     // our own dummy key
  const bool win = e.vk == kLWin || e.vk == kRWin;
  if (!win) { if (e.down) s.armed = false; return Act::None; }   // Win+X (physical or injected): not a bare press
  if (e.injected) return Act::None;                 // our "Windows Start menu" buttons and other tools keep the native behaviour
  bool& mine = e.vk == kLWin ? s.left : s.right;
  if (e.down) {
    if ((s.left || s.right) && e.ms - s.lastWinDown > kStaleMs) s = State{};
    s.lastWinDown = e.ms;
    if (mine) return Act::None;                     // auto repeat
    const bool both = s.left || s.right;
    mine = true;
    s.armed = !both && !otherHeld() && mayIntercept();
    return s.armed ? Act::Mask : Act::None;
  }
  if (!mine) return Act::None;                      // release of a press we never saw
  mine = false;
  const bool toggle = s.armed && !s.left && !s.right;
  s.armed = false;
  return toggle ? Act::Toggle : Act::None;
}
}  // namespace dgn::winkey

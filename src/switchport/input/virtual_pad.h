#pragma once

#include <cstdint>
#include <string_view>

struct SDL_Joystick;

namespace switchport::input {

/// For tests: an Xbox 360 controller that SDL reports to this process alone, beside the host's own.
class VirtualPad {
public:
  /// Throws `std::runtime_error` when SDL cannot make one.
  VirtualPad();
  ~VirtualPad();
  VirtualPad(const VirtualPad &) = delete;
  VirtualPad &operator=(const VirtualPad &) = delete;

  /// Centres the sticks and lets every button go.
  void release();
  /// Moves a button (above 0 is down) or an axis (-1 to 1, a trigger from 0) by SDL's name, such as "a", "dpup" or
  /// "leftx"; false for a name of neither.
  [[nodiscard]] bool move(std::string_view name, float value);

private:
  std::uint32_t id_ = 0;
  SDL_Joystick *joystick_ = nullptr;
};

} // namespace switchport::input

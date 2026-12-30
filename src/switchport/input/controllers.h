#pragma once

#include "switchport/input/controller_state.h"

#include <array>
#include <memory>
#include <mutex>
#include <vector>

struct SDL_Gamepad;

namespace switchport::input {

/// Whose letters or shapes a controller has on its buttons.
enum class PadKind : std::uint8_t { Console, PlayStation, Other };

/// The host's controllers, one player each in the order they were plugged in, and the keyboard for the first player.
/// The four buttons on the right go by their place, as on the console: the program's A is the right one, whatever is
/// printed on it.
class Controllers final : public ControllerSource {
public:
  Controllers();
  ~Controllers() override;
  Controllers(const Controllers &) = delete;
  Controllers &operator=(const Controllers &) = delete;

  /// Swaps the program's A and B, so the bottom button is A.
  void set_bottom_is_a(bool bottom_is_a);
  /// That of the first controller; `Other` without one.
  [[nodiscard]] PadKind first_kind() const;

  /// The player's last input came from the keyboard, or there is no controller.
  [[nodiscard]] bool keyboard_used_last() const;

  /// On the main thread, after the window handled its events.
  void update();

  ControllerStates sample() override;
  void rumble(std::size_t player, bool right_side, const Rumble &value) override;

private:
  struct CloseGamepad {
    void operator()(SDL_Gamepad *gamepad) const;
  };
  struct Pad {
    std::unique_ptr<SDL_Gamepad, CloseGamepad> gamepad;
    std::uint32_t id = 0;
    std::array<Rumble, 2> sides{};
  };

  void follow_connections();

  mutable std::mutex mutex_;
  std::vector<Pad> pads_;
  ControllerStates states_{};
  bool bottom_is_a_ = false;
  bool keyboard_used_last_ = false;
};

} // namespace switchport::input

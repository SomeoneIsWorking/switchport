#pragma once

#include "switchport/input/controller_state.h"

#include <array>
#include <memory>
#include <mutex>
#include <vector>

struct SDL_Gamepad;

namespace switchport::input {

/// The host's controllers, one player each in the order they were plugged in, and the keyboard for the first player.
/// Buttons go by what is printed on them, so the prompt for A means the A button on an Xbox controller too.
class Controllers final : public ControllerSource {
public:
  Controllers();
  ~Controllers() override;
  Controllers(const Controllers &) = delete;
  Controllers &operator=(const Controllers &) = delete;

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

  std::mutex mutex_;
  std::vector<Pad> pads_;
  ControllerStates states_{};
};

} // namespace switchport::input

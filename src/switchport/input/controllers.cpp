#include "switchport/input/controllers.h"

#include <SDL3/SDL.h>

#include <lucent/log.h>

#include <algorithm>
#include <span>

namespace switchport::input {

namespace {

constexpr Sint16 kTriggerPressed = 0x2000;
/// Longer than the time between two values from the game.
constexpr Uint32 kRumbleMilliseconds = 500;

struct ButtonMapping {
  SDL_GamepadButton from;
  Button to;
};
constexpr std::array kButtons = {
    ButtonMapping{SDL_GAMEPAD_BUTTON_EAST, kA},
    ButtonMapping{SDL_GAMEPAD_BUTTON_SOUTH, kB},
    ButtonMapping{SDL_GAMEPAD_BUTTON_NORTH, kX},
    ButtonMapping{SDL_GAMEPAD_BUTTON_WEST, kY},
    ButtonMapping{SDL_GAMEPAD_BUTTON_LEFT_STICK, kStickL},
    ButtonMapping{SDL_GAMEPAD_BUTTON_RIGHT_STICK, kStickR},
    ButtonMapping{SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, kL},
    ButtonMapping{SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kR},
    ButtonMapping{SDL_GAMEPAD_BUTTON_START, kPlus},
    ButtonMapping{SDL_GAMEPAD_BUTTON_BACK, kMinus},
    ButtonMapping{SDL_GAMEPAD_BUTTON_DPAD_LEFT, kLeft},
    ButtonMapping{SDL_GAMEPAD_BUTTON_DPAD_UP, kUp},
    ButtonMapping{SDL_GAMEPAD_BUTTON_DPAD_RIGHT, kRight},
    ButtonMapping{SDL_GAMEPAD_BUTTON_DPAD_DOWN, kDown},
};

struct KeyMapping {
  SDL_Scancode from;
  Button to;
};
constexpr std::array kKeys = {
    KeyMapping{SDL_SCANCODE_RETURN, kA},
    KeyMapping{SDL_SCANCODE_SPACE, kA},
    KeyMapping{SDL_SCANCODE_BACKSPACE, kB},
    KeyMapping{SDL_SCANCODE_ESCAPE, kB},
    KeyMapping{SDL_SCANCODE_F, kX},
    KeyMapping{SDL_SCANCODE_R, kY},
    KeyMapping{SDL_SCANCODE_Q, kL},
    KeyMapping{SDL_SCANCODE_E, kR},
    KeyMapping{SDL_SCANCODE_LSHIFT, kZL},
    KeyMapping{SDL_SCANCODE_LCTRL, kZR},
    KeyMapping{SDL_SCANCODE_C, kStickL},
    KeyMapping{SDL_SCANCODE_V, kStickR},
    KeyMapping{SDL_SCANCODE_TAB, kPlus},
    KeyMapping{SDL_SCANCODE_M, kMinus},
    KeyMapping{SDL_SCANCODE_LEFT, kLeft},
    KeyMapping{SDL_SCANCODE_UP, kUp},
    KeyMapping{SDL_SCANCODE_RIGHT, kRight},
    KeyMapping{SDL_SCANCODE_DOWN, kDown},
};

Stick read_stick(SDL_Gamepad *gamepad, SDL_GamepadAxis x, SDL_GamepadAxis y) {
  // SDL counts downwards.
  return {.x = std::max<std::int32_t>(SDL_GetGamepadAxis(gamepad, x), -kStickRange),
          .y = std::min<std::int32_t>(-SDL_GetGamepadAxis(gamepad, y), kStickRange)};
}

ControllerState read_gamepad(SDL_Gamepad *gamepad, bool bottom_is_a) {
  ControllerState state{.connected = true};
  for (const ButtonMapping &mapping : kButtons) {
    state.buttons |= SDL_GetGamepadButton(gamepad, mapping.from) ? mapping.to : 0U;
  }
  if (bottom_is_a) {
    const bool a = (state.buttons & kA) != 0;
    const bool b = (state.buttons & kB) != 0;
    state.buttons = (state.buttons & ~(std::uint64_t{kA} | std::uint64_t{kB})) | (a ? kB : 0U) | (b ? kA : 0U);
  }
  state.buttons |= SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerPressed ? kZL : 0U;
  state.buttons |= SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerPressed ? kZR : 0U;
  state.left = read_stick(gamepad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
  state.right = read_stick(gamepad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
  return state;
}

struct StickKeys {
  SDL_Scancode left;
  SDL_Scancode right;
  SDL_Scancode up;
  SDL_Scancode down;
};

void press_stick(Stick &stick, std::span<const bool> keys, const StickKeys &with) {
  const int x = int{keys[with.right]} - int{keys[with.left]};
  const int y = int{keys[with.up]} - int{keys[with.down]};
  if (x == 0 && y == 0) {
    return;
  }
  const float length = x != 0 && y != 0 ? 0.7071F : 1.0F;
  stick = {.x = static_cast<std::int32_t>(static_cast<float>(x * kStickRange) * length),
           .y = static_cast<std::int32_t>(static_cast<float>(y * kStickRange) * length)};
}

void add_keyboard(ControllerState &state) {
  int count = 0;
  const bool *pressed = SDL_GetKeyboardState(&count);
  const std::span keys(pressed, static_cast<std::size_t>(count));
  if ((SDL_GetModState() & SDL_KMOD_ALT) != 0) {
    return;
  }
  for (const KeyMapping &mapping : kKeys) {
    state.buttons |= keys[mapping.from] ? mapping.to : 0U;
  }
  press_stick(state.left,
              keys,
              {.left = SDL_SCANCODE_A, .right = SDL_SCANCODE_D, .up = SDL_SCANCODE_W, .down = SDL_SCANCODE_S});
  press_stick(state.right,
              keys,
              {.left = SDL_SCANCODE_J, .right = SDL_SCANCODE_L, .up = SDL_SCANCODE_I, .down = SDL_SCANCODE_K});
}

Uint16 strength(float amplitude) {
  return static_cast<Uint16>(std::clamp(amplitude, 0.0F, 1.0F) * 65535.0F);
}

} // namespace

void Controllers::CloseGamepad::operator()(SDL_Gamepad *gamepad) const {
  SDL_CloseGamepad(gamepad);
}

Controllers::Controllers() {
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    lucent::warn("input", "no controllers: {}", SDL_GetError());
  }
  states_[0].connected = true;
}

Controllers::~Controllers() {
  pads_.clear();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void Controllers::follow_connections() {
  int count = 0;
  const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
  const std::span present(ids.get(), ids == nullptr ? 0 : static_cast<std::size_t>(count));
  std::erase_if(pads_, [&](const Pad &pad) {
    return std::ranges::find(present, pad.id) == present.end();
  });
  for (const SDL_JoystickID id : present) {
    if (std::ranges::find(pads_, id, &Pad::id) != pads_.end() || pads_.size() == kPlayers) {
      continue;
    }
    if (SDL_Gamepad *gamepad = SDL_OpenGamepad(id); gamepad != nullptr) {
      lucent::info("input", "controller {}: {}", pads_.size() + 1, SDL_GetGamepadName(gamepad));
      pads_.push_back({.gamepad = decltype(Pad::gamepad)(gamepad), .id = id});
    }
  }
}

void Controllers::set_bottom_is_a(bool bottom_is_a) {
  const std::lock_guard lock(mutex_);
  bottom_is_a_ = bottom_is_a;
}

bool Controllers::has_console_letters() const {
  const std::lock_guard lock(mutex_);
  if (pads_.empty()) {
    return false;
  }
  switch (SDL_GetGamepadType(pads_.front().gamepad.get())) {
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    return true;
  default:
    return false;
  }
}

void Controllers::update() {
  const std::lock_guard lock(mutex_);
  // The window's events do this too, but a run by tools may have no window.
  SDL_UpdateGamepads();
  follow_connections();
  states_ = {};
  for (std::size_t player = 0; player < pads_.size(); ++player) {
    states_.at(player) = read_gamepad(pads_.at(player).gamepad.get(), bottom_is_a_);
  }
  states_[0].connected = true;
  add_keyboard(states_[0]);
}

ControllerStates Controllers::sample() {
  const std::lock_guard lock(mutex_);
  return states_;
}

void Controllers::rumble(std::size_t player, bool right_side, const Rumble &value) {
  const std::lock_guard lock(mutex_);
  if (player >= pads_.size()) {
    return;
  }
  Pad &pad = pads_.at(player);
  pad.sides.at(right_side ? 1 : 0) = value;
  SDL_RumbleGamepad(pad.gamepad.get(),
                    strength(std::max(pad.sides[0].low_amplitude, pad.sides[1].low_amplitude)),
                    strength(std::max(pad.sides[0].high_amplitude, pad.sides[1].high_amplitude)),
                    kRumbleMilliseconds);
}

} // namespace switchport::input

#pragma once

#include "switchport/input/controller_state.h"

#include <SDL3/SDL_scancode.h>

#include <array>

/// Which keys are the first player's buttons and sticks.
namespace switchport::input {

struct KeyMapping {
  SDL_Scancode from;
  Button to;
};
/// Of two keys for one button the first is the one to show.
inline constexpr std::array kKeys = {
    KeyMapping{SDL_SCANCODE_RETURN, kA},
    KeyMapping{SDL_SCANCODE_SPACE, kA},
    KeyMapping{SDL_SCANCODE_ESCAPE, kB},
    KeyMapping{SDL_SCANCODE_BACKSPACE, kB},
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

struct DirectionKeys {
  SDL_Scancode left;
  SDL_Scancode right;
  SDL_Scancode up;
  SDL_Scancode down;
};
inline constexpr DirectionKeys kLeftStickKeys = {
    .left = SDL_SCANCODE_A, .right = SDL_SCANCODE_D, .up = SDL_SCANCODE_W, .down = SDL_SCANCODE_S};
inline constexpr DirectionKeys kRightStickKeys = {
    .left = SDL_SCANCODE_J, .right = SDL_SCANCODE_L, .up = SDL_SCANCODE_I, .down = SDL_SCANCODE_K};

/// The key to show for a button; `SDL_SCANCODE_UNKNOWN` without one.
constexpr SDL_Scancode key_of(Button button) {
  for (const KeyMapping &mapping : kKeys) {
    if (mapping.to == button) {
      return mapping.from;
    }
  }
  return SDL_SCANCODE_UNKNOWN;
}

} // namespace switchport::input

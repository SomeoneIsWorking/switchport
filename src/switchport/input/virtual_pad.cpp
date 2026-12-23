#include "switchport/input/virtual_pad.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace switchport::input {

namespace {

constexpr Uint16 kMicrosoft = 0x045E;
constexpr Uint16 kXbox360 = 0x028E;
constexpr int kButtonCount = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;

bool is_trigger(int axis) {
  return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
}

/// SDL reports a trigger of a virtual pad over the whole range.
Sint16 position(int axis, float value) {
  const float place = is_trigger(axis) ? value * 2.0F - 1.0F : value;
  return static_cast<Sint16>(std::clamp(place, -1.0F, 1.0F) * static_cast<float>(SDL_JOYSTICK_AXIS_MAX));
}

} // namespace

VirtualPad::VirtualPad() {
  // The window of a test never has the focus.
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    throw std::runtime_error(std::string("no controllers: ") + SDL_GetError());
  }
  SDL_VirtualJoystickDesc description;
  SDL_INIT_INTERFACE(&description);
  description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  description.vendor_id = kMicrosoft;
  description.product_id = kXbox360;
  description.naxes = SDL_GAMEPAD_AXIS_COUNT;
  description.nbuttons = kButtonCount;
  description.name = "Virtual Xbox 360 Controller";
  id_ = SDL_AttachVirtualJoystick(&description);
  joystick_ = id_ == 0 ? nullptr : SDL_OpenJoystick(id_);
  if (joystick_ == nullptr) {
    const std::string reason = SDL_GetError();
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    throw std::runtime_error("no virtual controller: " + reason);
  }
  release();
}

VirtualPad::~VirtualPad() {
  SDL_CloseJoystick(joystick_);
  SDL_DetachVirtualJoystick(id_);
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void VirtualPad::release() {
  for (int button = 0; button < kButtonCount; ++button) {
    SDL_SetJoystickVirtualButton(joystick_, button, false);
  }
  for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
    SDL_SetJoystickVirtualAxis(joystick_, axis, position(axis, 0));
  }
}

bool VirtualPad::move(std::string_view name, float value) {
  const std::string text(name);
  if (const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(text.c_str());
      button != SDL_GAMEPAD_BUTTON_INVALID) {
    return SDL_SetJoystickVirtualButton(joystick_, button, value > 0);
  }
  if (const SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(text.c_str()); axis != SDL_GAMEPAD_AXIS_INVALID) {
    return SDL_SetJoystickVirtualAxis(joystick_, axis, position(axis, value));
  }
  return false;
}

} // namespace switchport::input

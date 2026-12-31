#pragma once

#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <span>
#include <unordered_map>

namespace switchport::nvn {

/// Tells from a shader's code what it will be drawn with, for shaders no run drew with yet. Programs keep to few
/// habits, so what is known of other shaders mostly holds for a new one. Callable from any thread.
class ShaderForesight {
public:
  /// A shader was drawn with this state.
  void learn(const ShaderCode &code, const ShaderState &state);
  /// `next` is the stage that reads what this one writes, if any.
  [[nodiscard]] ShaderState state(const ShaderCode &code, const ShaderCode *next) const;
  /// What its slots will hold, from a translation that did not know.
  [[nodiscard]] static SlotKinds slots(std::span<const ShaderResource> resources);

private:
  using Attributes = std::array<std::uint8_t, kVertexAttributes>;
  mutable std::mutex mutex_;
  /// How often vertex shaders that read the same inputs had them of these kinds.
  std::map<VaryingMask, std::map<Attributes, std::uint32_t>> attributes_;
};

} // namespace switchport::nvn

#pragma once

#include <cstdint>

namespace switchport::nvn {

/// How shaders and what they read are handed to the driver.
enum class ShaderUse : std::uint8_t {
  /// Shader objects and descriptor buffers: a shader is compiled once and known long before it is drawn with.
  Objects,
  /// Pipelines and descriptor sets, as most programs do: for drivers that fail with the former.
  Pipelines,
};

} // namespace switchport::nvn

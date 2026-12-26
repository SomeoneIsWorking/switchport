#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace switchport::nvn {

/// How shaders and what they read are handed to the driver.
enum class ShaderUse : std::uint8_t {
  /// Shader objects and descriptor buffers: a shader is compiled once and known long before it is drawn with.
  Objects,
  /// Shader objects and descriptor sets: for drivers that fail with shader objects and descriptor buffers together.
  ObjectsAndSets,
  /// Pipelines and descriptor sets, as most programs do: for drivers that fail with the former.
  Pipelines,
  /// Pipelines that hold more of the state, and a copy of the program's memory: only what `plain_card.h` allows.
  Plain,
};

[[nodiscard]] constexpr bool uses_pipelines(ShaderUse use) {
  return use == ShaderUse::Pipelines || use == ShaderUse::Plain;
}

/// Whether sets of descriptors are bytes in a buffer; the others come from pools.
[[nodiscard]] constexpr bool uses_descriptor_buffers(ShaderUse use) {
  return use == ShaderUse::Objects;
}

[[nodiscard]] constexpr std::string_view name_of(ShaderUse use) {
  switch (use) {
  case ShaderUse::Objects:
    return "objects";
  case ShaderUse::ObjectsAndSets:
    return "objects-sets";
  case ShaderUse::Pipelines:
    return "pipelines";
  default:
    return "plain";
  }
}

[[nodiscard]] constexpr std::optional<ShaderUse> shader_use_named(std::string_view name) {
  for (const ShaderUse use : {ShaderUse::Objects, ShaderUse::ObjectsAndSets, ShaderUse::Pipelines, ShaderUse::Plain}) {
    if (name == name_of(use)) {
      return use;
    }
  }
  return std::nullopt;
}

} // namespace switchport::nvn

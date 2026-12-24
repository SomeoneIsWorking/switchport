#pragma once

#include <nvn.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace switchport::nvn {

/// Components of the 32 vectors one stage hands to the next: a bit each, four per vector.
using VaryingMask = std::array<std::uint32_t, 4>;

/// One stage's compiled shader as the program hands it over: where its parts are and what its control section says.
struct ShaderSections {
  NVNshaderStage stage = NVN_SHADER_STAGE_VERTEX;
  /// The instructions, for graphics stages behind the hardware's own header; then the constants.
  std::span<const std::uint8_t> code;
  std::span<const std::uint8_t> constants;
  std::array<std::int32_t, 3> workgroup{};
  std::int32_t shared_memory = 0;
  bool early_depth_test = false;
  VaryingMask reads{};
  VaryingMask writes{};
};

/// The bytes a control section gives its code; 0 when it is not one.
[[nodiscard]] std::uint32_t shader_code_bytes(const std::uint8_t *control);

/// Reads a stage; nothing, with a line in the log, when the two are not a shader.
[[nodiscard]] std::optional<ShaderSections> read_shader(const std::uint8_t *control, const std::uint8_t *code);

/// The bytes of a control section that change how its code is translated.
[[nodiscard]] std::span<const std::uint8_t> shader_settings(const std::uint8_t *control);

} // namespace switchport::nvn

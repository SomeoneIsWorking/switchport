#include "switchport/nvn/shader_sections.h"

#include <lucent/log.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace switchport::nvn {

namespace {

// Offsets in a control section.
constexpr std::size_t kControlConstants = 0x700;
constexpr std::size_t kControlCodeBytes = 0x704;
constexpr std::size_t kControlStage = 0x714;
constexpr std::size_t kControlEarlyTests = 0x718;
constexpr std::size_t kControlWorkgroup = 0x748;
constexpr std::size_t kControlSharedMemory = 0x754;
constexpr std::uint32_t kControlMagic = 0x98761234;
// The marks in front of the code.
constexpr std::uint32_t kGraphicsMagic = 0x12345678;
constexpr std::uint32_t kComputeMagic = 0x12345679;
constexpr std::size_t kCodeHeader = 0x30;
/// The hardware's own header in front of the instructions of graphics stages.
constexpr std::size_t kProgramHeader = 0x50;
constexpr std::size_t kHeaderInputs = 0x18;
constexpr std::size_t kHeaderOutputs = 0x36;
constexpr std::size_t kComputeCode = 0x100;
constexpr std::uint32_t kLargestCode = 1U << 24U;

template <typename Value> Value read(const std::uint8_t *data, std::size_t offset) {
  Value value;
  std::memcpy(&value, data + offset, sizeof(value));
  return value;
}

/// The stage a graphics shader's own header names.
NVNshaderStage stage_of(std::uint32_t header) {
  switch (header >> 10U & 0xFU) {
  case 2:
    return NVN_SHADER_STAGE_TESS_CONTROL;
  case 3:
    return NVN_SHADER_STAGE_TESS_EVALUATION;
  case 4:
    return NVN_SHADER_STAGE_GEOMETRY;
  case 5:
    return NVN_SHADER_STAGE_FRAGMENT;
  default:
    return NVN_SHADER_STAGE_VERTEX;
  }
}

/// The vectors a fragment shader reads, from its header: two bits of interpolation per component.
VaryingMask fragment_inputs(const std::uint8_t *header) {
  const auto modes = read<std::array<std::uint64_t, 4>>(header, kHeaderInputs);
  VaryingMask result{};
  for (std::size_t component = 0; component < 128; ++component) {
    if ((modes.at(component / 32) >> component % 32 * 2 & 3U) != 0) {
      result.at(component / 32) |= 1U << component % 32;
    }
  }
  return result;
}

/// Where a shader's instructions start. The compiler of SDK 4 puts no mark in front of compute code.
std::optional<std::size_t> code_start(const std::uint8_t *control, std::uint32_t mark) {
  if (mark == kGraphicsMagic) {
    return kCodeHeader;
  }
  if (mark == kComputeMagic) {
    return kComputeCode;
  }
  if (read<std::uint32_t>(control, kControlStage) == NVN_SHADER_STAGE_COMPUTE) {
    return 0;
  }
  return std::nullopt;
}

} // namespace

std::uint32_t shader_code_bytes(const std::uint8_t *control) {
  return control != nullptr && read<std::uint32_t>(control, 0) == kControlMagic
             ? read<std::uint32_t>(control, kControlCodeBytes)
             : 0;
}

std::span<const std::uint8_t> shader_settings(const std::uint8_t *control) {
  return {control + kControlConstants, kControlSharedMemory + 4 - kControlConstants};
}

std::optional<ShaderSections> read_shader(const std::uint8_t *control, const std::uint8_t *code) {
  const std::uint32_t bytes = shader_code_bytes(control);
  if (code == nullptr || bytes < sizeof(std::uint32_t) || bytes > kLargestCode) {
    lucent::error("nvn", "a shader's control section or code is not one: {} bytes of code", bytes);
    return std::nullopt;
  }
  const std::uint32_t mark = read<std::uint32_t>(code, 0);
  const std::optional<std::size_t> start = code_start(control, mark);
  const bool compute = mark != kGraphicsMagic;
  if (!start || bytes <= *start + (compute ? 0 : kProgramHeader)) {
    lucent::error("nvn", "a shader's {} bytes of code start with {:#x}", bytes, mark);
    return std::nullopt;
  }
  const std::span<const std::uint8_t> whole(code, bytes);
  ShaderSections sections{.code = whole.subspan(*start),
                          .constants = whole.subspan(std::min(read<std::uint32_t>(control, kControlConstants), bytes)),
                          .early_depth_test = read<std::uint32_t>(control, kControlEarlyTests) != 0};
  if (compute) {
    sections.stage = NVN_SHADER_STAGE_COMPUTE;
    sections.workgroup = read<std::array<std::int32_t, 3>>(control, kControlWorkgroup);
    sections.shared_memory = read<std::int32_t>(control, kControlSharedMemory);
    return sections;
  }
  const std::uint8_t *header = code + kCodeHeader;
  sections.stage = stage_of(read<std::uint32_t>(header, 0));
  if (sections.stage == NVN_SHADER_STAGE_FRAGMENT) {
    sections.reads = fragment_inputs(header);
  } else {
    sections.reads = read<VaryingMask>(header, kHeaderInputs);
    sections.writes = read<VaryingMask>(header, kHeaderOutputs);
  }
  return sections;
}

} // namespace switchport::nvn

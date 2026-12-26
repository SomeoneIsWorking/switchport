#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace switchport::nvn {

/// What a trial has the card do, each by itself.
enum class TrialWork : std::uint8_t {
  WriteBuffer,
  WriteImage,
  Draw,
  /// A shader with more memory of its own than fits in registers.
  Spill,
  /// The same as `WriteBuffer` in memory the program and the card share.
  WriteShared,
};

inline constexpr std::array kTrialWorks{
    TrialWork::WriteBuffer, TrialWork::WriteImage, TrialWork::Draw, TrialWork::Spill, TrialWork::WriteShared};

[[nodiscard]] constexpr std::string_view name_of(TrialWork work) {
  switch (work) {
  case TrialWork::WriteBuffer:
    return "a shader that writes a buffer";
  case TrialWork::WriteImage:
    return "a shader that writes an image";
  case TrialWork::Spill:
    return "a shader with much memory of its own";
  case TrialWork::WriteShared:
    return "a shader that writes memory shared with the program";
  default:
    return "a draw";
  }
}

} // namespace switchport::nvn

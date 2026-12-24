#pragma once

#include <cstdint>

/// Instructions for changes to a program's code.
namespace switchport::cpu::arm64 {

/// From the instruction at `place` to `target`.
struct Reach {
  std::uint64_t place;
  std::uint64_t target;
};

/// adrp x<to>, <page of the target>
constexpr std::uint32_t page_of(std::uint32_t to, Reach reach) {
  const auto pages = static_cast<std::uint32_t>((reach.target >> 12U) - (reach.place >> 12U));
  return 0x90000000U | (pages & 3U) << 29U | (pages >> 2U & 0x7FFFFU) << 5U | to;
}

/// add x<to>, x<to>, <offset of target in its page>
constexpr std::uint32_t add_offset_of(std::uint32_t to, std::uint64_t target) {
  return 0x91000000U | static_cast<std::uint32_t>(target & 0xFFFU) << 10U | to << 5U | to;
}

/// br x<to>
constexpr std::uint32_t jump(std::uint32_t to) {
  return 0xD61F0000U | to << 5U;
}

/// bl <target>, for the instruction at `place`; the two are less than 128 MiB apart.
constexpr std::uint32_t call(std::uint64_t place, std::uint64_t target) {
  return 0x94000000U | (static_cast<std::uint32_t>((target - place) >> 2U) & 0x3FFFFFFU);
}

/// mov w<to>, #value
constexpr std::uint32_t move(std::uint32_t to, std::uint16_t value) {
  return 0x52800000U | static_cast<std::uint32_t>(value) << 5U | to;
}

/// movk x<to>, #value, lsl #32
constexpr std::uint32_t move_upper(std::uint32_t to, std::uint16_t value) {
  return 0xF2C00000U | static_cast<std::uint32_t>(value) << 5U | to;
}

inline constexpr std::uint32_t kNoOperation = 0xD503201F;

} // namespace switchport::cpu::arm64

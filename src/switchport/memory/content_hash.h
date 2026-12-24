#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace switchport::memory {

/// A fast hash to notice that memory changed. Not for untrusted data.
inline std::uint64_t content_hash(const void *data, std::size_t size, std::uint64_t seed = 0) {
  constexpr std::uint64_t kA = 0x9E3779B97F4A7C15;
  constexpr std::uint64_t kB = 0xC2B2AE3D27D4EB4F;
  const auto fold = [](std::uint64_t a, std::uint64_t b) {
    // Zero would swallow the other factor.
    const auto product = static_cast<unsigned __int128>(a == 0 ? kA : a) * (b == 0 ? kB : b);
    return static_cast<std::uint64_t>(product) ^ static_cast<std::uint64_t>(product >> 64U);
  };
  const auto *bytes = static_cast<const std::uint8_t *>(data);
  std::uint64_t lanes[4] = {seed ^ kA, seed ^ kB, seed + kA, seed + kB};
  std::size_t left = size;
  while (left >= 64) {
    std::uint64_t words[8];
    std::memcpy(words, bytes, sizeof(words));
    for (std::size_t i = 0; i < 4; ++i) {
      lanes[i] = fold(words[2 * i] ^ kA ^ lanes[i], words[2 * i + 1] ^ kB);
    }
    bytes += 64;
    left -= 64;
  }
  std::uint64_t tail[8] = {};
  std::memcpy(tail, bytes, left);
  for (std::size_t i = 0; i < 4; ++i) {
    lanes[i] = fold(tail[2 * i] ^ kA ^ lanes[i], tail[2 * i + 1] ^ kB);
  }
  return fold(lanes[0] ^ lanes[1] ^ size, lanes[2] + kA) ^ fold(lanes[3], lanes[1] ^ kB);
}

} // namespace switchport::memory

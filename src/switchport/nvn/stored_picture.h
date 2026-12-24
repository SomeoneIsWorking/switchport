#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace switchport::nvn {

/// Unpacks the largest level of a picture as games keep them in files: ASTC blocks of 5x5 texels in the order of the
/// console's graphics memory. Returns rows of RGBA texels. Throws `std::runtime_error` when `stored` is too short.
[[nodiscard]] std::vector<std::uint8_t>
unpack_astc_5x5(std::span<const std::uint8_t> stored, std::uint32_t width, std::uint32_t height);

} // namespace switchport::nvn

#pragma once

#include <cstdint>
#include <vector>

namespace switchport::nvn {

/// A finished picture as the player would see it: top row first, four bytes a pixel, red first.
struct Frame {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t number = 0;
    std::vector<std::uint8_t> pixels;
};

} // namespace switchport::nvn

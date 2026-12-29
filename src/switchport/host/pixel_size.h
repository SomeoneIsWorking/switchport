#pragma once

#include <cstdint>

namespace switchport::host {

/// Of a window, nothing while it cannot be seen.
struct PixelSize {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
};

} // namespace switchport::host

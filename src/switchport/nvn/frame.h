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

/// Which texels a maintainer wants.
struct TextureRequest {
  std::uint64_t storage = 0;
  /// The hash of the shader whose first draw or dispatch the copy comes before; 0 for the end of the frame.
  std::uint64_t before_shader = 0;
  /// The layer, or the slice of a texture with depth.
  std::uint32_t layer = 0;
};

/// The first level of one layer of a texture as the graphics card holds it, rows without gaps.
struct RawPicture {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  /// The `VkFormat` by number.
  std::uint32_t format = 0;
  std::vector<std::uint8_t> bytes;
};

} // namespace switchport::nvn

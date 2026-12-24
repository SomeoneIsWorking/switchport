#include "switchport/nvn/stored_picture.h"

#include "switchport/nvn/astc_decoder.h"
#include "switchport/nvn/formats.h"
#include "switchport/nvn/texture_layout.h"

#include <cstddef>
#include <stdexcept>

namespace switchport::nvn {

std::vector<std::uint8_t>
unpack_astc_5x5(std::span<const std::uint8_t> stored, std::uint32_t width, std::uint32_t height) {
  const FormatInfo &format = format_info(NVN_FORMAT_RGBA_ASTC_5x5);
  const TextureLayout layout({.format = NVN_FORMAT_RGBA_ASTC_5x5, .width = width, .height = height, .depth = 1});
  if (stored.size() < layout.size()) {
    throw std::runtime_error("a picture is shorter than its size");
  }
  const std::size_t across = (width + format.block_width - 1U) / format.block_width;
  const std::size_t down = (height + format.block_height - 1U) / format.block_height;
  const std::size_t row_bytes = across * format.block_bytes;
  std::vector<std::uint8_t> blocks(row_bytes * down);
  layout.read(stored.data(),
              0,
              0,
              {.width = width, .height = height},
              {.data = blocks.data(), .row_bytes = row_bytes, .slice_bytes = blocks.size()});
  std::vector<std::uint8_t> texels(std::size_t{width} * height * 4);
  AstcDecoder().decode(format, blocks.data(), width, height, texels.data());
  return texels;
}

} // namespace switchport::nvn

#include "switchport/nvn/redrawn_pictures.h"

#include "switchport/memory/content_hash.h"
#include "switchport/nvn/astc_decoder.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

namespace {

bool is_of(const RedrawnPicture &picture, const FormatInfo &format) {
  return AstcDecoder::is_astc(format) && picture.block_width == format.block_width &&
         picture.block_height == format.block_height;
}

} // namespace

bool RedrawnPictures::has(const FormatInfo &format) const {
  return std::ranges::any_of(pictures_, [&format](const RedrawnPicture &picture) {
    return is_of(picture, format);
  });
}

const RedrawnPicture *RedrawnPictures::find(const FormatInfo &format,
                                            std::uint32_t width,
                                            std::uint32_t height,
                                            std::span<const std::uint8_t> blocks) const {
  for (const RedrawnPicture &picture : pictures_) {
    if (!is_of(picture, format) || picture.width != width || picture.height != height) {
      continue;
    }
    const std::uint64_t content = memory::content_hash(blocks.data(), blocks.size());
    lucent::debug("texture", "a picture of a redrawn one's size holds {:#x}", content);
    if (content == picture.content) {
      return &picture;
    }
  }
  return nullptr;
}

} // namespace switchport::nvn

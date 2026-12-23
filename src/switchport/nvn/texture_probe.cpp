#include "switchport/nvn/texture_probe.h"

#include <algorithm>
#include <utility>

namespace switchport::nvn {

std::optional<RawPicture> TextureProbe::take(const TextureRequest &request, std::chrono::milliseconds timeout) {
  std::unique_lock lock(mutex_);
  request_ = request;
  texels_.reset();
  waiting_ = true;
  finished_.wait_for(lock, timeout, [this] {
    return texels_.has_value();
  });
  waiting_ = false;
  request_.reset();
  return std::exchange(texels_, std::nullopt);
}

bool TextureProbe::wanted_before(std::uint64_t shader) {
  if (!waiting_) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  return request_ && request_->before_shader == shader;
}

void TextureProbe::record() {
  const TextureRequest request = [this] {
    const std::lock_guard lock(mutex_);
    return std::exchange(request_, std::nullopt).value_or(TextureRequest{});
  }();
  Image *image = images_.at(request.storage);
  if (image == nullptr || image->samples != VK_SAMPLE_COUNT_1_BIT ||
      request.layer >= std::max(image->layers, image->extent.depth)) {
    return;
  }
  const FormatInfo &format = images_.held_format(image->textures.front()->shape.format);
  const std::size_t plane = std::size_t{(image->extent.width + format.block_width - 1U) / format.block_width} *
                            ((image->extent.height + format.block_height - 1U) / format.block_height) *
                            format.block_bytes;
  // The stencil values follow the depth.
  const std::size_t stencil = format.has_stencil ? std::size_t{image->extent.width} * image->extent.height : 0;
  const std::size_t depth = format.vulkan == VK_FORMAT_D32_SFLOAT_S8_UINT ? stencil * 4 : plane;
  const std::size_t bytes = depth + stencil;
  const Transient copy = stream_.readback().take(bytes, 256);
  const VkImageAspectFlags aspect = format.is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
  const bool has_depth = image->extent.depth > 1;
  const VkBufferImageCopy region{
      .bufferOffset = copy.offset,
      .bufferRowLength = 0,
      .bufferImageHeight = 0,
      .imageSubresource = {.aspectMask = aspect,
                           .mipLevel = 0,
                           .baseArrayLayer = has_depth ? 0 : request.layer,
                           .layerCount = 1},
      .imageOffset = {.x = 0, .y = 0, .z = has_depth ? static_cast<std::int32_t>(request.layer) : 0},
      .imageExtent = {.width = image->extent.width, .height = image->extent.height, .depth = 1}};
  vkCmdCopyImageToBuffer(stream_.commands(), image->handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &region);
  if (stencil != 0) {
    VkBufferImageCopy second = region;
    second.bufferOffset += depth;
    second.imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    vkCmdCopyImageToBuffer(stream_.commands(), image->handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &second);
  }
  image->used = stream_.ticket();
  stream_.on_finished([this,
                       copy,
                       bytes,
                       width = image->extent.width,
                       height = image->extent.height,
                       number = static_cast<std::uint32_t>(format.vulkan)] {
    {
      const std::lock_guard lock(mutex_);
      texels_ = RawPicture{.width = width, .height = height, .format = number, .bytes = {copy.data, copy.data + bytes}};
    }
    finished_.notify_all();
  });
}

} // namespace switchport::nvn

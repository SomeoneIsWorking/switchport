#include "switchport/nvn/presenter.h"

#include <algorithm>
#include <cstring>

namespace switchport::nvn {

void Presenter::schedule(std::uint32_t index, std::uint32_t interval) {
  const std::lock_guard lock(schedule_mutex_);
  const Clock::time_point from = std::max(Clock::now(), next_slot_);
  next_slot_ = from + kRefresh * std::max(interval, 1U);
  shown_.push_back({.index = index, .from = from});
  if (shown_.size() > kMaxWindowTextures * 2) {
    shown_.pop_front();
  }
}

Presenter::Clock::time_point Presenter::free_at(std::uint32_t index) const {
  const std::lock_guard lock(schedule_mutex_);
  for (std::size_t i = shown_.size(); i-- > 0;) {
    if (shown_.at(i).index == index) {
      // It leaves the screen when the next one comes.
      return i + 1 < shown_.size() ? shown_.at(i + 1).from : Clock::time_point{};
    }
  }
  return {};
}

void Presenter::record_capture(TextureInfo &texture, bool upper_left) {
  GpuStream &stream = renderer_.stream();
  const Image &image = renderer_.images().use(texture, ImageStore::Intent::Read);
  const FormatInfo &format = format_info(texture.shape.format);
  if (format.block_bytes != 4) {
    return;
  }
  const std::uint32_t width = image.extent.width;
  const std::uint32_t height = image.extent.height;
  const Transient copy = stream.readback().take(std::uint64_t{width} * height * 4, 256);
  const VkBufferImageCopy region{.bufferOffset = copy.offset,
                                 .bufferRowLength = 0,
                                 .bufferImageHeight = 0,
                                 .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                                      .mipLevel = 0,
                                                      .baseArrayLayer = 0,
                                                      .layerCount = 1},
                                 .imageOffset = {},
                                 .imageExtent = {.width = width, .height = height, .depth = 1}};
  vkCmdCopyImageToBuffer(stream.commands(), image.handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &region);
  const std::uint64_t number = presented_;
  const bool blue_first = format.vulkan == VK_FORMAT_B8G8R8A8_UNORM || format.vulkan == VK_FORMAT_B8G8R8A8_SRGB;
  stream.on_finished([this, copy, width, height, number, upper_left, blue_first] {
    Frame frame{.width = width,
                .height = height,
                .number = number,
                .pixels = std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
    const std::size_t row = std::size_t{width} * 4;
    for (std::uint32_t y = 0; y < height; ++y) {
      std::memcpy(frame.pixels.data() + y * row, copy.data + (upper_left ? y : height - 1 - y) * row, row);
    }
    for (std::size_t i = 0; blue_first && i < frame.pixels.size(); i += 4) {
      std::swap(frame.pixels[i], frame.pixels[i + 2]);
    }
    {
      const std::lock_guard lock(capture_mutex_);
      capture_ = std::move(frame);
    }
    captured_.notify_all();
  });
}

void Presenter::show(TextureInfo &texture, bool upper_left) {
  ++presented_;
  const bool wanted = [this] {
    const std::lock_guard lock(capture_mutex_);
    return std::exchange(capture_wanted_, false);
  }();
  if (wanted) {
    renderer_.open_commands();
    record_capture(texture, upper_left);
  }
  const auto wanted_texture = [this] {
    const std::lock_guard lock(capture_mutex_);
    return std::exchange(wanted_texture_, std::nullopt);
  }();
  if (wanted_texture) {
    renderer_.open_commands();
    record_texture(*wanted_texture);
  }
  std::optional<PresentSync> shown;
  if (swapchain_ != nullptr) {
    renderer_.open_commands();
    const Image &picture = renderer_.images().use(texture, ImageStore::Intent::Read);
    shown = swapchain_->draw(renderer_.stream().commands(), picture, upper_left);
  }
  renderer_.flush(shown.value_or(PresentSync{}));
  if (shown) {
    swapchain_->present();
  }
  renderer_.next_frame();
}

void Presenter::record_texture(std::uint64_t storage) {
  Image *image = renderer_.images().at(storage);
  if (image == nullptr || image->samples != VK_SAMPLE_COUNT_1_BIT) {
    return;
  }
  const FormatInfo &format = renderer_.images().held_format(image->textures.front()->shape.format);
  const std::size_t plane = std::size_t{(image->extent.width + format.block_width - 1U) / format.block_width} *
                            ((image->extent.height + format.block_height - 1U) / format.block_height) *
                            format.block_bytes;
  // The stencil values follow the depth.
  const std::size_t stencil = format.has_stencil ? std::size_t{image->extent.width} * image->extent.height : 0;
  const std::size_t depth = format.vulkan == VK_FORMAT_D32_SFLOAT_S8_UINT ? stencil * 4 : plane;
  const std::size_t bytes = depth + stencil;
  GpuStream &stream = renderer_.stream();
  const Transient copy = stream.readback().take(bytes, 256);
  const VkImageAspectFlags aspect = format.is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
  const VkBufferImageCopy region{
      .bufferOffset = copy.offset,
      .bufferRowLength = 0,
      .bufferImageHeight = 0,
      .imageSubresource = {.aspectMask = aspect, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
      .imageOffset = {},
      .imageExtent = {.width = image->extent.width, .height = image->extent.height, .depth = 1}};
  vkCmdCopyImageToBuffer(stream.commands(), image->handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &region);
  if (stencil != 0) {
    VkBufferImageCopy second = region;
    second.bufferOffset += depth;
    second.imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    vkCmdCopyImageToBuffer(stream.commands(), image->handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &second);
  }
  image->used = stream.ticket();
  stream.on_finished([this,
                      copy,
                      bytes,
                      width = image->extent.width,
                      height = image->extent.height,
                      number = static_cast<std::uint32_t>(format.vulkan)] {
    {
      const std::lock_guard lock(capture_mutex_);
      texture_ =
          RawPicture{.width = width, .height = height, .format = number, .bytes = {copy.data, copy.data + bytes}};
    }
    captured_.notify_all();
  });
}

std::optional<RawPicture> Presenter::capture_texture(std::uint64_t storage, std::chrono::milliseconds timeout) {
  std::unique_lock lock(capture_mutex_);
  wanted_texture_ = storage;
  texture_.reset();
  captured_.wait_for(lock, timeout, [this] {
    return texture_.has_value();
  });
  return std::exchange(texture_, std::nullopt);
}

std::optional<Frame> Presenter::capture(std::chrono::milliseconds timeout) {
  std::unique_lock lock(capture_mutex_);
  capture_wanted_ = true;
  capture_.reset();
  captured_.wait_for(lock, timeout, [this] {
    return capture_.has_value();
  });
  return std::exchange(capture_, std::nullopt);
}

} // namespace switchport::nvn

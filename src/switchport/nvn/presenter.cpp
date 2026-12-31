#include "switchport/nvn/presenter.h"

#include "switchport/cpu/core.h"

#include <lucent/log.h>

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
  lucent::debug("first", "{} picture {}", cpu::system_tick(), presented_.load());
  const bool wanted = [this] {
    const std::lock_guard lock(capture_mutex_);
    return std::exchange(capture_wanted_, false);
  }();
  if (wanted) {
    renderer_.open_commands();
    record_capture(texture, upper_left);
  }
  if (renderer_.probe().wanted_before(0)) {
    renderer_.open_commands();
    renderer_.probe().record();
  }
  std::optional<PresentSync> shown;
  if (swapchain_ != nullptr) {
    renderer_.open_commands();
    const Image &picture = renderer_.images().use(texture, ImageStore::Intent::Read);
    renderer_.stream().mark(renderer_.stream().commands(), "the copy to the window");
    shown = swapchain_->draw(renderer_.stream().commands(), picture, upper_left);
  }
  renderer_.flush(shown.value_or(PresentSync{}));
  if (shown) {
    swapchain_->present();
  }
  renderer_.next_frame();
  pauses_.picture(first_time_work());
}

FirstTimeWork Presenter::first_time_work() const {
  const Renderer::Counts counts = renderer_.counts();
  const cpu::Translating code = process_.translating();
  return {.shaders = {.count = counts.shader_translations, .ticks = counts.shader_ticks},
          .pipelines = {.count = counts.pipelines_late, .ticks = counts.pipeline_ticks},
          .textures = {.count = counts.textures, .ticks = counts.texture_ticks},
          .code = {.count = code.blocks, .ticks = code.ticks}};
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

#include "switchport/nvn/frame_sample.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <span>
#include <string>

namespace switchport::nvn {

namespace {

constexpr std::uint32_t kPoints = 8;
/// Between two texels in the copy: a multiple of every texel size.
constexpr std::uint32_t kApart = 48;
constexpr std::uint64_t kBufferBytes = 64;
/// Of a pass with many draws, the first shaders are enough to know it by.
constexpr std::size_t kNamedShaders = 4;

/// The middle of one of `kPoints` equal parts.
std::int32_t middle(std::uint32_t part, std::uint32_t size) {
  return static_cast<std::int32_t>((std::uint64_t{part} * 2 + 1) * size / (std::uint64_t{kPoints} * 2));
}

std::string hexadecimal(std::span<const std::uint8_t> bytes) {
  std::string text;
  for (std::size_t at = bytes.size(); at-- > 0;) {
    std::format_to(std::back_inserter(text), "{:02x}", bytes[at]);
  }
  return text;
}

std::string hexadecimal(const std::vector<std::string> &values) {
  if (std::ranges::adjacent_find(values, std::ranges::not_equal_to{}) == values.end()) {
    return std::format(" all {}", values.front());
  }
  std::string text;
  for (const std::string &value : values) {
    text += ' ' + value;
  }
  return text;
}

} // namespace

void FrameSample::uses(std::uint64_t shader) {
  if (on_ && shaders_.size() < kNamedShaders && std::ranges::find(shaders_, shader) == shaders_.end()) {
    shaders_.push_back(shader);
  }
}

void FrameSample::writes(const BufferPlace &place) {
  if (on_ && place.size != 0) {
    buffers_.push_back(place);
  }
}

void FrameSample::after_work() {
  if (!on_) {
    return;
  }
  const std::vector<Image *> images = images_.written_after(seen_writes_);
  seen_writes_ = images_.writes();
  if (images.empty() && buffers_.empty()) {
    shaders_.clear();
    return;
  }
  std::string names;
  for (const std::uint64_t shader : shaders_) {
    std::format_to(std::back_inserter(names), " {:016x}", shader);
  }
  lucent::info("sample", "{}:{}", ++work_, names);
  full_barrier(stream_.commands());
  for (Image *image : images) {
    take(*image);
  }
  for (const BufferPlace &place : buffers_) {
    take(place);
  }
  full_barrier(stream_.commands());
  stream_.note_work();
  shaders_.clear();
  buffers_.clear();
}

void FrameSample::take(Image &image) {
  const FormatInfo &format = images_.held_format(image.textures.front()->shape.format);
  if (image.samples != VK_SAMPLE_COUNT_1_BIT || format.compressed() || format.vulkan == VK_FORMAT_S8_UINT) {
    return;
  }
  const Transient copy = stream_.readback().take(std::uint64_t{kPoints} * kApart, kApart);
  std::array<VkBufferImageCopy, kPoints> regions{};
  for (std::uint32_t i = 0; i < kPoints; ++i) {
    regions.at(i) = {.bufferOffset = copy.offset + std::uint64_t{i} * kApart,
                     .bufferRowLength = 0,
                     .bufferImageHeight = 0,
                     .imageSubresource = {.aspectMask = static_cast<VkImageAspectFlags>(
                                              format.is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                                          .mipLevel = 0,
                                          .baseArrayLayer = static_cast<std::uint32_t>(middle(i, image.layers)),
                                          .layerCount = 1},
                     .imageOffset = {.x = middle(i, image.extent.width),
                                     .y = middle(i * 3 % kPoints, image.extent.height),
                                     .z = middle(i, image.extent.depth)},
                     .imageExtent = {.width = 1, .height = 1, .depth = 1}};
  }
  vkCmdCopyImageToBuffer(
      stream_.commands(), image.handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, kPoints, regions.data());
  image.used = stream_.ticket();
  stream_.on_finished([copy,
                       work = work_,
                       bytes = format.is_depth ? std::min<std::size_t>(format.block_bytes, 4) : format.block_bytes,
                       what = std::format("format {} {}x{}x{}",
                                          static_cast<std::uint32_t>(format.vulkan),
                                          image.extent.width,
                                          image.extent.height,
                                          std::max(image.extent.depth, image.layers))] {
    std::vector<std::string> values;
    values.reserve(kPoints);
    for (std::uint32_t i = 0; i < kPoints; ++i) {
      values.push_back(hexadecimal(std::span(copy.data + std::size_t{i} * kApart, bytes)));
    }
    lucent::info("sample", "{} {}:{}", work, what, hexadecimal(values));
  });
}

void FrameSample::take(const BufferPlace &place) {
  const std::uint64_t bytes = std::min(place.size, kBufferBytes) / 4 * 4;
  if (bytes == 0) {
    return;
  }
  const Transient copy = stream_.readback().take(bytes, 16);
  const VkBufferCopy region{.srcOffset = place.offset, .dstOffset = copy.offset, .size = bytes};
  vkCmdCopyBuffer(stream_.commands(), place.buffer, copy.buffer, 1, &region);
  stream_.on_finished([copy, work = work_, bytes, size = place.size] {
    std::vector<std::string> values;
    values.reserve(bytes / 4);
    for (std::uint64_t at = 0; at < bytes; at += 4) {
      values.push_back(hexadecimal(std::span(copy.data + at, 4)));
    }
    lucent::info("sample", "{} buffer of {:#x} bytes:{}", work, size, hexadecimal(values));
  });
}

void FrameSample::next_frame() {
  if (on_) {
    lucent::info("sample", "the frame ends");
  }
  on_ = wanted_.exchange(false);
  work_ = 0;
  seen_writes_ = images_.writes();
  shaders_.clear();
  buffers_.clear();
}

} // namespace switchport::nvn

#include "switchport/nvn/transfers.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

namespace {

constexpr std::uint64_t kLargestInlineUpdate = 65536;

} // namespace

Transfers::Place Transfers::place(const TextureUse &use, const NVNcopyRegion &region, ImageStore::Intent intent) {
  const Image &image = images_.use(*use.texture, intent);
  const ResolvedView view = images_.view(*use.texture, use.view, ViewUse::Copy);
  Place result;
  result.image = image.handle;
  result.layers = {.aspectMask = format_info(use.texture->shape.format).aspects(),
                   .mipLevel = view.first_level,
                   .baseArrayLayer = 0,
                   .layerCount = 1};
  const auto first = static_cast<std::uint32_t>(std::max(region.zoffset, 0));
  const auto count = static_cast<std::uint32_t>(std::max(region.depth, 1));
  // One-dimensional arrays count their layers in y.
  const bool rows_are_layers = use.texture->shape.target == NVN_TEXTURE_TARGET_1D_ARRAY;
  result.offset = {.x = region.xoffset, .y = rows_are_layers ? 0 : region.yoffset, .z = 0};
  result.extent = {.width = static_cast<std::uint32_t>(region.width),
                   .height = rows_are_layers ? 1 : static_cast<std::uint32_t>(std::max(region.height, 1)),
                   .depth = 1};
  if (image.volume) {
    result.offset.z = static_cast<std::int32_t>(first);
    result.extent.depth = count;
  } else if (rows_are_layers) {
    result.layers.baseArrayLayer = view.first_layer + static_cast<std::uint32_t>(region.yoffset);
    result.layers.layerCount = static_cast<std::uint32_t>(std::max(region.height, 1));
  } else {
    result.layers.baseArrayLayer = view.first_layer + first;
    result.layers.layerCount = count;
  }
  return result;
}

void Transfers::run(const CopyBuffer &command) {
  const auto source = pools_.find(command.source);
  const auto target = pools_.find(command.destination);
  if (!source || !target) {
    lucent::error(
        "nvn", "a buffer copy {:#x} to {:#x} is outside of all memory pools", command.source, command.destination);
    return;
  }
  const VkBufferCopy region{.srcOffset = source->offset,
                            .dstOffset = target->offset,
                            .size = std::min({command.size, source->left(), target->left()})};
  if (region.size > 0) {
    pools_.will_read(*source, region.size);
    pools_.will_write(*target, region.size, PoolChanges::Writes::Whole);
    vkCmdCopyBuffer(stream_.commands(), source->pool->buffer(), target->pool->buffer(), 1, &region);
  }
}

void Transfers::run(const CopyBufferTexture &command) {
  if (command.texture.texture == nullptr || command.region.width <= 0) {
    return;
  }
  const auto buffer = pools_.find(command.buffer);
  if (!buffer) {
    lucent::error("nvn", "a texture copy with {:#x} is outside of all memory pools", command.buffer);
    return;
  }
  const FormatInfo &format = format_info(command.texture.texture->shape.format);
  lucent::debug("texture",
                "copy {} {:#x} format {:#x}: {}x{} at {},{},{}, strides {} {}",
                command.to_texture ? "to" : "from",
                command.texture.texture->storage,
                static_cast<std::uint32_t>(command.texture.texture->shape.format),
                command.region.width,
                command.region.height,
                command.region.xoffset,
                command.region.yoffset,
                command.region.zoffset,
                command.row_stride,
                command.image_stride);
  const Place where =
      place(command.texture, command.region, command.to_texture ? ImageStore::Intent::Write : ImageStore::Intent::Read);
  const std::uint64_t tight_row =
      std::uint64_t{(where.extent.width + format.block_width - 1U) / format.block_width} * format.block_bytes;
  const std::uint64_t row = command.row_stride != 0 ? command.row_stride : tight_row;
  const std::uint64_t rows = (where.extent.height + format.block_height - 1U) / format.block_height;
  const std::uint64_t slice = command.image_stride != 0 ? command.image_stride : row * rows;
  if (images_.is_unpacked(command.texture.texture->shape.format)) {
    copy_unpacked(command, where, *buffer, row, slice);
    return;
  }
  const VkBufferImageCopy region{.bufferOffset = buffer->offset,
                                 .bufferRowLength =
                                     static_cast<std::uint32_t>(row / format.block_bytes * format.block_width),
                                 .bufferImageHeight = static_cast<std::uint32_t>(slice / row * format.block_height),
                                 .imageSubresource = where.layers,
                                 .imageOffset = where.offset,
                                 .imageExtent = where.extent};
  // The last row and slice end where their texels do.
  const std::uint64_t slices = std::uint64_t{where.extent.depth} * where.layers.layerCount;
  const std::uint64_t size = slice * (slices - 1) + row * (rows - 1) + tight_row;
  if (command.to_texture) {
    pools_.will_read(*buffer, size);
    vkCmdCopyBufferToImage(
        stream_.commands(), buffer->pool->buffer(), where.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
  } else {
    // Between rows the bytes stay as they are.
    pools_.will_write(*buffer,
                      size,
                      row == tight_row && slice == row * rows ? PoolChanges::Writes::Whole
                                                              : PoolChanges::Writes::Somewhere);
    vkCmdCopyImageToBuffer(
        stream_.commands(), where.image, VK_IMAGE_LAYOUT_GENERAL, buffer->pool->buffer(), 1, &region);
  }
}

void Transfers::copy_unpacked(const CopyBufferTexture &command,
                              const Place &where,
                              const PoolPlace &buffer,
                              std::uint64_t row_bytes,
                              std::uint64_t slice_bytes) {
  if (!command.to_texture || !buffer.pool->cpu_visible()) {
    lucent::error("nvn", "a copy {} an ASTC texture is not implemented", command.to_texture ? "on the GPU to" : "from");
    return;
  }
  const VkExtent3D extent{where.extent.width, where.extent.height, where.extent.depth * where.layers.layerCount};
  const Transient texels = images_.unpack(
      command.texture.texture->shape.format, buffer.pool->memory + buffer.offset, row_bytes, slice_bytes, extent);
  const VkBufferImageCopy region{.bufferOffset = texels.offset,
                                 .bufferRowLength = 0,
                                 .bufferImageHeight = 0,
                                 .imageSubresource = where.layers,
                                 .imageOffset = where.offset,
                                 .imageExtent = where.extent};
  vkCmdCopyBufferToImage(stream_.commands(), texels.buffer, where.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
}

void Transfers::run(const CopyTexture &command) {
  if (command.source.texture == nullptr || command.destination.texture == nullptr) {
    return;
  }
  const auto whole = [](const TextureUse &use) {
    const VkExtent3D extent =
        use.texture->shape.extent((use.view.set & TextureViewRecord::kLevels) != 0 ? use.view.first_level : 0);
    return NVNcopyRegion{.xoffset = 0,
                         .yoffset = 0,
                         .zoffset = 0,
                         .width = static_cast<int>(extent.width),
                         .height = static_cast<int>(extent.height),
                         .depth = static_cast<int>(std::max(extent.depth, use.texture->shape.layers()))};
  };
  const Place from =
      place(command.source, command.resolve ? whole(command.source) : command.source_region, ImageStore::Intent::Read);
  const Place to = place(command.destination,
                         command.resolve ? whole(command.destination) : command.destination_region,
                         ImageStore::Intent::Write);
  const FormatInfo &from_format = images_.held_format(command.source.texture->shape.format);
  const FormatInfo &to_format = images_.held_format(command.destination.texture->shape.format);
  const bool from_samples = command.source.texture->shape.samples > 1;
  if (from_samples && command.destination.texture->shape.samples <= 1) {
    const VkImageResolve region{.srcSubresource = from.layers,
                                .srcOffset = from.offset,
                                .dstSubresource = to.layers,
                                .dstOffset = to.offset,
                                .extent = from.extent};
    vkCmdResolveImage(
        stream_.commands(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    return;
  }
  constexpr std::uint32_t kMirrors =
      NVN_COPY_FLAGS_MIRROR_X_BIT | NVN_COPY_FLAGS_MIRROR_Y_BIT | NVN_COPY_FLAGS_MIRROR_Z_BIT;
  const bool same_size = from.extent.width == to.extent.width && from.extent.height == to.extent.height &&
                         from.extent.depth == to.extent.depth;
  const bool same_blocks =
      from_format.block_bytes == to_format.block_bytes && from_format.is_depth == to_format.is_depth;
  if (same_blocks && (command.flags & kMirrors) == 0 &&
      (same_size || from_format.block_width != to_format.block_width)) {
    // Extents count in the source's texels when only one side is compressed.
    const VkImageCopy region{.srcSubresource = from.layers,
                             .srcOffset = from.offset,
                             .dstSubresource = to.layers,
                             .dstOffset = to.offset,
                             .extent = from.extent};
    vkCmdCopyImage(
        stream_.commands(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    return;
  }
  const auto corners = [&](const Place &at, bool mirrored) {
    VkOffset3D first = at.offset;
    VkOffset3D last{.x = at.offset.x + static_cast<std::int32_t>(at.extent.width),
                    .y = at.offset.y + static_cast<std::int32_t>(at.extent.height),
                    .z = at.offset.z + static_cast<std::int32_t>(at.extent.depth)};
    if (mirrored && (command.flags & NVN_COPY_FLAGS_MIRROR_X_BIT) != 0) {
      std::swap(first.x, last.x);
    }
    if (mirrored && (command.flags & NVN_COPY_FLAGS_MIRROR_Y_BIT) != 0) {
      std::swap(first.y, last.y);
    }
    return std::array{first, last};
  };
  VkImageBlit region{};
  region.srcSubresource = from.layers;
  region.dstSubresource = to.layers;
  std::ranges::copy(corners(from, false), region.srcOffsets);
  std::ranges::copy(corners(to, true), region.dstOffsets);
  const bool smooth = (command.flags & NVN_COPY_FLAGS_LINEAR_FILTER_BIT) != 0 && !from_format.is_depth;
  vkCmdBlitImage(stream_.commands(),
                 from.image,
                 VK_IMAGE_LAYOUT_GENERAL,
                 to.image,
                 VK_IMAGE_LAYOUT_GENERAL,
                 1,
                 &region,
                 smooth ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void Transfers::run(const ClearBuffer &command) {
  if (const auto target = pools_.find(command.address)) {
    const std::uint64_t size = std::min(command.size, target->left()) / 4 * 4;
    if (size > 0) {
      pools_.will_write(*target, size, PoolChanges::Writes::Whole);
      vkCmdFillBuffer(stream_.commands(), target->pool->buffer(), target->offset, size, command.value);
    }
  }
}

void Transfers::run(const ClearTexture &command) {
  if (command.texture.texture == nullptr) {
    return;
  }
  const Place where = place(command.texture, command.region, ImageStore::Intent::Write);
  const VkImageSubresourceRange range{.aspectMask = where.layers.aspectMask,
                                      .baseMipLevel = where.layers.mipLevel,
                                      .levelCount = 1,
                                      .baseArrayLayer = where.layers.baseArrayLayer,
                                      .layerCount = where.layers.layerCount};
  const VkExtent3D whole = command.texture.texture->shape.extent(where.layers.mipLevel);
  if (where.extent.width < whole.width || where.extent.height < whole.height || where.extent.depth < whole.depth) {
    lucent::error("nvn",
                  "a clear of a part of a texture ({}x{} of {}x{}) clears all of it",
                  where.extent.width,
                  where.extent.height,
                  whole.width,
                  whole.height);
  }
  if ((range.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) != 0) {
    VkClearColorValue value{};
    std::ranges::copy(command.value, value.uint32);
    vkCmdClearColorImage(stream_.commands(), where.image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
  } else {
    const VkClearDepthStencilValue value{.depth = std::bit_cast<float>(command.value[0]), .stencil = 0};
    vkCmdClearDepthStencilImage(stream_.commands(), where.image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
  }
}

void Transfers::run(const UpdateBuffer &command) {
  const auto target = pools_.find(command.buffer + command.offset);
  if (!target || command.count == 0) {
    return;
  }
  const std::uint64_t size = std::min(command.count * sizeof(std::uint32_t), target->left());
  pools_.will_write(*target, size, PoolChanges::Writes::Whole);
  if (size <= kLargestInlineUpdate) {
    vkCmdUpdateBuffer(stream_.commands(), target->pool->buffer(), target->offset, size, trailing(command));
    return;
  }
  const Transient data = stream_.transient().take(size, 16);
  std::memcpy(data.data, trailing(command), size);
  const VkBufferCopy region{.srcOffset = data.offset, .dstOffset = target->offset, .size = size};
  vkCmdCopyBuffer(stream_.commands(), data.buffer, target->pool->buffer(), 1, &region);
}

void Transfers::run(const ReportValue &command) {
  if (command.mode != ReportValue::kWrite) {
    lucent::error("nvn", "an event that adds to its value is not implemented");
    return;
  }
  if (const auto target = pools_.find(command.address)) {
    pools_.will_write(*target, sizeof(command.value), PoolChanges::Writes::Whole);
    vkCmdFillBuffer(stream_.commands(), target->pool->buffer(), target->offset, sizeof(command.value), command.value);
  }
}

} // namespace switchport::nvn

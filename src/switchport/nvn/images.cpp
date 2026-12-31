#include "switchport/nvn/images.h"

#include "switchport/cpu/core.h"
#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>

namespace switchport::nvn {

namespace {

constexpr std::string_view kUpload = "an image upload";

/// Batches an image stays unused before it may go.
constexpr std::uint64_t kIdleBatches = 240;

VkImageViewType view_type(NVNtextureTarget target, ViewUse use) {
  switch (target) {
  case NVN_TEXTURE_TARGET_1D:
    return VK_IMAGE_VIEW_TYPE_1D;
  case NVN_TEXTURE_TARGET_1D_ARRAY:
    return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
  case NVN_TEXTURE_TARGET_3D:
    return use == ViewUse::Target ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_3D;
  case NVN_TEXTURE_TARGET_2D_ARRAY:
  case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY:
    return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  case NVN_TEXTURE_TARGET_CUBEMAP:
    return use == ViewUse::Sampled ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY:
    return use == ViewUse::Sampled ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  default:
    return use == ViewUse::Target ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
  }
}

VkComponentSwizzle component(std::uint8_t swizzle, const FormatInfo &format) {
  if (format.is_depth && swizzle >= NVN_TEXTURE_SWIZZLE_R && swizzle <= NVN_TEXTURE_SWIZZLE_B) {
    return VK_COMPONENT_SWIZZLE_R;
  }
  switch (swizzle) {
  case NVN_TEXTURE_SWIZZLE_ZERO:
    return VK_COMPONENT_SWIZZLE_ZERO;
  case NVN_TEXTURE_SWIZZLE_ONE:
    return VK_COMPONENT_SWIZZLE_ONE;
  case NVN_TEXTURE_SWIZZLE_R:
    return VK_COMPONENT_SWIZZLE_R;
  case NVN_TEXTURE_SWIZZLE_G:
    return VK_COMPONENT_SWIZZLE_G;
  case NVN_TEXTURE_SWIZZLE_B:
    return VK_COMPONENT_SWIZZLE_B;
  default:
    return format.opaque || format.is_depth ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_A;
  }
}

/// A storage image may not have an sRGB format: the program's shader writes the encoded values itself.
VkFormat without_srgb(VkFormat format) {
  switch (format) {
  case VK_FORMAT_R8G8B8A8_SRGB:
    return VK_FORMAT_R8G8B8A8_UNORM;
  case VK_FORMAT_B8G8R8A8_SRGB:
    return VK_FORMAT_B8G8R8A8_UNORM;
  default:
    return format;
  }
}

VkImageMemoryBarrier2 first_layout(const Image &image, VkImageAspectFlags aspects) {
  return {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
          .pNext = nullptr,
          .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
          .srcAccessMask = 0,
          .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
          .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
          .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
          .newLayout = VK_IMAGE_LAYOUT_GENERAL,
          .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
          .image = image.handle,
          .subresourceRange = {.aspectMask = aspects,
                               .baseMipLevel = 0,
                               .levelCount = VK_REMAINING_MIP_LEVELS,
                               .baseArrayLayer = 0,
                               .layerCount = VK_REMAINING_ARRAY_LAYERS}};
}

/// The CPU can lay these texels out for the graphics card as they are.
bool copies_plainly(const FormatInfo &format) {
  return !format.is_depth || format.vulkan == VK_FORMAT_D16_UNORM ||
         (format.vulkan == VK_FORMAT_D32_SFLOAT && format.block_bytes == 4);
}

/// The first level of both is the same bytes in the same places.
bool shares_layout(const TextureShape &left, const TextureShape &right) {
  const auto row_bytes = [](const TextureShape &shape) {
    const FormatInfo &format = format_info(shape.format);
    return (shape.extent(0).width + format.block_width - 1U) / format.block_width * format.block_bytes;
  };
  const auto rows = [](const TextureShape &shape) {
    const FormatInfo &format = format_info(shape.format);
    return (shape.extent(0).height + format.block_height - 1U) / format.block_height;
  };
  return row_bytes(left) == row_bytes(right) && rows(left) == rows(right) && left.linear() == right.linear() &&
         left.extent(0).depth == right.extent(0).depth && left.layers() == right.layers() && left.samples <= 1 &&
         right.samples <= 1;
}

} // namespace

std::size_t ImageStore::TextureKeyHash::operator()(const TextureKey &key) const {
  std::uint64_t swizzle = key.reads_stencil;
  for (const std::uint8_t each : key.swizzle) {
    swizzle = swizzle << 8 | each;
  }
  return memory::content_hash(&key.shape, sizeof(key.shape), key.storage ^ swizzle * 0x9E3779B97F4A7C15);
}

ImageStore::ImageStore(const GpuDevice &device,
                       GpuStream &stream,
                       PoolStore &pools,
                       ImageAddresses &addresses,
                       std::function<void()> leave_rendering)
    : device_(device), stream_(stream), pools_(pools), addresses_(addresses),
      leave_rendering_(std::move(leave_rendering)) {}

ImageStore::~ImageStore() {
  for (const auto &[storage, image] : images_) {
    destroy(*image);
  }
  for (const auto &image : replaced_) {
    destroy(*image);
  }
}

TextureInfo *ImageStore::intern(
    const TextureShape &shape, Swizzle swizzle, std::uint8_t reads_stencil, Pool &pool, std::uint64_t offset) {
  const TextureKey key{
      .storage = pool.identity + offset, .shape = shape, .swizzle = swizzle, .reads_stencil = reads_stencil};
  const std::lock_guard lock(textures_mutex_);
  auto &texture = textures_[key];
  if (texture == nullptr) {
    texture = std::make_unique<TextureInfo>(shape, key.storage);
    texture->swizzle = swizzle;
    texture->reads_stencil = reads_stencil;
    by_storage_.emplace(key.storage, texture.get());
  }
  texture->pool = &pool;
  texture->offset = offset;
  ++texture->revision;
  return texture.get();
}

void ImageStore::storage_changed(std::uint64_t storage, std::uint64_t size) {
  constexpr std::uint64_t kLargestTexture = 1ULL << 30;
  const std::lock_guard lock(textures_mutex_);
  for (auto at = by_storage_.lower_bound(storage > kLargestTexture ? storage - kLargestTexture : 0);
       at != by_storage_.end() && at->first < storage + size;
       ++at) {
    if (at->first + at->second->layout.size() > storage) {
      ++at->second->revision;
    }
  }
}

void ImageStore::pool_gone(const Pool &pool) {
  const std::lock_guard lock(textures_mutex_);
  for (auto at = by_storage_.lower_bound(pool.identity);
       at != by_storage_.end() && at->first < pool.identity + pool.size;
       ++at) {
    const Pool *expected = &pool;
    if (at->second->pool == expected) {
      at->second->pool = nullptr;
    }
  }
}

VkCommandBuffer ImageStore::commands_for(const Image &image, std::string_view work) {
  if (image.used == stream_.ticket() && image.in_main) {
    leave_rendering_();
    full_barrier(stream_.commands());
    stream_.mark(stream_.commands(), work);
    return stream_.commands();
  }
  const VkCommandBuffer commands = stream_.early_commands();
  stream_.mark(commands, work);
  return commands;
}

Image *ImageStore::find_shared(const TextureInfo &texture) const {
  const FormatInfo &format = format_info(texture.shape.format);
  const VkExtent3D extent = texture.shape.extent(0);
  const auto [first, last] = images_.equal_range(texture.storage);
  for (auto at = first; at != last; ++at) {
    Image &image = *at->second;
    const TextureInfo &other = *image.textures.front();
    const FormatInfo &other_format = format_info(other.shape.format);
    const bool same_texels = format.is_depth || other_format.is_depth
                                 ? format.vulkan == other_format.vulkan
                                 : format.block_bytes == other_format.block_bytes &&
                                       format.block_width == other_format.block_width &&
                                       format.block_height == other_format.block_height;
    if (same_texels && image.extent.width == extent.width && image.extent.height == extent.height &&
        image.extent.depth == extent.depth && image.layers == texture.shape.layers() &&
        image.levels == std::max(texture.shape.levels, 1U) && other.shape.samples == texture.shape.samples &&
        other.shape.linear() == texture.shape.linear() && image.volume == (texture.shape.dimensions() == 3)) {
      return &image;
    }
  }
  return nullptr;
}

Image &ImageStore::create(TextureInfo &texture, bool as_storage) {
  const TextureShape &shape = texture.shape;
  const FormatInfo &format = held_format(shape.format);
  auto owned = std::make_unique<Image>();
  Image &image = *owned;
  image.serial = next_serial_++;
  image.format = format.vulkan;
  image.extent = shape.extent(0);
  image.levels = std::max(shape.levels, 1U);
  image.layers = shape.layers();
  image.samples = static_cast<VkSampleCountFlagBits>(std::max(shape.samples, 1U));
  image.volume = shape.dimensions() == 3;
  image.is_storage = as_storage;
  image.storage = texture.storage;
  image.bytes = texture.layout.size();

  const VkFormatFeatureFlags2 features = device_.format_properties(format.vulkan).optimalTilingFeatures;
  VkImageUsageFlags usage =
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  if ((features & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT) == 0) {
    lucent::error(
        "gpu", "the graphics card cannot read texture format {:#x}", static_cast<std::uint32_t>(shape.format));
  }
  if ((features & VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT) != 0) {
    usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  }
  if ((features & VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
    usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  }
  if (as_storage) {
    usage |= VK_IMAGE_USAGE_STORAGE_BIT;
  }
  VkImageCreateFlags flags = 0;
  if (!format.is_depth && !format.has_stencil) {
    flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
  }
  if (image.volume) {
    flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
  }
  if (shape.dimensions() == 2 && image.layers >= 6 && image.extent.width == image.extent.height &&
      image.samples == VK_SAMPLE_COUNT_1_BIT) {
    flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
  }
  const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                               .pNext = nullptr,
                               .flags = flags,
                               .imageType = shape.dimensions() == 1   ? VK_IMAGE_TYPE_1D
                                            : shape.dimensions() == 2 ? VK_IMAGE_TYPE_2D
                                                                      : VK_IMAGE_TYPE_3D,
                               .format = format.vulkan,
                               .extent = image.extent,
                               .mipLevels = image.levels,
                               .arrayLayers = image.layers,
                               .samples = image.samples,
                               .tiling = VK_IMAGE_TILING_OPTIMAL,
                               .usage = usage,
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                               .queueFamilyIndexCount = 0,
                               .pQueueFamilyIndices = nullptr,
                               .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  VmaAllocationInfo placed{};
  check(vmaCreateImage(device_.allocator(), &info, &allocation, &image.handle, &image.allocation, &placed),
        "create a texture");
  addresses_.add(image.handle, image.allocation, as_storage, image.extent);
  image.memory_bytes = placed.size;
  image_bytes_ += placed.size;

  const VkImageMemoryBarrier2 barrier = first_layout(image, format.aspects());
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .pNext = nullptr,
                                    .dependencyFlags = 0,
                                    .memoryBarrierCount = 0,
                                    .pMemoryBarriers = nullptr,
                                    .bufferMemoryBarrierCount = 0,
                                    .pBufferMemoryBarriers = nullptr,
                                    .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &barrier};
  const VkCommandBuffer commands = stream_.early_commands();
  stream_.mark(commands, "a new image");
  vkCmdPipelineBarrier2(commands, &dependency);
  images_.emplace(image.storage, std::move(owned));
  return image;
}

Image &ImageStore::find_or_create(TextureInfo &texture, bool as_storage) {
  if (texture.image == nullptr) {
    Image *image = find_shared(texture);
    if (image == nullptr) {
      image = &create(texture, as_storage);
    }
    image->textures.push_back(&texture);
    texture.image = image;
  }
  if (as_storage && !texture.image->is_storage) {
    make_storage(texture, texture.image);
  }
  return *texture.image;
}

void ImageStore::make_storage(TextureInfo &texture, Image *&image) {
  // The same texels in an image that shaders may write.
  Image &old = *image;
  Image &next = create(texture, true);
  ++generation_;
  next.content = old.content.load();
  next.returning = old.returning;
  next.written = old.written;
  next.checked = old.checked;
  next.last_write = old.last_write;
  next.shown_write = old.shown_write;
  if (old.used != 0) {
    leave_rendering_();
    const VkCommandBuffer commands = stream_.commands();
    full_barrier(commands);
    std::vector<VkImageCopy> regions;
    for (std::uint32_t level = 0; level < old.levels; ++level) {
      const VkImageSubresourceLayers layers{
          .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level, .baseArrayLayer = 0, .layerCount = old.layers};
      regions.push_back({.srcSubresource = layers,
                         .srcOffset = {},
                         .dstSubresource = layers,
                         .dstOffset = {},
                         .extent = texture.shape.extent(level)});
    }
    stream_.mark(commands, "a copy to an image that shaders write");
    vkCmdCopyImage(commands,
                   old.handle,
                   VK_IMAGE_LAYOUT_GENERAL,
                   next.handle,
                   VK_IMAGE_LAYOUT_GENERAL,
                   static_cast<std::uint32_t>(regions.size()),
                   regions.data());
    full_barrier(commands);
    stream_.note_work();
    old.used = next.used = stream_.ticket();
    next.in_main = true;
  }
  next.textures = std::exchange(old.textures, {});
  for (TextureInfo *each : next.textures) {
    each->image = &next;
  }
  for (auto &[each, target] : to_write_back_) {
    if (target == &old) {
      target = &next;
    }
  }
  retire(old);
}

void ImageStore::retire(const Image &image) {
  const auto [first, last] = images_.equal_range(image.storage);
  const auto at = std::find_if(first, last, [&image](const auto &each) {
    return each.second.get() == &image;
  });
  replaced_.push_back(std::move(at->second));
  images_.erase(at);
}

void ImageStore::destroy(Image &image) {
  for (const auto &[key, view] : image.views) {
    vkDestroyImageView(device_.handle(), view, nullptr);
  }
  addresses_.remove(image.handle);
  vmaDestroyImage(device_.allocator(), image.handle, image.allocation);
  image_bytes_ -= image.memory_bytes;
}

void ImageStore::clear(Image &image) {
  const VkCommandBuffer commands = commands_for(image, "an image clear");
  const FormatInfo &format = format_info(image.textures.front()->shape.format);
  const VkImageSubresourceRange range{.aspectMask = format.aspects(),
                                      .baseMipLevel = 0,
                                      .levelCount = VK_REMAINING_MIP_LEVELS,
                                      .baseArrayLayer = 0,
                                      .layerCount = VK_REMAINING_ARRAY_LAYERS};
  if (format.is_depth || format.has_stencil) {
    const VkClearDepthStencilValue value{.depth = 0, .stencil = 0};
    vkCmdClearDepthStencilImage(commands, image.handle, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
  } else {
    const VkClearColorValue value{};
    vkCmdClearColorImage(commands, image.handle, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
  }
}

void ImageStore::upload(TextureInfo &texture, Image &image, const std::uint8_t *texels) {
  const FormatInfo &format = format_info(texture.shape.format);
  std::vector<VkBufferImageCopy> regions;
  std::uint64_t total = 0;
  const auto rows_of = [&](std::uint32_t level) {
    const VkExtent3D extent = texture.shape.extent(level);
    const std::size_t row =
        std::size_t{(extent.width + format.block_width - 1U) / format.block_width} * format.block_bytes;
    return TextureLayout::Rows{.data = nullptr,
                               .row_bytes = row,
                               .slice_bytes = row * ((extent.height + format.block_height - 1U) / format.block_height)};
  };
  for (std::uint32_t level = 0; level < image.levels; ++level) {
    const VkExtent3D extent = texture.shape.extent(level);
    total = (total + 15) / 16 * 16;
    regions.push_back({.bufferOffset = total,
                       .bufferRowLength = 0,
                       .bufferImageHeight = 0,
                       .imageSubresource = {.aspectMask = format.aspects(),
                                            .mipLevel = level,
                                            .baseArrayLayer = 0,
                                            .layerCount = image.layers},
                       .imageOffset = {},
                       .imageExtent = extent});
    total += rows_of(level).slice_bytes * extent.depth * image.layers;
  }
  const bool unpacks = is_unpacked(texture.shape.format);
  image.redrawn = nullptr;
  Transient staging;
  std::uint8_t *target = nullptr;
  if (unpacks) {
    blocks_.resize(total);
    target = blocks_.data();
  } else {
    staging = stream_.transient().take(total, 256);
    target = staging.data;
  }
  for (std::uint32_t level = 0; level < image.levels; ++level) {
    const VkExtent3D extent = texture.shape.extent(level);
    TextureLayout::Rows rows = rows_of(level);
    rows.data = target + regions[level].bufferOffset;
    for (std::uint32_t layer = 0; layer < image.layers; ++layer) {
      texture.layout.read(
          texels, level, layer, {.width = extent.width, .height = extent.height, .depth = extent.depth}, rows);
      rows.data += rows.slice_bytes * extent.depth;
    }
    regions[level].bufferOffset += staging.offset;
  }
  if (unpacks) {
    image.redrawn_revision = redrawn_.revision();
    image.redrawn = redrawn_.find(format, image.extent.width, image.extent.height, {target, rows_of(0).slice_bytes});
    for (std::uint32_t level = 0; level < image.levels; ++level) {
      VkExtent3D extent = texture.shape.extent(level);
      extent.depth *= image.layers;
      const TextureLayout::Rows rows = rows_of(level);
      const Transient texels_of_level = unpack(texture.shape.format,
                                               target + regions[level].bufferOffset,
                                               rows.row_bytes,
                                               rows.slice_bytes,
                                               extent,
                                               image.redrawn);
      regions[level].bufferOffset = texels_of_level.offset;
      vkCmdCopyBufferToImage(commands_for(image, kUpload),
                             texels_of_level.buffer,
                             image.handle,
                             VK_IMAGE_LAYOUT_GENERAL,
                             1,
                             &regions[level]);
    }
    return;
  }
  vkCmdCopyBufferToImage(commands_for(image, kUpload),
                         staging.buffer,
                         image.handle,
                         VK_IMAGE_LAYOUT_GENERAL,
                         static_cast<std::uint32_t>(regions.size()),
                         regions.data());
}

const FormatInfo &ImageStore::held_format(NVNformat format) const {
  const FormatInfo &own = format_info(format);
  if (!AstcDecoder::is_astc(own) ||
      (!redrawn_.has(own) &&
       (device_.format_properties(own.vulkan).optimalTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT) != 0)) {
    return own;
  }
  return format_info(format >= NVN_FORMAT_RGBA_ASTC_4x4_SRGB ? NVN_FORMAT_RGBA8_SRGB : NVN_FORMAT_RGBA8);
}

Transient ImageStore::unpack(NVNformat format,
                             const std::uint8_t *blocks,
                             std::size_t row_bytes,
                             std::size_t slice_bytes,
                             VkExtent3D extent,
                             const RedrawnPicture *redrawn) {
  constexpr std::size_t kTexelBytes = 4;
  const FormatInfo &from = format_info(format);
  const std::size_t picture = std::size_t{extent.width} * extent.height * kTexelBytes;
  const std::size_t tight = std::size_t{(extent.width + from.block_width - 1U) / from.block_width} * from.block_bytes;
  const std::size_t rows = (extent.height + from.block_height - 1U) / from.block_height;
  const Transient target = stream_.transient().take(picture * extent.depth, 256);
  // Decoding reads and writes around its place, which is slow in memory meant for the graphics card.
  texels_.resize(picture);
  std::vector<std::uint8_t> gathered;
  for (std::uint32_t slice = 0; slice < extent.depth; ++slice) {
    const std::uint8_t *source = blocks + slice * slice_bytes;
    if (row_bytes != tight) {
      gathered.resize(tight * rows);
      for (std::size_t row = 0; row < rows; ++row) {
        std::memcpy(gathered.data() + row * tight, source + row * row_bytes, tight);
      }
      source = gathered.data();
    }
    astc_.decode(from, source, extent.width, extent.height, texels_.data());
    if (redrawn != nullptr) {
      redrawn->redraw(texels_, extent.width, extent.height);
    }
    std::memcpy(target.data + slice * picture, texels_.data(), picture);
  }
  return target;
}

bool ImageStore::may_differ(const Pool &pool, const TextureInfo &texture, Image &image) const {
  if (!pool.cpu_visible()) {
    return false;
  }
  const std::uint64_t now = pool.flushes ? pool.flushes->of(texture.offset, texture.layout.size()) : frame_;
  return std::exchange(image.checked, now) != now;
}

void ImageStore::refresh(TextureInfo &texture, Image &image) {
  Pool *pool = texture.pool;
  if (pool == nullptr || image.returning > stream_.finished()) {
    return;
  }
  const std::uint32_t revision = texture.revision;
  const bool fresh = image.used == 0 && image.content == 0;
  const bool may_change = may_differ(*pool, texture, image);
  const bool outdated = image.redrawn != nullptr && image.redrawn_revision != redrawn_.revision();
  if (!fresh && texture.seen_revision == revision && !may_change && !outdated) {
    return;
  }
  texture.seen_revision = revision;
  const FormatInfo &format = format_info(texture.shape.format);
  const std::uint64_t offset = texture.offset;
  const std::uint64_t size = std::min(texture.layout.size(), pool->size - std::min(pool->size, offset));
  if (size < texture.layout.size()) {
    lucent::error("nvn", "a texture's storage runs past its memory pool");
    return;
  }
  if (image.samples != VK_SAMPLE_COUNT_1_BIT || !copies_plainly(format)) {
    if (fresh) {
      image.content = 1;
      clear(image);
    }
    return;
  }
  const std::uint64_t begin = cpu::system_tick();
  const std::uint8_t *texels = pools_.gather(*pool, offset, size, scratch_);
  const std::uint64_t content = memory::content_hash(texels, size) | 1U;
  if (content == image.content && !outdated) {
    return;
  }
  if (!fresh) {
    lucent::debug("texture",
                  "new texels for {}x{} format {:#x} at {:#x}, revision {}",
                  image.extent.width,
                  image.extent.height,
                  static_cast<std::uint32_t>(texture.shape.format),
                  texture.storage,
                  revision);
  }
  image.content = content;
  upload(texture, image, texels);
  ++uploads_;
  upload_ticks_ += cpu::system_tick() - begin;
  lucent::debug("first",
                "{} texture {:#x} {} {}",
                cpu::system_tick(),
                static_cast<std::uint32_t>(texture.shape.format),
                size,
                cpu::system_tick() - begin);
}

void ImageStore::take_newer(const TextureInfo &texture, Image &image) {
  Image *newest = nullptr;
  for (auto [at, end] = images_.equal_range(image.storage); at != end; ++at) {
    Image &other = *at->second;
    if (&other != &image && other.last_write > (newest == nullptr ? image.shown_write : newest->last_write)) {
      newest = &other;
    }
  }
  if (newest == nullptr) {
    return;
  }
  image.shown_write = newest->last_write;
  const TextureShape &from = newest->textures.front()->shape;
  const TextureShape &to = texture.shape;
  const FormatInfo &from_format = format_info(from.format);
  const FormatInfo &to_format = format_info(to.format);
  if (!shares_layout(from, to) || !copies_plainly(from_format) || !copies_plainly(to_format) ||
      is_unpacked(from.format) || is_unpacked(to.format)) {
    lucent::debug("texture",
                  "{}x{} format {:#x} at {:#x} cannot show what was written as {}x{} format {:#x}",
                  image.extent.width,
                  image.extent.height,
                  static_cast<std::uint32_t>(to.format),
                  image.storage,
                  newest->extent.width,
                  newest->extent.height,
                  static_cast<std::uint32_t>(from.format));
    return;
  }
  leave_rendering_();
  const VkCommandBuffer commands = stream_.commands();
  const std::uint64_t row =
      std::uint64_t{(image.extent.width + to_format.block_width - 1U) / to_format.block_width} * to_format.block_bytes;
  const std::uint64_t rows = (image.extent.height + to_format.block_height - 1U) / to_format.block_height;
  const Transient between = stream_.scratch().take(row * rows * image.extent.depth * image.layers, 256);
  const auto region = [&between](const Image &of, const FormatInfo &format) {
    return VkBufferImageCopy{.bufferOffset = between.offset,
                             .bufferRowLength = 0,
                             .bufferImageHeight = 0,
                             .imageSubresource = {.aspectMask = format.aspects(),
                                                  .mipLevel = 0,
                                                  .baseArrayLayer = 0,
                                                  .layerCount = of.layers},
                             .imageOffset = {},
                             .imageExtent = of.extent};
  };
  const VkBufferImageCopy out = region(*newest, from_format);
  const VkBufferImageCopy in = region(image, to_format);
  full_barrier(commands);
  stream_.mark(commands, "a copy between two images of the same memory");
  vkCmdCopyImageToBuffer(commands, newest->handle, VK_IMAGE_LAYOUT_GENERAL, between.buffer, 1, &out);
  full_barrier(commands);
  vkCmdCopyBufferToImage(commands, between.buffer, image.handle, VK_IMAGE_LAYOUT_GENERAL, 1, &in);
  full_barrier(commands);
  stream_.note_work();
  newest->used = stream_.ticket();
  newest->in_main = true;
}

Image &ImageStore::use(TextureInfo &texture, Intent intent, bool as_storage) {
  Image &image = find_or_create(texture, as_storage);
  refresh(texture, image);
  take_newer(texture, image);
  if (intent == Intent::Write) {
    image.last_write = image.shown_write = ++writes_;
  }
  image.used = stream_.ticket();
  image.in_main = true;
  if (intent == Intent::Write && image.written != stream_.ticket()) {
    image.written = stream_.ticket();
    Pool *pool = texture.pool;
    // Programs read rows; what is in the console's block order only the graphics card reads.
    if (texture.shape.linear() && pool != nullptr && pool->cpu_visible() && image.samples == VK_SAMPLE_COUNT_1_BIT &&
        copies_plainly(format_info(texture.shape.format)) && !is_unpacked(texture.shape.format)) {
      to_write_back_.emplace_back(&texture, &image);
    }
  }
  return image;
}

ResolvedView ImageStore::view(TextureInfo &texture, const TextureViewRecord &view, ViewUse use) {
  Image &image = *texture.image;
  const auto is_set = [&view](TextureViewRecord::Set bit) {
    return (view.set & bit) != 0;
  };
  ViewKey key{
      .view = view,
      .swizzle = use != ViewUse::Sampled               ? kIdentitySwizzle
                 : is_set(TextureViewRecord::kSwizzle) ? view.swizzle
                                                       : texture.swizzle,
      .reads_stencil = is_set(TextureViewRecord::kStencilMode) ? view.reads_stencil : texture.reads_stencil,
      .use = use,
      .target = is_set(TextureViewRecord::kTarget) ? static_cast<NVNtextureTarget>(view.target) : texture.shape.target,
      .format = is_set(TextureViewRecord::kFormat) ? static_cast<NVNformat>(view.format) : texture.shape.format};
  ResolvedView result;
  result.first_level = is_set(TextureViewRecord::kLevels) ? view.first_level : 0;
  result.first_layer = is_set(TextureViewRecord::kLayers) ? view.first_layer : 0;
  result.extent = texture.shape.extent(result.first_level);
  const std::uint32_t slices =
      image.volume && use != ViewUse::Sampled && use != ViewUse::Storage ? result.extent.depth : image.layers;
  result.layers = view.layers_of(slices);
  if (use == ViewUse::Copy) {
    return result;
  }
  for (const auto &[known, handle] : image.views) {
    if (known == key) {
      result.view = handle;
      return result;
    }
  }
  result.view = create_view(image, key, result);
  image.views.emplace_back(key, result.view);
  return result;
}

VkImageView ImageStore::create_view(const Image &image, const ViewKey &key, const ResolvedView &range) const {
  const FormatInfo &format = held_format(key.format);
  VkImageAspectFlags aspects = format.aspects();
  if (key.use == ViewUse::Sampled && format.is_depth && format.has_stencil) {
    aspects = key.reads_stencil != 0 ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
  }
  VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT;
  if (key.use == ViewUse::Storage) {
    usage = VK_IMAGE_USAGE_STORAGE_BIT;
  } else if (key.use == ViewUse::Target) {
    usage = format.is_depth || format.has_stencil ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                  : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  }
  const VkImageViewUsageCreateInfo usage_info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .pNext = nullptr, .usage = usage};
  const VkImageViewType type = view_type(key.target, key.use);
  std::uint32_t layers = range.layers;
  if (type == VK_IMAGE_VIEW_TYPE_1D || type == VK_IMAGE_VIEW_TYPE_2D || type == VK_IMAGE_VIEW_TYPE_3D) {
    layers = 1;
  } else if (type == VK_IMAGE_VIEW_TYPE_CUBE) {
    layers = 6;
  }
  const bool one_level = key.use != ViewUse::Sampled;
  const std::uint32_t levels = one_level ? 1 : key.view.levels_of(image.levels);
  const VkImageViewCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .pNext = &usage_info,
      .flags = 0,
      .image = image.handle,
      .viewType = type,
      .format = key.use == ViewUse::Storage ? without_srgb(format.vulkan) : format.vulkan,
      .components = {.r = component(key.swizzle[0], format),
                     .g = component(key.swizzle[1], format),
                     .b = component(key.swizzle[2], format),
                     .a = component(key.swizzle[3], format)},
      .subresourceRange = {.aspectMask = aspects,
                           .baseMipLevel = range.first_level,
                           .levelCount = levels,
                           .baseArrayLayer = image.volume && type == VK_IMAGE_VIEW_TYPE_3D ? 0 : range.first_layer,
                           .layerCount = layers}};
  VkImageViewCreateInfo plain = info;
  if (key.use != ViewUse::Sampled) {
    plain.components = {};
  }
  VkImageView view = VK_NULL_HANDLE;
  check(vkCreateImageView(device_.handle(), &plain, nullptr, &view), "create a view of a texture");
  return view;
}

void ImageStore::write_back(TextureInfo &texture, Image &image) {
  Pool *pool = texture.pool;
  if (pool == nullptr) {
    return;
  }
  const FormatInfo &format = format_info(texture.shape.format);
  const VkExtent3D extent = image.extent;
  const std::size_t row =
      std::size_t{(extent.width + format.block_width - 1U) / format.block_width} * format.block_bytes;
  const std::size_t slice = row * ((extent.height + format.block_height - 1U) / format.block_height);
  // Only the first level: programs read back what they drew, not a whole chain.
  const Transient copy = stream_.readback().take(slice * extent.depth * image.layers, 256);
  const VkBufferImageCopy region{.bufferOffset = copy.offset,
                                 .bufferRowLength = 0,
                                 .bufferImageHeight = 0,
                                 .imageSubresource = {.aspectMask = format.aspects(),
                                                      .mipLevel = 0,
                                                      .baseArrayLayer = 0,
                                                      .layerCount = image.layers},
                                 .imageOffset = {},
                                 .imageExtent = extent};
  stream_.mark(stream_.commands(), "a copy back to the program");
  vkCmdCopyImageToBuffer(stream_.commands(), image.handle, VK_IMAGE_LAYOUT_GENERAL, copy.buffer, 1, &region);
  image.returning = stream_.ticket();
  lucent::debug("texture",
                "{}x{} format {:#x} at {:#x} goes back to the program",
                extent.width,
                extent.height,
                static_cast<std::uint32_t>(texture.shape.format),
                texture.storage);
  stream_.on_finished([&texture, &image, memory = pool->memory + texture.offset, data = copy.data, row, slice, extent] {
    TextureLayout::Rows rows{.data = data, .row_bytes = row, .slice_bytes = slice};
    for (std::uint32_t layer = 0; layer < image.layers; ++layer) {
      texture.layout.write(
          memory, 0, layer, {.width = extent.width, .height = extent.height, .depth = extent.depth}, rows);
      rows.data += slice * extent.depth;
    }
    image.content = memory::content_hash(memory, texture.layout.size()) | 1U;
    if (Pool *back = texture.pool; back != nullptr) {
      back->note_write(texture.offset, texture.layout.size());
    }
  });
}

void ImageStore::finish_batch() {
  if (!to_write_back_.empty()) {
    leave_rendering_();
    full_barrier(stream_.commands());
    for (const auto &[texture, image] : to_write_back_) {
      write_back(*texture, *image);
    }
    to_write_back_.clear();
  }
}

std::vector<Image *> ImageStore::written_after(std::uint64_t writes) const {
  std::vector<Image *> found;
  for (const auto &[storage, image] : images_) {
    if (image->last_write > writes && !image->textures.empty()) {
      found.push_back(image.get());
    }
  }
  std::ranges::sort(found, {}, &Image::last_write);
  return found;
}

Image *ImageStore::at(std::uint64_t storage) const {
  Image *latest = nullptr;
  for (auto [each, end] = images_.equal_range(storage); each != end; ++each) {
    if (latest == nullptr || each->second->used > latest->used) {
      latest = each->second.get();
    }
  }
  return latest;
}

void ImageStore::next_frame() {
  ++frame_;
  const std::uint64_t finished = stream_.finished();
  for (auto at = images_.begin(); at != images_.end();) {
    Image &image = *at->second;
    const bool gone = std::ranges::all_of(image.textures, [](const TextureInfo *texture) {
      return texture->pool.load() == nullptr;
    });
    if (gone && image.used + kIdleBatches < stream_.ticket() && std::max(image.used, image.returning) <= finished) {
      for (TextureInfo *texture : image.textures) {
        texture->image = nullptr;
      }
      destroy(image);
      at = images_.erase(at);
    } else {
      ++at;
    }
  }
  std::erase_if(replaced_, [this, finished](const std::unique_ptr<Image> &image) {
    if (std::max(image->used, image->returning) > finished) {
      return false;
    }
    destroy(*image);
    return true;
  });
}

} // namespace switchport::nvn

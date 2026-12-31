#include "switchport/nvn/nothing_bound.h"

#include "switchport/nvn/shaders.h"

#include <cstring>

namespace switchport::nvn {

namespace {

/// The largest uniform buffer a program binds.
constexpr std::uint64_t kBytes = 0x10000;
/// Every driver has it for both kinds of texel buffer.
constexpr VkFormat kTexelFormat = VK_FORMAT_R32_SFLOAT;
constexpr std::uint32_t kStorageBit = 1U << 16;
constexpr std::uint32_t kCubeFaces = 6;

VkImageViewType view_type(std::uint16_t kind, bool storage) {
  const bool layered = (kind & kSamplerArray) != 0;
  switch (kind & 0xFFU) {
  case kSampler1D:
    return layered ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
  case kSampler3D:
    return VK_IMAGE_VIEW_TYPE_3D;
  case kSamplerCube:
    if (storage) {
      return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    }
    return layered ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
  default:
    return layered ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
  }
}

VkImageType image_type(VkImageViewType type) {
  switch (type) {
  case VK_IMAGE_VIEW_TYPE_1D:
  case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
    return VK_IMAGE_TYPE_1D;
  case VK_IMAGE_VIEW_TYPE_3D:
    return VK_IMAGE_TYPE_3D;
  default:
    return VK_IMAGE_TYPE_2D;
  }
}

VkFormat format_of(std::uint16_t kind) {
  if ((kind & kSamplerShadow) != 0) {
    return VK_FORMAT_D32_SFLOAT;
  }
  if ((kind & kSamplerSigned) != 0) {
    return VK_FORMAT_R32_SINT;
  }
  return (kind & kSamplerUnsigned) != 0 ? VK_FORMAT_R32_UINT : VK_FORMAT_R8G8B8A8_UNORM;
}

GpuBuffer zeros(const GpuDevice &device, VkBufferUsageFlags usage) {
  GpuBuffer buffer(device, kBytes, usage, GpuBuffer::Access::Upload);
  std::memset(buffer.mapped(), 0, kBytes);
  return buffer;
}

} // namespace

NothingBound::NothingBound(const GpuDevice &device, GpuStream &stream) : device_(device), stream_(stream) {
  if (device.shader_use() != ShaderUse::Narrow) {
    return;
  }
  zeros_.emplace(zeros(device,
                       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                           VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT));
  written_.emplace(zeros(device, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT));
  texels_ = make_texels(*zeros_);
  written_texels_ = make_texels(*written_);
}

NothingBound::~NothingBound() {
  for (const auto &[kind, picture] : pictures_) {
    vkDestroyImageView(device_.handle(), picture.view, nullptr);
    vmaDestroyImage(device_.allocator(), picture.image, picture.memory);
  }
  vkDestroyBufferView(device_.handle(), texels_, nullptr);
  vkDestroyBufferView(device_.handle(), written_texels_, nullptr);
}

VkBuffer NothingBound::buffer(VkDescriptorType type) const {
  if (type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
    return written_ ? written_->handle() : VK_NULL_HANDLE;
  }
  return buffer();
}

VkBufferView NothingBound::make_texels(const GpuBuffer &buffer) const {
  const VkBufferViewCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
                                    .pNext = nullptr,
                                    .flags = 0,
                                    .buffer = buffer.handle(),
                                    .format = kTexelFormat,
                                    .offset = 0,
                                    .range = VK_WHOLE_SIZE};
  VkBufferView view = VK_NULL_HANDLE;
  check(vkCreateBufferView(device_.handle(), &info, nullptr, &view), "make a view of a buffer of zeros");
  return view;
}

VkImageView NothingBound::view(std::uint16_t kind, bool storage) {
  if (!zeros_) {
    return VK_NULL_HANDLE;
  }
  const auto [at, is_new] = pictures_.try_emplace(kind | (storage ? kStorageBit : 0U));
  if (is_new) {
    at->second = make(kind, storage);
  }
  return at->second.view;
}

NothingBound::Picture NothingBound::make(std::uint16_t kind, bool storage) {
  const VkImageViewType type = view_type(kind, storage);
  const bool cube = type == VK_IMAGE_VIEW_TYPE_CUBE || type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
  const bool many = (kind & kSamplerMultisample) != 0 && !storage;
  const VkFormat format = format_of(kind);
  const VkImageSubresourceRange whole{
      .aspectMask =
          VkImageAspectFlags{format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT},
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = cube ? kCubeFaces : 1};
  const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                               .pNext = nullptr,
                               .flags = cube ? VkImageCreateFlags{VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT} : 0,
                               .imageType = image_type(type),
                               .format = format,
                               .extent = {.width = 1, .height = 1, .depth = 1},
                               .mipLevels = 1,
                               .arrayLayers = whole.layerCount,
                               .samples = many ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT,
                               .tiling = VK_IMAGE_TILING_OPTIMAL,
                               .usage =
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                   VkImageUsageFlags{storage ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT},
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                               .queueFamilyIndexCount = 0,
                               .pQueueFamilyIndices = nullptr,
                               .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  Picture picture;
  check(vmaCreateImage(device_.allocator(), &info, &allocation, &picture.image, &picture.memory, nullptr),
        "make an image of zeros");
  const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .image = picture.image,
                                   .viewType = type,
                                   .format = format,
                                   .components = {},
                                   .subresourceRange = whole};
  check(vkCreateImageView(device_.handle(), &view, nullptr, &picture.view), "make a view of an image of zeros");

  const VkCommandBuffer commands = stream_.early_commands();
  VkImageMemoryBarrier2 ready{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                              .pNext = nullptr,
                              .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                              .srcAccessMask = VK_ACCESS_2_NONE,
                              .dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT,
                              .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                              .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                              .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = picture.image,
                              .subresourceRange = whole};
  VkDependencyInfo before{};
  before.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  before.imageMemoryBarrierCount = 1;
  before.pImageMemoryBarriers = &ready;
  vkCmdPipelineBarrier2(commands, &before);
  if (format == VK_FORMAT_D32_SFLOAT) {
    const VkClearDepthStencilValue zero{};
    vkCmdClearDepthStencilImage(commands, picture.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
  } else {
    const VkClearColorValue zero{};
    vkCmdClearColorImage(commands, picture.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &whole);
  }
  full_barrier(commands);
  return picture;
}

} // namespace switchport::nvn

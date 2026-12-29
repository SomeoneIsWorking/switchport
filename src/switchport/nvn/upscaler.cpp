#include "switchport/nvn/upscaler.h"

#include "switchport/nvn/upscaler_shaders.h"

#include <cmath>
#include <cstring>

namespace switchport::nvn {

namespace {

constexpr std::uint32_t kConstants = 1;
constexpr std::uint32_t kResult = 35;
constexpr std::uint32_t kPicture = Bindings::kLastOwnBinding;
constexpr std::uint32_t kGroup = 16;
constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
/// In stops below the sharpest, as AMD's sample has it.
constexpr float kSharpness = 0.2F;

SamplerState smooth_and_clamped() {
  SamplerState state;
  state.min_filter = NVN_MIN_FILTER_LINEAR;
  state.mag_filter = NVN_MAG_FILTER_LINEAR;
  state.wrap = {NVN_WRAP_MODE_CLAMP_TO_EDGE, NVN_WRAP_MODE_CLAMP_TO_EDGE, NVN_WRAP_MODE_CLAMP_TO_EDGE};
  return state;
}

/// `FsrEasuCon` of ffx_fsr1.h for a picture that fills its texture.
std::array<float, 16> enlarging_constants(VkExtent2D from, VkExtent2D to) {
  const auto width = static_cast<float>(from.width);
  const auto height = static_cast<float>(from.height);
  const float across = width / static_cast<float>(to.width);
  const float down = height / static_cast<float>(to.height);
  return {across,
          down,
          0.5F * across - 0.5F,
          0.5F * down - 0.5F,
          1 / width,
          1 / height,
          1 / width,
          -1 / height,
          -1 / width,
          2 / height,
          1 / width,
          2 / height,
          0,
          4 / height,
          0,
          0};
}

} // namespace

Upscaler::Upscaler(const GpuDevice &device, GpuStream &stream, ShaderStore &shaders)
    : device_(device), stream_(stream), shaders_(shaders), samplers_(device),
      sampler_(samplers_.intern(smooth_and_clamped())), enlarge_(shaders.make_compute(upscaler_shaders::kEnlarge)),
      sharpen_(shaders.make_compute(upscaler_shaders::kSharpen)) {}

Upscaler::~Upscaler() {
  for (const Result *result : {&enlarged_, &sharpened_}) {
    vkDestroyImageView(device_.handle(), result->view, nullptr);
    vmaDestroyImage(device_.allocator(), result->image, result->allocation);
  }
  shaders_.destroy(*enlarge_);
  shaders_.destroy(*sharpen_);
}

const PreparedTexture *Upscaler::enlarge(
    VkImageView picture, VkExtent2D size, VkExtent2D wanted, const DescriptorSets &sets, const Dispatch &dispatch) {
  if (!enlarge_->usable() || !sharpen_->usable()) {
    return nullptr;
  }
  resize(wanted, sets);
  PreparedTexture source{.sampler = sampler_->handle, .view = picture};
  sets.prepare(source);
  run(*enlarge_, source, enlarged_, enlarging_constants(size, wanted), dispatch);
  run(*sharpen_, enlarged_.texture, sharpened_, std::array{std::exp2(-kSharpness), 0.0F, 0.0F, 0.0F}, dispatch);
  return &sharpened_.texture;
}

void Upscaler::run(const ShaderVariant &shader,
                   const PreparedTexture &picture,
                   const Result &result,
                   std::span<const float> constants,
                   const Dispatch &dispatch) {
  const Transient memory = stream_.transient().take(constants.size_bytes(), 256);
  std::memcpy(memory.data, constants.data(), constants.size_bytes());
  dispatch(shader,
           [&](DescriptorSets &sets) {
             sets.buffer(kConstants,
                         {.buffer = memory.buffer,
                          .offset = memory.offset,
                          .address = memory.address,
                          .size = constants.size_bytes()});
             sets.image(kResult, result.view);
             sets.texture(kPicture, picture);
           },
           {(size_.width + kGroup - 1) / kGroup, (size_.height + kGroup - 1) / kGroup, 1});
}

void Upscaler::resize(VkExtent2D size, const DescriptorSets &sets) {
  if (size.width == size_.width && size.height == size_.height) {
    return;
  }
  release();
  size_ = size;
  create(enlarged_, sets);
  create(sharpened_, sets);
}

void Upscaler::release() {
  for (Result *result : {&enlarged_, &sharpened_}) {
    if (result->image != VK_NULL_HANDLE) {
      stream_.on_finished([&device = device_, old = *result] {
        vkDestroyImageView(device.handle(), old.view, nullptr);
        vmaDestroyImage(device.allocator(), old.image, old.allocation);
      });
    }
    *result = {};
  }
}

void Upscaler::create(Result &result, const DescriptorSets &sets) {
  const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                               .pNext = nullptr,
                               .flags = 0,
                               .imageType = VK_IMAGE_TYPE_2D,
                               .format = kFormat,
                               .extent = {.width = size_.width, .height = size_.height, .depth = 1},
                               .mipLevels = 1,
                               .arrayLayers = 1,
                               .samples = VK_SAMPLE_COUNT_1_BIT,
                               .tiling = VK_IMAGE_TILING_OPTIMAL,
                               .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                               .queueFamilyIndexCount = 0,
                               .pQueueFamilyIndices = nullptr,
                               .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(device_.allocator(), &info, &allocation, &result.image, &result.allocation, nullptr),
        "create a picture to enlarge into");
  constexpr VkImageSubresourceRange kWhole{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                           .baseMipLevel = 0,
                                           .levelCount = 1,
                                           .baseArrayLayer = 0,
                                           .layerCount = 1};
  const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .image = result.image,
                                   .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                   .format = kFormat,
                                   .components = {},
                                   .subresourceRange = kWhole};
  check(vkCreateImageView(device_.handle(), &view, nullptr, &result.view), "create a view");
  const VkImageMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                      .pNext = nullptr,
                                      .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                                      .srcAccessMask = 0,
                                      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                      .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                                      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .image = result.image,
                                      .subresourceRange = kWhole};
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .pNext = nullptr,
                                    .dependencyFlags = 0,
                                    .memoryBarrierCount = 0,
                                    .pMemoryBarriers = nullptr,
                                    .bufferMemoryBarrierCount = 0,
                                    .pBufferMemoryBarriers = nullptr,
                                    .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &barrier};
  vkCmdPipelineBarrier2(stream_.commands(), &dependency);
  result.texture = {.sampler = sampler_->handle, .view = result.view};
  sets.prepare(result.texture);
}

} // namespace switchport::nvn

#include "switchport/nvn/trial_bench.h"

#include "switchport/memory/host_pages.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace switchport::nvn {

namespace {

/// A driver restarts a card that works on one thing for about two seconds.
constexpr std::uint64_t kLongestWork = 10'000'000'000;
constexpr std::uint32_t kSourceBinding = 1;
constexpr std::uint32_t kTargetBinding = 19;
constexpr std::uint32_t kImageBinding = 35;
constexpr VkExtent3D kVolume{.width = 1, .height = 1, .depth = 6};
constexpr VkFormat kVolumeFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr std::uint64_t kSharedBytes = 0x100000;
constexpr std::array<std::uint32_t, 4> kOnes{1, 1, 1, 1};
constexpr VkImageSubresourceRange kWhole{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                         .baseMipLevel = 0,
                                         .levelCount = 1,
                                         .baseArrayLayer = 0,
                                         .layerCount = VK_REMAINING_ARRAY_LAYERS};

} // namespace

TrialBench::ProgramPages::ProgramPages() : base_(memory::host::allocate(kSharedBytes)) {}

TrialBench::ProgramPages::~ProgramPages() {
  memory::host::unreserve(base_, kSharedBytes);
}

std::uint8_t *TrialBench::ProgramPages::data() const {
  return reinterpret_cast<std::uint8_t *>(base_); // NOLINT(performance-no-int-to-ptr): a host address
}

TrialBench::TrialBench(const GpuDevice &device, const DescriptorLayout &layout)
    : device_(device), way_(std::make_unique<TrialWay>(device, layout)) {
  if (device.shared_pages() != SharedPages::None) {
    shared_.emplace(device, pages_.data(), kSharedBytes);
  }
  make_images();
  write_descriptors();
  make_commands();
}

TrialBench::~TrialBench() {
  device_.wait_idle();
  vkDestroyFence(device_.handle(), fence_, nullptr);
  vkDestroyCommandPool(device_.handle(), command_pool_, nullptr);
  for (const Image &each : {picture_, volume_}) {
    vkDestroyImageView(device_.handle(), each.view, nullptr);
    vmaDestroyImage(device_.allocator(), each.image, each.memory);
  }
}

bool TrialBench::can(TrialWork work) const {
  return work != TrialWork::WriteShared || shared_.has_value();
}

std::optional<TrialWork> TrialBench::lost_with() {
  const auto *const lost = std::ranges::find_if(kTrialWorks, [this](TrialWork work) {
    return can(work) && !survives(work);
  });
  return lost == kTrialWorks.end() ? std::nullopt : std::optional(*lost);
}

bool TrialBench::survives(TrialWork work) {
  const VkDevice device = device_.handle();
  record(work);
  const VkCommandBufferSubmitInfo commands{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                           .pNext = nullptr,
                                           .commandBuffer = commands_,
                                           .deviceMask = 0};
  const VkSubmitInfo2 batch{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                            .pNext = nullptr,
                            .flags = 0,
                            .waitSemaphoreInfoCount = 0,
                            .pWaitSemaphoreInfos = nullptr,
                            .commandBufferInfoCount = 1,
                            .pCommandBufferInfos = &commands,
                            .signalSemaphoreInfoCount = 0,
                            .pSignalSemaphoreInfos = nullptr};
  return vkQueueSubmit2(device_.queue(), 1, &batch, fence_) == VK_SUCCESS &&
         vkWaitForFences(device, 1, &fence_, VK_TRUE, kLongestWork) == VK_SUCCESS &&
         vkResetFences(device, 1, &fence_) == VK_SUCCESS;
}

/// With the flags and uses the renderer gives images that shaders write.
TrialBench::Image TrialBench::make_image(
    VkImageType type, VkFormat format, VkExtent3D extent, VkImageCreateFlags flags, VkImageUsageFlags usage) const {
  Image made;
  const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                               .pNext = nullptr,
                               .flags = flags,
                               .imageType = type,
                               .format = format,
                               .extent = extent,
                               .mipLevels = 1,
                               .arrayLayers = 1,
                               .samples = VK_SAMPLE_COUNT_1_BIT,
                               .tiling = VK_IMAGE_TILING_OPTIMAL,
                               .usage = usage,
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                               .queueFamilyIndexCount = 0,
                               .pQueueFamilyIndices = nullptr,
                               .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(device_.allocator(), &info, &allocation, &made.image, &made.memory, nullptr),
        "create an image for the trial");
  const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .image = made.image,
                                   .viewType = type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
                                   .format = format,
                                   .components = {},
                                   .subresourceRange = kWhole};
  check(vkCreateImageView(device_.handle(), &view, nullptr, &made.view), "create a view for the trial");
  return made;
}

void TrialBench::make_images() {
  constexpr VkImageUsageFlags kCopied =
      VkImageUsageFlags{VK_IMAGE_USAGE_TRANSFER_SRC_BIT} | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  constexpr VkImageCreateFlags kFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
  picture_ = make_image(VK_IMAGE_TYPE_2D,
                        TrialWay::kPictureFormat,
                        {.width = TrialWay::kPicture.width, .height = TrialWay::kPicture.height, .depth = 1},
                        kFlags,
                        kCopied | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
  volume_ = make_image(VK_IMAGE_TYPE_3D,
                       kVolumeFormat,
                       kVolume,
                       kFlags | VkImageCreateFlags{VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT},
                       kCopied | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
}

void TrialBench::write_descriptors() {
  source_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, GpuBuffer::Access::Upload);
  std::memcpy(source_.mapped(), kOnes.data(), sizeof(kOnes));
  target_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, GpuBuffer::Access::Device);
  using Set = TrialWay::Set;
  const auto place = [](const auto &buffer, VkDeviceSize offset = 0) {
    return BufferPlace{
        .buffer = buffer.handle(), .offset = offset, .address = buffer.address() + offset, .size = sizeof(kOnes)};
  };
  way_->buffer(Set::Own, kSourceBinding, place(source_));
  way_->buffer(Set::Own, kTargetBinding, place(target_));
  way_->image(Set::Own, kImageBinding, volume_.view);
  if (shared_) {
    way_->buffer(Set::Shared, kSourceBinding, place(*shared_));
    way_->buffer(Set::Shared, kTargetBinding, place(*shared_, kSharedBytes / 2));
  }
}

void TrialBench::make_commands() {
  const VkCommandPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                     .pNext = nullptr,
                                     .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                     .queueFamilyIndex = device_.queue_family()};
  check(vkCreateCommandPool(device_.handle(), &pool, nullptr, &command_pool_), "create commands for the trial");
  const VkCommandBufferAllocateInfo buffer{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                           .pNext = nullptr,
                                           .commandPool = command_pool_,
                                           .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                           .commandBufferCount = 1};
  check(vkAllocateCommandBuffers(device_.handle(), &buffer, &commands_), "create commands for the trial");
  const VkFenceCreateInfo fence{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .pNext = nullptr, .flags = 0};
  check(vkCreateFence(device_.handle(), &fence, nullptr, &fence_), "create a fence for the trial");
}

void TrialBench::record(TrialWork work) {
  const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                       .pNext = nullptr,
                                       .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                                       .pInheritanceInfo = nullptr};
  check(vkBeginCommandBuffer(commands_, &begin), "begin the trial's commands");
  using Compute = TrialWay::Compute;
  using Set = TrialWay::Set;
  switch (work) {
  case TrialWork::WriteBuffer:
    way_->dispatch(commands_, Compute::Copy, Set::Own);
    break;
  case TrialWork::Spill:
    way_->dispatch(commands_, Compute::Spill, Set::Own);
    break;
  case TrialWork::WriteShared:
    way_->dispatch(commands_, Compute::Copy, Set::Shared);
    break;
  case TrialWork::WriteImage:
    make_writable(volume_.image);
    way_->dispatch(commands_, Compute::Fill, Set::Own);
    break;
  case TrialWork::Draw:
    make_writable(picture_.image);
    draw();
    break;
  }
  check(vkEndCommandBuffer(commands_), "end the trial's commands");
}

void TrialBench::make_writable(VkImage image) {
  const VkImageMemoryBarrier2 ready{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                    .pNext = nullptr,
                                    .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                    .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                                    .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                    .dstAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                    .image = image,
                                    .subresourceRange = kWhole};
  const VkDependencyInfo before{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                .pNext = nullptr,
                                .dependencyFlags = 0,
                                .memoryBarrierCount = 0,
                                .pMemoryBarriers = nullptr,
                                .bufferMemoryBarrierCount = 0,
                                .pBufferMemoryBarriers = nullptr,
                                .imageMemoryBarrierCount = 1,
                                .pImageMemoryBarriers = &ready};
  vkCmdPipelineBarrier2(commands_, &before);
}

void TrialBench::draw() {
  const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                        .pNext = nullptr,
                                        .imageView = picture_.view,
                                        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
                                        .resolveMode = VK_RESOLVE_MODE_NONE,
                                        .resolveImageView = VK_NULL_HANDLE,
                                        .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                        .clearValue = {}};
  const VkRenderingInfo pass{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                             .pNext = nullptr,
                             .flags = 0,
                             .renderArea = {.offset = {}, .extent = TrialWay::kPicture},
                             .layerCount = 1,
                             .viewMask = 0,
                             .colorAttachmentCount = 1,
                             .pColorAttachments = &color,
                             .pDepthAttachment = nullptr,
                             .pStencilAttachment = nullptr};
  vkCmdBeginRendering(commands_, &pass);
  way_->draw(commands_);
  vkCmdEndRendering(commands_);
}

} // namespace switchport::nvn

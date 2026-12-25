#include "switchport/nvn/shader_trial.h"

#include "switchport/memory/host_pages.h"
#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/pools.h"
#include "switchport/nvn/shader_history.h"
#include "switchport/nvn/shaders.h"
#include "switchport/nvn/trial_shaders.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <iterator>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace switchport::nvn {

namespace {

/// A driver restarts a card that works on one thing for about two seconds.
constexpr std::uint64_t kLongestWork = 10'000'000'000;
constexpr std::chrono::seconds kLongestTrial{90};
constexpr VkExtent2D kPicture{.width = 16, .height = 16};
constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t kSourceBinding = 1;
constexpr std::uint32_t kTargetBinding = 19;
constexpr std::array<const char *, 1> kInstanceExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};

constexpr std::uint32_t kImageBinding = 35;
constexpr VkExtent3D kVolume{.width = 1, .height = 1, .depth = 6};
constexpr VkFormat kVolumeFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr std::size_t kMakers = 4;
constexpr std::uint64_t kSharedBytes = 1ULL << 20;

std::string_view name_of(TrialWork work) {
  switch (work) {
  case TrialWork::WriteBuffer:
    return "a shader that writes a buffer";
  case TrialWork::WriteImage:
    return "a shader that writes an image";
  case TrialWork::Spill:
    return "a shader with much memory of its own";
  case TrialWork::WriteShared:
    return "a shader that writes memory shared with the program";
  default:
    return "a draw";
  }
}

/// An image with its memory and a view of all of it.
struct TrialImage {
  VkImage image = VK_NULL_HANDLE;
  VmaAllocation memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
};

/// Memory as the program gets it.
class ProgramPages {
public:
  ProgramPages() = default;
  ~ProgramPages() {
    memory::host::unreserve(base_, kSharedBytes);
  }
  ProgramPages(const ProgramPages &) = delete;
  ProgramPages &operator=(const ProgramPages &) = delete;

  [[nodiscard]] std::uint8_t *data() const {
    return reinterpret_cast<std::uint8_t *>(base_); // NOLINT(performance-no-int-to-ptr): a host address
  }

private:
  std::uint64_t base_ = memory::host::allocate(kSharedBytes);
};

/// The card as the renderer opens it, with small work of each kind.
class OpenedCard final : public TrialCard {
public:
  explicit OpenedCard(std::span<const RecordedShader> shaders) : shaders_(shaders) {
    if (device_.shader_use() != ShaderUse::Objects) {
      throw std::runtime_error("its driver has no shader objects");
    }
    make_shaders();
    make_images();
    write_descriptors();
    make_commands();
  }
  ~OpenedCard() override {
    device_.wait_idle();
    const VkDevice device = device_.handle();
    for (const auto &variant : made_) {
      store_.destroy(*variant);
    }
    for (const VkShaderEXT shader : {copy_, fill_, spill_, triangle_, color_}) {
      vkDestroyShaderEXT(device, shader, nullptr);
    }
    vkDestroyFence(device, fence_, nullptr);
    vkDestroyCommandPool(device, command_pool_, nullptr);
    for (const TrialImage &each : {picture_, volume_}) {
      vkDestroyImageView(device, each.view, nullptr);
      vmaDestroyImage(device_.allocator(), each.image, each.memory);
    }
  }
  OpenedCard(const OpenedCard &) = delete;
  OpenedCard &operator=(const OpenedCard &) = delete;

  void make(std::size_t shader) override {
    const RecordedShader &from = shaders_[shader];
    made_.push_back(store_.translate(from.code, from.state, from.slots));
  }

  std::optional<TrialWork> lost_with() override {
    for (const TrialWork work :
         {TrialWork::WriteBuffer, TrialWork::WriteImage, TrialWork::Draw, TrialWork::Spill, TrialWork::WriteShared}) {
      if (!survives(work)) {
        return work;
      }
    }
    return std::nullopt;
  }

  std::optional<TrialWork> lost_while_making(std::size_t count) override {
    std::atomic<std::size_t> next = 0;
    std::atomic<std::size_t> making = kMakers;
    std::array<std::vector<std::unique_ptr<ShaderVariant>>, kMakers> made;
    std::optional<TrialWork> lost;
    {
      std::vector<std::jthread> makers;
      makers.reserve(kMakers);
      for (auto &mine : made) {
        makers.emplace_back([&](const std::stop_token &stop) {
          for (std::size_t shader = next++; shader < count && !stop.stop_requested(); shader = next++) {
            const RecordedShader &from = shaders_[shader];
            mine.push_back(store_.translate(from.code, from.state, from.slots));
          }
          --making;
        });
      }
      while (!lost && making != 0) {
        lost = lost_with();
      }
      for (std::jthread &maker : makers) {
        maker.request_stop();
      }
    }
    for (auto &each : made) {
      std::ranges::move(each, std::back_inserter(made_));
    }
    return lost ? lost : lost_with();
  }

private:
  bool survives(TrialWork kind) {
    const VkDevice device = device_.handle();
    record(kind);
    const VkCommandBufferSubmitInfo commands{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                             .pNext = nullptr,
                                             .commandBuffer = commands_,
                                             .deviceMask = 0};
    const VkSubmitInfo2 work{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                             .pNext = nullptr,
                             .flags = 0,
                             .waitSemaphoreInfoCount = 0,
                             .pWaitSemaphoreInfos = nullptr,
                             .commandBufferInfoCount = 1,
                             .pCommandBufferInfos = &commands,
                             .signalSemaphoreInfoCount = 0,
                             .pSignalSemaphoreInfos = nullptr};
    return vkQueueSubmit2(device_.queue(), 1, &work, fence_) == VK_SUCCESS &&
           vkWaitForFences(device, 1, &fence_, VK_TRUE, kLongestWork) == VK_SUCCESS &&
           vkResetFences(device, 1, &fence_) == VK_SUCCESS;
  }

  [[nodiscard]] VkShaderEXT
  make_shader(VkShaderStageFlagBits stage, VkShaderStageFlags next, std::span<const std::uint32_t> words) const {
    const VkShaderCreateInfoEXT info{.sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
                                     .pNext = nullptr,
                                     .flags = 0,
                                     .stage = stage,
                                     .nextStage = next,
                                     .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
                                     .codeSize = words.size_bytes(),
                                     .pCode = words.data(),
                                     .pName = "main",
                                     .setLayoutCount = DescriptorLayout::kSets,
                                     .pSetLayouts = layout_.sets().data(),
                                     .pushConstantRangeCount = 0,
                                     .pPushConstantRanges = nullptr,
                                     .pSpecializationInfo = nullptr};
    VkShaderEXT shader = VK_NULL_HANDLE;
    check(vkCreateShadersEXT(device_.handle(), 1, &info, nullptr, &shader), "create a shader for the trial");
    return shader;
  }

  void make_shaders() {
    copy_ = make_shader(VK_SHADER_STAGE_COMPUTE_BIT, 0, trial_shaders::kCopy);
    fill_ = make_shader(VK_SHADER_STAGE_COMPUTE_BIT, 0, trial_shaders::kFill);
    spill_ = make_shader(VK_SHADER_STAGE_COMPUTE_BIT, 0, trial_shaders::kSpill);
    triangle_ = make_shader(VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, trial_shaders::kTriangle);
    color_ = make_shader(VK_SHADER_STAGE_FRAGMENT_BIT, 0, trial_shaders::kColor);
  }

  /// With the flags and uses the renderer gives images that shaders write.
  [[nodiscard]] TrialImage make_image(
      VkImageType type, VkFormat format, VkExtent3D extent, VkImageCreateFlags flags, VkImageUsageFlags usage) const {
    TrialImage made;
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
                                     .viewType =
                                         type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
                                     .format = format,
                                     .components = {},
                                     .subresourceRange = kWhole};
    check(vkCreateImageView(device_.handle(), &view, nullptr, &made.view), "create a view for the trial");
    return made;
  }

  void make_images() {
    constexpr VkImageUsageFlags kCopied = VkImageUsageFlags{VK_IMAGE_USAGE_TRANSFER_SRC_BIT} |
                                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr VkImageCreateFlags kFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
    picture_ = make_image(VK_IMAGE_TYPE_2D,
                          kPictureFormat,
                          {.width = kPicture.width, .height = kPicture.height, .depth = 1},
                          kFlags,
                          kCopied | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    volume_ = make_image(VK_IMAGE_TYPE_3D,
                         kVolumeFormat,
                         kVolume,
                         kFlags | VkImageCreateFlags{VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT},
                         kCopied | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
  }

  void describe(std::uint32_t binding, VkDeviceAddress address, VkDeviceSize bytes, VkDeviceSize set = 0) {
    const VkDescriptorAddressInfoEXT place{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                           .pNext = nullptr,
                                           .address = address,
                                           .range = bytes,
                                           .format = VK_FORMAT_UNDEFINED};
    VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                                .pNext = nullptr,
                                .type = DescriptorLayout::type(binding),
                                .data = {}};
    // The members of the union are pointers to the same structure.
    info.data.pUniformBuffer = &place;
    write(binding, info, set);
  }

  void write(std::uint32_t binding, const VkDescriptorGetInfoEXT &info, VkDeviceSize set = 0) {
    vkGetDescriptorEXT(device_.handle(),
                       &info,
                       layout_.descriptor_bytes(binding),
                       descriptors_.mapped() + set + layout_.offset(binding));
  }

  void write_descriptors() {
    VkDeviceSize bytes = 0;
    vkGetDescriptorSetLayoutSizeEXT(device_.handle(), layout_.sets()[1], &bytes);
    const VkDeviceSize step = device_.descriptor_sizes().descriptorBufferOffsetAlignment;
    shared_set_ = (bytes + step - 1) / step * step;
    descriptors_ = GpuBuffer(device_, shared_set_ + bytes, kDescriptorUsage, GpuBuffer::Access::Upload);
    std::memset(descriptors_.mapped(), 0, shared_set_ + bytes);
    constexpr std::array<std::uint32_t, 4> kOnes{1, 1, 1, 1};
    source_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, GpuBuffer::Access::Upload);
    std::memcpy(source_.mapped(), kOnes.data(), sizeof(kOnes));
    target_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, GpuBuffer::Access::Device);
    describe(kSourceBinding, source_.address(), source_.size());
    describe(kTargetBinding, target_.address(), target_.size());
    describe(kSourceBinding, shared_.address(), sizeof(kOnes), shared_set_);
    describe(kTargetBinding, shared_.address() + kSharedBytes / 2, sizeof(kOnes), shared_set_);
    const VkDescriptorImageInfo volume{
        .sampler = VK_NULL_HANDLE, .imageView = volume_.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                                .pNext = nullptr,
                                .type = DescriptorLayout::type(kImageBinding),
                                .data = {}};
    info.data.pStorageImage = &volume;
    write(kImageBinding, info);
  }

  void make_commands() {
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

  void record(TrialWork work) {
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .pNext = nullptr,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                                         .pInheritanceInfo = nullptr};
    check(vkBeginCommandBuffer(commands_, &begin), "begin the trial's commands");
    const VkDescriptorBufferBindingInfoEXT descriptors{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
                                                       .pNext = nullptr,
                                                       .address = descriptors_.address(),
                                                       .usage = kDescriptorUsage};
    vkCmdBindDescriptorBuffersEXT(commands_, 1, &descriptors);
    switch (work) {
    case TrialWork::WriteBuffer:
      dispatch(copy_);
      break;
    case TrialWork::Spill:
      dispatch(spill_);
      break;
    case TrialWork::WriteShared:
      dispatch(copy_, shared_set_);
      break;
    case TrialWork::WriteImage:
      make_writable(volume_.image);
      dispatch(fill_);
      break;
    case TrialWork::Draw:
      make_writable(picture_.image);
      draw();
      break;
    }
    check(vkEndCommandBuffer(commands_), "end the trial's commands");
  }

  void bind_set(VkPipelineBindPoint point, std::uint32_t set, VkDeviceSize offset = 0) {
    constexpr std::uint32_t kBuffer = 0;
    vkCmdSetDescriptorBufferOffsetsEXT(commands_, point, layout_.pipeline(), set, 1, &kBuffer, &offset);
  }

  void dispatch(VkShaderEXT shader, VkDeviceSize set = 0) {
    constexpr VkShaderStageFlagBits kStage = VK_SHADER_STAGE_COMPUTE_BIT;
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, 1, set);
    vkCmdBindShadersEXT(commands_, 1, &kStage, &shader);
    vkCmdDispatch(commands_, 1, 1, 1);
  }

  void make_writable(VkImage image) {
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

  void draw() {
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
                               .renderArea = {.offset = {}, .extent = kPicture},
                               .layerCount = 1,
                               .viewMask = 0,
                               .colorAttachmentCount = 1,
                               .pColorAttachments = &color,
                               .pDepthAttachment = nullptr,
                               .pStencilAttachment = nullptr};
    vkCmdBeginRendering(commands_, &pass);
    constexpr std::array kStageNames{VK_SHADER_STAGE_VERTEX_BIT,
                                     VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                     VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                     VK_SHADER_STAGE_GEOMETRY_BIT,
                                     VK_SHADER_STAGE_FRAGMENT_BIT};
    const std::array<VkShaderEXT, kStageNames.size()> shaders{
        triangle_, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, color_};
    bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, 2);
    vkCmdBindShadersEXT(commands_, kStageNames.size(), kStageNames.data(), shaders.data());
    DrawState state;
    TargetShape target{.colors = 1};
    target.formats[0] = NVN_FORMAT_RGBA8;
    state.apply(commands_, target, NVN_DRAW_PRIMITIVE_TRIANGLES);
    const VkViewport viewport{.x = 0,
                              .y = 0,
                              .width = static_cast<float>(kPicture.width),
                              .height = static_cast<float>(kPicture.height),
                              .minDepth = 0,
                              .maxDepth = 1};
    vkCmdSetViewportWithCount(commands_, 1, &viewport);
    vkCmdDraw(commands_, 3, 1, 0, 0);
    vkCmdEndRendering(commands_);
  }

  static constexpr VkImageSubresourceRange kWhole{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                                  .baseMipLevel = 0,
                                                  .levelCount = 1,
                                                  .baseArrayLayer = 0,
                                                  .layerCount = VK_REMAINING_ARRAY_LAYERS};
  static constexpr VkBufferUsageFlags kDescriptorUsage =
      VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT;

  std::span<const RecordedShader> shaders_;
  GpuDevice device_{kInstanceExtensions, ShaderUse::Objects};
  DescriptorLayout layout_{device_};
  ShaderStore store_{device_, layout_};
  std::vector<std::unique_ptr<ShaderVariant>> made_;
  VkShaderEXT copy_ = VK_NULL_HANDLE;
  VkShaderEXT fill_ = VK_NULL_HANDLE;
  VkShaderEXT spill_ = VK_NULL_HANDLE;
  VkShaderEXT triangle_ = VK_NULL_HANDLE;
  VkShaderEXT color_ = VK_NULL_HANDLE;
  TrialImage picture_;
  TrialImage volume_;
  GpuBuffer descriptors_;
  GpuBuffer source_;
  GpuBuffer target_;
  ProgramPages pages_;
  SharedMemory shared_{device_, pages_.data(), kSharedBytes};
  VkDeviceSize shared_set_ = 0;
  VkCommandPool command_pool_ = VK_NULL_HANDLE;
  VkCommandBuffer commands_ = VK_NULL_HANDLE;
  VkFence fence_ = VK_NULL_HANDLE;
};

} // namespace

TrialResult try_shaders(std::size_t count,
                        const std::function<std::unique_ptr<TrialCard>()> &open_card,
                        std::chrono::seconds limit) {
  TrialResult result;
  const auto end = std::chrono::steady_clock::now() + limit;
  {
    const std::unique_ptr<TrialCard> card = open_card();
    result.lost_without = card->lost_with();
    while (!result.lost_without && !result.harmful && result.made < count && std::chrono::steady_clock::now() < end) {
      const std::size_t shader = result.made++;
      card->make(shader);
      if (card->lost_with()) {
        result.harmful = shader;
      }
    }
  }
  if (result.harmful) {
    const std::unique_ptr<TrialCard> card = open_card();
    card->make(*result.harmful);
    result.alone = card->lost_with().has_value();
  } else if (!result.lost_without && result.made == count) {
    result.lost_while_making = open_card()->lost_while_making(count);
  }
  return result;
}

std::string find_cause_of_loss(const std::filesystem::path &shaders) {
  const std::vector<RecordedShader> recorded = read_shaders(shaders);
  lucent::info("trial", "looking for what loses the graphics card with shader objects, {} shaders to try", recorded.size());
  try {
    const TrialResult result = try_shaders(
        recorded.size(),
        [&recorded] {
          return std::make_unique<OpenedCard>(recorded);
        },
        kLongestTrial);
    if (result.lost_without) {
      return std::format("{} loses the card without any of the game's shaders", name_of(*result.lost_without));
    }
    if (result.harmful) {
      const ShaderCode &code = recorded.at(*result.harmful).code;
      return std::format("shader {:016x} loses the card by being there ({}; stage {}, {} bytes, number {} of {})",
                         code.hash,
                         result.alone ? "also alone" : "not alone",
                         static_cast<int>(code.stage),
                         code.code.size(),
                         result.made,
                         recorded.size());
    }
    if (result.lost_while_making) {
      return std::format("{} loses the card while shaders are made", name_of(*result.lost_while_making));
    }
    return std::format("none of {} shaders loses the card, {} tried", recorded.size(), result.made);
  } catch (const std::exception &error) {
    return std::format("the card cannot be tried: {}", error.what());
  }
}

} // namespace switchport::nvn

#include "switchport/nvn/shader_trial.h"

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/shader_history.h"
#include "switchport/nvn/shaders.h"
#include "switchport/nvn/trial_shaders.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <span>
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

/// The card as the renderer opens it, with a small draw and a small dispatch.
class OpenedCard final : public TrialCard {
public:
  explicit OpenedCard(std::span<const RecordedShader> shaders) : shaders_(shaders) {
    make_shaders();
    make_picture();
    write_descriptors();
    make_commands();
  }
  ~OpenedCard() override {
    device_.wait_idle();
    const VkDevice device = device_.handle();
    for (const auto &variant : made_) {
      vkDestroyShaderEXT(device, variant->handle, nullptr);
    }
    for (const VkShaderEXT shader : {copy_, triangle_, color_}) {
      vkDestroyShaderEXT(device, shader, nullptr);
    }
    vkDestroyFence(device, fence_, nullptr);
    vkDestroyCommandPool(device, command_pool_, nullptr);
    vkDestroyImageView(device, view_, nullptr);
    vmaDestroyImage(device_.allocator(), picture_, picture_memory_);
  }
  OpenedCard(const OpenedCard &) = delete;
  OpenedCard &operator=(const OpenedCard &) = delete;

  void make(std::size_t shader) override {
    const RecordedShader &from = shaders_[shader];
    made_.push_back(store_.translate(from.code, from.state, from.slots));
  }

  bool works() override {
    const VkDevice device = device_.handle();
    record();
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

private:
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
    triangle_ = make_shader(VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, trial_shaders::kTriangle);
    color_ = make_shader(VK_SHADER_STAGE_FRAGMENT_BIT, 0, trial_shaders::kColor);
  }

  void make_picture() {
    const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                 .pNext = nullptr,
                                 .flags = 0,
                                 .imageType = VK_IMAGE_TYPE_2D,
                                 .format = kPictureFormat,
                                 .extent = {.width = kPicture.width, .height = kPicture.height, .depth = 1},
                                 .mipLevels = 1,
                                 .arrayLayers = 1,
                                 .samples = VK_SAMPLE_COUNT_1_BIT,
                                 .tiling = VK_IMAGE_TILING_OPTIMAL,
                                 .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                 .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                 .queueFamilyIndexCount = 0,
                                 .pQueueFamilyIndices = nullptr,
                                 .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    check(vmaCreateImage(device_.allocator(), &info, &allocation, &picture_, &picture_memory_, nullptr),
          "create a picture for the trial");
    const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .pNext = nullptr,
                                     .flags = 0,
                                     .image = picture_,
                                     .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                     .format = kPictureFormat,
                                     .components = {},
                                     .subresourceRange = kWhole};
    check(vkCreateImageView(device_.handle(), &view, nullptr, &view_), "create a view for the trial");
  }

  void describe(std::uint32_t binding, const GpuBuffer &buffer) {
    const VkDescriptorAddressInfoEXT place{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                           .pNext = nullptr,
                                           .address = buffer.address(),
                                           .range = buffer.size(),
                                           .format = VK_FORMAT_UNDEFINED};
    VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                                .pNext = nullptr,
                                .type = DescriptorLayout::type(binding),
                                .data = {}};
    // The members of the union are pointers to the same structure.
    info.data.pUniformBuffer = &place;
    vkGetDescriptorEXT(
        device_.handle(), &info, layout_.descriptor_bytes(binding), descriptors_.mapped() + layout_.offset(binding));
  }

  void write_descriptors() {
    VkDeviceSize bytes = 0;
    vkGetDescriptorSetLayoutSizeEXT(device_.handle(), layout_.sets()[1], &bytes);
    descriptors_ = GpuBuffer(device_, bytes, kDescriptorUsage, GpuBuffer::Access::Upload);
    std::memset(descriptors_.mapped(), 0, bytes);
    constexpr std::array<std::uint32_t, 4> kOnes{1, 1, 1, 1};
    source_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, GpuBuffer::Access::Upload);
    std::memcpy(source_.mapped(), kOnes.data(), sizeof(kOnes));
    target_ = GpuBuffer(device_, sizeof(kOnes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, GpuBuffer::Access::Device);
    describe(kSourceBinding, source_);
    describe(kTargetBinding, target_);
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

  void record() {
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
    dispatch();
    draw();
    check(vkEndCommandBuffer(commands_), "end the trial's commands");
  }

  void bind_set(VkPipelineBindPoint point, std::uint32_t set) {
    constexpr std::uint32_t kBuffer = 0;
    constexpr VkDeviceSize kOffset = 0;
    vkCmdSetDescriptorBufferOffsetsEXT(commands_, point, layout_.pipeline(), set, 1, &kBuffer, &kOffset);
  }

  void dispatch() {
    constexpr VkShaderStageFlagBits kStage = VK_SHADER_STAGE_COMPUTE_BIT;
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, 1);
    vkCmdBindShadersEXT(commands_, 1, &kStage, &copy_);
    vkCmdDispatch(commands_, 1, 1, 1);
  }

  void draw() {
    const VkImageMemoryBarrier2 ready{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                      .pNext = nullptr,
                                      .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                      .srcAccessMask = 0,
                                      .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                      .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .image = picture_,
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
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                          .pNext = nullptr,
                                          .imageView = view_,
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
                                                  .layerCount = 1};
  static constexpr VkBufferUsageFlags kDescriptorUsage =
      VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT;

  std::span<const RecordedShader> shaders_;
  GpuDevice device_{kInstanceExtensions};
  DescriptorLayout layout_{device_};
  ShaderStore store_{device_, layout_};
  std::vector<std::unique_ptr<ShaderVariant>> made_;
  VkShaderEXT copy_ = VK_NULL_HANDLE;
  VkShaderEXT triangle_ = VK_NULL_HANDLE;
  VkShaderEXT color_ = VK_NULL_HANDLE;
  VkImage picture_ = VK_NULL_HANDLE;
  VmaAllocation picture_memory_ = VK_NULL_HANDLE;
  VkImageView view_ = VK_NULL_HANDLE;
  GpuBuffer descriptors_;
  GpuBuffer source_;
  GpuBuffer target_;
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
    result.works_without = card->works();
    while (result.works_without && !result.harmful && result.made < count && std::chrono::steady_clock::now() < end) {
      const std::size_t shader = result.made++;
      card->make(shader);
      if (!card->works()) {
        result.harmful = shader;
      }
    }
  }
  if (result.harmful) {
    const std::unique_ptr<TrialCard> card = open_card();
    card->make(*result.harmful);
    result.alone = !card->works();
  }
  return result;
}

void report_harmful_shader(const std::filesystem::path &shaders) {
  const std::vector<RecordedShader> recorded = read_shaders(shaders);
  lucent::info("trial", "looking for a shader that loses the graphics card, {} to try", recorded.size());
  try {
    const TrialResult result = try_shaders(
        recorded.size(),
        [&recorded] {
          return std::make_unique<OpenedCard>(recorded);
        },
        kLongestTrial);
    if (!result.works_without) {
      lucent::error("trial", "the graphics card is lost without any shader of the game");
    } else if (result.harmful) {
      const ShaderCode &code = recorded.at(*result.harmful).code;
      lucent::error("trial",
                    "the graphics card is lost once shader {:016x} exists (stage {}, {} bytes, number {}), {}",
                    code.hash,
                    static_cast<int>(code.stage),
                    code.code.size(),
                    result.made,
                    result.alone ? "also alone" : "but not alone");
    } else {
      lucent::info("trial", "no shader loses the graphics card by being made, {} tried", result.made);
    }
  } catch (const std::exception &error) {
    lucent::error("trial", "the graphics card cannot be tried: {}", error.what());
  }
}

} // namespace switchport::nvn

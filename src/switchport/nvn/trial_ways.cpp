#include "switchport/nvn/trial_ways.h"

#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/trial_shaders.h"

#include <array>
#include <cstring>
#include <span>

namespace switchport::nvn {

/// The trial's shaders in the driver's form.
class TrialShaders {
public:
  TrialShaders() = default;
  virtual ~TrialShaders() = default;
  TrialShaders(const TrialShaders &) = delete;
  TrialShaders &operator=(const TrialShaders &) = delete;

  virtual void dispatch(VkCommandBuffer commands, TrialWay::Compute shader) const = 0;
  virtual void draw(VkCommandBuffer commands) const = 0;
};

/// What they read, in the driver's form.
class TrialSets {
public:
  using Set = TrialWay::Set;

  TrialSets() = default;
  virtual ~TrialSets() = default;
  TrialSets(const TrialSets &) = delete;
  TrialSets &operator=(const TrialSets &) = delete;

  virtual void buffer(Set set, std::uint32_t binding, const BufferPlace &place) = 0;
  virtual void image(Set set, std::uint32_t binding, VkImageView view) = 0;
  virtual void bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, Set set) const = 0;
};

namespace {

constexpr std::size_t kComputeShaders = 3;
constexpr std::size_t kSetsWritten = 2;
/// The stages' own numbers of their set.
constexpr std::uint32_t kComputeSet = 1;
constexpr std::uint32_t kFragmentSet = 2;

constexpr VkViewport kViewport{.x = 0,
                               .y = 0,
                               .width = static_cast<float>(TrialWay::kPicture.width),
                               .height = static_cast<float>(TrialWay::kPicture.height),
                               .minDepth = 0,
                               .maxDepth = 1};

std::span<const std::uint32_t> words_of(TrialWay::Compute shader) {
  switch (shader) {
  case TrialWay::Compute::Fill:
    return trial_shaders::kFill;
  case TrialWay::Compute::Spill:
    return trial_shaders::kSpill;
  default:
    return trial_shaders::kCopy;
  }
}

class ShaderObjects final : public TrialShaders {
public:
  ShaderObjects(const GpuDevice &device, const DescriptorLayout &layout) : device_(device), layout_(layout) {
    for (std::size_t each = 0; each < kComputeShaders; ++each) {
      compute_.at(each) = make_shader(VK_SHADER_STAGE_COMPUTE_BIT, 0, words_of(static_cast<TrialWay::Compute>(each)));
    }
    triangle_ = make_shader(VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, trial_shaders::kTriangle);
    color_ = make_shader(VK_SHADER_STAGE_FRAGMENT_BIT, 0, trial_shaders::kColor);
  }
  ~ShaderObjects() override {
    for (const VkShaderEXT shader : compute_) {
      vkDestroyShaderEXT(device_.handle(), shader, nullptr);
    }
    vkDestroyShaderEXT(device_.handle(), triangle_, nullptr);
    vkDestroyShaderEXT(device_.handle(), color_, nullptr);
  }
  ShaderObjects(const ShaderObjects &) = delete;
  ShaderObjects &operator=(const ShaderObjects &) = delete;

  void dispatch(VkCommandBuffer commands, TrialWay::Compute shader) const override {
    constexpr VkShaderStageFlagBits kStage = VK_SHADER_STAGE_COMPUTE_BIT;
    vkCmdBindShadersEXT(commands, 1, &kStage, &compute_.at(static_cast<std::size_t>(shader)));
    vkCmdDispatch(commands, 1, 1, 1);
  }

  void draw(VkCommandBuffer commands) const override {
    constexpr std::array kStageNames{VK_SHADER_STAGE_VERTEX_BIT,
                                     VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                     VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                     VK_SHADER_STAGE_GEOMETRY_BIT,
                                     VK_SHADER_STAGE_FRAGMENT_BIT};
    const std::array<VkShaderEXT, kStageNames.size()> shaders{
        triangle_, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, color_};
    vkCmdBindShadersEXT(commands, kStageNames.size(), kStageNames.data(), shaders.data());
    DrawState state(ShaderUse::Objects);
    TargetShape target{.colors = 1};
    target.formats[0] = NVN_FORMAT_RGBA8;
    state.apply(commands, target, NVN_DRAW_PRIMITIVE_TRIANGLES);
    vkCmdSetViewportWithCount(commands, 1, &kViewport);
    vkCmdDraw(commands, 3, 1, 0, 0);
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

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  std::array<VkShaderEXT, kComputeShaders> compute_{};
  VkShaderEXT triangle_ = VK_NULL_HANDLE;
  VkShaderEXT color_ = VK_NULL_HANDLE;
};

/// Pipelines with nothing outside Vulkan 1.3.
class ShaderPipelines final : public TrialShaders {
public:
  ShaderPipelines(const GpuDevice &device, const DescriptorLayout &layout) : device_(device), layout_(layout) {
    for (std::size_t each = 0; each < kComputeShaders; ++each) {
      compute_.at(each) = make_compute(words_of(static_cast<TrialWay::Compute>(each)));
    }
    graphics_ = make_graphics();
  }
  ~ShaderPipelines() override {
    for (const VkPipeline pipeline : compute_) {
      vkDestroyPipeline(device_.handle(), pipeline, nullptr);
    }
    vkDestroyPipeline(device_.handle(), graphics_, nullptr);
  }
  ShaderPipelines(const ShaderPipelines &) = delete;
  ShaderPipelines &operator=(const ShaderPipelines &) = delete;

  void dispatch(VkCommandBuffer commands, TrialWay::Compute shader) const override {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, compute_.at(static_cast<std::size_t>(shader)));
    vkCmdDispatch(commands, 1, 1, 1);
  }

  void draw(VkCommandBuffer commands) const override {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, graphics_);
    vkCmdDraw(commands, 3, 1, 0, 0);
  }

private:
  /// A shader for as long as a pipeline is made from it.
  class Module {
  public:
    Module(const GpuDevice &device, std::span<const std::uint32_t> words) : device_(device) {
      const VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                          .pNext = nullptr,
                                          .flags = 0,
                                          .codeSize = words.size_bytes(),
                                          .pCode = words.data()};
      check(vkCreateShaderModule(device.handle(), &info, nullptr, &module_), "create a shader for the trial");
    }
    ~Module() {
      vkDestroyShaderModule(device_.handle(), module_, nullptr);
    }
    Module(const Module &) = delete;
    Module &operator=(const Module &) = delete;

    [[nodiscard]] VkPipelineShaderStageCreateInfo stage(VkShaderStageFlagBits which) const {
      return {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
              .pNext = nullptr,
              .flags = 0,
              .stage = which,
              .module = module_,
              .pName = "main",
              .pSpecializationInfo = nullptr};
    }

  private:
    const GpuDevice &device_;
    VkShaderModule module_ = VK_NULL_HANDLE;
  };

  [[nodiscard]] VkPipeline make_compute(std::span<const std::uint32_t> words) const {
    const Module module(device_, words);
    const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                           .pNext = nullptr,
                                           .flags = 0,
                                           .stage = module.stage(VK_SHADER_STAGE_COMPUTE_BIT),
                                           .layout = layout_.pipeline(),
                                           .basePipelineHandle = VK_NULL_HANDLE,
                                           .basePipelineIndex = 0};
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateComputePipelines(device_.handle(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "create a pipeline for the trial");
    return pipeline;
  }

  [[nodiscard]] VkPipeline make_graphics() const {
    const Module triangle(device_, trial_shaders::kTriangle);
    const Module color(device_, trial_shaders::kColor);
    const std::array stages{triangle.stage(VK_SHADER_STAGE_VERTEX_BIT), color.stage(VK_SHADER_STAGE_FRAGMENT_BIT)};
    VkPipelineVertexInputStateCreateInfo vertices{};
    vertices.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    constexpr VkRect2D kAll{.offset = {}, .extent = TrialWay::kPicture};
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.pViewports = &kViewport;
    viewport.scissorCount = 1;
    viewport.pScissors = &kAll;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.lineWidth = 1;
    constexpr VkPipelineMultisampleStateCreateInfo samples{.sType =
                                                               VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                           .pNext = nullptr,
                                                           .flags = 0,
                                                           .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
                                                           .sampleShadingEnable = VK_FALSE,
                                                           .minSampleShading = 0,
                                                           .pSampleMask = nullptr,
                                                           .alphaToCoverageEnable = VK_FALSE,
                                                           .alphaToOneEnable = VK_FALSE};
    VkPipelineColorBlendAttachmentState written{};
    written.colorWriteMask = VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT} | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &written;
    VkPipelineRenderingCreateInfo targets{};
    targets.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    targets.colorAttachmentCount = 1;
    targets.pColorAttachmentFormats = &TrialWay::kPictureFormat;
    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &targets;
    info.stageCount = stages.size();
    info.pStages = stages.data();
    info.pVertexInputState = &vertices;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pColorBlendState = &blend;
    info.layout = layout_.pipeline();
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateGraphicsPipelines(device_.handle(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "create a pipeline for the trial");
    return pipeline;
  }

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  std::array<VkPipeline, kComputeShaders> compute_{};
  VkPipeline graphics_ = VK_NULL_HANDLE;
};

/// Sets as bytes in a buffer (VK_EXT_descriptor_buffer).
class BufferSets final : public TrialSets {
public:
  BufferSets(const GpuDevice &device, const DescriptorLayout &layout) : device_(device), layout_(layout) {
    VkDeviceSize bytes = 0;
    vkGetDescriptorSetLayoutSizeEXT(device.handle(), layout.sets()[1], &bytes);
    const VkDeviceSize step = device.descriptor_sizes().descriptorBufferOffsetAlignment;
    step_ = (bytes + step - 1) / step * step;
    descriptors_ = GpuBuffer(device, step_ * kSetsWritten, kDescriptorUsage, GpuBuffer::Access::Upload);
    std::memset(descriptors_.mapped(), 0, descriptors_.size());
  }

  void buffer(Set set, std::uint32_t binding, const BufferPlace &place) override {
    const VkDescriptorAddressInfoEXT address{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                             .pNext = nullptr,
                                             .address = place.address,
                                             .range = place.size,
                                             .format = VK_FORMAT_UNDEFINED};
    // The members of the union are pointers to the same structure.
    write(set, binding, {.pUniformBuffer = &address});
  }

  void image(Set set, std::uint32_t binding, VkImageView view) override {
    const VkDescriptorImageInfo place{
        .sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    write(set, binding, {.pStorageImage = &place});
  }

  void bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, Set set) const override {
    constexpr std::uint32_t kBuffer = 0;
    const VkDescriptorBufferBindingInfoEXT memory{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
                                                  .pNext = nullptr,
                                                  .address = descriptors_.address(),
                                                  .usage = kDescriptorUsage};
    vkCmdBindDescriptorBuffersEXT(commands, 1, &memory);
    const VkDeviceSize offset = step_ * static_cast<VkDeviceSize>(set);
    vkCmdSetDescriptorBufferOffsetsEXT(commands, point, layout_.pipeline(), number, 1, &kBuffer, &offset);
  }

private:
  void write(Set set, std::uint32_t binding, const VkDescriptorDataEXT &data) {
    const VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                                      .pNext = nullptr,
                                      .type = DescriptorLayout::type(binding),
                                      .data = data};
    vkGetDescriptorEXT(device_.handle(),
                       &info,
                       layout_.descriptor_bytes(binding),
                       descriptors_.mapped() + step_ * static_cast<VkDeviceSize>(set) + layout_.offset(binding));
  }

  static constexpr VkBufferUsageFlags kDescriptorUsage =
      VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  GpuBuffer descriptors_;
  VkDeviceSize step_ = 0;
};

/// Sets from a pool.
class PoolSets final : public TrialSets {
public:
  PoolSets(const GpuDevice &device, const DescriptorLayout &layout) : device_(device), layout_(layout) {
    std::array<VkDescriptorPoolSize, DescriptorLayout::kBindings> room{};
    for (std::uint32_t binding = 0; binding < room.size(); ++binding) {
      room.at(binding) = {.type = DescriptorLayout::type(binding), .descriptorCount = kSetsWritten};
    }
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .pNext = nullptr,
                                          .flags = 0,
                                          .maxSets = kSetsWritten,
                                          .poolSizeCount = room.size(),
                                          .pPoolSizes = room.data()};
    check(vkCreateDescriptorPool(device_.handle(), &pool, nullptr, &pool_), "create descriptors for the trial");
    const std::array<VkDescriptorSetLayout, kSetsWritten> layouts{layout_.sets()[1], layout_.sets()[1]};
    const VkDescriptorSetAllocateInfo sets{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                           .pNext = nullptr,
                                           .descriptorPool = pool_,
                                           .descriptorSetCount = kSetsWritten,
                                           .pSetLayouts = layouts.data()};
    check(vkAllocateDescriptorSets(device_.handle(), &sets, sets_.data()), "create descriptors for the trial");
  }
  ~PoolSets() override {
    vkDestroyDescriptorPool(device_.handle(), pool_, nullptr);
  }
  PoolSets(const PoolSets &) = delete;
  PoolSets &operator=(const PoolSets &) = delete;

  void buffer(Set set, std::uint32_t binding, const BufferPlace &place) override {
    const VkDescriptorBufferInfo info{.buffer = place.buffer, .offset = place.offset, .range = place.size};
    write(set, binding, nullptr, &info);
  }

  void image(Set set, std::uint32_t binding, VkImageView view) override {
    const VkDescriptorImageInfo place{
        .sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    write(set, binding, &place, nullptr);
  }

  void bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, Set set) const override {
    vkCmdBindDescriptorSets(
        commands, point, layout_.pipeline(), number, 1, &sets_.at(static_cast<std::size_t>(set)), 0, nullptr);
  }

private:
  void write(Set set, std::uint32_t binding, const VkDescriptorImageInfo *image, const VkDescriptorBufferInfo *buffer) {
    const VkWriteDescriptorSet info{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                    .pNext = nullptr,
                                    .dstSet = sets_.at(static_cast<std::size_t>(set)),
                                    .dstBinding = binding,
                                    .dstArrayElement = 0,
                                    .descriptorCount = 1,
                                    .descriptorType = DescriptorLayout::type(binding),
                                    .pImageInfo = image,
                                    .pBufferInfo = buffer,
                                    .pTexelBufferView = nullptr};
    vkUpdateDescriptorSets(device_.handle(), 1, &info, 0, nullptr);
  }

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  std::array<VkDescriptorSet, kSetsWritten> sets_{};
};

} // namespace

TrialWay::TrialWay(const GpuDevice &device, const DescriptorLayout &layout) {
  if (uses_pipelines(device.shader_use())) {
    shaders_ = std::make_unique<ShaderPipelines>(device, layout);
  } else {
    shaders_ = std::make_unique<ShaderObjects>(device, layout);
  }
  if (uses_descriptor_buffers(device.shader_use())) {
    sets_ = std::make_unique<BufferSets>(device, layout);
  } else {
    sets_ = std::make_unique<PoolSets>(device, layout);
  }
}

TrialWay::~TrialWay() = default;

void TrialWay::buffer(Set set, std::uint32_t binding, const BufferPlace &place) {
  sets_->buffer(set, binding, place);
}

void TrialWay::image(Set set, std::uint32_t binding, VkImageView view) {
  sets_->image(set, binding, view);
}

void TrialWay::dispatch(VkCommandBuffer commands, Compute shader, Set set) const {
  sets_->bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, kComputeSet, set);
  shaders_->dispatch(commands, shader);
}

void TrialWay::draw(VkCommandBuffer commands) const {
  sets_->bind(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, kFragmentSet, Set::Own);
  shaders_->draw(commands);
}

} // namespace switchport::nvn

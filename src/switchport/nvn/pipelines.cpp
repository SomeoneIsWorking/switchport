#include "switchport/nvn/pipelines.h"

#include "switchport/cpu/core.h"
#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>

namespace switchport::nvn {

namespace {

/// What `DrawState::apply` sets where there are pipelines; the last ones not where `is_plain`, and the
/// vertices' layout before them not with `ShaderUse::Narrow`.
constexpr std::array kDynamicState = {
    VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,
    VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT,
    VK_DYNAMIC_STATE_CULL_MODE,
    VK_DYNAMIC_STATE_FRONT_FACE,
    VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_BIAS,
    VK_DYNAMIC_STATE_LINE_WIDTH,
    VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
    VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_BOUNDS,
    VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
    VK_DYNAMIC_STATE_STENCIL_OP,
    VK_DYNAMIC_STATE_STENCIL_REFERENCE,
    VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
    VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
    VK_DYNAMIC_STATE_BLEND_CONSTANTS,
    VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
    VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE,
    VK_DYNAMIC_STATE_VERTEX_INPUT_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLIP_NEGATIVE_ONE_TO_ONE_EXT,
    VK_DYNAMIC_STATE_POLYGON_MODE_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLIP_ENABLE_EXT,
    VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,
    VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT,
    VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
    VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT,
    VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT,
    VK_DYNAMIC_STATE_SAMPLE_MASK_EXT,
    VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT,
};
constexpr std::size_t kFixedStates = 11;
constexpr std::size_t kGraphicsStages = 5;

std::uint32_t dynamic_states(ShaderUse use) {
  const std::size_t held = is_plain(use) ? kFixedStates + (use == ShaderUse::Narrow ? 1 : 0) : 0;
  return static_cast<std::uint32_t>(kDynamicState.size() - held);
}

/// A pipeline takes every topology of the class it was made for.
VkPrimitiveTopology class_of(VkPrimitiveTopology topology) {
  switch (topology) {
  case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:
  case VK_PRIMITIVE_TOPOLOGY_PATCH_LIST:
    return topology;
  case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:
  case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:
  case VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY:
  case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY:
    return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
  default:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  }
}

VkPipelineShaderStageCreateInfo stage_info(VkShaderStageFlagBits stage, VkShaderModule shader) {
  return {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .pNext = nullptr,
          .flags = 0,
          .stage = stage,
          .module = shader,
          .pName = "main",
          .pSpecializationInfo = nullptr};
}

/// `VertexLayout` as a pipeline takes it.
class VertexInput {
public:
  explicit VertexInput(const VertexLayout &layout) {
    for (std::uint32_t location = 0; location < kVertexAttributes; ++location) {
      const VertexLayout::Attribute &from = layout.attributes.at(location);
      if (from.format != VK_FORMAT_UNDEFINED) {
        attributes_.at(state_.vertexAttributeDescriptionCount++) = {
            .location = location, .binding = from.stream, .format = from.format, .offset = from.offset};
      }
    }
    for (std::uint32_t stream = 0; stream < kVertexStreams; ++stream) {
      if ((layout.used >> stream & 1) != 0) {
        const VertexLayout::Stream &from = layout.streams.at(stream);
        const bool steps = from.divisor != 0;
        bindings_.at(state_.vertexBindingDescriptionCount++) = {.binding = stream,
                                                                .stride = from.stride,
                                                                .inputRate = steps ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                                   : VK_VERTEX_INPUT_RATE_VERTEX};
        if (steps) {
          divisors_.at(divided_.vertexBindingDivisorCount++) = {.binding = stream, .divisor = from.divisor};
        }
      }
    }
    divided_.pVertexBindingDivisors = divisors_.data();
    state_.pNext = divided_.vertexBindingDivisorCount == 0 ? nullptr : &divided_;
    state_.pVertexBindingDescriptions = bindings_.data();
    state_.pVertexAttributeDescriptions = attributes_.data();
  }
  VertexInput(const VertexInput &) = delete;
  VertexInput &operator=(const VertexInput &) = delete;

  [[nodiscard]] const VkPipelineVertexInputStateCreateInfo &state() const {
    return state_;
  }

private:
  std::array<VkVertexInputBindingDescription, kVertexStreams> bindings_{};
  std::array<VkVertexInputBindingDivisorDescriptionEXT, kVertexStreams> divisors_{};
  std::array<VkVertexInputAttributeDescription, kVertexAttributes> attributes_{};
  VkPipelineVertexInputDivisorStateCreateInfoEXT divided_{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,
      .pNext = nullptr,
      .vertexBindingDivisorCount = 0,
      .pVertexBindingDivisors = nullptr};
  VkPipelineVertexInputStateCreateInfo state_{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                              .pNext = nullptr,
                                              .flags = 0,
                                              .vertexBindingDescriptionCount = 0,
                                              .pVertexBindingDescriptions = nullptr,
                                              .vertexAttributeDescriptionCount = 0,
                                              .pVertexAttributeDescriptions = nullptr};
};

/// A structure that says nothing, because dynamic state does.
template <typename Structure> Structure left_open(VkStructureType type) {
  Structure structure{};
  structure.sType = type;
  return structure;
}

} // namespace

Pipelines::Pipelines(const GpuDevice &device, const DescriptorLayout &layout)
    : device_(device), layout_(layout), use_(device.shader_use()) {
  const VkPipelineCacheCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
                                       .pNext = nullptr,
                                       .flags = 0,
                                       .initialDataSize = 0,
                                       .pInitialData = nullptr};
  check(vkCreatePipelineCache(device.handle(), &info, nullptr, &cache_), "make a cache of pipelines");
}

Pipelines::~Pipelines() {
  if (history_ != nullptr) {
    for (VkPipeline pipeline : history_->end()) {
      vkDestroyPipeline(device_.handle(), pipeline, nullptr);
    }
  }
  for (const auto &[key, pipeline] : made_) {
    vkDestroyPipeline(device_.handle(), pipeline, nullptr);
  }
  vkDestroyPipelineCache(device_.handle(), cache_, nullptr);
}

void Pipelines::remember(const history::Files &files) {
  // A record has no layout of vertices.
  if (!files.own.empty() && use_ != ShaderUse::Narrow) {
    history_ = std::make_unique<PipelineHistory>(files, is_plain(use_) ? "plain" : "", [this](const PipelineKey &key) {
      return create(key);
    });
  }
}

void Pipelines::ready(const ShaderVariant &shader) {
  if (history_ != nullptr) {
    history_->ready(shader.identity, shader.module);
  }
}

VkPipeline Pipelines::graphics(std::span<const ShaderVariant *const> shaders,
                               const TargetShape &targets,
                               std::uint32_t primitive,
                               const FixedState &state,
                               const VertexLayout *vertices) {
  PipelineKey key{.state = {.colors = targets.color_formats,
                            .color_count = targets.colors,
                            .depth = targets.depth_format,
                            .stencil = targets.stencil_format,
                            .topology = class_of(topology(primitive)),
                            .fixed = state},
                  .vertices = intern(vertices)};
  for (std::size_t stage = 0; stage < kGraphicsStages; ++stage) {
    key.shaders.at(stage) = shaders[stage] == nullptr ? VK_NULL_HANDLE : shaders[stage]->module;
  }
  return find(key, shaders);
}

std::size_t Pipelines::LayoutHash::operator()(const VertexLayout &layout) const {
  return memory::content_hash(static_cast<const void *>(&layout), sizeof(layout));
}

bool Pipelines::SameLayout::operator()(const VertexLayout &left, const VertexLayout &right) const {
  return std::memcmp(&left, &right, sizeof(left)) == 0;
}

const VertexLayout *Pipelines::intern(const VertexLayout *vertices) {
  if (vertices == nullptr) {
    return nullptr;
  }
  if (last_layout_ == nullptr || !SameLayout{}(*last_layout_, *vertices)) {
    last_layout_ = &*layouts_.insert(*vertices).first;
  }
  return last_layout_;
}

VkPipeline Pipelines::compute(const ShaderVariant &shader) {
  PipelineKey key;
  key.shaders.at(NVN_SHADER_STAGE_COMPUTE) = shader.module;
  std::array<const ShaderVariant *, kStages> shaders{};
  shaders.at(NVN_SHADER_STAGE_COMPUTE) = &shader;
  return find(key, shaders);
}

VkPipeline Pipelines::find(const PipelineKey &key, std::span<const ShaderVariant *const> shaders) {
  if (last_ != nullptr && last_->first == key) {
    return last_->second;
  }
  const auto known = made_.find(key);
  if (known != made_.end()) {
    last_ = &*known;
    return last_->second;
  }
  const std::uint64_t begin = cpu::system_tick();
  const std::optional<VkPipeline> prepared = history_ == nullptr ? std::nullopt : history_->take(key);
  last_ = &*made_.emplace(key, prepared ? *prepared : create(key)).first;
  const std::uint64_t took = cpu::system_tick() - begin;
  ticks_ += took;
  lucent::debug("first", "{} {} {}", begin + took, prepared ? "prepared pipeline" : "pipeline", took);
  if (history_ != nullptr && !prepared) {
    PipelineRecord record{.state = key.state};
    bool lasting = true;
    for (std::size_t stage = 0; stage < shaders.size(); ++stage) {
      if (shaders[stage] != nullptr) {
        record.shaders.at(stage) = shaders[stage]->identity;
        lasting = lasting && shaders[stage]->identity != 0;
      }
    }
    if (lasting) {
      history_->add(record);
    }
  }
  return last_->second;
}

VkPipeline Pipelines::create(const PipelineKey &key) const {
  VkShaderModule compute = key.shaders.at(NVN_SHADER_STAGE_COMPUTE);
  return compute == VK_NULL_HANDLE ? create_graphics(key) : create_compute(compute);
}

VkPipeline Pipelines::create_graphics(const PipelineKey &key) const {
  std::array<VkPipelineShaderStageCreateInfo, kGraphicsStages> stages{};
  std::uint32_t stage_count = 0;
  for (std::size_t stage = 0; stage < kGraphicsStages; ++stage) {
    if (key.shaders.at(stage) != VK_NULL_HANDLE) {
      stages.at(stage_count++) = stage_info(vulkan_stage(static_cast<NVNshaderStage>(stage)), key.shaders.at(stage));
    }
  }
  const VkPipelineRenderingCreateInfo targets{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                              .pNext = nullptr,
                                              .viewMask = 0,
                                              .colorAttachmentCount = key.state.color_count,
                                              .pColorAttachmentFormats = key.state.colors.data(),
                                              .depthAttachmentFormat = key.state.depth,
                                              .stencilAttachmentFormat = key.state.stencil};
  auto assembly =
      left_open<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  assembly.topology = key.state.topology;
  auto tessellation =
      left_open<VkPipelineTessellationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO);
  tessellation.patchControlPoints = key.state.fixed.patch_size;
  auto patches = left_open<VkPipelineTessellationDomainOriginStateCreateInfo>(
      VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO);
  patches.domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT;
  tessellation.pNext = &patches;
  auto viewports = left_open<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  auto depth_range = left_open<VkPipelineViewportDepthClipControlCreateInfoEXT>(
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT);
  depth_range.negativeOneToOne = key.state.fixed.near_is_minus_w;
  viewports.pNext = &depth_range;
  auto raster =
      left_open<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  raster.lineWidth = 1;
  raster.polygonMode = key.state.fixed.polygon_mode;
  raster.depthClampEnable = key.state.fixed.depth_clamp;
  auto provoking = left_open<VkPipelineRasterizationProvokingVertexStateCreateInfoEXT>(
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT);
  provoking.provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
  // A driver that lacks it takes the first vertex.
  raster.pNext = use_ == ShaderUse::Narrow ? nullptr : &provoking;
  auto samples =
      left_open<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  samples.rasterizationSamples = key.state.fixed.samples;
  samples.pSampleMask = &key.state.fixed.sample_mask;
  samples.alphaToCoverageEnable = key.state.fixed.alpha_to_coverage;
  const auto depth =
      left_open<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
  auto blend = left_open<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  blend.attachmentCount = key.state.color_count;
  blend.pAttachments = key.state.fixed.blend.data();
  blend.logicOpEnable = key.state.fixed.logic;
  blend.logicOp = key.state.fixed.logic_op;
  const VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                 .pNext = nullptr,
                                                 .flags = 0,
                                                 .dynamicStateCount = dynamic_states(use_),
                                                 .pDynamicStates = kDynamicState.data()};
  std::optional<VertexInput> vertices;
  if (key.vertices != nullptr) {
    vertices.emplace(*key.vertices);
  }
  const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                          .pNext = &targets,
                                          .flags = 0,
                                          .stageCount = stage_count,
                                          .pStages = stages.data(),
                                          .pVertexInputState = vertices ? &vertices->state() : nullptr,
                                          .pInputAssemblyState = &assembly,
                                          .pTessellationState = &tessellation,
                                          .pViewportState = &viewports,
                                          .pRasterizationState = &raster,
                                          .pMultisampleState = &samples,
                                          .pDepthStencilState = &depth,
                                          .pColorBlendState = &blend,
                                          .pDynamicState = &dynamic,
                                          .layout = layout_.pipeline(),
                                          .renderPass = VK_NULL_HANDLE,
                                          .subpass = 0,
                                          .basePipelineHandle = VK_NULL_HANDLE,
                                          .basePipelineIndex = -1};
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateGraphicsPipelines(device_.handle(), cache_, 1, &info, nullptr, &pipeline);
  if (result != VK_SUCCESS) {
    lucent::error("shader", "the graphics driver refused a pipeline ({})", static_cast<int>(result));
    return VK_NULL_HANDLE;
  }
  return pipeline;
}

VkPipeline Pipelines::create_compute(VkShaderModule shader) const {
  const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                         .pNext = nullptr,
                                         .flags = 0,
                                         .stage = stage_info(VK_SHADER_STAGE_COMPUTE_BIT, shader),
                                         .layout = layout_.pipeline(),
                                         .basePipelineHandle = VK_NULL_HANDLE,
                                         .basePipelineIndex = -1};
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateComputePipelines(device_.handle(), cache_, 1, &info, nullptr, &pipeline);
  if (result != VK_SUCCESS) {
    lucent::error("shader", "the graphics driver refused a compute pipeline ({})", static_cast<int>(result));
    return VK_NULL_HANDLE;
  }
  return pipeline;
}

} // namespace switchport::nvn

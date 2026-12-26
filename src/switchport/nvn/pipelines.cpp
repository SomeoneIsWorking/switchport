#include "switchport/nvn/pipelines.h"

#include "switchport/cpu/core.h"
#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

namespace {

/// All that `DrawState::apply` sets; the drivers that need `FixedState` in a pipeline get the first ones only.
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
    VK_DYNAMIC_STATE_LOGIC_OP_EXT,
    VK_DYNAMIC_STATE_VERTEX_INPUT_EXT,
    VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
    VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE,
    VK_DYNAMIC_STATE_PATCH_CONTROL_POINTS_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLIP_NEGATIVE_ONE_TO_ONE_EXT,
    VK_DYNAMIC_STATE_POLYGON_MODE_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT,
    VK_DYNAMIC_STATE_DEPTH_CLIP_ENABLE_EXT,
    VK_DYNAMIC_STATE_PROVOKING_VERTEX_MODE_EXT,
    VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,
    VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT,
    VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
    VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT,
    VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT,
    VK_DYNAMIC_STATE_SAMPLE_MASK_EXT,
    VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT,
    VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT,
    VK_DYNAMIC_STATE_TESSELLATION_DOMAIN_ORIGIN_EXT,
};
constexpr std::size_t kFixedStates = 14;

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

/// A structure that says nothing, because dynamic state does.
template <typename Structure> Structure left_open(VkStructureType type) {
  Structure structure{};
  structure.sType = type;
  return structure;
}

} // namespace

std::size_t Pipelines::KeyHash::operator()(const Key &key) const {
  std::uint64_t hash = memory::content_hash(static_cast<const void *>(key.shaders.data()), sizeof(key.shaders));
  hash = memory::content_hash(key.colors.data(), sizeof(key.colors), hash);
  hash = memory::content_hash(static_cast<const void *>(&key.state), sizeof(key.state), hash);
  const std::array<std::uint32_t, 4> rest{key.color_count,
                                          static_cast<std::uint32_t>(key.depth),
                                          static_cast<std::uint32_t>(key.stencil),
                                          static_cast<std::uint32_t>(key.topology)};
  return memory::content_hash(rest.data(), sizeof(rest), hash);
}

Pipelines::Pipelines(const GpuDevice &device, const DescriptorLayout &layout)
    : device_(device), layout_(layout), all_dynamic_(device.shader_use() != ShaderUse::Plain) {
  const VkPipelineCacheCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
                                       .pNext = nullptr,
                                       .flags = 0,
                                       .initialDataSize = 0,
                                       .pInitialData = nullptr};
  check(vkCreatePipelineCache(device.handle(), &info, nullptr, &cache_), "make a cache of pipelines");
}

Pipelines::~Pipelines() {
  for (const auto &[key, pipeline] : graphics_) {
    vkDestroyPipeline(device_.handle(), pipeline, nullptr);
  }
  for (const auto &[shader, pipeline] : compute_) {
    vkDestroyPipeline(device_.handle(), pipeline, nullptr);
  }
  vkDestroyPipelineCache(device_.handle(), cache_, nullptr);
}

VkPipeline Pipelines::graphics(std::span<const ShaderVariant *const> shaders,
                               const TargetShape &targets,
                               std::uint32_t primitive,
                               const FixedState &state) {
  Key key{.color_count = targets.colors,
          .depth = targets.depth_format,
          .stencil = targets.stencil_format,
          .topology = class_of(topology(primitive)),
          .state = state};
  key.colors = targets.color_formats;
  for (std::size_t stage = 0; stage < kGraphicsStages; ++stage) {
    key.shaders.at(stage) = shaders[stage] == nullptr ? VK_NULL_HANDLE : shaders[stage]->module;
  }
  if (last_ == nullptr || !(last_->first == key)) {
    const auto known = graphics_.find(key);
    last_ = known != graphics_.end() ? &*known : &*graphics_.emplace(key, create(key)).first;
  }
  return last_->second;
}

VkPipeline Pipelines::create(const Key &key) {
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
                                              .colorAttachmentCount = key.color_count,
                                              .pColorAttachmentFormats = key.colors.data(),
                                              .depthAttachmentFormat = key.depth,
                                              .stencilAttachmentFormat = key.stencil};
  auto assembly =
      left_open<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  assembly.topology = key.topology;
  auto tessellation =
      left_open<VkPipelineTessellationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO);
  tessellation.patchControlPoints = 1;
  auto patches = left_open<VkPipelineTessellationDomainOriginStateCreateInfo>(
      VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO);
  patches.domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT;
  tessellation.pNext = &patches;
  auto viewports =
      left_open<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  auto depth_range = left_open<VkPipelineViewportDepthClipControlCreateInfoEXT>(
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT);
  depth_range.negativeOneToOne = key.state.near_is_minus_w;
  viewports.pNext = &depth_range;
  auto raster =
      left_open<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  raster.lineWidth = 1;
  raster.polygonMode = key.state.polygon_mode;
  raster.depthClampEnable = key.state.depth_clamp;
  auto clip = left_open<VkPipelineRasterizationDepthClipStateCreateInfoEXT>(
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT);
  clip.depthClipEnable = key.state.depth_clamp == VK_FALSE ? VK_TRUE : VK_FALSE;
  auto provoking = left_open<VkPipelineRasterizationProvokingVertexStateCreateInfoEXT>(
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT);
  provoking.provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
  clip.pNext = &provoking;
  raster.pNext = &clip;
  auto samples =
      left_open<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  samples.rasterizationSamples = key.state.samples;
  samples.pSampleMask = &key.state.sample_mask;
  samples.alphaToCoverageEnable = key.state.alpha_to_coverage;
  const auto depth =
      left_open<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
  auto blend = left_open<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  blend.attachmentCount = key.color_count;
  blend.pAttachments = key.state.blend.data();
  blend.logicOpEnable = key.state.logic;
  const VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                 .pNext = nullptr,
                                                 .flags = 0,
                                                 .dynamicStateCount = static_cast<std::uint32_t>(
                                                     kDynamicState.size() - (all_dynamic_ ? 0 : kFixedStates)),
                                                 .pDynamicStates = kDynamicState.data()};
  const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                          .pNext = &targets,
                                          .flags = 0,
                                          .stageCount = stage_count,
                                          .pStages = stages.data(),
                                          .pVertexInputState = nullptr,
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
  const std::uint64_t begin = cpu::system_tick();
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateGraphicsPipelines(device_.handle(), cache_, 1, &info, nullptr, &pipeline);
  const std::uint64_t took = cpu::system_tick() - begin;
  ticks_ += took;
  lucent::debug("first", "{} pipeline {}", begin + took, took);
  if (result != VK_SUCCESS) {
    lucent::error("shader", "the graphics driver refused a pipeline ({})", static_cast<int>(result));
    return VK_NULL_HANDLE;
  }
  return pipeline;
}

VkPipeline Pipelines::compute(const ShaderVariant &shader) {
  const auto [at, is_new] = compute_.try_emplace(shader.module, VK_NULL_HANDLE);
  if (is_new) {
    const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                           .pNext = nullptr,
                                           .flags = 0,
                                           .stage = stage_info(VK_SHADER_STAGE_COMPUTE_BIT, shader.module),
                                           .layout = layout_.pipeline(),
                                           .basePipelineHandle = VK_NULL_HANDLE,
                                           .basePipelineIndex = -1};
    const VkResult result = vkCreateComputePipelines(device_.handle(), cache_, 1, &info, nullptr, &at->second);
    if (result != VK_SUCCESS) {
      lucent::error("shader", "the graphics driver refused a compute pipeline ({})", static_cast<int>(result));
      at->second = VK_NULL_HANDLE;
    }
  }
  return at->second;
}

} // namespace switchport::nvn

#pragma once

#include "switchport/nvn/draw_state.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace switchport::nvn {

/// What a pipeline is made from besides its shaders.
struct PipelineState {
  std::array<VkFormat, kColorTargets> colors{};
  std::uint32_t color_count = 0;
  VkFormat depth = VK_FORMAT_UNDEFINED;
  VkFormat stencil = VK_FORMAT_UNDEFINED;
  VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
  FixedState fixed;
};
static_assert(std::has_unique_object_representations_v<PipelineState>, "it is compared, hashed and kept as bytes");

/// By `NVNshaderStage`, null for a stage that is not used. A compute pipeline has only that stage and no state.
struct PipelineKey {
  std::array<VkShaderModule, kStages> shaders{};
  PipelineState state;
  /// One of `Pipelines::layouts_`, or null where vertices are set while drawing.
  const VertexLayout *vertices = nullptr;
  bool operator==(const PipelineKey &other) const;
};
struct PipelineKeyHash {
  std::size_t operator()(const PipelineKey &key) const;
};

/// The same with `ShaderVariant::identity`, which lasts from run to run.
struct PipelineRecord {
  std::array<std::uint64_t, kStages> shaders{};
  PipelineState state;
  /// So that no byte is left open.
  std::uint32_t zero = 0;
};
static_assert(std::has_unique_object_representations_v<PipelineRecord>, "it is written as it is");

} // namespace switchport::nvn

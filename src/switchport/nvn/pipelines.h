#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>

namespace switchport::nvn {

/// The pipelines shaders are drawn with where the device has no shader objects, made when first needed. All state of
/// `DrawState` stays outside of them.
class Pipelines {
public:
  Pipelines(const GpuDevice &device, const DescriptorLayout &layout);
  ~Pipelines();
  Pipelines(const Pipelines &) = delete;
  Pipelines &operator=(const Pipelines &) = delete;

  /// The shaders by `NVNshaderStage`, null for a stage that is not used.
  [[nodiscard]] VkPipeline
  graphics(std::span<const ShaderVariant *const> shaders, const TargetShape &targets, std::uint32_t primitive);
  [[nodiscard]] VkPipeline compute(const ShaderVariant &shader);

private:
  static constexpr std::size_t kGraphicsStages = 5;
  struct Key {
    std::array<VkShaderModule, kGraphicsStages> shaders{};
    std::array<VkFormat, kColorTargets> colors{};
    std::uint32_t color_count = 0;
    VkFormat depth = VK_FORMAT_UNDEFINED;
    VkFormat stencil = VK_FORMAT_UNDEFINED;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    bool operator==(const Key &) const = default;
  };
  struct KeyHash {
    std::size_t operator()(const Key &key) const;
  };
  [[nodiscard]] VkPipeline create(const Key &key) const;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  std::unordered_map<Key, VkPipeline, KeyHash> graphics_;
  std::unordered_map<VkShaderModule, VkPipeline> compute_;
};

} // namespace switchport::nvn

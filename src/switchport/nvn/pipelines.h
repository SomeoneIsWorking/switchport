#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <unordered_map>
#include <utility>

namespace switchport::nvn {

/// The pipelines shaders are drawn with where the device has no shader objects, made when first needed. The state of
/// `DrawState` stays outside of them, but for `FixedState` with `ShaderUse::Plain`.
class Pipelines {
public:
  Pipelines(const GpuDevice &device, const DescriptorLayout &layout);
  ~Pipelines();
  Pipelines(const Pipelines &) = delete;
  Pipelines &operator=(const Pipelines &) = delete;

  /// The shaders by `NVNshaderStage`, null for a stage that is not used.
  [[nodiscard]] VkPipeline graphics(std::span<const ShaderVariant *const> shaders,
                                    const TargetShape &targets,
                                    std::uint32_t primitive,
                                    const FixedState &state);
  [[nodiscard]] VkPipeline compute(const ShaderVariant &shader);
  /// Pipelines to draw with that were made so far, and the time that took.
  [[nodiscard]] std::size_t count() const {
    return graphics_.size();
  }
  [[nodiscard]] std::uint64_t ticks() const {
    return ticks_;
  }

private:
  static constexpr std::size_t kGraphicsStages = 5;
  struct Key {
    std::array<VkShaderModule, kGraphicsStages> shaders{};
    std::array<VkFormat, kColorTargets> colors{};
    std::uint32_t color_count = 0;
    VkFormat depth = VK_FORMAT_UNDEFINED;
    VkFormat stencil = VK_FORMAT_UNDEFINED;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    FixedState state;
    bool operator==(const Key &other) const {
      return shaders == other.shaders && colors == other.colors && color_count == other.color_count &&
             depth == other.depth && stencil == other.stencil && topology == other.topology &&
             std::memcmp(&state, &other.state, sizeof(state)) == 0;
    }
  };
  struct KeyHash {
    std::size_t operator()(const Key &key) const;
  };
  [[nodiscard]] VkPipeline create(const Key &key);

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  bool all_dynamic_;
  std::uint64_t ticks_ = 0;
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  std::unordered_map<Key, VkPipeline, KeyHash> graphics_;
  /// The one drawn with last, which the next draw mostly uses as well.
  const std::pair<const Key, VkPipeline> *last_ = nullptr;
  std::unordered_map<VkShaderModule, VkPipeline> compute_;
};

} // namespace switchport::nvn

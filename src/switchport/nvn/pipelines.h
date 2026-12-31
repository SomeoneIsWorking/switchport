#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/pipeline_history.h"
#include "switchport/nvn/pipeline_key.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <memory>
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

  /// Prepares in the background what earlier runs drew with, and adds what this one does.
  void remember(const history::Files &files);
  /// A shader has its identity, so what waits for it can be made. Callable from any thread.
  void ready(const ShaderVariant &shader);
  /// See `PipelineHistory::together`.
  void together(const std::array<std::uint64_t, kStages> &shaders);

  /// The shaders by `NVNshaderStage`, null for a stage that is not used.
  [[nodiscard]] VkPipeline graphics(std::span<const ShaderVariant *const> shaders,
                                    const TargetShape &targets,
                                    std::uint32_t primitive,
                                    const FixedState &state);
  [[nodiscard]] VkPipeline compute(const ShaderVariant &shader);
  /// Pipelines so far, how many of them were not prepared, and the time the renderer spent on them.
  [[nodiscard]] std::size_t count() const {
    return made_.size();
  }
  [[nodiscard]] std::uint64_t waited_for() const {
    return waited_for_;
  }
  [[nodiscard]] std::uint64_t ticks() const {
    return ticks_;
  }

private:
  [[nodiscard]] VkPipeline find(const PipelineKey &key, std::span<const ShaderVariant *const> shaders);
  /// Callable from any thread.
  [[nodiscard]] VkPipeline create(const PipelineKey &key) const;
  [[nodiscard]] VkPipeline create_graphics(const PipelineKey &key) const;
  [[nodiscard]] VkPipeline create_compute(VkShaderModule shader) const;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  bool sets_most_;
  std::uint64_t waited_for_ = 0;
  std::uint64_t ticks_ = 0;
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  std::unordered_map<PipelineKey, VkPipeline, PipelineKeyHash> made_;
  /// The one drawn with last, which the next draw mostly uses as well.
  const std::pair<const PipelineKey, VkPipeline> *last_ = nullptr;
  /// The last member: its threads use the others.
  std::unique_ptr<PipelineHistory> history_;
};

} // namespace switchport::nvn

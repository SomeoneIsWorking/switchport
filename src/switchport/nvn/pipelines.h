#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/pipeline_history.h"
#include "switchport/nvn/pipeline_key.h"
#include "switchport/nvn/shaders.h"

#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace switchport::nvn {

/// The pipelines shaders are drawn with where the device has no shader objects, made when first needed. The state of
/// `DrawState` stays outside of them, but for `FixedState` where `is_plain`, and the vertices' layout with
/// `ShaderUse::Narrow`.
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

  /// The shaders by `NVNshaderStage`, null for a stage that is not used; `vertices` as `DrawState::vertices` gives
  /// them.
  [[nodiscard]] VkPipeline graphics(std::span<const ShaderVariant *const> shaders,
                                    const TargetShape &targets,
                                    std::uint32_t primitive,
                                    const FixedState &state,
                                    const VertexLayout *vertices);
  [[nodiscard]] VkPipeline compute(const ShaderVariant &shader);
  /// Pipelines so far, and the time the renderer spent on those that were not prepared.
  [[nodiscard]] std::size_t count() const {
    return made_.size();
  }
  [[nodiscard]] std::uint64_t ticks() const {
    return ticks_;
  }

private:
  struct LayoutHash {
    std::size_t operator()(const VertexLayout &layout) const;
  };
  struct SameLayout {
    bool operator()(const VertexLayout &left, const VertexLayout &right) const;
  };
  [[nodiscard]] const VertexLayout *intern(const VertexLayout *vertices);
  [[nodiscard]] VkPipeline find(const PipelineKey &key, std::span<const ShaderVariant *const> shaders);
  /// Callable from any thread.
  [[nodiscard]] VkPipeline create(const PipelineKey &key) const;
  [[nodiscard]] VkPipeline create_graphics(const PipelineKey &key) const;
  [[nodiscard]] VkPipeline create_compute(VkShaderModule shader) const;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  ShaderUse use_;
  std::uint64_t ticks_ = 0;
  VkPipelineCache cache_ = VK_NULL_HANDLE;
  std::unordered_set<VertexLayout, LayoutHash, SameLayout> layouts_;
  const VertexLayout *last_layout_ = nullptr;
  std::unordered_map<PipelineKey, VkPipeline, PipelineKeyHash> made_;
  /// The one drawn with last, which the next draw mostly uses as well.
  const std::pair<const PipelineKey, VkPipeline> *last_ = nullptr;
  /// The last member: its threads use the others.
  std::unique_ptr<PipelineHistory> history_;
};

} // namespace switchport::nvn

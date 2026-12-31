#pragma once

#include "switchport/nvn/bindings.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/frame_sample.h"
#include "switchport/nvn/frame_trace.h"
#include "switchport/nvn/image_addresses.h"
#include "switchport/nvn/pipelines.h"
#include "switchport/nvn/render_pass.h"
#include "switchport/nvn/texture_probe.h"
#include "switchport/nvn/transfers.h"
#include "switchport/nvn/upscaler.h"
#include "switchport/nvn/upscaling.h"

#include <atomic>
#include <functional>
#include <optional>

namespace switchport::nvn {

/// Carries out recordings on the graphics card. One thread uses it.
class Renderer {
public:
  Renderer(const GpuDevice &device, Timeline &timeline);
  ~Renderer();
  Renderer(const Renderer &) = delete;
  Renderer &operator=(const Renderer &) = delete;

  [[nodiscard]] PoolStore &pools() {
    return pools_;
  }
  [[nodiscard]] ImageStore &images() {
    return images_;
  }
  /// Prepares in the background what earlier runs drew with, and adds what this one does. Call before the first shader.
  void remember(const history::Files &shaders, const history::Files &pipelines, bool foresees);
  [[nodiscard]] ShaderStore &shaders() {
    return shaders_;
  }
  [[nodiscard]] GpuStream &stream() {
    return stream_;
  }

  [[nodiscard]] FrameTrace &trace() {
    return trace_;
  }

  [[nodiscard]] FrameSample &sample() {
    return sample_;
  }

  [[nodiscard]] TextureProbe &probe() {
    return probe_;
  }

  [[nodiscard]] Upscaling &upscaling() {
    return upscaling_;
  }

  void set_origin(NVNwindowOriginMode origin) {
    origin_ = origin;
  }
  void set_depth_mode(NVNdepthMode mode) {
    depth_mode_ = mode;
  }

  /// Runs commands in order; `fence` is called where the recording has one.
  void execute(const Recording &recording, const std::function<void()> &fence);
  /// Sends what is recorded to the graphics card.
  void flush(const PresentSync &present = {});
  /// Sends what is recorded and waits until the graphics card is done with all of it.
  void drain();
  void next_frame();
  /// Closes rendering so commands of any kind may follow, after everything before.
  void open_commands();

  struct Counts {
    std::uint64_t draws = 0;
    std::uint64_t dispatches = 0;
    std::uint64_t passes_cut_by_updates = 0;
    std::uint64_t shader_translations = 0;
    /// Spent on them, on the renderer's thread.
    std::uint64_t shader_ticks = 0;
    std::uint64_t skipped_draws = 0;
    std::uint64_t pipelines = 0;
    /// Those that a draw waited for.
    std::uint64_t pipelines_late = 0;
    /// Spent making them, on the renderer's thread.
    std::uint64_t pipeline_ticks = 0;
    std::uint64_t textures = 0;
    std::uint64_t texture_ticks = 0;
    PoolCopy::Traffic memory;
  };
  [[nodiscard]] Counts counts() const {
    Counts counts = counts_;
    counts.shader_translations = shaders_.translations();
    counts.shader_ticks = shaders_.ticks();
    counts.textures = images_.uploads();
    counts.texture_ticks = images_.upload_ticks();
    counts.memory = pools_.traffic();
    if (pipelines_) {
      counts.pipelines = pipelines_->count();
      counts.pipelines_late = pipelines_->waited_for();
      counts.pipeline_ticks = pipelines_->ticks();
    }
    return counts;
  }

private:
  static constexpr std::size_t kGraphicsStageCount = 5;
  void run(const CommandHeader &header, const std::uint8_t *data);
  template <typename Command> void transfer(const std::uint8_t *data);
  void bind(const BindProgram &command);
  void draw(const Draw &command);
  /// Has the draw read an enlarged scene where it is about to stretch one. Whether it does.
  bool enlarge_scene(const Draw &command);
  /// Between two barriers for everything.
  void dispatch_own(const ShaderVariant &shader,
                    const std::function<void(DescriptorSets &sets)> &describe,
                    const std::array<std::uint32_t, 3> &groups);
  void draw(const DrawIndirect &command);
  void draw_texture(const DrawTexture &command);
  void dispatch(const Dispatch &command);
  void report(const ReportCounter &command);
  void trace_targets(const SetRenderTargets &targets);
  /// The first words of a buffer as numbers, as they are now.
  void trace_program(std::size_t first, std::size_t count);
  /// Copies a texture a maintainer wants before one of these stages runs.
  void probe_program(std::size_t first, std::size_t count);
  /// False when nothing can be drawn.
  bool prepare_draw(std::uint32_t primitive, std::uint64_t mesh);
  /// Gives the second draw of a mesh the tolerance of the console's depth.
  void follow_depth(std::uint64_t mesh, const ShaderVariant *fragment);
  /// False when the driver refused them.
  bool bind_shaders(const std::array<Bindings::Set, kStages> &sets, std::uint32_t primitive);
  void
  bind_sets(VkPipelineBindPoint point, std::span<const std::uint32_t> numbers, std::span<const std::uint64_t> sets);
  void bind_vertex_buffers();
  /// `count` is empty for an indirect draw, whose count only the graphics card knows.
  bool bind_indices(std::uint64_t address, std::uint32_t type, std::optional<std::uint32_t> count);
  bool draw_quads(const Draw &command);
  void update_support(bool compute);
  void fill_pools();

  const GpuDevice &device_;
  FrameTrace trace_;
  DescriptorLayout layout_;
  PoolStore pools_;
  ImageAddresses image_addresses_;
  GpuStream stream_;
  FrameSample sample_;
  RenderPass pass_;
  ImageStore images_;
  ShaderStore shaders_;
  Bindings bindings_;
  Transfers transfers_;
  TextureProbe probe_;
  Upscaling upscaling_;
  /// Once it was needed.
  std::optional<Upscaler> upscaler_;
  /// A picture shows one scene.
  bool scene_enlarged_ = false;
  DrawState state_;
  CoarseDepth coarse_depth_;
  std::atomic<NVNwindowOriginMode> origin_ = NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT;
  std::atomic<NVNdepthMode> depth_mode_ = NVN_DEPTH_MODE_NEAR_IS_MINUS_W;
  std::array<ShaderCode *, kStages> program_{};
  /// By stage: what the next stage reads and this one never writes.
  std::array<VaryingMask, kStages> unwritten_{};
  /// Only where the device draws with them.
  std::optional<Pipelines> pipelines_;
  VkPipeline bound_pipeline_ = VK_NULL_HANDLE;
  std::array<const ShaderVariant *, kGraphicsStageCount> bound_shaders_{};
  bool shaders_known_ = false;
  bool barrier_waiting_ = false;
  bool dispatched_ = false;
  std::uint64_t bound_descriptors_ = 0;
  std::uint64_t support_set_ = 0;
  BufferPlace support_buffer_{};
  std::array<float, 4> support_viewport_{};
  std::uint32_t since_flush_ = 0;
  const std::function<void()> *fence_ = nullptr;
  Counts counts_;
};

} // namespace switchport::nvn

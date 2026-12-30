#pragma once

#include "switchport/nvn/commands.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/frame_sample.h"
#include "switchport/nvn/images.h"

#include <array>

namespace switchport::nvn {

/// The bound render targets, and the Vulkan rendering that is open on them. Rendering opens with the first draw or
/// clear and closes when something else has to run.
class RenderPass {
public:
  RenderPass(GpuStream &stream, ImageStore &images, FrameSample &sample)
      : stream_(stream), images_(images), sample_(sample) {}

  void set_targets(const SetRenderTargets &targets);
  void clear(const ClearColor &command, const VkRect2D &area);
  void clear(const ClearDepthStencil &command, const VkRect2D &area);
  /// Makes sure draws land in the targets.
  void enter();
  void leave();
  /// Clears that were put off until something draws are carried out.
  void settle();
  [[nodiscard]] bool open() const {
    return open_;
  }
  [[nodiscard]] const TargetShape &shape() const {
    return shape_;
  }
  [[nodiscard]] const TextureUse &depth() const {
    return targets_.depth;
  }
  /// The first color target, or null.
  [[nodiscard]] const TextureInfo *color() const {
    return targets_.color_count == 0 ? nullptr : targets_.color[0].texture;
  }
  [[nodiscard]] VkExtent2D extent() const {
    return extent_;
  }

private:
  [[nodiscard]] bool covers(const VkRect2D &area) const;
  [[nodiscard]] VkRect2D cut(const VkRect2D &area) const;
  void clear_now(const VkClearAttachment &attachment, const VkRect2D &area);

  GpuStream &stream_;
  ImageStore &images_;
  FrameSample &sample_;
  SetRenderTargets targets_;
  TargetShape shape_;
  VkExtent2D extent_{};
  std::uint32_t layers_ = 1;
  /// Clears waiting for rendering to open; the last one is for depth and stencil.
  static constexpr std::size_t kDepthClear = kColorTargets;
  std::array<VkClearValue, kColorTargets + 1> clears_{};
  std::uint32_t pending_colors_ = 0;
  bool pending_depth_ = false;
  bool pending_stencil_ = false;
  bool open_ = false;
};

} // namespace switchport::nvn

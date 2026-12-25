#pragma once

#include "switchport/nvn/commands.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <string>

namespace switchport::nvn {

/// What the bound render targets mean for the state of a draw.
struct TargetShape {
  std::uint32_t colors = 0;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  bool has_depth = false;
  bool has_stencil = false;
  std::array<NVNformat, kColorTargets> formats{};
  /// Of the views that are drawn into.
  std::array<VkFormat, kColorTargets> color_formats{};
  VkFormat depth_format = VK_FORMAT_UNDEFINED;
  VkFormat stencil_format = VK_FORMAT_UNDEFINED;
};

[[nodiscard]] VkPrimitiveTopology topology(std::uint32_t primitive);

/// NVN's fixed-function state: it lasts from command buffer to command buffer, and `apply` gives Vulkan what changed.
class DrawState {
public:
  DrawState() {
    // Programs draw before they ever set a scissor.
    scissors_.fill({.x = 0, .y = 0, .width = kLargestTarget, .height = kLargestTarget});
  }
  void set_origin(NVNwindowOriginMode origin, NVNdepthMode depth);
  /// True when the command is one of state and was taken.
  bool take(const CommandHeader &header, const std::uint8_t *data);
  /// A new command buffer knows nothing.
  void forget() {
    dirty_ = kAll;
  }
  void targets_changed() {
    dirty_ |= kBlend | kDepth;
  }

  void apply(VkCommandBuffer commands, const TargetShape &targets, std::uint32_t primitive);
  [[nodiscard]] ShaderState shader_state(const TargetShape &targets, std::uint32_t primitive) const;
  [[nodiscard]] VkRect2D scissor(std::uint32_t index) const;
  [[nodiscard]] const Viewport &viewport() const {
    return viewports_[0];
  }
  /// The state that decides what a draw leaves on its first target, for a maintainer.
  [[nodiscard]] std::string describe() const;
  [[nodiscard]] bool upper_left() const {
    return origin_ == NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT;
  }
  [[nodiscard]] bool renders() const {
    return renders_;
  }

private:
  static constexpr int kLargestTarget = 16384;
  enum Dirty : std::uint32_t {
    kViewport = 1,
    kRaster = 2,
    kDepth = 4,
    kBlend = 8,
    kVertex = 16,
    kStencilValues = 32,
    kTopology = 64,
    kAll = 127
  };

  void set_value(const SetValue &command);
  void set_stencil(const SetStencil &command);
  void apply_viewports(VkCommandBuffer commands) const;
  void apply_raster(VkCommandBuffer commands) const;
  void apply_depth(VkCommandBuffer commands, const TargetShape &targets) const;
  void apply_stencil_values(VkCommandBuffer commands) const;
  void apply_blend(VkCommandBuffer commands, const TargetShape &targets) const;
  void apply_vertex(VkCommandBuffer commands) const;

  std::uint32_t dirty_ = kAll;
  NVNwindowOriginMode origin_ = NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT;
  NVNdepthMode depth_mode_ = NVN_DEPTH_MODE_NEAR_IS_MINUS_W;
  std::array<BlendStateRecord, kColorTargets> blend_{};
  ColorStateRecord color_{.blend_enable = 0, .logic_op = NVN_LOGIC_OP_COPY, .alpha_test = NVN_ALPHA_FUNC_ALWAYS};
  ChannelMaskRecord channels_{.mask = 0xFFFFFFFF};
  MultisampleRecord multisample_{};
  PolygonRecord polygon_{
      .cull_face = NVN_FACE_NONE, .front_face = NVN_FRONT_FACE_CCW, .mode = NVN_POLYGON_MODE_FILL, .offset_enables = 0};
  DepthStencilRecord depth_{};
  std::array<VertexAttributeRecord, kVertexAttributes> attributes_{};
  std::uint32_t attribute_count_ = 0;
  std::array<VertexStreamRecord, kVertexStreams> streams_{};
  std::array<Viewport, switchport::nvn::kViewports> viewports_{};
  std::array<DepthRange, switchport::nvn::kViewports> depth_ranges_{};
  std::array<NVNrectangle, switchport::nvn::kViewports> scissors_{};
  std::uint32_t viewport_count_ = 1;
  /// Front then back.
  std::array<std::uint32_t, 2> stencil_reference_{};
  std::array<std::uint32_t, 2> stencil_write_mask_{0xFF, 0xFF};
  std::array<std::uint32_t, 2> stencil_compare_mask_{0xFF, 0xFF};
  std::array<float, 4> blend_color_{};
  SetPolygonOffset offset_{};
  SetDepthBounds bounds_{};
  SetPrimitiveRestart restart_{};
  float line_width_ = 1;
  float point_size_ = 1;
  float alpha_reference_ = 0;
  std::uint32_t patch_size_ = 1;
  std::uint32_t sample_mask_ = ~0U;
  std::uint32_t applied_primitive_ = ~0U;
  bool depth_clamp_ = false;
  bool discard_ = false;
  bool renders_ = true;
  bool alpha_test_reported_ = false;
};

} // namespace switchport::nvn

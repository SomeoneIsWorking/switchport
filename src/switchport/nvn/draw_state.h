#pragma once

#include "switchport/nvn/coarse_depth.h"
#include "switchport/nvn/commands.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>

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

/// The state that pipelines hold.
struct FixedState {
  /// With every way that has pipelines: AMD's and Intel's drivers on Windows cannot set these while drawing.
  VkLogicOp logic_op = VK_LOGIC_OP_COPY;
  std::uint32_t patch_size = 1;
  /// Only where `is_plain`, whose drivers may lack VK_EXT_extended_dynamic_state3.
  VkBool32 near_is_minus_w = VK_FALSE;
  VkPolygonMode polygon_mode = VK_POLYGON_MODE_FILL;
  VkBool32 depth_clamp = VK_FALSE;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  VkSampleMask sample_mask = ~0U;
  VkBool32 alpha_to_coverage = VK_FALSE;
  VkBool32 logic = VK_FALSE;
  /// Only of the targets that are drawn into, and without an equation where nothing is blended.
  std::array<VkPipelineColorBlendAttachmentState, kColorTargets> blend{};
};
static_assert(std::has_unique_object_representations_v<FixedState>, "it is compared and hashed as bytes");

/// Where the vertex shader's inputs come from.
struct VertexLayout {
  struct Attribute {
    /// Undefined for an input that is not fed.
    VkFormat format;
    std::uint32_t offset;
    std::uint32_t stream;
  };
  struct Stream {
    std::uint32_t stride;
    std::uint32_t divisor;
  };
  /// By location; none feeds from a stream past the last.
  std::array<Attribute, kVertexAttributes> attributes;
  /// Zeros for a stream nothing feeds from.
  std::array<Stream, kVertexStreams> streams;
  /// A bit for each stream something feeds from.
  std::uint32_t used;
};
static_assert(std::has_unique_object_representations_v<VertexLayout>, "it is compared and hashed as bytes");

[[nodiscard]] VkPrimitiveTopology topology(std::uint32_t primitive);

/// NVN's fixed-function state: it lasts from command buffer to command buffer, and `apply` gives Vulkan what changed.
class DrawState {
public:
  /// `apply` sets every state but what a pipeline holds with this use.
  explicit DrawState(ShaderUse use)
      : has_pipelines_(uses_pipelines(use)), sets_most_(!is_plain(use)), sets_vertices_(use != ShaderUse::Narrow) {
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
  /// What the pipeline of the next draw holds; ask before `apply`.
  [[nodiscard]] const FixedState &fixed(const TargetShape &targets, std::uint32_t primitive);
  /// The same for its vertices; null where they are set while drawing.
  [[nodiscard]] const VertexLayout *vertices();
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
  /// How a draw orders depths that leaves its own wherever nothing is in front; nothing for any other draw.
  [[nodiscard]] std::optional<DepthOrder> lays_down_depth() const;
  /// Only pixels of the same depth as the target's are drawn, and the depth stays.
  [[nodiscard]] bool wants_equal_depth() const;
  /// The next draws take a depth for equal that is a little behind; nothing for the program's own test.
  void set_tolerance(std::optional<DepthOrder> order);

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
  [[nodiscard]] bool offsets_depth() const;
  void apply_raster(VkCommandBuffer commands) const;
  void apply_depth(VkCommandBuffer commands, const TargetShape &targets) const;
  void apply_stencil_values(VkCommandBuffer commands) const;
  void apply_blend(VkCommandBuffer commands, const TargetShape &targets) const;
  [[nodiscard]] FixedState gather_fixed(const TargetShape &targets) const;
  [[nodiscard]] VertexLayout gather_vertices() const;
  void apply_vertex(VkCommandBuffer commands) const;

  bool has_pipelines_;
  bool sets_most_;
  bool sets_vertices_;
  FixedState fixed_{};
  VertexLayout vertices_{};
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
  std::optional<DepthOrder> tolerance_;
  bool depth_clamp_ = false;
  bool discard_ = false;
  bool renders_ = true;
  bool alpha_test_reported_ = false;
};

} // namespace switchport::nvn

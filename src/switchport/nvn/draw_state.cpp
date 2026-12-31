#include "switchport/nvn/draw_state.h"

#include "switchport/nvn/samplers.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

namespace {

/// In steps of a float of the mesh's depth: more than two shaders' rounding, and far less than a step of 24 bits.
inline constexpr float kToleranceUnits = 256;
/// Corners that round to neighbouring places of the grid, which has 256 to a pixel, move the depth this much.
inline constexpr float kToleranceSlope = 1.0F / 128;

VkBlendFactor blend_factor(std::uint8_t function) {
  switch (function) {
  case NVN_BLEND_FUNC_ZERO:
    return VK_BLEND_FACTOR_ZERO;
  case NVN_BLEND_FUNC_SRC_COLOR:
    return VK_BLEND_FACTOR_SRC_COLOR;
  case NVN_BLEND_FUNC_ONE_MINUS_SRC_COLOR:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
  case NVN_BLEND_FUNC_SRC_ALPHA:
    return VK_BLEND_FACTOR_SRC_ALPHA;
  case NVN_BLEND_FUNC_ONE_MINUS_SRC_ALPHA:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  case NVN_BLEND_FUNC_DST_ALPHA:
    return VK_BLEND_FACTOR_DST_ALPHA;
  case NVN_BLEND_FUNC_ONE_MINUS_DST_ALPHA:
    return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
  case NVN_BLEND_FUNC_DST_COLOR:
    return VK_BLEND_FACTOR_DST_COLOR;
  case NVN_BLEND_FUNC_ONE_MINUS_DST_COLOR:
    return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
  case NVN_BLEND_FUNC_SRC_ALPHA_SATURATE:
    return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
  case NVN_BLEND_FUNC_SRC1_COLOR:
    return VK_BLEND_FACTOR_SRC1_COLOR;
  case NVN_BLEND_FUNC_ONE_MINUS_SRC1_COLOR:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
  case NVN_BLEND_FUNC_SRC1_ALPHA:
    return VK_BLEND_FACTOR_SRC1_ALPHA;
  case NVN_BLEND_FUNC_ONE_MINUS_SRC1_ALPHA:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
  case NVN_BLEND_FUNC_CONSTANT_COLOR:
    return VK_BLEND_FACTOR_CONSTANT_COLOR;
  case NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_COLOR:
    return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
  case NVN_BLEND_FUNC_CONSTANT_ALPHA:
    return VK_BLEND_FACTOR_CONSTANT_ALPHA;
  case NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_ALPHA:
    return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
  default:
    return VK_BLEND_FACTOR_ONE;
  }
}
bool uses_second_source(std::uint8_t function) {
  return function >= NVN_BLEND_FUNC_SRC1_COLOR && function <= NVN_BLEND_FUNC_ONE_MINUS_SRC1_ALPHA;
}
VkPolygonMode polygon_mode(std::uint32_t mode) {
  return mode == NVN_POLYGON_MODE_POINT  ? VK_POLYGON_MODE_POINT
         : mode == NVN_POLYGON_MODE_LINE ? VK_POLYGON_MODE_LINE
                                         : VK_POLYGON_MODE_FILL;
}
VkBlendOp blend_op(std::uint8_t equation) {
  switch (equation) {
  case NVN_BLEND_EQUATION_SUB:
    return VK_BLEND_OP_SUBTRACT;
  case NVN_BLEND_EQUATION_REVERSE_SUB:
    return VK_BLEND_OP_REVERSE_SUBTRACT;
  case NVN_BLEND_EQUATION_MIN:
    return VK_BLEND_OP_MIN;
  case NVN_BLEND_EQUATION_MAX:
    return VK_BLEND_OP_MAX;
  default:
    return VK_BLEND_OP_ADD;
  }
}
VkStencilOp stencil_op(std::uint32_t op) {
  // NVN counts from 1 and has INVERT before the wrapping pair, Vulkan clamps first and inverts next: the same order.
  return static_cast<VkStencilOp>(std::clamp(op, 1U, 8U) - 1);
}
VkBool32 flag(bool on) {
  return on ? VK_TRUE : VK_FALSE;
}

/// The translator's numbers for what a geometry shader is fed.
std::uint8_t input_topology(std::uint32_t primitive) {
  switch (primitive) {
  case NVN_DRAW_PRIMITIVE_POINTS:
    return 0;
  case NVN_DRAW_PRIMITIVE_LINES:
  case NVN_DRAW_PRIMITIVE_LINE_LOOP:
  case NVN_DRAW_PRIMITIVE_LINE_STRIP:
    return 1;
  case NVN_DRAW_PRIMITIVE_LINES_ADJACENCY:
  case NVN_DRAW_PRIMITIVE_LINE_STRIP_ADJACENCY:
    return 2;
  case NVN_DRAW_PRIMITIVE_TRIANGLES_ADJACENCY:
  case NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP_ADJACENCY:
    return 4;
  default:
    return 3;
  }
}

bool is_strip(VkPrimitiveTopology topology) {
  switch (topology) {
  case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:
  case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:
  case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN:
  case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY:
  case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY:
    return true;
  default:
    return false;
  }
}

template <typename Values, typename Command> void store(Values &values, const Command &command) {
  for (std::uint32_t i = 0; i < command.count && command.first + i < values.size(); ++i) {
    values.at(command.first + i) = trailing(command)[i];
  }
}

} // namespace

VkPrimitiveTopology topology(std::uint32_t primitive) {
  switch (primitive) {
  case NVN_DRAW_PRIMITIVE_POINTS:
    return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
  case NVN_DRAW_PRIMITIVE_LINES:
    return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
  case NVN_DRAW_PRIMITIVE_LINE_LOOP:
  case NVN_DRAW_PRIMITIVE_LINE_STRIP:
    return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
  case NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP:
  case NVN_DRAW_PRIMITIVE_QUAD_STRIP:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  case NVN_DRAW_PRIMITIVE_TRIANGLE_FAN:
  case NVN_DRAW_PRIMITIVE_POLYGON:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
  case NVN_DRAW_PRIMITIVE_LINES_ADJACENCY:
    return VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY;
  case NVN_DRAW_PRIMITIVE_LINE_STRIP_ADJACENCY:
    return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY;
  case NVN_DRAW_PRIMITIVE_TRIANGLES_ADJACENCY:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY;
  case NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP_ADJACENCY:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY;
  case NVN_DRAW_PRIMITIVE_PATCHES:
    return VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
  default:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  }
}

void DrawState::set_origin(NVNwindowOriginMode origin, NVNdepthMode depth) {
  if (origin != origin_ || depth != depth_mode_) {
    origin_ = origin;
    depth_mode_ = depth;
    dirty_ |= kViewport | kRaster;
  }
}

void DrawState::set_value(const SetValue &command) {
  switch (command.field) {
  case SetValue::kDepthClamp:
    depth_clamp_ = command.bits != 0;
    dirty_ |= kRaster;
    break;
  case SetValue::kLineWidth:
    line_width_ = std::bit_cast<float>(command.bits);
    dirty_ |= kRaster;
    break;
  case SetValue::kPointSize:
    point_size_ = std::bit_cast<float>(command.bits);
    break;
  case SetValue::kPatchSize:
    patch_size_ = command.bits;
    dirty_ |= kTopology;
    break;
  case SetValue::kSampleMask:
    sample_mask_ = command.bits;
    dirty_ |= kBlend;
    break;
  case SetValue::kRasterizerDiscard:
    discard_ = command.bits != 0;
    dirty_ |= kRaster;
    break;
  case SetValue::kAlphaReference:
    alpha_reference_ = std::bit_cast<float>(command.bits);
    break;
  case SetValue::kRenderEnable:
    renders_ = command.bits != 0;
    break;
  default:
    break;
  }
}

void DrawState::set_stencil(const SetStencil &command) {
  auto &values = command.field == SetStencil::kReference   ? stencil_reference_
                 : command.field == SetStencil::kWriteMask ? stencil_write_mask_
                                                           : stencil_compare_mask_;
  if ((command.faces & NVN_FACE_FRONT) != 0) {
    values[0] = command.value;
  }
  if ((command.faces & NVN_FACE_BACK) != 0) {
    values[1] = command.value;
  }
  dirty_ |= kStencilValues;
}

bool DrawState::take(const CommandHeader &header, const std::uint8_t *data) {
  switch (header.op) {
  case Op::BindBlend: {
    const auto &blend = payload<BindBlend>(data).state;
    blend_.at(blend.target & 7) = blend;
    dirty_ |= kBlend;
    break;
  }
  case Op::BindColor:
    color_ = payload<BindColor>(data).state;
    if (color_.alpha_test != NVN_ALPHA_FUNC_ALWAYS && color_.alpha_test != 0 &&
        !std::exchange(alpha_test_reported_, true)) {
      lucent::error("nvn", "alpha test function {} is not implemented", std::uint32_t{color_.alpha_test});
    }
    dirty_ |= kBlend;
    break;
  case Op::BindChannelMask:
    channels_ = payload<BindChannelMask>(data).state;
    dirty_ |= kBlend;
    break;
  case Op::BindMultisample:
    multisample_ = payload<BindMultisample>(data).state;
    dirty_ |= kBlend;
    break;
  case Op::BindPolygon:
    polygon_ = payload<BindPolygon>(data).state;
    dirty_ |= kRaster;
    break;
  case Op::BindDepthStencil:
    depth_ = payload<BindDepthStencil>(data).state;
    dirty_ |= kDepth;
    break;
  case Op::BindVertexAttributes: {
    const auto &command = payload<BindVertexAttributes>(data);
    attribute_count_ = static_cast<std::uint32_t>(std::min<std::uint64_t>(command.count, attributes_.size()));
    std::copy_n(trailing(command), attribute_count_, attributes_.begin());
    dirty_ |= kVertex;
    break;
  }
  case Op::BindVertexStreams: {
    const auto &command = payload<BindVertexStreams>(data);
    std::copy_n(trailing(command), std::min<std::uint64_t>(command.count, streams_.size()), streams_.begin());
    dirty_ |= kVertex;
    break;
  }
  case Op::SetViewports: {
    const auto &command = payload<SetViewports>(data);
    store(viewports_, command);
    viewport_count_ =
        std::clamp(command.first + command.count, viewport_count_, static_cast<std::uint32_t>(viewports_.size()));
    dirty_ |= kViewport;
    break;
  }
  case Op::SetScissors:
    store(scissors_, payload<SetScissors>(data));
    dirty_ |= kViewport;
    break;
  case Op::SetDepthRanges:
    store(depth_ranges_, payload<SetDepthRanges>(data));
    dirty_ |= kViewport;
    break;
  case Op::SetStencil:
    set_stencil(payload<SetStencil>(data));
    break;
  case Op::SetValue:
    set_value(payload<SetValue>(data));
    break;
  case Op::SetPolygonOffset:
    offset_ = payload<SetPolygonOffset>(data);
    dirty_ |= kRaster;
    break;
  case Op::SetBlendColor:
    blend_color_ = payload<SetBlendColor>(data).color;
    dirty_ |= kBlend;
    break;
  case Op::SetDepthBounds:
    bounds_ = payload<SetDepthBounds>(data);
    dirty_ |= kDepth;
    break;
  case Op::SetPrimitiveRestart:
    restart_ = payload<SetPrimitiveRestart>(data);
    dirty_ |= kTopology;
    break;
  default:
    return false;
  }
  return true;
}

std::string DrawState::describe() const {
  const BlendStateRecord &blend = blend_[0];
  const VkRect2D cut = scissor(0);
  std::string text = std::format("viewport {},{} {}x{}, scissor {},{} {}x{}, blend {} colour {}*{} {} alpha {}*{} {}, "
                                 "channels {:#x}, depth test {} write {} compare {}, stencil {}, streams",
                                 viewport().x,
                                 viewport().y,
                                 viewport().width,
                                 viewport().height,
                                 cut.offset.x,
                                 cut.offset.y,
                                 cut.extent.width,
                                 cut.extent.height,
                                 color_.blend_enable & 1,
                                 blend.source_color,
                                 blend.destination_color,
                                 static_cast<int>(blend.color_equation),
                                 blend.source_alpha,
                                 blend.destination_alpha,
                                 static_cast<int>(blend.alpha_equation),
                                 channels_.mask & 0xF,
                                 static_cast<int>(depth_.depth_test),
                                 static_cast<int>(depth_.depth_write),
                                 static_cast<int>(depth_.depth_function),
                                 static_cast<int>(depth_.stencil_test));
  for (std::uint32_t i = 0; i < attribute_count_; ++i) {
    std::format_to(std::back_inserter(text),
                   " {}:{:#x}@{}/{}",
                   static_cast<int>(attributes_.at(i).stream),
                   static_cast<int>(attributes_.at(i).format),
                   static_cast<int>(attributes_.at(i).offset),
                   static_cast<int>(streams_.at(attributes_.at(i).stream).stride));
  }
  return text;
}

VkRect2D DrawState::scissor(std::uint32_t index) const {
  const NVNrectangle &scissor = scissors_.at(index);
  const int right = std::max(scissor.x, 0) == scissor.x ? scissor.width : scissor.width + scissor.x;
  const int bottom = std::max(scissor.y, 0) == scissor.y ? scissor.height : scissor.height + scissor.y;
  return {.offset = {.x = std::max(scissor.x, 0), .y = std::max(scissor.y, 0)},
          .extent = {.width = static_cast<std::uint32_t>(std::max(right, 0)),
                     .height = static_cast<std::uint32_t>(std::max(bottom, 0))}};
}

void DrawState::apply_viewports(VkCommandBuffer commands) const {
  std::array<VkViewport, switchport::nvn::kViewports> viewports{};
  std::array<VkRect2D, switchport::nvn::kViewports> scissors{};
  for (std::uint32_t i = 0; i < viewport_count_; ++i) {
    const Viewport &from = viewports_.at(i);
    // Rows count from the origin in either mode. Vulkan's clip space points down, NVN's up.
    const bool flips = upper_left();
    viewports.at(i) = {.x = from.x,
                       .y = flips ? from.y + from.height : from.y,
                       .width = std::max(from.width, 1.0F),
                       .height = flips ? -from.height : from.height,
                       .minDepth = std::clamp(depth_ranges_.at(i).near_value, 0.0F, 1.0F),
                       .maxDepth = std::clamp(depth_ranges_.at(i).far_value, 0.0F, 1.0F)};
    scissors.at(i) = scissor(i);
  }
  vkCmdSetViewportWithCount(commands, viewport_count_, viewports.data());
  vkCmdSetScissorWithCount(commands, viewport_count_, scissors.data());
  if (sets_most_) {
    vkCmdSetDepthClipNegativeOneToOneEXT(commands, flag(depth_mode_ == NVN_DEPTH_MODE_NEAR_IS_MINUS_W));
  }
}

bool DrawState::offsets_depth() const {
  const std::uint32_t bit = polygon_.mode == NVN_POLYGON_MODE_POINT  ? NVN_POLYGON_OFFSET_ENABLE_POINT
                            : polygon_.mode == NVN_POLYGON_MODE_LINE ? NVN_POLYGON_OFFSET_ENABLE_LINE
                                                                     : NVN_POLYGON_OFFSET_ENABLE_FILL;
  return (polygon_.offset_enables & bit) != 0;
}

std::optional<DepthOrder> DrawState::lays_down_depth() const {
  const bool everywhere = bounds_.enable == 0 && multisample_.alpha_to_coverage == 0 && !offsets_depth() &&
                          (depth_.stencil_test == 0 || (depth_.front.function == NVN_STENCIL_FUNC_ALWAYS &&
                                                        depth_.back.function == NVN_STENCIL_FUNC_ALWAYS));
  if (depth_.depth_test == 0 || depth_.depth_write == 0 || !everywhere) {
    return std::nullopt;
  }
  switch (depth_.depth_function) {
  case NVN_DEPTH_FUNC_LESS:
  case NVN_DEPTH_FUNC_LEQUAL:
    return DepthOrder::Smaller;
  case NVN_DEPTH_FUNC_GREATER:
  case NVN_DEPTH_FUNC_GEQUAL:
    return DepthOrder::Larger;
  default:
    return std::nullopt;
  }
}

bool DrawState::wants_equal_depth() const {
  return depth_.depth_test != 0 && depth_.depth_write == 0 && depth_.depth_function == NVN_DEPTH_FUNC_EQUAL &&
         !offsets_depth();
}

void DrawState::set_tolerance(std::optional<DepthOrder> order) {
  if (order != tolerance_) {
    tolerance_ = order;
    dirty_ |= kRaster | kDepth;
  }
}

void DrawState::apply_raster(VkCommandBuffer commands) const {
  const std::uint32_t cull = (polygon_.cull_face & NVN_FACE_FRONT ? VK_CULL_MODE_FRONT_BIT : 0U) |
                             (polygon_.cull_face & NVN_FACE_BACK ? VK_CULL_MODE_BACK_BIT : 0U);
  vkCmdSetCullMode(commands, cull);
  // With the origin below, rows count upwards while Vulkan takes them to go down.
  const bool counter_clockwise = (polygon_.front_face == NVN_FRONT_FACE_CCW) == upper_left();
  vkCmdSetFrontFace(commands, counter_clockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
  vkCmdSetDepthBiasEnable(commands, flag(tolerance_.has_value() || offsets_depth()));
  if (tolerance_) {
    const float towards = *tolerance_ == DepthOrder::Larger ? 1.0F : -1.0F;
    vkCmdSetDepthBias(commands, towards * kToleranceUnits, 0, towards * kToleranceSlope);
  } else {
    vkCmdSetDepthBias(commands, offset_.units, offset_.clamp, offset_.factor);
  }
  vkCmdSetLineWidth(commands, line_width_);
  vkCmdSetRasterizerDiscardEnable(commands, flag(discard_));
  if (sets_most_) {
    vkCmdSetPolygonModeEXT(commands, polygon_mode(polygon_.mode));
    vkCmdSetDepthClampEnableEXT(commands, flag(depth_clamp_));
    vkCmdSetDepthClipEnableEXT(commands, flag(!depth_clamp_));
  }
  if (!has_pipelines_) {
    vkCmdSetProvokingVertexModeEXT(commands, VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
  }
}

void DrawState::apply_depth(VkCommandBuffer commands, const TargetShape &targets) const {
  const bool test = depth_.depth_test != 0 && targets.has_depth;
  vkCmdSetDepthTestEnable(commands, flag(test));
  vkCmdSetDepthWriteEnable(commands, flag(test && depth_.depth_write != 0));
  vkCmdSetDepthCompareOp(commands,
                         !tolerance_                         ? compare_op(depth_.depth_function)
                         : *tolerance_ == DepthOrder::Larger ? VK_COMPARE_OP_GREATER_OR_EQUAL
                                                             : VK_COMPARE_OP_LESS_OR_EQUAL);
  vkCmdSetDepthBoundsTestEnable(commands, flag(bounds_.enable != 0 && targets.has_depth));
  vkCmdSetDepthBounds(commands, std::clamp(bounds_.minimum, 0.0F, 1.0F), std::clamp(bounds_.maximum, 0.0F, 1.0F));
  vkCmdSetStencilTestEnable(commands, flag(depth_.stencil_test != 0 && targets.has_stencil));
  const auto set_face = [commands](VkStencilFaceFlags side, const DepthStencilRecord::Face &face) {
    vkCmdSetStencilOp(commands,
                      side,
                      stencil_op(face.fail),
                      stencil_op(face.depth_pass),
                      stencil_op(face.depth_fail),
                      compare_op(face.function));
  };
  set_face(VK_STENCIL_FACE_FRONT_BIT, depth_.front);
  set_face(VK_STENCIL_FACE_BACK_BIT, depth_.back);
}

void DrawState::apply_stencil_values(VkCommandBuffer commands) const {
  constexpr std::array kSides = {VK_STENCIL_FACE_FRONT_BIT, VK_STENCIL_FACE_BACK_BIT};
  for (std::size_t side = 0; side < kSides.size(); ++side) {
    vkCmdSetStencilReference(commands, kSides.at(side), stencil_reference_.at(side));
    vkCmdSetStencilWriteMask(commands, kSides.at(side), stencil_write_mask_.at(side));
    vkCmdSetStencilCompareMask(commands, kSides.at(side), stencil_compare_mask_.at(side));
  }
}

FixedState DrawState::gather_fixed(const TargetShape &targets) const {
  const bool logic = color_.logic_op != NVN_LOGIC_OP_COPY;
  FixedState state{.near_is_minus_w = flag(depth_mode_ == NVN_DEPTH_MODE_NEAR_IS_MINUS_W),
                   .polygon_mode = polygon_mode(polygon_.mode),
                   .depth_clamp = flag(depth_clamp_),
                   .samples = targets.samples,
                   .sample_mask = sample_mask_ & (2U << (targets.samples - 1U)) - 1U,
                   .alpha_to_coverage =
                       flag(multisample_.alpha_to_coverage != 0 && targets.samples != VK_SAMPLE_COUNT_1_BIT),
                   .logic = flag(logic)};
  for (std::uint32_t i = 0; i < targets.colors; ++i) {
    VkPipelineColorBlendAttachmentState &target = state.blend.at(i);
    if ((std::uint32_t{color_.blend_enable} >> i & 1U) != 0 && !logic) {
      const BlendStateRecord &blend = blend_.at(i);
      target = {.blendEnable = VK_TRUE,
                .srcColorBlendFactor = blend_factor(blend.source_color),
                .dstColorBlendFactor = blend_factor(blend.destination_color),
                .colorBlendOp = blend_op(blend.color_equation),
                .srcAlphaBlendFactor = blend_factor(blend.source_alpha),
                .dstAlphaBlendFactor = blend_factor(blend.destination_alpha),
                .alphaBlendOp = blend_op(blend.alpha_equation),
                .colorWriteMask = 0};
    }
    target.colorWriteMask = channels_.mask >> (4 * i) & 0xFU;
  }
  return state;
}

const FixedState &DrawState::fixed(const TargetShape &targets, std::uint32_t primitive) {
  if (!sets_most_ && (dirty_ & (kViewport | kRaster | kBlend)) != 0) {
    fixed_ = gather_fixed(targets);
  }
  fixed_.logic_op = static_cast<VkLogicOp>(color_.logic_op);
  fixed_.patch_size = primitive == NVN_DRAW_PRIMITIVE_PATCHES ? std::max(patch_size_, 1U) : 1;
  return fixed_;
}

void DrawState::apply_blend(VkCommandBuffer commands, const TargetShape &targets) const {
  vkCmdSetBlendConstants(commands, blend_color_.data());
  if (!sets_most_) {
    return;
  }
  const FixedState state = gather_fixed(targets);
  std::array<VkBool32, kColorTargets> enables{};
  std::array<VkColorBlendEquationEXT, kColorTargets> equations{};
  std::array<VkColorComponentFlags, kColorTargets> masks{};
  for (std::uint32_t i = 0; i < targets.colors; ++i) {
    const VkPipelineColorBlendAttachmentState &target = state.blend.at(i);
    enables.at(i) = target.blendEnable;
    equations.at(i) = {.srcColorBlendFactor = target.srcColorBlendFactor,
                       .dstColorBlendFactor = target.dstColorBlendFactor,
                       .colorBlendOp = target.colorBlendOp,
                       .srcAlphaBlendFactor = target.srcAlphaBlendFactor,
                       .dstAlphaBlendFactor = target.dstAlphaBlendFactor,
                       .alphaBlendOp = target.alphaBlendOp};
    masks.at(i) = target.colorWriteMask;
  }
  if (targets.colors > 0) {
    vkCmdSetColorBlendEnableEXT(commands, 0, targets.colors, enables.data());
    vkCmdSetColorBlendEquationEXT(commands, 0, targets.colors, equations.data());
    vkCmdSetColorWriteMaskEXT(commands, 0, targets.colors, masks.data());
  }
  vkCmdSetLogicOpEnableEXT(commands, state.logic);
  vkCmdSetRasterizationSamplesEXT(commands, state.samples);
  vkCmdSetSampleMaskEXT(commands, state.samples, &state.sample_mask);
  vkCmdSetAlphaToCoverageEnableEXT(commands, state.alpha_to_coverage);
  if (!has_pipelines_) {
    vkCmdSetLogicOpEXT(commands, static_cast<VkLogicOp>(color_.logic_op));
    vkCmdSetAlphaToOneEnableEXT(commands, VK_FALSE);
  }
}

VertexLayout DrawState::gather_vertices() const {
  VertexLayout layout{};
  for (std::uint32_t location = 0; location < attribute_count_; ++location) {
    const VertexAttributeRecord &attribute = attributes_.at(location);
    const VkFormat format = format_info(static_cast<NVNformat>(attribute.format)).vulkan;
    if (format != VK_FORMAT_UNDEFINED && attribute.stream < kVertexStreams) {
      const VertexStreamRecord &from = streams_.at(attribute.stream);
      layout.attributes.at(location) = {.format = format, .offset = attribute.offset, .stream = attribute.stream};
      layout.streams.at(attribute.stream) = {.stride = from.stride, .divisor = from.divisor};
      layout.used |= 1U << attribute.stream;
    }
  }
  return layout;
}

const VertexLayout *DrawState::vertices() {
  if (sets_vertices_) {
    return nullptr;
  }
  if ((dirty_ & kVertex) != 0) {
    vertices_ = gather_vertices();
  }
  return &vertices_;
}

void DrawState::apply_vertex(VkCommandBuffer commands) const {
  const VertexLayout layout = gather_vertices();
  std::array<VkVertexInputBindingDescription2EXT, kVertexStreams> bindings{};
  std::array<VkVertexInputAttributeDescription2EXT, kVertexAttributes> attributes{};
  std::uint32_t binding_count = 0;
  std::uint32_t attribute_count = 0;
  for (std::uint32_t location = 0; location < kVertexAttributes; ++location) {
    const VertexLayout::Attribute &attribute = layout.attributes.at(location);
    if (attribute.format != VK_FORMAT_UNDEFINED) {
      attributes.at(attribute_count++) = {.sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT,
                                          .pNext = nullptr,
                                          .location = location,
                                          .binding = attribute.stream,
                                          .format = attribute.format,
                                          .offset = attribute.offset};
    }
  }
  for (std::uint32_t stream = 0; stream < kVertexStreams; ++stream) {
    if ((layout.used >> stream & 1) != 0) {
      const VertexLayout::Stream &from = layout.streams.at(stream);
      bindings.at(binding_count++) = {.sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT,
                                      .pNext = nullptr,
                                      .binding = stream,
                                      .stride = from.stride,
                                      .inputRate = from.divisor == 0 ? VK_VERTEX_INPUT_RATE_VERTEX
                                                                     : VK_VERTEX_INPUT_RATE_INSTANCE,
                                      .divisor = std::max(from.divisor, 1U)};
    }
  }
  vkCmdSetVertexInputEXT(commands, binding_count, bindings.data(), attribute_count, attributes.data());
}

void DrawState::apply(VkCommandBuffer commands, const TargetShape &targets, std::uint32_t primitive) {
  if (primitive != applied_primitive_ || (dirty_ & kTopology) != 0) {
    applied_primitive_ = primitive;
    vkCmdSetPrimitiveTopology(commands, topology(primitive));
    // Lists cannot restart without VK_EXT_primitive_topology_list_restart.
    vkCmdSetPrimitiveRestartEnable(commands,
                                   flag(restart_.enable != 0 && (sets_vertices_ || is_strip(topology(primitive)))));
    if (!has_pipelines_) {
      vkCmdSetPatchControlPointsEXT(commands, std::max(patch_size_, 1U));
      vkCmdSetTessellationDomainOriginEXT(commands, VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT);
    }
  }
  if ((dirty_ & kViewport) != 0) {
    apply_viewports(commands);
  }
  if ((dirty_ & kRaster) != 0) {
    apply_raster(commands);
  }
  if ((dirty_ & kDepth) != 0) {
    apply_depth(commands, targets);
  }
  if ((dirty_ & kStencilValues) != 0) {
    apply_stencil_values(commands);
  }
  if ((dirty_ & kBlend) != 0) {
    apply_blend(commands, targets);
  }
  if (sets_vertices_ && (dirty_ & kVertex) != 0) {
    apply_vertex(commands);
  }
  dirty_ = 0;
}

ShaderState DrawState::shader_state(const TargetShape &targets, std::uint32_t primitive) const {
  ShaderState state;
  for (std::uint32_t i = 0; i < attribute_count_; ++i) {
    const auto format = static_cast<NVNformat>(attributes_.at(i).format);
    state.attributes.at(i) = static_cast<std::uint8_t>(format_info(format).kind);
  }
  for (std::uint32_t i = 0; i < targets.colors; ++i) {
    state.outputs.at(i) = static_cast<std::uint8_t>(format_info(targets.formats.at(i)).kind);
  }
  state.topology = input_topology(primitive);
  state.point_size = point_size_;
  state.flags = upper_left() ? ShaderState::kOriginUpperLeft : 0;
  const BlendStateRecord &first = blend_[0];
  if ((color_.blend_enable & 1) != 0 &&
      (uses_second_source(first.source_color) || uses_second_source(first.destination_color) ||
       uses_second_source(first.source_alpha) || uses_second_source(first.destination_alpha))) {
    state.flags |= ShaderState::kDualSourceBlend;
  }
  return state;
}

} // namespace switchport::nvn

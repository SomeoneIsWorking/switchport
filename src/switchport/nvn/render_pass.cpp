#include "switchport/nvn/render_pass.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::nvn {

namespace {

NVNformat format_of(const TextureUse &use) {
  return (use.view.set & TextureViewRecord::kFormat) != 0 ? static_cast<NVNformat>(use.view.format)
                                                          : use.texture->shape.format;
}

} // namespace

void RenderPass::set_targets(const SetRenderTargets &targets) {
  settle();
  leave();
  targets_ = targets;
  shape_ = {};
  shape_.colors = std::min<std::uint32_t>(targets.color_count, kColorTargets);
  extent_ = {.width = 16384, .height = 16384};
  layers_ = 2048;
  const auto add = [this](const TextureUse &use) {
    const TextureShape &shape = use.texture->shape;
    const bool levels = (use.view.set & TextureViewRecord::kLevels) != 0;
    const VkExtent3D extent = shape.extent(levels ? use.view.first_level : 0);
    extent_.width = std::min(extent_.width, extent.width);
    extent_.height = std::min(extent_.height, extent.height);
    const bool some_layers = (use.view.set & TextureViewRecord::kLayers) != 0;
    layers_ = std::min(layers_,
                       some_layers ? std::max<std::uint32_t>(use.view.layer_count, 1)
                                   : std::max(shape.layers(), extent.depth));
    shape_.samples = static_cast<VkSampleCountFlagBits>(std::max(shape.samples, 1U));
  };
  for (std::uint32_t i = 0; i < shape_.colors; ++i) {
    const TextureUse &use = targets_.color.at(i);
    if (use.texture != nullptr) {
      add(use);
      shape_.formats.at(i) = format_of(use);
      shape_.color_formats.at(i) = images_.held_format(shape_.formats.at(i)).vulkan;
    }
  }
  if (targets_.depth.texture != nullptr) {
    add(targets_.depth);
    const FormatInfo &format = format_info(targets_.depth.texture->shape.format);
    shape_.has_depth = format.is_depth;
    shape_.has_stencil = format.has_stencil;
    const VkFormat held = images_.held_format(format_of(targets_.depth)).vulkan;
    shape_.depth_format = format.is_depth ? held : VK_FORMAT_UNDEFINED;
    shape_.stencil_format = format.has_stencil ? held : VK_FORMAT_UNDEFINED;
  }
  if (layers_ == 2048) {
    layers_ = 1;
  }
}

bool RenderPass::covers(const VkRect2D &area) const {
  return area.offset.x <= 0 && area.offset.y <= 0 && area.extent.width >= extent_.width &&
         area.extent.height >= extent_.height;
}

VkRect2D RenderPass::cut(const VkRect2D &area) const {
  const auto left = std::min(static_cast<std::uint32_t>(area.offset.x), extent_.width);
  const auto top = std::min(static_cast<std::uint32_t>(area.offset.y), extent_.height);
  return {.offset = area.offset,
          .extent = {.width = std::min(area.extent.width, extent_.width - left),
                     .height = std::min(area.extent.height, extent_.height - top)}};
}

void RenderPass::clear_now(const VkClearAttachment &attachment, const VkRect2D &area) {
  enter();
  const VkClearRect rectangle{.rect = cut(area), .baseArrayLayer = 0, .layerCount = layers_};
  if (rectangle.rect.extent.width > 0 && rectangle.rect.extent.height > 0) {
    stream_.mark(stream_.commands(), "a clear");
    vkCmdClearAttachments(stream_.commands(), 1, &attachment, 1, &rectangle);
  }
}

void RenderPass::clear(const ClearColor &command, const VkRect2D &area) {
  if (command.target >= shape_.colors || targets_.color.at(command.target).texture == nullptr || command.mask == 0) {
    return;
  }
  if ((command.mask & 0xF) != 0xF) {
    lucent::error("nvn", "a clear of only some color channels ({:#x}) clears all of them", command.mask);
  }
  VkClearValue value{};
  std::ranges::copy(command.value, value.color.uint32);
  if (!open_ && covers(area)) {
    clears_.at(command.target) = value;
    pending_colors_ |= 1U << command.target;
    return;
  }
  clear_now({.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = command.target, .clearValue = value}, area);
}

void RenderPass::clear(const ClearDepthStencil &command, const VkRect2D &area) {
  const bool depth = command.clear_depth != 0 && shape_.has_depth;
  const bool stencil = command.stencil_mask != 0 && shape_.has_stencil;
  if (!depth && !stencil) {
    return;
  }
  VkClearValue value{};
  value.depthStencil = {.depth = std::clamp(command.depth, 0.0F, 1.0F), .stencil = command.stencil};
  if (!open_ && covers(area)) {
    VkClearDepthStencilValue &waiting = clears_.at(kDepthClear).depthStencil;
    waiting.depth = depth ? value.depthStencil.depth : waiting.depth;
    waiting.stencil = stencil ? value.depthStencil.stencil : waiting.stencil;
    pending_depth_ = pending_depth_ || depth;
    pending_stencil_ = pending_stencil_ || stencil;
    return;
  }
  const VkImageAspectFlags aspects = (depth ? VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT} : 0) |
                                     (stencil ? VkImageAspectFlags{VK_IMAGE_ASPECT_STENCIL_BIT} : 0);
  clear_now({.aspectMask = aspects, .colorAttachment = 0, .clearValue = value}, area);
}

void RenderPass::settle() {
  if (pending_colors_ != 0 || pending_depth_ || pending_stencil_) {
    enter();
  }
}

void RenderPass::enter() {
  if (open_) {
    return;
  }
  std::array<VkRenderingAttachmentInfo, kColorTargets> colors{};
  VkRenderingAttachmentInfo depth{};
  VkRenderingAttachmentInfo stencil{};
  const auto attach = [this](const TextureUse &use, bool cleared, const VkClearValue &value) {
    VkRenderingAttachmentInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    info.loadOp = cleared ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    info.clearValue = value;
    if (use.texture != nullptr) {
      images_.use(*use.texture, ImageStore::Intent::Write);
      info.imageView = images_.view(*use.texture, use.view, ViewUse::Target).view;
    }
    return info;
  };
  for (std::uint32_t i = 0; i < shape_.colors; ++i) {
    colors.at(i) = attach(targets_.color.at(i), (pending_colors_ >> i & 1) != 0, clears_.at(i));
  }
  depth = attach(targets_.depth, pending_depth_, clears_.at(kDepthClear));
  stencil = depth;
  stencil.loadOp = pending_stencil_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;

  // Draws in one set of targets come after those in the last.
  constexpr VkPipelineStageFlags2 kStages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                                            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
  constexpr VkAccessFlags2 kWrites =
      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                 .pNext = nullptr,
                                 .srcStageMask = kStages,
                                 .srcAccessMask = kWrites,
                                 .dstStageMask = kStages,
                                 .dstAccessMask = kWrites | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                                                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .pNext = nullptr,
                                    .dependencyFlags = 0,
                                    .memoryBarrierCount = 1,
                                    .pMemoryBarriers = &barrier,
                                    .bufferMemoryBarrierCount = 0,
                                    .pBufferMemoryBarriers = nullptr,
                                    .imageMemoryBarrierCount = 0,
                                    .pImageMemoryBarriers = nullptr};
  vkCmdPipelineBarrier2(stream_.commands(), &dependency);
  const VkRenderingInfo info{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                             .pNext = nullptr,
                             .flags = 0,
                             .renderArea = {.offset = {}, .extent = extent_},
                             .layerCount = layers_,
                             .viewMask = 0,
                             .colorAttachmentCount = shape_.colors,
                             .pColorAttachments = colors.data(),
                             .pDepthAttachment = shape_.has_depth ? &depth : nullptr,
                             .pStencilAttachment = shape_.has_stencil ? &stencil : nullptr};
  stream_.mark(stream_.commands(), "the start of a pass");
  vkCmdBeginRendering(stream_.commands(), &info);
  stream_.note_work();
  pending_colors_ = 0;
  pending_depth_ = false;
  pending_stencil_ = false;
  open_ = true;
}

void RenderPass::leave() {
  if (open_) {
    vkCmdEndRendering(stream_.commands());
    open_ = false;
  }
}

} // namespace switchport::nvn

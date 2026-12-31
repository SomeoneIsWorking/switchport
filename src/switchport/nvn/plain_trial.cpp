#include "switchport/nvn/plain_trial.h"

#include "switchport/memory/host_pages.h"
#include "switchport/nvn/trial_shaders.h"

#include <chrono>
#include <cstring>
#include <format>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::uint64_t kPoolBytes = 0x100000;
constexpr std::uint64_t kSource = 0;
constexpr std::uint64_t kTarget = 0x10000;
constexpr std::uint64_t kTargetBytes = 0x100;
/// Within the range the shader may write, but left alone by it.
constexpr std::uint64_t kNeighbour = kTarget + 0x40;
constexpr std::uint64_t kCorners = 0x20000;
constexpr std::uint64_t kPixels = 0x40000;
constexpr std::uint32_t kSide = 64;
constexpr std::uint32_t kRounds = 40;
constexpr std::uint32_t kComputeSet = 1;
constexpr std::uint32_t kFragmentSet = 2;
constexpr std::uint32_t kSourceBinding = 1;
constexpr std::uint32_t kTargetBinding = 19;
constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkImageSubresourceRange kWhole{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1};

} // namespace

PlainTrial::ProgramPages::ProgramPages() : base_(memory::host::allocate(kPoolBytes)) {}

PlainTrial::ProgramPages::~ProgramPages() {
  memory::host::unreserve(base_, kPoolBytes);
}

std::uint8_t *PlainTrial::ProgramPages::data() const {
  return reinterpret_cast<std::uint8_t *>(base_); // NOLINT(performance-no-int-to-ptr): a host address
}

std::string_view PlainTrial::name_of(Work work) {
  switch (work) {
  case Work::ShareMemory:
    return "memory the program and a shader both change";
  case Work::DrawVertices:
    return "a draw with vertices of the program's";
  case Work::Blend:
    return "blending";
  default:
    return "a draw into some of the channels";
  }
}

PlainTrial::PlainTrial(const GpuDevice &device, const DescriptorLayout &layout)
    : device_(device), layout_(layout), pools_(device),
      pool_(pools_.create(
          pages_.data(), kPoolBytes, NVN_MEMORY_POOL_FLAGS_CPU_CACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED)),
      stream_(device, timeline_, {}), nothing_(device, stream_),
      sets_(make_descriptor_sets(device, layout, stream_, nothing_)), pipelines_(device, layout),
      add_(make_shader(trial_shaders::kCopy)), vertices_(make_shader(trial_shaders::kQuad)),
      shade_(make_shader(trial_shaders::kShade)) {
  make_picture();
  target_.colors = 1;
  target_.formats[0] = NVN_FORMAT_RGBA8;
  target_.color_formats[0] = kFormat;
  const struct {
    SetViewports command{.first = 0, .count = 1};
    Viewport viewport{.x = 0, .y = 0, .width = kSide, .height = kSide};
  } viewport;
  set(viewport.command);
  const struct {
    BindVertexAttributes command{.count = 2};
    std::array<VertexAttributeRecord, 2> attributes{
        {{.format = NVN_FORMAT_RG32F, .offset = offsetof(Corner, place), .stream = 0},
         {.format = NVN_FORMAT_RGBA32F, .offset = offsetof(Corner, shade), .stream = 0}}};
  } attributes;
  set(attributes.command);
  const struct {
    BindVertexStreams command{.count = 1};
    VertexStreamRecord stream{.stride = sizeof(Corner), .divisor = 0};
  } streams;
  set(streams.command);
}

PlainTrial::~PlainTrial() {
  device_.wait_idle();
  vkDestroyImageView(device_.handle(), view_, nullptr);
  vmaDestroyImage(device_.allocator(), picture_, picture_memory_);
  for (const ShaderVariant *shader : {&add_, &vertices_, &shade_}) {
    vkDestroyShaderModule(device_.handle(), shader->module, nullptr);
  }
}

std::string PlainTrial::wrong_with(Work work) {
  switch (work) {
  case Work::ShareMemory:
    return share_memory();
  case Work::DrawVertices: {
    // Twice, so that the second draw needs vertices that changed.
    write_words(kSource, {1, 1, 1, 1});
    write_corners({1, 0, 0, 1});
    begin_picture(true);
    draw();
    end_picture();
    send();
    write_corners({0, 1, 0, 1});
    begin_picture(true);
    draw();
    end_picture();
    return finish() ? compare({0, 255, 0, 255}) : "the card is lost";
  }
  case Work::Blend: {
    write_words(kSource, {1, 1, 1, 1});
    write_corners({0.2F, 0.4F, 0, 0.2F});
    set(BindColor{.state = {.blend_enable = 1, .logic_op = NVN_LOGIC_OP_COPY, .alpha_test = NVN_ALPHA_FUNC_ALWAYS}});
    BindBlend blend{};
    blend.state.color_equation = NVN_BLEND_EQUATION_ADD;
    blend.state.alpha_equation = NVN_BLEND_EQUATION_ADD;
    blend.state.source_color = NVN_BLEND_FUNC_ONE;
    blend.state.destination_color = NVN_BLEND_FUNC_ONE;
    blend.state.source_alpha = NVN_BLEND_FUNC_ONE;
    blend.state.destination_alpha = NVN_BLEND_FUNC_ONE;
    set(blend);
    begin_picture(true);
    draw();
    draw();
    end_picture();
    set(BindColor{.state = {.blend_enable = 0, .logic_op = NVN_LOGIC_OP_COPY, .alpha_test = NVN_ALPHA_FUNC_ALWAYS}});
    return finish() ? compare({102, 204, 0, 102}) : "the card is lost";
  }
  default: {
    write_words(kSource, {1, 1, 1, 1});
    write_corners({1, 1, 1, 1});
    set(BindChannelMask{.state = {.mask = 0b1010}});
    begin_picture(true);
    draw();
    end_picture();
    set(BindChannelMask{.state = {.mask = ~0U}});
    return finish() ? compare({0, 255, 0, 255}) : "the card is lost";
  }
  }
}

std::string PlainTrial::share_memory() {
  std::uint32_t sum = 0;
  write_words(kTarget, {});
  for (std::uint32_t round = 1; round <= kRounds; ++round) {
    write_words(kSource, {round, 0, 0, 1});
    write_words(kNeighbour, {round, round, round, round});
    sum += round;
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, kComputeSet, true);
    vkCmdBindPipeline(stream_.commands(), VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.compute(add_));
    vkCmdDispatch(stream_.commands(), 1, 1, 1);
    send();
  }
  if (!finish()) {
    return "the card is lost";
  }
  std::array<std::uint32_t, 4> found{};
  std::memcpy(found.data(), pages_.data() + kTarget, sizeof(found));
  if (found != std::array{sum, 0U, 0U, kRounds}) {
    return std::format("the shader's sums are {} and {}, not {} and {}", found[0], found[3], sum, kRounds);
  }
  std::memcpy(found.data(), pages_.data() + kNeighbour, sizeof(found));
  if (found != std::array{kRounds, kRounds, kRounds, kRounds}) {
    return std::format("the program's own value became {}, not {}", found[0], kRounds);
  }
  // A result the program resets must not come back.
  write_words(kTarget, {});
  bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, kComputeSet, true);
  vkCmdBindPipeline(stream_.commands(), VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.compute(add_));
  vkCmdDispatch(stream_.commands(), 1, 1, 1);
  if (!finish()) {
    return "the card is lost";
  }
  std::memcpy(found.data(), pages_.data() + kTarget, sizeof(found));
  return found[0] == kRounds ? "" : std::format("after a reset the sum is {}, not {}", found[0], kRounds);
}

std::string PlainTrial::compare(const Color &wanted) const {
  const auto at = [this](std::uint32_t x, std::uint32_t y) {
    Color color{};
    std::memcpy(color.data(), pages_.data() + kPixels + (std::uint64_t{y} * kSide + x) * sizeof(color), sizeof(color));
    return color;
  };
  const auto differs = [&](std::uint32_t x, std::uint32_t y, const Color &expected) {
    const Color found = at(x, y);
    return found == expected ? std::string()
                             : std::format("{},{} is {} {} {} {}, not {} {} {} {}",
                                           x,
                                           y,
                                           found[0],
                                           found[1],
                                           found[2],
                                           found[3],
                                           expected[0],
                                           expected[1],
                                           expected[2],
                                           expected[3]);
  };
  std::string wrong = differs(kSide / 4, kSide / 2, wanted);
  return wrong.empty() ? differs(kSide * 3 / 4, kSide / 2, {}) : wrong;
}

ShaderVariant PlainTrial::make_shader(std::span<const std::uint32_t> words) const {
  const VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                      .pNext = nullptr,
                                      .flags = 0,
                                      .codeSize = words.size_bytes(),
                                      .pCode = words.data()};
  ShaderVariant shader;
  check(vkCreateShaderModule(device_.handle(), &info, nullptr, &shader.module), "create a shader for the trial");
  return shader;
}

void PlainTrial::make_picture() {
  const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                               .pNext = nullptr,
                               .flags = 0,
                               .imageType = VK_IMAGE_TYPE_2D,
                               .format = kFormat,
                               .extent = {.width = kSide, .height = kSide, .depth = 1},
                               .mipLevels = 1,
                               .arrayLayers = 1,
                               .samples = VK_SAMPLE_COUNT_1_BIT,
                               .tiling = VK_IMAGE_TILING_OPTIMAL,
                               .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                               .queueFamilyIndexCount = 0,
                               .pQueueFamilyIndices = nullptr,
                               .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(device_.allocator(), &info, &allocation, &picture_, &picture_memory_, nullptr),
        "create an image for the trial");
  const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .image = picture_,
                                   .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                   .format = kFormat,
                                   .components = {},
                                   .subresourceRange = kWhole};
  check(vkCreateImageView(device_.handle(), &view, nullptr, &view_), "create a view for the trial");
}

template <typename Command> void PlainTrial::set(const Command &command) {
  state_.take({.op = Command::kOp, .bytes = 0}, reinterpret_cast<const std::uint8_t *>(&command));
}

void PlainTrial::write(std::uint64_t offset, std::span<const std::uint8_t> bytes) {
  std::memcpy(pages_.data() + offset, bytes.data(), bytes.size());
  pool_->note_write(offset, bytes.size());
}

void PlainTrial::write_words(std::uint64_t offset, const std::array<std::uint32_t, 4> &words) {
  write(offset, {reinterpret_cast<const std::uint8_t *>(words.data()), sizeof(words)});
}

void PlainTrial::write_corners(const std::array<float, 4> &shade) {
  std::array<Corner, 6> corners{};
  constexpr std::array<std::array<float, 2>, 6> kPlaces{{{-1, -1}, {0, -1}, {-1, 1}, {0, -1}, {0, 1}, {-1, 1}}};
  for (std::size_t i = 0; i < corners.size(); ++i) {
    corners.at(i) = {.place = kPlaces.at(i), .shade = shade};
  }
  write(kCorners, {reinterpret_cast<const std::uint8_t *>(corners.data()), sizeof(corners)});
}

BufferPlace PlainTrial::place(std::uint64_t offset, std::uint64_t size) {
  const VkDeviceAddress address = pools_.address(*pool_);
  return {.buffer = pool_->buffer(), .offset = offset, .address = address + offset, .size = size};
}

void PlainTrial::bind_set(VkPipelineBindPoint point, std::uint32_t number, bool writes) {
  constexpr std::uint64_t kSourceBytes = 16;
  const BufferPlace source = place(kSource, kSourceBytes);
  const BufferPlace target = place(kTarget, kTargetBytes);
  pools_.will_read({.pool = pool_, .offset = kSource}, kSourceBytes);
  if (writes) {
    pools_.will_write({.pool = pool_, .offset = kTarget}, kTargetBytes, PoolChanges::Writes::Somewhere);
  }
  sets_->begin(DescriptorSets::Kind::Stage, layout_.offset(kTargetBinding) + layout_.descriptor_bytes(kTargetBinding));
  sets_->buffer(kSourceBinding, source);
  sets_->buffer(kTargetBinding, target);
  const std::uint64_t set = sets_->end();
  sets_->bind_memory(stream_.commands());
  sets_->bind(stream_.commands(), point, number, set);
  stream_.note_work();
}

void PlainTrial::begin_picture(bool clears) {
  const VkCommandBuffer commands = stream_.commands();
  const VkImageMemoryBarrier2 ready{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                    .pNext = nullptr,
                                    .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                    .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                                    .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                    .dstAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
                                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                    .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                    .image = picture_,
                                    .subresourceRange = kWhole};
  VkDependencyInfo before{};
  before.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  before.imageMemoryBarrierCount = 1;
  before.pImageMemoryBarriers = &ready;
  vkCmdPipelineBarrier2(commands, &before);
  VkRenderingAttachmentInfo color{};
  color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  color.imageView = view_;
  color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
  color.loadOp = clears ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo pass{};
  pass.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  pass.renderArea = {.offset = {}, .extent = {.width = kSide, .height = kSide}};
  pass.layerCount = 1;
  pass.colorAttachmentCount = 1;
  pass.pColorAttachments = &color;
  bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, kFragmentSet, false);
  vkCmdBeginRendering(commands, &pass);
  // Each batch sets all state anew, as in the renderer.
  state_.forget();
}

void PlainTrial::draw() {
  const VkCommandBuffer commands = stream_.commands();
  const BufferPlace corners = place(kCorners, sizeof(Corner) * 6);
  pools_.will_read({.pool = pool_, .offset = kCorners}, corners.size);
  std::array<const ShaderVariant *, 5> shaders{};
  shaders.at(NVN_SHADER_STAGE_VERTEX) = &vertices_;
  shaders.at(NVN_SHADER_STAGE_FRAGMENT) = &shade_;
  vkCmdBindPipeline(commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    pipelines_.graphics(shaders,
                                        target_,
                                        NVN_DRAW_PRIMITIVE_TRIANGLES,
                                        state_.fixed(target_, NVN_DRAW_PRIMITIVE_TRIANGLES),
                                        state_.vertices()));
  state_.apply(commands, target_, NVN_DRAW_PRIMITIVE_TRIANGLES);
  vkCmdBindVertexBuffers(commands, 0, 1, &corners.buffer, &corners.offset);
  vkCmdDraw(commands, 6, 1, 0, 0);
}

void PlainTrial::end_picture() {
  const VkCommandBuffer commands = stream_.commands();
  vkCmdEndRendering(commands);
  full_barrier(commands);
  constexpr std::uint64_t kBytes = std::uint64_t{kSide} * kSide * sizeof(Color);
  const VkBufferImageCopy region{.bufferOffset = kPixels,
                                 .bufferRowLength = 0,
                                 .bufferImageHeight = 0,
                                 .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                                      .mipLevel = 0,
                                                      .baseArrayLayer = 0,
                                                      .layerCount = 1},
                                 .imageOffset = {},
                                 .imageExtent = {.width = kSide, .height = kSide, .depth = 1}};
  pools_.will_write({.pool = pool_, .offset = kPixels}, kBytes, PoolChanges::Writes::Whole);
  vkCmdCopyImageToBuffer(commands, picture_, VK_IMAGE_LAYOUT_GENERAL, pool_->buffer(), 1, &region);
}

void PlainTrial::send() {
  pools_.exchange(stream_);
  stream_.submit();
  sets_->forget();
}

bool PlainTrial::finish() {
  const std::uint64_t ticket = stream_.ticket();
  send();
  // A driver restarts a card that works on one thing for about two seconds.
  return stream_.wait(ticket, std::chrono::seconds(10)) && !stream_.lost();
}

} // namespace switchport::nvn

#include "switchport/nvn/renderer.h"

#include <lucent/log.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>

namespace switchport::nvn {

namespace {

/// Draws after which work is sent on, so the graphics card starts before the frame is complete.
constexpr std::uint32_t kDrawsPerBatch = 1000;

/// A graphics card that takes longer than this has stopped.
constexpr std::chrono::seconds kLongestDrain{10};

/// The translator's support buffer; every entry takes 16 bytes.
struct SupportBuffer {
  std::array<std::uint32_t, 4> alpha_test{};
  std::array<std::array<std::uint32_t, 4>, 8> is_bgra{};
  std::array<float, 4> viewport_inverse{};
  std::array<float, 4> viewport_size{};
  std::array<std::uint32_t, 4> scale_count{};
  std::array<std::array<float, 4>, 73> render_scale{};
  std::array<std::int32_t, 4> feedback_offset{};
  std::array<std::int32_t, 4> feedback_vertices{};
};

constexpr std::array kGraphicsStages = {VK_SHADER_STAGE_VERTEX_BIT,
                                        VK_SHADER_STAGE_FRAGMENT_BIT,
                                        VK_SHADER_STAGE_GEOMETRY_BIT,
                                        VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                        VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT};

/// From one draw's arguments to the next. The console takes 0 for arguments without a gap, which Vulkan forbids.
std::uint32_t distance(std::uint32_t stride, std::size_t packed) {
  return stride == 0 ? static_cast<std::uint32_t>(packed) : stride;
}

TextureSize size_of(const TextureShape &shape) {
  return {.width = shape.width, .height = shape.height, .depth = shape.depth};
}

constexpr std::string_view name_of(Op transfer) {
  switch (transfer) {
  case Op::CopyBuffer:
    return "a buffer copy";
  case Op::CopyBufferTexture:
    return "a copy between a buffer and a texture";
  case Op::CopyTexture:
    return "a texture copy";
  case Op::ClearBuffer:
    return "a buffer clear";
  case Op::ClearTexture:
    return "a texture clear";
  case Op::UpdateBuffer:
    return "a buffer update";
  default:
    return "a reported value";
  }
}

} // namespace

Renderer::Renderer(const GpuDevice &device, Timeline &timeline)
    : device_(device), layout_(device), pools_(device), image_addresses_(device),
      stream_(device,
              timeline,
              {.address =
                   [this](VkDeviceAddress address) {
                     if (const auto place = pools_.find(address)) {
                       return std::format("{:#x} into a memory pool of {:#x} bytes", place->offset, place->pool->size);
                     }
                     return image_addresses_.name(address).value_or("in no memory pool or image");
                   },
               .written =
                   [this] {
                     return image_addresses_.describe_written();
                   }}),
      sample_(stream_, images_), pass_(stream_, images_, sample_), images_(device,
                                                                           stream_,
                                                                           pools_,
                                                                           image_addresses_,
                                                                           [this] {
                                                                             pass_.leave();
                                                                           }),
      shaders_(device, layout_), bindings_(device, layout_, stream_, pools_, images_, shaders_, trace_, sample_),
      transfers_(stream_, pools_, images_), probe_(stream_, images_), state_(device.shader_use()) {
  if (uses_pipelines(device.shader_use())) {
    pipelines_.emplace(device, layout_);
  }
}

void Renderer::remember(const history::Files &shaders, const history::Files &pipelines, bool foresees) {
  ShaderStore::Prepared prepared;
  if (pipelines_) {
    pipelines_->remember(pipelines);
    prepared = {.ready =
                    [this](const ShaderVariant &shader) {
                      pipelines_->ready(shader);
                    },
                .together =
                    [this](const std::array<std::uint64_t, kStages> &together) {
                      pipelines_->together(together);
                    }};
  }
  shaders_.remember(shaders, foresees, std::move(prepared));
}

Renderer::~Renderer() {
  // Its threads tell the pipelines, which go first.
  shaders_.stop_preparing();
  device_.wait_idle();
}

void Renderer::fill_pools() {
  // A pool of the graphics card's own memory starts with what the program had in it.
  for (Pool *pool : pools_.take_unfilled()) {
    const Transient source = stream_.transient().take(pool->size, 16);
    std::memcpy(source.data, pool->memory, pool->size);
    const VkBufferCopy region{.srcOffset = source.offset, .dstOffset = 0, .size = pool->size};
    const VkCommandBuffer commands = stream_.early_commands();
    stream_.mark(commands, "a memory pool's first content");
    vkCmdCopyBuffer(commands, source.buffer, pool->device.handle(), 1, &region);
  }
}

void Renderer::execute(const Recording &recording, const std::function<void()> &fence) {
  fence_ = &fence;
  state_.set_origin(origin_, depth_mode_);
  recording.for_each([this, &recording, &fence](const CommandHeader &header, const std::uint8_t *data) {
    if (header.op == Op::Call) {
      execute(*recording.calls.at(payload<Call>(data).index), fence);
    } else {
      run(header, data);
    }
  });
}

void Renderer::flush(const PresentSync &present) {
  pass_.settle();
  pass_.leave();
  images_.finish_batch();
  fill_pools();
  pools_.exchange(stream_);
  stream_.submit(present);
  state_.forget();
  bindings_.forget();
  shaders_known_ = false;
  barrier_waiting_ = false;
  dispatched_ = false;
  bound_descriptors_ = 0;
  support_buffer_ = {};
  since_flush_ = 0;
}

void Renderer::drain() {
  const std::uint64_t ticket = stream_.ticket();
  flush();
  stream_.wait(ticket, kLongestDrain);
}

void Renderer::next_frame() {
  scene_enlarged_ = false;
  images_.next_frame();
  pools_.next_picture();
  trace_.next_frame();
  sample_.next_frame();
  coarse_depth_.next_frame();
}

void Renderer::open_commands() {
  pass_.settle();
  pass_.leave();
  full_barrier(stream_.commands());
  stream_.note_work();
  barrier_waiting_ = false;
  dispatched_ = false;
}

template <typename Command> void Renderer::transfer(const std::uint8_t *data) {
  if (Command::kOp == Op::UpdateBuffer && pass_.open()) {
    ++counts_.passes_cut_by_updates;
  }
  open_commands();
  stream_.mark(stream_.commands(), name_of(Command::kOp));
  transfers_.run(payload<Command>(data));
  sample_.after_work();
  barrier_waiting_ = true;
}

void Renderer::run(const CommandHeader &header, const std::uint8_t *data) {
  if (state_.take(header, data)) {
    return;
  }
  switch (header.op) {
  case Op::SetRenderTargets:
    pass_.set_targets(payload<SetRenderTargets>(data));
    trace_targets(payload<SetRenderTargets>(data));
    state_.targets_changed();
    break;
  case Op::ClearColor:
    trace_.line("clear color {}", payload<ClearColor>(data).target);
    pass_.clear(payload<ClearColor>(data), state_.scissor(0));
    break;
  case Op::ClearDepthStencil:
    trace_.line("clear depth {}", payload<ClearDepthStencil>(data).depth);
    pass_.clear(payload<ClearDepthStencil>(data), state_.scissor(0));
    if (payload<ClearDepthStencil>(data).clear_depth != 0) {
      coarse_depth_.cleared(pass_.depth());
    }
    break;
  case Op::BindProgram:
    bind(payload<BindProgram>(data));
    break;
  case Op::BindBuffers:
    bindings_.take(payload<BindBuffers>(data));
    break;
  case Op::BindHandles:
    bindings_.take(payload<BindHandles>(data));
    break;
  case Op::SetDescriptorPool:
    bindings_.take(payload<SetDescriptorPool>(data));
    break;
  case Op::Draw:
    draw(payload<Draw>(data));
    break;
  case Op::DrawIndirect:
    draw(payload<DrawIndirect>(data));
    break;
  case Op::DrawTexture:
    draw_texture(payload<DrawTexture>(data));
    break;
  case Op::Dispatch:
    dispatch(payload<Dispatch>(data));
    break;
  case Op::Barrier:
    barrier_waiting_ = true;
    break;
  case Op::CopyBuffer:
    trace_.line("copy buffer, {} bytes", payload<CopyBuffer>(data).size);
    transfer<CopyBuffer>(data);
    break;
  case Op::CopyBufferTexture:
    trace_.line("copy {} texture {:#x}, {}x{}",
                payload<CopyBufferTexture>(data).to_texture ? "to" : "from",
                payload<CopyBufferTexture>(data).texture.texture->storage,
                payload<CopyBufferTexture>(data).region.width,
                payload<CopyBufferTexture>(data).region.height);
    transfer<CopyBufferTexture>(data);
    break;
  case Op::CopyTexture:
    trace_.line("copy texture {:#x} to {:#x}",
                payload<CopyTexture>(data).source.texture->storage,
                payload<CopyTexture>(data).destination.texture->storage);
    transfer<CopyTexture>(data);
    break;
  case Op::ClearBuffer:
    transfer<ClearBuffer>(data);
    break;
  case Op::ClearTexture:
    transfer<ClearTexture>(data);
    break;
  case Op::UpdateBuffer:
    trace_.line("update buffer {:#x}+{:#x}, {} words",
                payload<UpdateBuffer>(data).buffer,
                payload<UpdateBuffer>(data).offset,
                payload<UpdateBuffer>(data).count);
    transfer<UpdateBuffer>(data);
    break;
  case Op::ReportValue:
    transfer<ReportValue>(data);
    break;
  case Op::ReportCounter:
    report(payload<ReportCounter>(data));
    break;
  case Op::FenceSync:
    (*fence_)();
    break;
  default:
    break;
  }
}

void Renderer::trace_targets(const SetRenderTargets &targets) {
  if (!trace_.on()) {
    return;
  }
  const auto show = [this](std::string_view kind, const TextureUse &use) {
    if (use.texture != nullptr) {
      trace_.line("target {} {:#x} {}x{} format {:#x}",
                  kind,
                  use.texture->storage,
                  use.texture->shape.width,
                  use.texture->shape.height,
                  static_cast<std::uint32_t>(use.texture->shape.format));
    }
  };
  for (std::uint32_t i = 0; i < targets.color_count; ++i) {
    show("color", targets.color.at(i));
  }
  show("depth", targets.depth);
}

void Renderer::trace_program(std::size_t first, std::size_t count) {
  if (!trace_.on()) {
    return;
  }
  for (std::size_t stage = first; stage < first + count; ++stage) {
    if (program_.at(stage) != nullptr) {
      trace_.line("  stage {} {:016x}", stage, program_.at(stage)->hash);
    }
  }
  trace_.line("  {}", state_.describe());
  for (std::size_t i = 0; i < bindings_.vertex_buffers().size(); ++i) {
    const NVNbufferRange &range = bindings_.vertex_buffers().at(i);
    if (range.size != 0) {
      trace_.line("  vertices {} at {:#x}+{:#x}: {}", i, range.address, range.size, words(pools_, range, 56));
    }
  }
}

void Renderer::probe_program(std::size_t first, std::size_t count) {
  for (std::size_t stage = first; stage < first + count; ++stage) {
    if (program_.at(stage) != nullptr && probe_.wanted_before(program_.at(stage)->hash)) {
      open_commands();
      probe_.record();
    }
  }
}

void Renderer::bind(const BindProgram &command) {
  for (std::size_t stage = 0; stage < kStages; ++stage) {
    if ((command.stages >> stage & 1) != 0) {
      program_.at(stage) = command.program == nullptr ? nullptr : command.program->stages.at(stage);
    }
  }
  for (std::size_t stage = 0; stage < kGraphicsStages.size(); ++stage) {
    const ShaderCode *code = program_.at(stage);
    unwritten_.at(stage) = code == nullptr
                               ? VaryingMask{}
                               : unwritten_outputs(*code, stage_after(program_, static_cast<NVNshaderStage>(stage)));
  }
}

void Renderer::update_support(bool compute) {
  const Viewport &viewport = state_.viewport();
  const std::array<float, 4> size = {viewport.width, viewport.height, compute ? 1.0F : 0.0F, 0};
  if (support_buffer_.size == 0 || size != support_viewport_) {
    const Transient memory = stream_.transient().take(sizeof(SupportBuffer), 256);
    SupportBuffer values;
    values.viewport_inverse = {
        viewport.width != 0 ? 2 / viewport.width : 0, viewport.height != 0 ? 2 / viewport.height : 0, 1, 1};
    values.viewport_size = {viewport.width, viewport.height, 1, 1};
    for (auto &scale : values.render_scale) {
      scale[0] = 1;
    }
    std::memcpy(memory.data, &values, sizeof(values));
    support_buffer_ = {
        .buffer = memory.buffer, .offset = memory.offset, .address = memory.address, .size = sizeof(SupportBuffer)};
    support_viewport_ = size;
    support_set_ = bindings_.write_support_set(support_buffer_);
    bound_descriptors_ = 0;
  } else if (bindings_.sets().memory() != bound_descriptors_) {
    support_set_ = bindings_.write_support_set(support_buffer_);
  }
}

void Renderer::bind_sets(VkPipelineBindPoint point,
                         std::span<const std::uint32_t> numbers,
                         std::span<const std::uint64_t> sets) {
  for (std::size_t i = 0; i < numbers.size(); ++i) {
    bindings_.sets().bind(stream_.commands(), point, numbers[i], sets[i]);
  }
}

bool Renderer::bind_shaders(const std::array<Bindings::Set, kStages> &sets, std::uint32_t primitive) {
  bool changed = !shaders_known_;
  std::array<const ShaderVariant *, kGraphicsStages.size()> shaders{};
  for (std::size_t stage = 0; stage < kGraphicsStages.size(); ++stage) {
    shaders.at(stage) = sets.at(stage).variant;
    changed = changed || shaders.at(stage) != bound_shaders_.at(stage);
  }
  if (pipelines_) {
    VkPipeline pipeline =
        pipelines_->graphics(shaders, pass_.shape(), primitive, state_.fixed(pass_.shape(), primitive));
    if (pipeline == VK_NULL_HANDLE) {
      return false;
    }
    if (pipeline != bound_pipeline_ || !shaders_known_) {
      bound_pipeline_ = pipeline;
      vkCmdBindPipeline(stream_.commands(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    }
  } else if (changed) {
    std::array<VkShaderEXT, kGraphicsStages.size()> handles{};
    std::ranges::transform(shaders, handles.begin(), [](const ShaderVariant *shader) {
      return shader == nullptr ? VK_NULL_HANDLE : shader->handle;
    });
    vkCmdBindShadersEXT(
        stream_.commands(), static_cast<std::uint32_t>(kGraphicsStages.size()), kGraphicsStages.data(), handles.data());
  }
  shaders_known_ = true;
  if (changed) {
    bound_shaders_ = shaders;
    for (std::size_t stage = 0; stage < kGraphicsStages.size(); ++stage) {
      if (shaders.at(stage) != nullptr) {
        stream_.note_shader(program_.at(stage)->hash);
      }
    }
  }
  return true;
}

void Renderer::follow_depth(std::uint64_t mesh, const ShaderVariant *fragment) {
  state_.set_tolerance(std::nullopt);
  const TextureUse &depth = pass_.depth();
  if (!CoarseDepth::applies(depth)) {
    return;
  }
  if (const auto order = state_.lays_down_depth()) {
    if (fragment == nullptr || !fragment->changes_coverage) {
      coarse_depth_.laid_down(depth, mesh, *order);
    }
  } else if (state_.wants_equal_depth()) {
    state_.set_tolerance(coarse_depth_.find(depth, mesh));
  }
}

bool Renderer::prepare_draw(std::uint32_t primitive, std::uint64_t mesh) {
  if (!state_.renders() || program_[NVN_SHADER_STAGE_VERTEX] == nullptr) {
    return false;
  }
  if (barrier_waiting_ || dispatched_) {
    open_commands();
  }
  const TargetShape &targets = pass_.shape();
  ShaderState state = state_.shader_state(targets, primitive);
  std::array<Bindings::Set, kStages> sets{};
  // Descriptor memory may move on while sets are written; then the first ones are written once more.
  for (int attempt = 0; attempt < 2; ++attempt) {
    const std::uint64_t before = bindings_.sets().memory();
    for (std::size_t stage = 0; stage < kGraphicsStages.size(); ++stage) {
      ShaderCode *code = program_.at(stage);
      if (code != nullptr) {
        state.unwritten = unwritten_.at(stage);
        sets.at(stage) = bindings_.prepare(static_cast<NVNshaderStage>(stage), *code, state);
        if (sets.at(stage).variant == nullptr) {
          ++counts_.skipped_draws;
          return false;
        }
      }
    }
    update_support(false);
    if (before == bindings_.sets().memory()) {
      break;
    }
  }
  pass_.enter();
  const VkCommandBuffer commands = stream_.commands();
  std::array<std::uint32_t, DescriptorLayout::kSets> numbers{};
  std::array<std::uint64_t, DescriptorLayout::kSets> chosen{};
  std::size_t count = 0;
  const bool rebind = bound_descriptors_ != bindings_.sets().memory();
  if (rebind) {
    bound_descriptors_ = bindings_.sets().memory();
    bindings_.sets().bind_memory(commands);
    numbers.at(count) = 0;
    chosen.at(count++) = support_set_;
  }
  for (std::size_t stage = 0; stage < kGraphicsStages.size(); ++stage) {
    if (sets.at(stage).variant != nullptr && (rebind || sets.at(stage).changed || !shaders_known_)) {
      numbers.at(count) = static_cast<std::uint32_t>(stage + 1);
      chosen.at(count++) = sets.at(stage).set;
    }
  }
  bind_sets(VK_PIPELINE_BIND_POINT_GRAPHICS, std::span(numbers).first(count), std::span(chosen).first(count));
  if (!bind_shaders(sets, primitive)) {
    ++counts_.skipped_draws;
    return false;
  }
  follow_depth(mesh, sets.at(NVN_SHADER_STAGE_FRAGMENT).variant);
  state_.apply(commands, targets, primitive);
  bind_vertex_buffers();
  const ShaderCode *fragment = program_[NVN_SHADER_STAGE_FRAGMENT];
  stream_.mark(commands, "a draw", {program_[NVN_SHADER_STAGE_VERTEX]->hash, fragment == nullptr ? 0 : fragment->hash});
  sample_.uses(program_[NVN_SHADER_STAGE_VERTEX]->hash);
  if (fragment != nullptr) {
    sample_.uses(fragment->hash);
  }
  ++counts_.draws;
  ++since_flush_;
  return true;
}

void Renderer::bind_vertex_buffers() {
  if (!bindings_.take_vertex_buffers_changed()) {
    return;
  }
  std::array<VkBuffer, kVertexStreams> buffers{};
  std::array<VkDeviceSize, kVertexStreams> offsets{};
  std::array<VkDeviceSize, kVertexStreams> sizes{};
  for (std::size_t i = 0; i < kVertexStreams; ++i) {
    const NVNbufferRange &range = bindings_.vertex_buffers().at(i);
    const auto place = range.address == 0 ? std::nullopt : pools_.find(range.address);
    if (place && range.size > 0) {
      pools_.will_read(*place, range.size);
      buffers.at(i) = place->pool->buffer();
      offsets.at(i) = place->offset;
      sizes.at(i) = std::min(range.size, place->left());
    } else {
      sizes.at(i) = VK_WHOLE_SIZE;
    }
  }
  vkCmdBindVertexBuffers2(stream_.commands(), 0, kVertexStreams, buffers.data(), offsets.data(), sizes.data(), nullptr);
}

bool Renderer::bind_indices(std::uint64_t address, std::uint32_t type, std::optional<std::uint32_t> count) {
  const auto place = pools_.find(address);
  if (!place) {
    lucent::error("nvn", "an index buffer at {:#x} is outside of all memory pools", address);
    return false;
  }
  pools_.will_read(*place, count ? std::uint64_t{*count} << std::min(type, 2U) : place->left());
  const VkIndexType types[] = {VK_INDEX_TYPE_UINT8_EXT, VK_INDEX_TYPE_UINT16, VK_INDEX_TYPE_UINT32};
  vkCmdBindIndexBuffer(stream_.commands(), place->pool->buffer(), place->offset, types[std::min(type, 2U)]);
  return true;
}

bool Renderer::draw_quads(const Draw &command) {
  const std::uint32_t quads = command.count / 4;
  const bool indexed = command.index_type != Draw::kNoIndices;
  const std::size_t index_bytes = indexed ? std::size_t{1} << command.index_type : 0;
  const std::uint8_t *source = indexed ? pools_.host(command.indices, command.count * index_bytes) : nullptr;
  if (quads == 0 || (indexed && source == nullptr)) {
    return false;
  }
  const Transient memory = stream_.transient().take(quads * 6 * sizeof(std::uint32_t), 4);
  auto *target = reinterpret_cast<std::uint32_t *>(memory.data);
  const auto index = [&](std::uint32_t i) {
    std::uint32_t value = i;
    if (indexed) {
      value = 0;
      std::memcpy(&value, source + i * index_bytes, index_bytes);
    }
    return value;
  };
  for (std::uint32_t quad = 0; quad < quads; ++quad) {
    for (const std::uint32_t corner : {0U, 1U, 3U, 1U, 2U, 3U}) {
      *target++ = index(4 * quad + corner);
    }
  }
  vkCmdBindIndexBuffer(stream_.commands(), memory.buffer, memory.offset, VK_INDEX_TYPE_UINT32);
  vkCmdDrawIndexed(stream_.commands(),
                   quads * 6,
                   command.instances,
                   0,
                   indexed ? command.base_vertex : static_cast<std::int32_t>(command.first),
                   command.base_instance);
  return true;
}

void Renderer::dispatch_own(const ShaderVariant &shader,
                            const std::function<void(DescriptorSets &sets)> &describe,
                            const std::array<std::uint32_t, 3> &groups) {
  open_commands();
  const std::uint64_t set = bindings_.write_set(describe);
  const VkCommandBuffer commands = stream_.commands();
  if (bound_descriptors_ != bindings_.sets().memory()) {
    bindings_.sets().bind_memory(commands);
    // The next draw binds its sets again.
    bound_descriptors_ = 0;
  }
  bind_sets(VK_PIPELINE_BIND_POINT_COMPUTE, std::array{1U}, std::array{set});
  if (pipelines_) {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_->compute(shader));
  } else {
    constexpr VkShaderStageFlagBits kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    vkCmdBindShadersEXT(commands, 1, &kCompute, &shader.handle);
  }
  stream_.mark(commands, "the upscaler");
  vkCmdDispatch(commands, groups[0], groups[1], groups[2]);
  open_commands();
}

bool Renderer::enlarge_scene(const Draw &command) {
  if (command.count != 3 || scene_enlarged_ || !upscaling_.on() || !pass_.color()) {
    return false;
  }
  const std::array<std::uint64_t, 32> &handles = bindings_.textures(NVN_SHADER_STAGE_FRAGMENT);
  std::array<TextureSize, 32> sizes{};
  std::ranges::transform(handles, sizes.begin(), [this](std::uint64_t handle) {
    const TextureDescriptor *texture = bindings_.texture(handle);
    return texture == nullptr ? TextureSize{} : size_of(texture->texture->shape);
  });
  const TextureSize target = size_of(pass_.color()->shape);
  const auto slot = upscaling_.scene(target, sizes);
  if (!slot) {
    return false;
  }
  const TextureDescriptor &scene = *bindings_.texture(handles.at(*slot));
  images_.use(*scene.texture, ImageStore::Intent::Read);
  const ResolvedView view = images_.view(*scene.texture, scene.view, ViewUse::Sampled);
  Upscaler &upscaler = upscaler_ ? *upscaler_ : upscaler_.emplace(device_, stream_, shaders_);
  open_commands();
  const PreparedTexture *enlarged = upscaler.enlarge(
      view.view,
      {.width = view.extent.width, .height = view.extent.height},
      {.width = target.width, .height = target.height},
      bindings_.sets(),
      [this](const ShaderVariant &shader, const auto &describe, const std::array<std::uint32_t, 3> &groups) {
        dispatch_own(shader, describe, groups);
      });
  if (enlarged == nullptr) {
    return false;
  }
  trace_.line("  the scene is enlarged from {}x{}", view.extent.width, view.extent.height);
  bindings_.stand_in(handles.at(*slot), enlarged);
  scene_enlarged_ = true;
  return true;
}

void Renderer::draw(const Draw &command) {
  trace_.line("draw {}: {} from {}, {} instances", command.primitive, command.count, command.first, command.instances);
  if (trace_.on() && command.index_type != Draw::kNoIndices) {
    const NVNbufferRange indices{.address = command.indices,
                                 .size = std::uint64_t{command.count} << command.index_type};
    trace_.line("  indices {} at {:#x}, base {}: {}",
                command.index_type,
                command.indices,
                command.base_vertex,
                words(pools_, indices, 6));
  }
  trace_program(0, kGraphicsStages.size());
  probe_program(0, kGraphicsStages.size());
  const bool enlarged = enlarge_scene(command);
  if (command.count == 0 || command.instances == 0 ||
      !prepare_draw(command.primitive, mesh_of(command, bindings_.vertex_buffers()[0].address))) {
    trace_.line("  skipped");
    return;
  }
  if (command.primitive == NVN_DRAW_PRIMITIVE_QUADS) {
    draw_quads(command);
  } else if (command.index_type == Draw::kNoIndices) {
    vkCmdDraw(stream_.commands(), command.count, command.instances, command.first, command.base_instance);
  } else if (bind_indices(command.indices, command.index_type, command.count)) {
    vkCmdDrawIndexed(
        stream_.commands(), command.count, command.instances, 0, command.base_vertex, command.base_instance);
  }
  if (enlarged) {
    bindings_.stand_in(0, nullptr);
  }
  if (since_flush_ >= kDrawsPerBatch) {
    flush();
  }
}

void Renderer::draw(const DrawIndirect &command) {
  const auto arguments = pools_.find(command.arguments);
  const auto count = command.draw_count == 0 ? std::nullopt : pools_.find(command.draw_count);
  trace_.line("draw {} indirect", command.primitive);
  trace_program(0, kGraphicsStages.size());
  if (!arguments || (command.draw_count != 0 && !count) ||
      !prepare_draw(command.primitive, mesh_of(command, bindings_.vertex_buffers()[0].address))) {
    return;
  }
  const VkCommandBuffer commands = stream_.commands();
  const VkBuffer buffer = arguments->pool->buffer();
  const bool indexed = command.index_type != Draw::kNoIndices;
  const std::uint32_t stride =
      distance(command.stride, indexed ? sizeof(VkDrawIndexedIndirectCommand) : sizeof(VkDrawIndirectCommand));
  pools_.will_read(*arguments, std::uint64_t{stride} * (count ? command.max_draws : 1));
  if (count) {
    pools_.will_read(*count, sizeof(std::uint32_t));
  }
  if (!indexed) {
    if (count) {
      vkCmdDrawIndirectCount(
          commands, buffer, arguments->offset, count->pool->buffer(), count->offset, command.max_draws, stride);
    } else {
      vkCmdDrawIndirect(commands, buffer, arguments->offset, 1, 0);
    }
  } else if (bind_indices(command.indices, command.index_type, std::nullopt)) {
    if (count) {
      vkCmdDrawIndexedIndirectCount(
          commands, buffer, arguments->offset, count->pool->buffer(), count->offset, command.max_draws, stride);
    } else {
      vkCmdDrawIndexedIndirect(commands, buffer, arguments->offset, 1, 0);
    }
  }
}

void Renderer::draw_texture(const DrawTexture &command) {
  lucent::error("nvn", "DrawTexture with handle {:#x} is not implemented", command.handle);
}

void Renderer::dispatch(const Dispatch &command) {
  ShaderCode *code = program_[NVN_SHADER_STAGE_COMPUTE];
  const auto arguments = command.arguments == 0 ? std::nullopt : pools_.find(command.arguments);
  if (code == nullptr || (command.arguments != 0 && !arguments)) {
    return;
  }
  trace_.line("dispatch {}x{}x{}", command.groups[0], command.groups[1], command.groups[2]);
  trace_program(NVN_SHADER_STAGE_COMPUTE, 1);
  probe_program(NVN_SHADER_STAGE_COMPUTE, 1);
  // Results of one dispatch are in place for the next: the console's games rely on it without asking.
  open_commands();
  const Bindings::Set set = [&] {
    Bindings::Set result;
    for (int attempt = 0; attempt < 2; ++attempt) {
      const std::uint64_t before = bindings_.sets().memory();
      result = bindings_.prepare(NVN_SHADER_STAGE_COMPUTE, *code, {}, command.groups);
      if (result.variant == nullptr) {
        return result;
      }
      update_support(true);
      if (before == bindings_.sets().memory()) {
        break;
      }
    }
    return result;
  }();
  if (set.variant == nullptr) {
    ++counts_.skipped_draws;
    return;
  }
  const VkCommandBuffer commands = stream_.commands();
  if (bound_descriptors_ != bindings_.sets().memory()) {
    bindings_.sets().bind_memory(commands);
    // The next draw binds its sets again.
    bound_descriptors_ = 0;
  }
  constexpr std::array<std::uint32_t, 2> kNumbers = {0, 1};
  const std::array<std::uint64_t, 2> chosen = {support_set_, set.set};
  bind_sets(VK_PIPELINE_BIND_POINT_COMPUTE, kNumbers, chosen);
  stream_.note_shader(code->hash);
  if (pipelines_) {
    VkPipeline pipeline = pipelines_->compute(*set.variant);
    if (pipeline == VK_NULL_HANDLE) {
      ++counts_.skipped_draws;
      return;
    }
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
  } else {
    constexpr VkShaderStageFlagBits kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    vkCmdBindShadersEXT(commands, 1, &kCompute, &set.variant->handle);
  }
  stream_.mark(commands, "a dispatch", {code->hash});
  if (arguments) {
    pools_.will_read(*arguments, sizeof(VkDispatchIndirectCommand));
    vkCmdDispatchIndirect(commands, arguments->pool->buffer(), arguments->offset);
  } else {
    vkCmdDispatch(commands, command.groups[0], command.groups[1], command.groups[2]);
  }
  dispatched_ = true;
  sample_.uses(code->hash);
  sample_.after_work();
  ++counts_.dispatches;
}

void Renderer::report(const ReportCounter &command) {
  std::uint8_t *target = pools_.host(command.address, sizeof(NVNcounterData));
  const auto place = pools_.find(command.address);
  if (target == nullptr || !place) {
    return;
  }
  stream_.note_work();
  stream_.on_finished([target, place = *place] {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const NVNcounterData data{
        .counter = 0,
        .timestamp = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count())};
    std::memcpy(target, &data, sizeof(data));
    place.pool->note_write(place.offset, sizeof(data));
  });
}

} // namespace switchport::nvn

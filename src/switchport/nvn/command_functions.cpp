#include "switchport/nvn/recorder.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <atomic>

namespace switchport::nvn {

namespace {

bool truth(std::uint32_t value) {
  return (value & 0xFF) != 0;
}

template <typename Signature> struct RecorderCall;
template <typename Owner, typename Return, typename... Arguments>
struct RecorderCall<Return (Owner::*)(CommandRecorder &, Arguments...) const> {
  template <typename Function> static kernel::HostFunction wrap(Function function) {
    return [function = std::move(function)](cpu::Core &core) {
      ArgumentReader reader(core);
      std::tuple<NVNcommandBuffer *, Arguments...> arguments{reader.next<NVNcommandBuffer *>(),
                                                             reader.next<Arguments>()...};
      CommandRecorder &recorder = *record<CommandBufferRecord>(std::get<0>(arguments))->recorder;
      const auto run = [&](NVNcommandBuffer *, Arguments... rest) -> Return {
        return function(recorder, rest...);
      };
      if constexpr (std::is_void_v<Return>) {
        std::apply(run, arguments);
        recorder.settle(core);
      } else {
        return_value(core, std::apply(run, arguments));
      }
    };
  }
};

/// Adds the nvnCommandBuffer* functions; each takes the recorder in place of the guest's object.
class CommandFunctions {
public:
  explicit CommandFunctions(Functions &functions) : functions_(functions) {}

  template <typename Function> void add(std::string_view name, Function function) {
    functions_.add_raw(full(name), RecorderCall<decltype(&Function::operator())>::wrap(std::move(function)));
  }
  /// A function without an effect on the picture here.
  void ignore(std::string_view name) {
    functions_.add_raw(full(name), [](cpu::Core &) {});
  }
  /// A function no known title needs; using it is reported once.
  void missing(std::string_view name) {
    functions_.add_raw(full(name), [name = full(name), told = std::make_shared<std::atomic_flag>()](cpu::Core &) {
      if (!told->test_and_set()) {
        lucent::error("nvn", "{} is not implemented", name);
      }
    });
  }
  [[nodiscard]] Functions &all() {
    return functions_;
  }

private:
  static std::string full(std::string_view name) {
    return "nvnCommandBuffer" + std::string(name);
  }
  Functions &functions_;
};

TextureUse use(const NVNtexture *texture, const NVNtextureView *view) {
  TextureUse result;
  if (texture != nullptr) {
    result.texture = record<TextureRecord>(texture)->texture;
  }
  if (view != nullptr) {
    result.view = *record<TextureViewRecord>(view);
  }
  return result;
}

template <typename Value> std::array<std::uint32_t, 4> color_bits(const Value *color) {
  std::array<std::uint32_t, 4> bits{};
  static_assert(sizeof(bits) == 4 * sizeof(*color));
  std::memcpy(bits.data(), color, sizeof(bits));
  return bits;
}

void add_lifetime(CommandFunctions &f, RecordingStore &store) {
  f.all().add("nvnCommandBufferInitialize", [&store](NVNcommandBuffer *guest, NVNdevice *device) -> NVNboolean {
    std::memset(static_cast<void *>(guest), 0, sizeof(CommandBufferRecord));
    auto *buffer = record<CommandBufferRecord>(guest);
    buffer->recorder = new CommandRecorder(guest, store);
    buffer->device = device;
    return 1;
  });
  f.all().add("nvnCommandBufferFinalize", [](NVNcommandBuffer *guest) {
    auto *buffer = record<CommandBufferRecord>(guest);
    delete std::exchange(buffer->recorder, nullptr);
  });
  f.add("SetMemoryCallback", [](CommandRecorder &r, std::uint64_t callback) {
    r.memory_callback = callback;
  });
  f.add("SetMemoryCallbackData", [](CommandRecorder &r, std::uint64_t data) {
    r.memory_callback_data = data;
  });
  f.add("GetMemoryCallback", [](CommandRecorder &r) {
    return r.memory_callback;
  });
  f.add("GetMemoryCallbackData", [](CommandRecorder &r) {
    return r.memory_callback_data;
  });
  f.add("AddCommandMemory", [](CommandRecorder &r, const NVNmemoryPool *pool, std::int64_t offset, std::uint64_t size) {
    r.add_command_memory(command_memory_place(pool, offset), size);
  });
  f.add("AddControlMemory", [](CommandRecorder &r, void *, std::uint64_t size) {
    r.add_control_memory(size);
  });
  f.add("GetCommandMemorySize", [](CommandRecorder &r) {
    return r.command_memory().size;
  });
  f.add("GetCommandMemoryUsed", [](CommandRecorder &r) {
    return std::min(r.command_memory().used, r.command_memory().size);
  });
  f.add("GetCommandMemoryFree", [](CommandRecorder &r) {
    return r.command_memory().left();
  });
  f.add("GetControlMemorySize", [](CommandRecorder &r) {
    return r.control_memory().size;
  });
  f.add("GetControlMemoryUsed", [](CommandRecorder &r) {
    return std::min(r.control_memory().used, r.control_memory().size);
  });
  f.add("GetControlMemoryFree", [](CommandRecorder &r) {
    return r.control_memory().left();
  });
  f.add("BeginRecording", [](CommandRecorder &r) {
    r.begin();
  });
  f.add("EndRecording", [](CommandRecorder &r) {
    return r.end();
  });
  f.add("IsRecording", [](CommandRecorder &r) -> NVNboolean {
    return r.recording() ? 1 : 0;
  });
  const auto call = [](CommandRecorder &r, int count, const NVNcommandHandle *handles) {
    for (int i = 0; i < count; ++i) {
      r.call(handles[i]);
    }
  };
  f.add("CallCommands", call);
  f.add("CopyCommands", call);
  f.add("FenceSync", [](CommandRecorder &r, NVNsync *sync, int, int) {
    r.fence(record<SyncRecord>(sync));
  });
  f.ignore("WaitSync");
}

void add_state(CommandFunctions &f) {
  f.add("BindBlendState", [](CommandRecorder &r, const NVNblendState *state) {
    r.add(BindBlend{*record<BlendStateRecord>(state)});
  });
  f.add("BindColorState", [](CommandRecorder &r, const NVNcolorState *state) {
    r.add(BindColor{*record<ColorStateRecord>(state)});
  });
  f.add("BindChannelMaskState", [](CommandRecorder &r, const NVNchannelMaskState *state) {
    r.add(BindChannelMask{*record<ChannelMaskRecord>(state)});
  });
  f.add("BindMultisampleState", [](CommandRecorder &r, const NVNmultisampleState *state) {
    r.add(BindMultisample{*record<MultisampleRecord>(state)});
  });
  f.add("BindPolygonState", [](CommandRecorder &r, const NVNpolygonState *state) {
    r.add(BindPolygon{*record<PolygonRecord>(state)});
  });
  f.add("BindDepthStencilState", [](CommandRecorder &r, const NVNdepthStencilState *state) {
    r.add(BindDepthStencil{*record<DepthStencilRecord>(state)});
  });
  f.add("BindVertexAttribState", [](CommandRecorder &r, int count, const NVNvertexAttribState *states) {
    r.add(BindVertexAttributes{.count = static_cast<std::uint64_t>(count)},
          record<VertexAttributeRecord>(states),
          static_cast<std::size_t>(count));
  });
  f.add("BindVertexStreamState", [](CommandRecorder &r, int count, const NVNvertexStreamState *states) {
    r.add(BindVertexStreams{.count = static_cast<std::uint64_t>(count)},
          record<VertexStreamRecord>(states),
          static_cast<std::size_t>(count));
  });
  f.add("BindProgram", [](CommandRecorder &r, const NVNprogram *program, std::uint32_t stages) {
    r.add(BindProgram{.program = program == nullptr ? nullptr : record<ProgramRecord>(program)->program,
                      .stages = stages});
  });

  const auto set_value = [&f](std::string_view name, SetValue::Field field) {
    f.add(name, [field](CommandRecorder &r, std::uint32_t value) {
      r.add(SetValue{.field = field, .bits = value});
    });
  };
  const auto set_switch = [&f](std::string_view name, SetValue::Field field) {
    f.add(name, [field](CommandRecorder &r, std::uint32_t value) {
      r.add(SetValue{.field = field, .bits = truth(value) ? 1U : 0U});
    });
  };
  const auto set_float = [&f](std::string_view name, SetValue::Field field) {
    f.add(name, [field](CommandRecorder &r, float value) {
      r.add(SetValue{.field = field, .bits = std::bit_cast<std::uint32_t>(value)});
    });
  };
  set_value("SetPatchSize", SetValue::kPatchSize);
  set_value("SetSampleMask", SetValue::kSampleMask);
  set_switch("SetDepthClamp", SetValue::kDepthClamp);
  set_switch("SetRasterizerDiscard", SetValue::kRasterizerDiscard);
  set_switch("SetRenderEnable", SetValue::kRenderEnable);
  set_float("SetPointSize", SetValue::kPointSize);
  set_float("SetLineWidth", SetValue::kLineWidth);
  set_float("SetAlphaRef", SetValue::kAlphaReference);

  const auto set_stencil = [&f](std::string_view name, SetStencil::Field field) {
    f.add(name, [field](CommandRecorder &r, std::uint32_t faces, std::uint32_t value) {
      r.add(SetStencil{.field = field, .faces = faces, .value = value & 0xFF});
    });
  };
  set_stencil("SetStencilRef", SetStencil::kReference);
  set_stencil("SetStencilMask", SetStencil::kWriteMask);
  set_stencil("SetStencilValueMask", SetStencil::kCompareMask);

  f.add("SetPrimitiveRestart", [](CommandRecorder &r, std::uint32_t enable, std::uint32_t index) {
    r.add(SetPrimitiveRestart{.enable = truth(enable) ? 1U : 0U, .index = index});
  });
  f.add("SetPolygonOffsetClamp", [](CommandRecorder &r, float factor, float units, float clamp) {
    r.add(SetPolygonOffset{.factor = factor, .units = units, .clamp = clamp});
  });
  f.add("SetBlendColor", [](CommandRecorder &r, const float *color) {
    r.add(SetBlendColor{.color = {color[0], color[1], color[2], color[3]}});
  });
  f.add("SetDepthBounds", [](CommandRecorder &r, std::uint32_t enable, float minimum, float maximum) {
    r.add(SetDepthBounds{.enable = truth(enable) ? 1U : 0U, .minimum = minimum, .maximum = maximum});
  });

  f.add("SetViewport", [](CommandRecorder &r, int x, int y, int width, int height) {
    const Viewport viewport{.x = static_cast<float>(x),
                            .y = static_cast<float>(y),
                            .width = static_cast<float>(width),
                            .height = static_cast<float>(height)};
    r.add(SetViewports{.first = 0, .count = 1}, &viewport, 1);
  });
  f.add("SetViewports", [](CommandRecorder &r, std::uint32_t first, std::uint32_t count, const Viewport *viewports) {
    r.add(SetViewports{.first = first, .count = count}, viewports, count);
  });
  f.add("SetScissor", [](CommandRecorder &r, int x, int y, int width, int height) {
    const NVNrectangle rectangle{.x = x, .y = y, .width = width, .height = height};
    r.add(SetScissors{.first = 0, .count = 1}, &rectangle, 1);
  });
  f.add("SetScissors",
        [](CommandRecorder &r, std::uint32_t first, std::uint32_t count, const NVNrectangle *rectangles) {
          r.add(SetScissors{.first = first, .count = count}, rectangles, count);
        });
  f.add("SetDepthRange", [](CommandRecorder &r, float near_value, float far_value) {
    const DepthRange range{.near_value = near_value, .far_value = far_value};
    r.add(SetDepthRanges{.first = 0, .count = 1}, &range, 1);
  });
  f.add("SetDepthRanges", [](CommandRecorder &r, std::uint32_t first, std::uint32_t count, const DepthRange *ranges) {
    r.add(SetDepthRanges{.first = first, .count = count}, ranges, count);
  });
}

/// `nvnCommandBufferBind<name>` for one slot and `...s` for several.
template <typename Handle> void add_handle_binds(CommandFunctions &f, const std::string &name, HandleKind kind) {
  f.add("Bind" + name, [kind](CommandRecorder &r, std::uint32_t stage, std::uint32_t slot, std::uint64_t handle) {
    r.add(BindHandles{.kind = kind, .stage = stage, .first = slot, .count = 1}, &handle, 1);
  });
  f.add("Bind" + name + "s",
        [kind](CommandRecorder &r,
               std::uint32_t stage,
               std::uint32_t first,
               std::uint32_t count,
               const std::uint64_t *handles) {
          r.add(BindHandles{.kind = kind, .stage = stage, .first = first, .count = count}, handles, count);
        });
}

void add_bindings(CommandFunctions &f) {
  f.add("BindVertexBuffer", [](CommandRecorder &r, std::uint32_t slot, std::uint64_t address, std::uint64_t size) {
    const NVNbufferRange range{.address = address, .size = size};
    r.add(BindBuffers{.kind = BufferKind::Vertex, .stage = 0, .first = slot, .count = 1}, &range, 1);
  });
  f.add("BindVertexBuffers",
        [](CommandRecorder &r, std::uint32_t first, std::uint32_t count, const NVNbufferRange *ranges) {
          r.add(BindBuffers{.kind = BufferKind::Vertex, .stage = 0, .first = first, .count = count}, ranges, count);
        });
  for (const auto &[name, kind] :
       {std::pair{"UniformBuffer", BufferKind::Uniform}, {"StorageBuffer", BufferKind::Storage}}) {
    f.add(
        "Bind" + std::string(name),
        [kind](CommandRecorder &r, std::uint32_t stage, std::uint32_t slot, std::uint64_t address, std::uint64_t size) {
          const NVNbufferRange range{.address = address, .size = size};
          r.add(BindBuffers{.kind = kind, .stage = stage, .first = slot, .count = 1}, &range, 1);
        });
    f.add("Bind" + std::string(name) + "s",
          [kind](CommandRecorder &r,
                 std::uint32_t stage,
                 std::uint32_t first,
                 std::uint32_t count,
                 const NVNbufferRange *ranges) {
            r.add(BindBuffers{.kind = kind, .stage = stage, .first = first, .count = count}, ranges, count);
          });
  }
  add_handle_binds<NVNtextureHandle>(f, "Texture", HandleKind::Texture);
  add_handle_binds<NVNimageHandle>(f, "Image", HandleKind::Image);
  add_handle_binds<NVNseparateTextureHandle>(f, "SeparateTexture", HandleKind::SeparateTexture);
  add_handle_binds<NVNseparateSamplerHandle>(f, "SeparateSampler", HandleKind::SeparateSampler);
  f.add("SetTexturePool", [](CommandRecorder &r, const NVNtexturePool *pool) {
    r.add(SetDescriptorPool{.address = descriptor_pool_place(*record<DescriptorPoolRecord>(pool)), .samplers = false});
  });
  f.add("SetSamplerPool", [](CommandRecorder &r, const NVNsamplerPool *pool) {
    r.add(SetDescriptorPool{.address = descriptor_pool_place(*record<DescriptorPoolRecord>(pool)), .samplers = true});
  });
}

void add_draws(CommandFunctions &f) {
  f.add("DrawArrays", [](CommandRecorder &r, std::uint32_t primitive, std::uint32_t first, std::uint32_t count) {
    r.add(Draw{.primitive = primitive, .first = first, .count = count});
  });
  f.add("DrawArraysInstanced",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint32_t first,
           std::uint32_t count,
           std::uint32_t base_instance,
           std::uint32_t instances) {
          r.add(Draw{.primitive = primitive,
                     .first = first,
                     .count = count,
                     .base_instance = base_instance,
                     .instances = instances});
        });
  f.add(
      "DrawElements",
      [](CommandRecorder &r, std::uint32_t primitive, std::uint32_t type, std::uint32_t count, std::uint64_t indices) {
        r.add(Draw{.primitive = primitive, .index_type = type, .count = count, .indices = indices});
      });
  f.add("DrawElementsBaseVertex",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint32_t type,
           std::uint32_t count,
           std::uint64_t indices,
           std::int32_t base_vertex) {
          r.add(Draw{.primitive = primitive,
                     .index_type = type,
                     .count = count,
                     .base_vertex = base_vertex,
                     .indices = indices});
        });
  f.add("DrawElementsInstanced",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint32_t type,
           std::uint32_t count,
           std::uint64_t indices,
           std::int32_t base_vertex,
           std::uint32_t base_instance,
           std::uint32_t instances) {
          r.add(Draw{.primitive = primitive,
                     .index_type = type,
                     .count = count,
                     .base_vertex = base_vertex,
                     .base_instance = base_instance,
                     .instances = instances,
                     .indices = indices});
        });
  f.add("DrawArraysIndirect", [](CommandRecorder &r, std::uint32_t primitive, std::uint64_t arguments) {
    r.add(DrawIndirect{.primitive = primitive, .arguments = arguments});
  });
  f.add("DrawElementsIndirect",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint32_t type,
           std::uint64_t indices,
           std::uint64_t arguments) {
          r.add(DrawIndirect{.primitive = primitive, .index_type = type, .indices = indices, .arguments = arguments});
        });
  f.add("MultiDrawArraysIndirectCount",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint64_t arguments,
           std::uint64_t count,
           std::uint32_t most,
           std::int64_t stride) {
          r.add(DrawIndirect{.primitive = primitive,
                             .arguments = arguments,
                             .draw_count = count,
                             .max_draws = most,
                             .stride = static_cast<std::uint32_t>(stride)});
        });
  f.add("MultiDrawElementsIndirectCount",
        [](CommandRecorder &r,
           std::uint32_t primitive,
           std::uint32_t type,
           std::uint64_t indices,
           std::uint64_t arguments,
           std::uint64_t count,
           std::uint32_t most,
           std::int64_t stride) {
          r.add(DrawIndirect{.primitive = primitive,
                             .index_type = type,
                             .indices = indices,
                             .arguments = arguments,
                             .draw_count = count,
                             .max_draws = most,
                             .stride = static_cast<std::uint32_t>(stride)});
        });
  f.add("DrawTexture",
        [](CommandRecorder &r,
           std::uint64_t handle,
           const NVNdrawTextureRegion *target,
           const NVNdrawTextureRegion *source) {
          r.add(DrawTexture{.handle = handle, .target = *target, .source = *source});
        });
  f.add("DispatchCompute", [](CommandRecorder &r, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    r.add(Dispatch{.groups = {x, y, z}});
  });
  f.add("DispatchComputeIndirect", [](CommandRecorder &r, std::uint64_t arguments) {
    r.add(Dispatch{.arguments = arguments});
  });
  f.add("Barrier", [](CommandRecorder &r, std::uint32_t bits) {
    r.add(Barrier{.bits = bits});
  });
}

template <typename Value> void add_color_clears(CommandFunctions &f, const std::string &suffix) {
  f.add("ClearColor" + suffix, [](CommandRecorder &r, std::uint32_t target, const Value *color, std::uint32_t mask) {
    r.add(ClearColor{.target = target, .mask = mask, .value = color_bits(color)});
  });
  f.add("ClearTexture" + suffix,
        [](CommandRecorder &r,
           const NVNtexture *texture,
           const NVNtextureView *view,
           const NVNcopyRegion *region,
           const Value *color,
           std::uint32_t mask) {
          r.add(
              ClearTexture{.texture = use(texture, view), .region = *region, .value = color_bits(color), .mask = mask});
        });
}

void add_targets_and_copies(CommandFunctions &f) {
  f.add("SetRenderTargets",
        [](CommandRecorder &r,
           std::uint32_t count,
           const NVNtexture *const *colors,
           const NVNtextureView *const *views,
           const NVNtexture *depth,
           const NVNtextureView *depth_view) {
          SetRenderTargets command;
          command.color_count = count;
          for (std::uint32_t i = 0; i < count; ++i) {
            command.color.at(i) = use(colors[i], views == nullptr ? nullptr : views[i]);
          }
          command.depth = use(depth, depth_view);
          r.add(command);
        });
  add_color_clears<float>(f, "");
  add_color_clears<std::int32_t>(f, "i");
  add_color_clears<std::uint32_t>(f, "ui");
  f.add("ClearDepthStencil",
        [](CommandRecorder &r, float depth, std::uint32_t clear_depth, std::uint32_t stencil, std::uint32_t mask) {
          r.add(ClearDepthStencil{.depth = depth,
                                  .clear_depth = truth(clear_depth) ? 1U : 0U,
                                  .stencil = stencil & 0xFF,
                                  .stencil_mask = mask & 0xFF});
        });
  f.add("CopyBufferToBuffer",
        [](CommandRecorder &r, std::uint64_t source, std::uint64_t destination, std::uint64_t size, int) {
          r.add(CopyBuffer{.source = source, .destination = destination, .size = size});
        });
  f.add("CopyBufferToTexture",
        [](CommandRecorder &r,
           std::uint64_t buffer,
           const NVNtexture *texture,
           const NVNtextureView *view,
           const NVNcopyRegion *region,
           int) {
          r.add(CopyBufferTexture{.texture = use(texture, view),
                                  .region = *region,
                                  .buffer = buffer,
                                  .row_stride = static_cast<std::uint64_t>(r.copy_row_stride),
                                  .image_stride = static_cast<std::uint64_t>(r.copy_image_stride),
                                  .to_texture = true});
        });
  f.add("CopyTextureToBuffer",
        [](CommandRecorder &r,
           const NVNtexture *texture,
           const NVNtextureView *view,
           const NVNcopyRegion *region,
           std::uint64_t buffer,
           int) {
          r.add(CopyBufferTexture{.texture = use(texture, view),
                                  .region = *region,
                                  .buffer = buffer,
                                  .row_stride = static_cast<std::uint64_t>(r.copy_row_stride),
                                  .image_stride = static_cast<std::uint64_t>(r.copy_image_stride),
                                  .to_texture = false});
        });
  f.add("CopyTextureToTexture",
        [](CommandRecorder &r,
           const NVNtexture *source,
           const NVNtextureView *source_view,
           const NVNcopyRegion *source_region,
           const NVNtexture *target,
           const NVNtextureView *target_view,
           const NVNcopyRegion *target_region,
           std::uint32_t flags) {
          r.add(CopyTexture{.source = use(source, source_view),
                            .destination = use(target, target_view),
                            .source_region = *source_region,
                            .destination_region = *target_region,
                            .flags = flags});
        });
  const auto resolve = [](CommandRecorder &r, const NVNtexture *source, const NVNtexture *target) {
    r.add(CopyTexture{.source = use(source, nullptr), .destination = use(target, nullptr), .resolve = true});
  };
  const auto resolve_view = [](CommandRecorder &r,
                               const NVNtexture *source,
                               const NVNtextureView *source_view,
                               const NVNtexture *target,
                               const NVNtextureView *target_view) {
    r.add(CopyTexture{.source = use(source, source_view), .destination = use(target, target_view), .resolve = true});
  };
  f.add("Downsample", resolve);
  f.add("TiledDownsample", resolve);
  f.add("DownsampleTextureView", resolve_view);
  f.add("TiledDownsampleTextureView", resolve_view);
  f.add("ClearBuffer", [](CommandRecorder &r, std::uint64_t address, std::uint64_t size, std::uint32_t value) {
    r.add(ClearBuffer{.address = address, .size = size, .value = value});
  });
  f.add("UpdateUniformBuffer",
        [](CommandRecorder &r,
           std::uint64_t buffer,
           std::uint64_t buffer_size,
           std::int64_t offset,
           std::uint64_t size,
           const std::uint32_t *data) {
          const std::uint64_t words = size / sizeof(std::uint32_t);
          r.add(UpdateBuffer{.buffer = buffer,
                             .buffer_size = buffer_size,
                             .offset = static_cast<std::uint64_t>(offset),
                             .count = words},
                data,
                words);
        });
  f.add("SetCopyRowStride", [](CommandRecorder &r, std::int64_t stride) {
    r.copy_row_stride = stride;
  });
  f.add("SetCopyImageStride", [](CommandRecorder &r, std::int64_t stride) {
    r.copy_image_stride = stride;
  });
  f.add("GetCopyRowStride", [](CommandRecorder &r) {
    return r.copy_row_stride;
  });
  f.add("GetCopyImageStride", [](CommandRecorder &r) {
    return r.copy_image_stride;
  });
}

void add_reports(CommandFunctions &f) {
  f.add("ReportCounter", [](CommandRecorder &r, std::uint32_t counter, std::uint64_t address) {
    r.add(ReportCounter{.address = address, .counter = counter});
  });
  f.add("ResetCounter", [](CommandRecorder &r, std::uint32_t counter) {
    r.add(ResetCounter{.counter = counter});
  });
  f.add("ReportValue", [](CommandRecorder &r, std::uint32_t value, std::uint64_t address) {
    r.add(ReportValue{.address = address, .value = value});
  });
  f.add("SignalEvent",
        [](CommandRecorder &r, const NVNevent *event, std::uint32_t mode, int, int, std::uint32_t value) {
          r.add(ReportValue{.address = record<EventRecord>(event)->address,
                            .value = value,
                            .mode = mode == NVN_EVENT_SIGNAL_MODE_ADD ? ReportValue::kAdd : ReportValue::kWrite});
        });
}

} // namespace

void add_command_functions(Functions &functions, RecordingStore &store) {
  CommandFunctions f(functions);
  add_lifetime(f, store);
  add_state(f);
  add_bindings(f);
  add_draws(f);
  add_targets_and_copies(f);
  add_reports(f);
  // Hints about caches, compression, debugging and precision that change no picture here.
  for (const auto *name : {"SetDebugLabel",
                           "DiscardColor",
                           "DiscardDepthStencil",
                           "ResolveDepthBuffer",
                           "SaveZCullData",
                           "RestoreZCullData",
                           "SetTiledCacheAction",
                           "SetTiledCacheTileSize",
                           "SetShaderScratchMemory",
                           "SetConservativeRasterDilate",
                           "SetSubpixelPrecisionBias",
                           "PushDebugGroup",
                           "PushDebugGroupStatic",
                           "PushDebugGroupDynamic",
                           "PopDebugGroup",
                           "PopDebugGroupId",
                           "InsertDebugMarker",
                           "InsertDebugMarkerStatic",
                           "InsertDebugMarkerDynamic",
                           "InsertCheckpointStatic",
                           "InsertCheckpointDynamic",
                           "OverrideSubtileSize",
                           "SetColorReductionEnable",
                           "SetColorReductionThresholds",
                           "SetCommandMemoryCallbackEnabled",
                           "SetStencilCullCriteria",
                           "SetZCullZF32CompressionEnable"}) {
    f.ignore(name);
  }
  for (const auto *name : {"BindTransformFeedbackBuffer",
                           "BindTransformFeedbackBuffers",
                           "BeginTransformFeedback",
                           "EndTransformFeedback",
                           "PauseTransformFeedback",
                           "ResumeTransformFeedback",
                           "DrawTransformFeedback",
                           "SetInnerTessellationLevels",
                           "SetOuterTessellationLevels",
                           "SetProgramSubroutines",
                           "SetRenderEnableConditional",
                           "SetConservativeRasterEnable",
                           "SetViewportSwizzles",
                           "BindCoverageModulationTable",
                           "WaitEvent"}) {
    f.missing(name);
  }
}

} // namespace switchport::nvn

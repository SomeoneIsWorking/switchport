#include "switchport/nvn/driver.h"

#include "switchport/nvn/driver_context.h"

#include <lucent/log.h>

#include <format>
#include <future>
#include <initializer_list>

namespace switchport::nvn {

namespace {

constexpr std::string_view kLookUpName = "nvnDeviceGetProcAddress";

/// SDK functions that start the console's own driver, which nothing here needs.
constexpr std::initializer_list<std::string_view> kDriverStartNames = {
    "_ZN2nv18InitializeGraphicsEPvm",
    "_ZN2nv26InitializeGraphicsDevtoolsEPvm",
    "_ZN2nv16FinalizeGraphicsEv",
    "_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_",
    "_ZN2nv28SetGraphicsDevtoolsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_",
};

} // namespace

/// Built in this order and taken down in reverse: the renderer's thread stops first.
class Driver::Parts {
public:
  Parts(kernel::Process &process,
        const FindExport &find_export,
        const host::PictureSurface *surface,
        const ShaderOptions &shader_options)
      : device(surface == nullptr ? std::span<const char *const>(kNoWindowExtensions) : surface->instance_extensions(),
               shader_options.use),
        renderer(device, process.timeline()), presenter(device, renderer, process, surface),
        thread(process.timeline()) {
    renderer.shaders().write_to(shader_options.dump_folder);
    renderer.remember(shader_options.history, shader_options.pipeline_history, shader_options.foresees);
    Functions functions;
    const DriverContext context{.process = process,
                                .renderer = renderer,
                                .recordings = recordings,
                                .samplers = samplers,
                                .thread = thread,
                                .fences = fences,
                                .presenter = presenter};
    add_device_functions(functions, context);
    add_resource_functions(functions, context);
    add_state_functions(functions);
    add_command_functions(functions, recordings);
    functions.add(kLookUpName, [this](const NVNdevice *, const char *name) {
      return look_up(name);
    });
    for (const auto &[name, function] : functions.all()) {
      addresses_[name] = process.expose(name, function);
    }
    const auto loader = find_export("nvnBootstrapLoader");
    if (!loader) {
      throw std::runtime_error("the program's SDK has no NVN");
    }
    process.replace(*loader, "nvnBootstrapLoader", bind([this](const char *name) {
      return look_up(name);
    }));
    for (const std::string_view name : kDriverStartNames) {
      if (const auto address = find_export(name)) {
        process.replace(*address, std::string(name), [](cpu::Core &) {});
      }
    }
  }
  ~Parts() {
    thread.stop();
    device.wait_idle();
  }
  Parts(const Parts &) = delete;
  Parts &operator=(const Parts &) = delete;

  /// The swapchain extension of the device asks for it, window or not.
  static constexpr std::array<const char *, 1> kNoWindowExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
  GpuDevice device;
  Renderer renderer;
  SamplerStore samplers{device};
  RecordingStore recordings;
  FenceLine fences;
  Presenter presenter;
  RenderThread thread;

private:
  [[nodiscard]] std::uint64_t look_up(const char *name) const {
    const auto found = addresses_.find(name);
    if (found == addresses_.end()) {
      lucent::warn("nvn", "the program asks for {}, which is not implemented", name);
      return 0;
    }
    return found->second;
  }

  std::unordered_map<std::string, std::uint64_t> addresses_;
};

Driver::Driver(kernel::Process &process,
               const FindExport &find_export,
               const host::PictureSurface *surface,
               const ShaderOptions &shader_options)
    : parts_(std::make_unique<Parts>(process, find_export, surface, shader_options)) {}
Driver::~Driver() = default;

RedrawnPictures &Driver::redrawn() {
  return parts_->renderer.images().redrawn();
}

Upscaling &Driver::upscaling() {
  return parts_->renderer.upscaling();
}

std::optional<Frame> Driver::capture(std::chrono::milliseconds timeout) {
  return parts_->presenter.capture(timeout);
}

std::optional<RawPicture> Driver::capture_texture(const TextureRequest &request, std::chrono::milliseconds timeout) {
  return parts_->renderer.probe().take(request, timeout);
}

std::vector<std::uint8_t> Driver::read_memory(std::uint64_t address, std::size_t bytes) {
  const auto promise = std::make_shared<std::promise<std::vector<std::uint8_t>>>();
  std::future<std::vector<std::uint8_t>> answer = promise->get_future();
  parts_->thread.post([promise, address, bytes, &renderer = parts_->renderer] {
    const auto place = renderer.pools().find(address);
    if (bytes == 0 || !place || bytes > place->left()) {
      promise->set_value({});
      return;
    }
    renderer.open_commands();
    GpuStream &stream = renderer.stream();
    const Transient copy = stream.readback().take(bytes, 16);
    const VkBufferCopy region{.srcOffset = place->offset, .dstOffset = copy.offset, .size = bytes};
    vkCmdCopyBuffer(stream.commands(), place->pool->buffer(), copy.buffer, 1, &region);
    stream.on_finished([promise, copy, bytes] {
      promise->set_value({copy.data, copy.data + bytes});
    });
  });
  return answer.wait_for(std::chrono::seconds(5)) == std::future_status::ready ? answer.get()
                                                                               : std::vector<std::uint8_t>{};
}

std::optional<std::string> Driver::trace_frame(std::chrono::milliseconds timeout) {
  return parts_->renderer.trace().take(timeout);
}

void Driver::sample_frame() {
  parts_->renderer.sample().ask();
}

bool Driver::stopped() const {
  return parts_->renderer.stream().lost() || parts_->thread.failed();
}

void Driver::lose_card() {
  parts_->thread.post([&stream = parts_->renderer.stream()] {
    stream.lose();
  });
}

std::uint64_t Driver::presented() const {
  return parts_->presenter.presented();
}

std::string Driver::describe() const {
  const auto counts = std::make_shared<std::promise<Renderer::Counts>>();
  std::future<Renderer::Counts> answer = counts->get_future();
  parts_->thread.post([counts, &renderer = parts_->renderer] {
    counts->set_value(renderer.counts());
  });
  std::string text = std::format("presented {}\nfences {} of {}\n",
                                 parts_->presenter.presented(),
                                 parts_->fences.reached(),
                                 parts_->fences.last());
  if (answer.wait_for(std::chrono::seconds(1)) == std::future_status::ready) {
    const Renderer::Counts count = answer.get();
    text += std::format("draws {} (skipped {})\ndispatches {}\npasses cut by updates {}\nshader translations {}\n"
                        "pipelines {}, made in {:.1f} ms\n"
                        "memory compared {} KB, sent {} KB, fetched {} KB\n",
                        count.draws,
                        count.skipped_draws,
                        count.dispatches,
                        count.passes_cut_by_updates,
                        count.shader_translations,
                        count.pipelines,
                        static_cast<double>(count.pipeline_ticks) * 1000 / cpu::kTicksPerSecond,
                        count.memory.compared / 1024,
                        count.memory.sent / 1024,
                        count.memory.fetched / 1024);
  } else {
    text += "the renderer is busy\n";
  }
  return text;
}

} // namespace switchport::nvn

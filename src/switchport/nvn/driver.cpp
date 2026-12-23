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
        const std::filesystem::path &shader_folder)
      : device(surface == nullptr ? std::span<const char *const>(kNoWindowExtensions) : surface->instance_extensions()),
        presenter(device, renderer, surface) {
    renderer.shaders().write_to(shader_folder);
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
  Renderer renderer{device};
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
               const std::filesystem::path &shader_folder)
    : parts_(std::make_unique<Parts>(process, find_export, surface, shader_folder)) {}
Driver::~Driver() = default;

std::optional<Frame> Driver::capture(std::chrono::milliseconds timeout) {
  return parts_->presenter.capture(timeout);
}

std::optional<RawPicture> Driver::capture_texture(std::uint64_t storage, std::chrono::milliseconds timeout) {
  return parts_->presenter.capture_texture(storage, timeout);
}

std::optional<std::string> Driver::trace_frame(std::chrono::milliseconds timeout) {
  return parts_->renderer.trace().take(timeout);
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
    text += std::format("draws {} (skipped {})\ndispatches {}\npasses cut by updates {}\nshader translations {}\n",
                        count.draws,
                        count.skipped_draws,
                        count.dispatches,
                        count.passes_cut_by_updates,
                        count.shader_translations);
  } else {
    text += "the renderer is busy\n";
  }
  return text;
}

} // namespace switchport::nvn

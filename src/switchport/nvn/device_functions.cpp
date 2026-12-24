#include "switchport/nvn/driver_context.h"

#include <lucent/log.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

namespace switchport::nvn {

namespace {

/// What the console answers, by item number. Items 46 to 49 bound the shader binaries it takes: 1.5 to 1.16.
constexpr auto kDeviceIntegers = std::to_array<int>({
    55,   15,    14,        65536, 256,   8,     16,      4,     16,  32,    16,     4,      4,     4,      16,
    32,   32,    256,       256,   4,     8,     512,     256,   2,   256,   4096,   131072, 16,    1536,   1024,
    64,   1536,  65535,     65535, 65535, 8,     1048576, 4096,  16,  4096,  1,      1,      1,     262144, 15,
    2048, 1,     1,         16,    5,     1,     8,       8,     4,   32,    128,    32,     128,   65536,  1,
    4,    16384, 134217728, 2048,  16384, 16384, 1,       1,     1,   1,     5,      1,      1,     1,      1,
    1,    1,     16,        1024,  32,    4096,  65536,   65536, 256, 16384, 262144, 4096,   1,     4,      2,
    0,    4096,  16384,     4096,  128,   32,    65535,   1,     32,  256,   16,     65535,  65535, 256,    16383,
});

constexpr NVNboolean kTrue = 1;
constexpr std::uint64_t kSamplerHandleShift = 20;

std::uint64_t now_nanoseconds() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

} // namespace

int device_integer(NVNdeviceInfo item) {
  const auto index = static_cast<std::size_t>(item);
  if (index >= kDeviceIntegers.size()) {
    lucent::warn("nvn", "the program asks for the unknown device property {:#x}", index);
    return 0;
  }
  return kDeviceIntegers.at(index);
}

namespace {

void add_device(Functions &f, DriverContext c) {
  f.add("nvnDeviceBuilderSetDefaults", [](NVNdeviceBuilder *builder) {
    *reinterpret_cast<int *>(builder) = 0;
  });
  f.add("nvnDeviceBuilderSetFlags", [](NVNdeviceBuilder *builder, int flags) {
    *reinterpret_cast<int *>(builder) = flags;
  });
  f.add("nvnDeviceBuilderGetFlags", [](const NVNdeviceBuilder *builder) {
    return *reinterpret_cast<const int *>(builder);
  });
  f.add("nvnDeviceInitialize", [](NVNdevice *device, const NVNdeviceBuilder *) {
    *record<DeviceRecord>(device) = {};
    lucent::info("nvn", "the program opened the graphics device");
    return kTrue;
  });
  f.add("nvnDeviceFinalize", [](NVNdevice *) {});
  f.add("nvnDeviceSetDebugLabel", [](NVNdevice *, const char *) {});
  f.add("nvnDeviceGetInteger", [](const NVNdevice *, int item, int *value) {
    *value = device_integer(static_cast<NVNdeviceInfo>(item));
  });
  f.add("nvnDeviceSetWindowOriginMode", [c](NVNdevice *device, int mode) {
    record<DeviceRecord>(device)->origin = static_cast<NVNwindowOriginMode>(mode);
    c.renderer.set_origin(static_cast<NVNwindowOriginMode>(mode));
  });
  f.add("nvnDeviceGetWindowOriginMode", [](const NVNdevice *device) {
    return static_cast<int>(record<DeviceRecord>(device)->origin);
  });
  f.add("nvnDeviceSetDepthMode", [c](NVNdevice *device, int mode) {
    record<DeviceRecord>(device)->depth_mode = static_cast<NVNdepthMode>(mode);
    c.renderer.set_depth_mode(static_cast<NVNdepthMode>(mode));
  });
  f.add("nvnDeviceGetDepthMode", [](const NVNdevice *device) {
    return static_cast<int>(record<DeviceRecord>(device)->depth_mode);
  });

  f.add("nvnDeviceGetTextureHandle", [](const NVNdevice *, std::uint32_t texture, std::uint32_t sampler) {
    return std::uint64_t{texture} | std::uint64_t{sampler} << kSamplerHandleShift;
  });
  f.add("nvnDeviceGetTexelFetchHandle", [](const NVNdevice *, std::uint32_t texture) {
    return std::uint64_t{texture};
  });
  f.add("nvnDeviceGetImageHandle", [](const NVNdevice *, std::uint32_t texture) {
    return std::uint64_t{texture};
  });
  f.add("nvnDeviceGetSeparateTextureHandle", [](const NVNdevice *, std::uint32_t texture) {
    return std::uint64_t{texture};
  });
  f.add("nvnDeviceGetSeparateSamplerHandle", [](const NVNdevice *, std::uint32_t sampler) {
    return std::uint64_t{sampler} << kSamplerHandleShift;
  });

  f.add("nvnDeviceGetCurrentTimestampInNanoseconds", [](const NVNdevice *) {
    return now_nanoseconds();
  });
  f.add("nvnDeviceGetTimestampInNanoseconds", [](const NVNdevice *, const NVNcounterData *counter) {
    return static_cast<std::uint64_t>(counter->timestamp);
  });
  f.add("nvnDeviceFinalizeCommandHandle", [](NVNdevice *, NVNcommandHandle) {});
  // What the graphics card still uses outlives its object here, so nothing is put off.
  f.add("nvnDeviceApplyDeferredFinalizes", [](NVNdevice *, int) {});
  f.add("nvnDeviceInstallDebugCallback", [](NVNdevice *, std::uint64_t, void *, std::uint32_t) {});
  f.add("nvnDeviceGenerateDebugDomainId",
        [next = std::make_shared<std::atomic<int>>(0)](const NVNdevice *, const char *) {
          return ++*next;
        });
  f.add("nvnDeviceIsExternalDebuggerAttached", [](const NVNdevice *) {
    return NVNboolean{0};
  });
  f.add("nvnDeviceSetIntermediateShaderCache", [](NVNdevice *, int) {});
  for (const auto *name : {"Color", "Colori", "Colorui"}) {
    f.add(std::string("nvnDeviceRegisterFastClear") + name, [](NVNdevice *, const void *, int) {
      return kTrue;
    });
  }
  f.add("nvnDeviceRegisterFastClearDepth", [](NVNdevice *, float) {
    return kTrue;
  });
}

/// Puts work in the program's queue: fence numbers follow the order of the jobs.
class SubmissionLine {
public:
  explicit SubmissionLine(DriverContext context) : c_(context) {}

  void submit(std::span<const NVNcommandHandle> handles) {
    std::vector<std::shared_ptr<const Recording>> recordings;
    recordings.reserve(handles.size());
    for (const NVNcommandHandle handle : handles) {
      if (auto recording = c_.recordings.find(handle)) {
        recordings.push_back(std::move(recording));
      } else {
        lucent::error("nvn", "the program submitted commands {:#x} it has recorded over", handle);
      }
    }
    const std::lock_guard lock(mutex_);
    std::vector<std::uint64_t> fences;
    for (const auto &recording : recordings) {
      number_fences(*recording, fences);
    }
    unsent_ = true;
    c_.thread.post([this, recordings = std::move(recordings), fences = std::move(fences)] {
      std::size_t next = 0;
      const std::function<void()> fence = [&] {
        reach_when_done(fences.at(next++));
      };
      for (const auto &recording : recordings) {
        c_.renderer.execute(*recording, fence);
      }
    });
  }

  std::uint64_t fence(SyncRecord *sync) {
    const std::lock_guard lock(mutex_);
    const std::uint64_t fence = c_.fences.next();
    if (sync != nullptr) {
      sync->ticket = fence;
    }
    unsent_ = true;
    c_.thread.post([this, fence] {
      reach_when_done(fence);
    });
    return fence;
  }

  /// Programs ask whether a fence is reached in a loop, and each question flushes.
  void flush() {
    const std::lock_guard lock(mutex_);
    if (!std::exchange(unsent_, false)) {
      return;
    }
    c_.thread.post([this] {
      c_.renderer.flush();
    });
  }

  void present(WindowRecord &window, int index) {
    TextureInfo *texture = record<TextureRecord>(window.setup.textures.at(static_cast<std::size_t>(index)))->texture;
    const std::uint64_t now = cpu::system_tick();
    c_.process.timeline().add(
        {.ready = now, .begin = now, .end = now, .id = static_cast<std::uint32_t>(index), .track = Timeline::Present});
    c_.presenter.schedule(static_cast<std::uint32_t>(index),
                          static_cast<std::uint32_t>(std::max(window.setup.present_interval, 0)));
    const std::lock_guard lock(mutex_);
    unsent_ = false; // showing a picture sends everything
    c_.thread.post([this, texture, upper_left = window.upper_left] {
      c_.presenter.show(*texture, upper_left);
    });
  }

  /// False when the time ran out, or the program is ending.
  bool wait(std::uint64_t fence, std::uint64_t nanoseconds) const {
    constexpr std::chrono::nanoseconds kSlice = std::chrono::milliseconds(100);
    constexpr std::uint64_t kLongest = 1'000'000'000'000'000;
    const auto end = std::chrono::steady_clock::now() + std::chrono::nanoseconds(std::min(nanoseconds, kLongest));
    while (!c_.process.stopping()) {
      const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(end - std::chrono::steady_clock::now());
      if (c_.fences.wait(fence, std::clamp(left, std::chrono::nanoseconds(0), kSlice))) {
        return true;
      }
      if (left <= kSlice) {
        return false;
      }
    }
    return false;
  }

private:
  void number_fences(const Recording &recording, std::vector<std::uint64_t> &fences) {
    if (recording.fences.empty() && recording.calls.empty()) {
      return;
    }
    recording.for_each([&](const CommandHeader &header, const std::uint8_t *data) {
      if (header.op == Op::Call) {
        number_fences(*recording.calls.at(payload<Call>(data).index), fences);
      } else if (header.op == Op::FenceSync) {
        fences.push_back(c_.fences.next());
        recording.fences.at(payload<FenceSync>(data).index)->ticket = fences.back();
      }
    });
  }

  void reach_when_done(std::uint64_t fence) {
    GpuStream &stream = c_.renderer.stream();
    stream.note_work();
    stream.on_finished([this, fence] {
      c_.fences.reach(fence);
    });
  }

  DriverContext c_;
  std::mutex mutex_;
  /// Whether something was posted since the last flush.
  bool unsent_ = false;
};

void add_queue_builder(Functions &f) {
  f.add("nvnQueueBuilderSetDefaults", [](NVNqueueBuilder *builder) {
    NVNdevice *device = record<QueueBuilderRecord>(builder)->device;
    *record<QueueBuilderRecord>(builder) = {};
    record<QueueBuilderRecord>(builder)->device = device;
  });
  f.add("nvnQueueBuilderSetDevice", [](NVNqueueBuilder *builder, NVNdevice *device) {
    record<QueueBuilderRecord>(builder)->device = device;
  });
  f.add("nvnQueueBuilderGetDevice", [](const NVNqueueBuilder *builder) {
    return record<QueueBuilderRecord>(builder)->device;
  });
  f.add("nvnQueueBuilderSetFlags", [](NVNqueueBuilder *builder, std::uint32_t flags) {
    record<QueueBuilderRecord>(builder)->flags = flags;
  });
  f.add("nvnQueueBuilderGetFlags", [](const NVNqueueBuilder *builder) {
    return record<QueueBuilderRecord>(builder)->flags;
  });
  struct Named {
    const char *name;
    QueueBuilderRecord::Size size;
  };
  for (const Named &named : {Named{"CommandMemorySize", QueueBuilderRecord::kCommand},
                             Named{"ComputeMemorySize", QueueBuilderRecord::kCompute},
                             Named{"ControlMemorySize", QueueBuilderRecord::kControl},
                             Named{"CommandFlushThreshold", QueueBuilderRecord::kFlushThreshold}}) {
    f.add(std::string("nvnQueueBuilderSet") + named.name,
          [size = named.size](NVNqueueBuilder *builder, std::uint64_t bytes) {
            record<QueueBuilderRecord>(builder)->sizes.at(size) = static_cast<std::uint32_t>(bytes);
            record<QueueBuilderRecord>(builder)->given.at(size) = true;
          });
    f.add(std::string("nvnQueueBuilderGet") + named.name,
          [size = named.size](const NVNqueueBuilder *builder, std::uint32_t *bytes) -> NVNboolean {
            *bytes = record<QueueBuilderRecord>(builder)->sizes.at(size);
            return record<QueueBuilderRecord>(builder)->given.at(size) ? 1 : 0;
          });
  }
  f.add("nvnQueueBuilderSetQueueMemory", [](NVNqueueBuilder *builder, void *memory, std::uint64_t size) {
    record<QueueBuilderRecord>(builder)->memory = memory;
    record<QueueBuilderRecord>(builder)->memory_size = size;
  });
  f.add("nvnQueueBuilderGetMemory", [](const NVNqueueBuilder *builder) {
    return record<QueueBuilderRecord>(builder)->memory;
  });
  f.add("nvnQueueBuilderGetMemorySize", [](const NVNqueueBuilder *builder) {
    return record<QueueBuilderRecord>(builder)->memory_size;
  });
  f.add("nvnQueueBuilderGetQueueMemorySize", [](const NVNqueueBuilder *builder) {
    const auto &from = *record<QueueBuilderRecord>(builder);
    constexpr std::uint64_t kPage = 0x1000;
    std::uint64_t total = 0;
    for (const auto &[size, item] :
         {std::pair{QueueBuilderRecord::kCommand, NVN_DEVICE_INFO_QUEUE_COMMAND_MEMORY_DEFAULT_SIZE},
          std::pair{QueueBuilderRecord::kCompute, NVN_DEVICE_INFO_QUEUE_COMPUTE_MEMORY_DEFAULT_SIZE},
          std::pair{QueueBuilderRecord::kControl, NVN_DEVICE_INFO_QUEUE_CONTROL_MEMORY_DEFAULT_SIZE}}) {
      total += from.given.at(size) ? from.sizes.at(size) : static_cast<std::uint64_t>(device_integer(item));
    }
    return (total + kPage - 1) & ~(kPage - 1);
  });
}

void add_queue(Functions &f, DriverContext c, const std::shared_ptr<SubmissionLine> &line) {
  f.add("nvnQueueInitialize", [](NVNqueue *queue, const NVNqueueBuilder *builder) {
    record<QueueRecord>(queue)->device = record<QueueBuilderRecord>(builder)->device;
    return kTrue;
  });
  const auto finish = [c, line](cpu::Core &core) {
    const std::uint64_t fence = line->fence(nullptr);
    line->flush();
    c.process.scheduler().run_on_host(c.process.current(core), [line, fence] {
      line->wait(fence, ~0ULL);
      return kernel::WakeValues{};
    });
  };
  f.add_raw("nvnQueueFinalize", finish);
  f.add_raw("nvnQueueFinish", finish);
  f.add("nvnQueueSetDebugLabel", [](NVNqueue *, const char *) {});
  f.add("nvnQueueSubmitCommands", [line](NVNqueue *, int count, const NVNcommandHandle *handles) {
    line->submit({handles, static_cast<std::size_t>(count)});
  });
  f.add("nvnQueueFlush", [line](NVNqueue *) {
    line->flush();
  });
  f.add("nvnQueueFenceSync", [line](NVNqueue *, NVNsync *sync, int, int) {
    line->fence(record<SyncRecord>(sync));
  });
  // Everything runs in submission order, so the queue has already waited.
  f.add("nvnQueueWaitSync", [](NVNqueue *, const NVNsync *) {
    return kTrue;
  });
  f.add("nvnQueuePresentTexture", [line](NVNqueue *, NVNwindow *window, int index) {
    line->present(*record<WindowRecord>(window), index);
  });
  f.add("nvnQueueGetError", [](NVNqueue *, NVNqueueErrorInfo *error) {
    if (error != nullptr) {
      *error = {};
    }
    return static_cast<int>(NVN_QUEUE_GET_ERROR_RESULT_GPU_NO_ERROR);
  });
  for (const auto *name : {"Command", "Compute", "Control"}) {
    f.add(std::string("nvnQueueGetTotal") + name + "MemoryUsed", [](NVNqueue *) {
      return std::uint64_t{0};
    });
  }
  f.add("nvnQueueResetMemoryUsageCounts", [](NVNqueue *) {});
}

void add_syncs(Functions &f, DriverContext c, const std::shared_ptr<SubmissionLine> &line) {
  f.add("nvnSyncInitialize", [](NVNsync *sync, NVNdevice *) {
    *record<SyncRecord>(sync) = {};
    return kTrue;
  });
  f.add("nvnSyncFinalize", [](NVNsync *) {});
  f.add("nvnSyncSetDebugLabel", [](NVNsync *, const char *) {});
  f.add_raw("nvnSyncWait", [c, line](cpu::Core &core) {
    ArgumentReader reader(core);
    const auto *sync = record<SyncRecord>(reader.next<const NVNsync *>());
    const auto timeout = reader.next<std::uint64_t>();
    const std::uint64_t fence = sync->ticket;
    if (c.fences.reached() >= fence) {
      core.set_x(0, NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED);
      return;
    }
    line->flush();
    if (timeout == 0) {
      core.set_x(0, NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
      return;
    }
    c.process.scheduler().run_on_host(c.process.current(core), [line, fence, timeout] {
      const bool reached = line->wait(fence, timeout);
      return kernel::WakeValues{.x0 = static_cast<std::uint64_t>(reached ? NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED
                                                                         : NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED)};
    });
  });
}

void add_events(Functions &f, DriverContext c) {
  f.add("nvnEventBuilderSetDefaults", [](NVNeventBuilder *builder) {
    *record<EventBuilderRecord>(builder) = {};
  });
  f.add("nvnEventBuilderSetStorage", [](NVNeventBuilder *builder, NVNmemoryPool *pool, std::int64_t offset) {
    *record<EventBuilderRecord>(builder) = {.pool = pool, .offset = offset};
  });
  f.add("nvnEventBuilderGetMemoryPool", [](const NVNeventBuilder *builder) {
    return record<EventBuilderRecord>(builder)->pool;
  });
  f.add("nvnEventBuilderGetMemoryOffset", [](const NVNeventBuilder *builder) {
    return record<EventBuilderRecord>(builder)->offset;
  });
  f.add("nvnEventInitialize", [c](NVNevent *event, const NVNeventBuilder *builder) -> NVNboolean {
    const auto &from = *record<EventBuilderRecord>(builder);
    Pool *pool = from.pool == nullptr ? nullptr : record<PoolRecord>(from.pool)->pool;
    if (pool == nullptr || pool->memory == nullptr) {
      return 0;
    }
    *record<EventRecord>(event) = {.pool = from.pool,
                                   .offset = from.offset,
                                   .value = reinterpret_cast<std::uint32_t *>(pool->memory + from.offset),
                                   .address =
                                       c.renderer.pools().address(*pool) + static_cast<std::uint64_t>(from.offset)};
    return 1;
  });
  f.add("nvnEventFinalize", [](NVNevent *) {});
  f.add("nvnEventGetMemoryPool", [](const NVNevent *event) {
    return record<EventRecord>(event)->pool;
  });
  f.add("nvnEventGetMemoryOffset", [](const NVNevent *event) {
    return record<EventRecord>(event)->offset;
  });
  f.add("nvnEventGetValue", [](const NVNevent *event) {
    return std::atomic_ref(*record<EventRecord>(event)->value).load(std::memory_order_acquire);
  });
  f.add("nvnEventSignal", [](NVNevent *event, int mode, std::uint32_t value) {
    std::atomic_ref target(*record<EventRecord>(event)->value);
    if (mode == NVN_EVENT_SIGNAL_MODE_ADD) {
      target.fetch_add(value, std::memory_order_acq_rel);
    } else {
      target.store(value, std::memory_order_release);
    }
  });
}

/// The textures a window goes through: all it was given unless the program wants fewer.
int active_textures(const WindowBuilderRecord &setup) {
  return setup.active_count > 0 ? std::min(setup.active_count, setup.texture_count) : setup.texture_count;
}

/// The setters and getters windows and their builders share.
template <typename Guest, typename Setup> void add_window_fields(Functions &f, const std::string &prefix, Setup setup) {
  f.add(prefix + "SetPresentInterval", [setup](Guest *object, int interval) {
    setup(object).present_interval = interval;
  });
  f.add(prefix + "GetPresentInterval", [setup](Guest *object) {
    return setup(object).present_interval;
  });
  f.add(prefix + "SetNumActiveTextures", [setup](Guest *object, int count) {
    setup(object).active_count = count;
  });
  f.add(prefix + "GetNumActiveTextures", [setup](Guest *object) {
    return active_textures(setup(object));
  });
  f.add(prefix + "GetNumTextures", [setup](Guest *object) {
    return setup(object).texture_count;
  });
  f.add(prefix + "GetNativeWindow", [setup](Guest *object) {
    return setup(object).native_window;
  });
  f.add(prefix + "GetTexture", [setup](Guest *object, std::uint32_t index) {
    return setup(object).textures.at(index);
  });
}

/// Picks the window's next picture; the program goes on once it is off the screen. Both ways to ask have 0 for success.
void acquire_texture(DriverContext c, cpu::Core &core, WindowRecord &window, int &index) {
  const auto count = static_cast<std::uint32_t>(std::max(active_textures(window.setup), 1));
  const std::uint32_t picked = window.next_texture % count;
  window.next_texture = (picked + 1) % count;
  index = static_cast<int>(picked);
  const Presenter::Clock::time_point free = c.presenter.free_at(picked);
  if (free <= Presenter::Clock::now()) {
    core.set_x(0, NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_SUCCESS);
    return;
  }
  c.process.scheduler().run_on_host(c.process.current(core), [free] {
    std::this_thread::sleep_until(free);
    return kernel::WakeValues{.x0 = NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_SUCCESS};
  });
}

void add_windows(Functions &f, DriverContext c) {
  const auto builder_setup = [](NVNwindowBuilder *builder) -> WindowBuilderRecord & {
    return *record<WindowBuilderRecord>(builder);
  };
  const auto window_setup = [](NVNwindow *window) -> WindowBuilderRecord & {
    return record<WindowRecord>(window)->setup;
  };
  add_window_fields<NVNwindowBuilder>(f, "nvnWindowBuilder", builder_setup);
  add_window_fields<NVNwindow>(f, "nvnWindow", window_setup);
  f.add("nvnWindowBuilderSetDefaults", [builder_setup](NVNwindowBuilder *builder) {
    NVNdevice *device = builder_setup(builder).device;
    builder_setup(builder) = {};
    builder_setup(builder).device = device;
  });
  f.add("nvnWindowBuilderSetDevice", [builder_setup](NVNwindowBuilder *builder, NVNdevice *device) {
    builder_setup(builder).device = device;
  });
  f.add("nvnWindowBuilderGetDevice", [builder_setup](NVNwindowBuilder *builder) {
    return builder_setup(builder).device;
  });
  f.add("nvnWindowBuilderSetNativeWindow", [builder_setup](NVNwindowBuilder *builder, void *window) {
    builder_setup(builder).native_window = window;
  });
  f.add("nvnWindowBuilderSetTextures",
        [builder_setup](NVNwindowBuilder *builder, int count, NVNtexture *const *textures) {
          const std::size_t kept = std::min(static_cast<std::size_t>(count), kMaxWindowTextures);
          builder_setup(builder).texture_count = static_cast<std::int32_t>(kept);
          std::copy_n(textures, kept, builder_setup(builder).textures.begin());
        });

  f.add("nvnWindowInitialize", [](NVNwindow *window, const NVNwindowBuilder *builder) {
    auto &to = *record<WindowRecord>(window);
    to = {};
    to.setup = *record<WindowBuilderRecord>(builder);
    const NVNdevice *device = to.setup.device;
    to.upper_left = device != nullptr && record<DeviceRecord>(device)->origin == NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT;
    const NVNtexture *first = to.setup.textures[0];
    if (first != nullptr) {
      const TextureShape &shape = record<TextureRecord>(first)->texture->shape;
      to.crop = {.x = 0, .y = 0, .width = static_cast<int>(shape.width), .height = static_cast<int>(shape.height)};
      lucent::info("nvn",
                   "the program's window has {} pictures of {}x{}, a new one each {} refreshes",
                   to.setup.texture_count,
                   shape.width,
                   shape.height,
                   to.setup.present_interval);
    }
    return kTrue;
  });
  f.add("nvnWindowFinalize", [](NVNwindow *) {});
  f.add("nvnWindowSetDebugLabel", [](NVNwindow *, const char *) {});
  f.add("nvnWindowSetCrop", [](NVNwindow *window, int x, int y, int width, int height) {
    record<WindowRecord>(window)->crop = {.x = x, .y = y, .width = width, .height = height};
  });
  f.add("nvnWindowGetCrop", [](const NVNwindow *window, NVNrectangle *crop) {
    *crop = record<WindowRecord>(window)->crop;
  });

  f.add_raw("nvnWindowAcquireTexture", [c](cpu::Core &core) {
    ArgumentReader reader(core);
    auto &window = *record<WindowRecord>(reader.next<NVNwindow *>());
    auto *sync = reader.next<NVNsync *>();
    auto *index = reader.next<int *>();
    if (sync != nullptr) {
      record<SyncRecord>(sync)->ticket = 0;
    }
    acquire_texture(c, core, window, *index);
  });
  f.add_raw("nvnQueueAcquireTexture", [c](cpu::Core &core) {
    ArgumentReader reader(core);
    reader.next<NVNqueue *>();
    auto &window = *record<WindowRecord>(reader.next<NVNwindow *>());
    acquire_texture(c, core, window, *reader.next<int *>());
  });
}

} // namespace

void add_device_functions(Functions &functions, DriverContext context) {
  const auto line = std::make_shared<SubmissionLine>(context);
  add_device(functions, context);
  add_queue_builder(functions);
  add_queue(functions, context, line);
  add_syncs(functions, context, line);
  add_events(functions, context);
  add_windows(functions, context);
}

} // namespace switchport::nvn

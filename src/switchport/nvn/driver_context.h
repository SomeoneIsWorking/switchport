#pragma once

#include "switchport/kernel/process.h"
#include "switchport/nvn/functions.h"
#include "switchport/nvn/presenter.h"
#include "switchport/nvn/recorder.h"
#include "switchport/nvn/renderer.h"
#include "switchport/nvn/samplers.h"
#include "switchport/nvn/submission.h"

namespace switchport::nvn {

/// What NVN's functions work on.
struct DriverContext {
    kernel::Process& process;
    Renderer& renderer;
    RecordingStore& recordings;
    SamplerStore& samplers;
    RenderThread& thread;
    FenceLine& fences;
    Presenter& presenter;
};

/// A clear colour, handle or other number the program asks the device for.
[[nodiscard]] int device_integer(NVNdeviceInfo item);

/// Device, queue, sync, event and window functions.
void add_device_functions(Functions& functions, DriverContext context);
/// Memory pool, buffer, texture, sampler, descriptor pool and program functions.
void add_resource_functions(Functions& functions, DriverContext context);

} // namespace switchport::nvn

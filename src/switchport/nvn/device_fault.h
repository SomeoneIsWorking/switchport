#pragma once

#include "switchport/nvn/gpu_device.h"

#include <functional>
#include <string>
#include <vector>

namespace switchport::nvn {

/// Says what an address of the graphics card belongs to.
using NameAddress = std::function<std::string(VkDeviceAddress)>;

/// What the driver knows about how a lost graphics card was lost, a line each.
[[nodiscard]] std::vector<std::string> explain_fault(const GpuDevice &device, const NameAddress &name);

} // namespace switchport::nvn

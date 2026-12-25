#pragma once

#include "switchport/nvn/gpu_device.h"

#include <functional>
#include <string>
#include <vector>

namespace switchport::nvn {

/// What the renderer can add to the driver's account.
struct FaultNames {
  /// What an address of the graphics card belongs to.
  std::function<std::string(VkDeviceAddress)> address;
  /// Lines on memory that shaders write.
  std::function<std::vector<std::string>()> written;
};

/// What the driver knows about how a lost graphics card was lost, a line each, and what `names` adds.
[[nodiscard]] std::vector<std::string> explain_fault(const GpuDevice &device, const FaultNames &names);

} // namespace switchport::nvn

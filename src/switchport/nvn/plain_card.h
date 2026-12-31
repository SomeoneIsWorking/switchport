#pragma once

#include <volk.h>

namespace switchport::nvn {

/// What a way that `is_plain` may ask of a graphics card: no more than the driver of a phone has on which it was tried
/// (HONOR VKJ-NX9, Adreno 722, Vulkan 1.3.284, driver 0x80320050), whatever else the card in use can do.
class PlainCard {
public:
  /// Switches off what the phone's driver lacks.
  static void limit(VkPhysicalDeviceFeatures &features);
  static void limit(VkPhysicalDeviceVulkan11Features &features);
  static void limit(VkPhysicalDeviceVulkan12Features &features);
  /// The stricter of the card's own limits and the phone's.
  static void limit(VkPhysicalDeviceLimits &limits);
};

} // namespace switchport::nvn

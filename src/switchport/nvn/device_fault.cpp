#include "switchport/nvn/device_fault.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>

namespace switchport::nvn {

namespace {

std::string_view name_of(VkDeviceFaultAddressTypeEXT type) {
  switch (type) {
  case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT:
    return "invalid read";
  case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT:
    return "invalid write";
  case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT:
    return "invalid execution";
  case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT:
    return "a shader was";
  case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT:
    return "a shader went wrong";
  case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT:
    return "a shader failed";
  default:
    return "nothing known";
  }
}

} // namespace

std::vector<std::string> explain_fault(const GpuDevice &device, const FaultNames &names) {
  if (!device.explains_faults()) {
    return {"the graphics driver cannot say why"};
  }
  VkDeviceFaultCountsEXT counts{.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT,
                                .pNext = nullptr,
                                .addressInfoCount = 0,
                                .vendorInfoCount = 0,
                                .vendorBinarySize = 0};
  if (const VkResult result = vkGetDeviceFaultInfoEXT(device.handle(), &counts, nullptr); result != VK_SUCCESS) {
    return {std::format("the graphics driver does not say why ({})", static_cast<int>(result))};
  }
  std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
  std::vector<VkDeviceFaultVendorInfoEXT> notes(counts.vendorInfoCount);
  counts.vendorBinarySize = 0;
  VkDeviceFaultInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT,
                            .pNext = nullptr,
                            .description = {},
                            .pAddressInfos = addresses.data(),
                            .pVendorInfos = notes.data(),
                            .pVendorBinaryData = nullptr};
  if (const VkResult result = vkGetDeviceFaultInfoEXT(device.handle(), &counts, &info); result < 0) {
    return {std::format("the graphics driver does not say why ({})", static_cast<int>(result))};
  }
  std::vector<std::string> lines = {std::format("the driver says: {}", info.description)};
  for (const VkDeviceFaultAddressInfoEXT &each : addresses) {
    lines.push_back(std::format("{} at {:#x}, exact to {:#x} bytes, {}",
                                name_of(each.addressType),
                                each.reportedAddress,
                                each.addressPrecision,
                                names.address(each.reportedAddress)));
  }
  for (const VkDeviceFaultVendorInfoEXT &each : notes) {
    lines.push_back(
        std::format("{}: code {:#x}, data {:#x}", each.description, each.vendorFaultCode, each.vendorFaultData));
  }
  std::ranges::move(names.written(), std::back_inserter(lines));
  return lines;
}

} // namespace switchport::nvn

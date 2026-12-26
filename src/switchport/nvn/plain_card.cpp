#include "switchport/nvn/plain_card.h"

#include <algorithm>
#include <cstdint>

namespace switchport::nvn {

void PlainCard::limit(VkPhysicalDeviceFeatures &features) {
  features.shaderFloat64 = VK_FALSE;
  features.shaderResourceMinLod = VK_FALSE;
  features.shaderResourceResidency = VK_FALSE;
  features.shaderStorageImageMultisample = VK_FALSE;
  features.sparseResidencyAliased = VK_FALSE;
  features.sparseResidencyImage3D = VK_FALSE;
}

void PlainCard::limit(VkPhysicalDeviceVulkan11Features &features) {
  features.multiviewGeometryShader = VK_FALSE;
  features.multiviewTessellationShader = VK_FALSE;
  features.storageInputOutput16 = VK_FALSE;
  features.storagePushConstant16 = VK_FALSE;
  features.uniformAndStorageBuffer16BitAccess = VK_FALSE;
}

void PlainCard::limit(VkPhysicalDeviceVulkan12Features &features) {
  features.bufferDeviceAddressMultiDevice = VK_FALSE;
  features.shaderBufferInt64Atomics = VK_FALSE;
  features.shaderSharedInt64Atomics = VK_FALSE;
  features.storagePushConstant8 = VK_FALSE;
  features.uniformAndStorageBuffer8BitAccess = VK_FALSE;
}

void PlainCard::limit(VkPhysicalDeviceLimits &limits) {
  constexpr std::uint32_t kStorageRange = 0x8000000;
  constexpr VkDeviceSize kOffsets = 64;
  constexpr VkSampleCountFlags kSamples =
      VkSampleCountFlags{VK_SAMPLE_COUNT_1_BIT} | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
  limits.maxStorageBufferRange = std::min(limits.maxStorageBufferRange, kStorageRange);
  limits.minStorageBufferOffsetAlignment = std::max(limits.minStorageBufferOffsetAlignment, kOffsets);
  limits.minTexelBufferOffsetAlignment = std::max(limits.minTexelBufferOffsetAlignment, kOffsets);
  limits.minUniformBufferOffsetAlignment = std::max(limits.minUniformBufferOffsetAlignment, kOffsets);
  limits.framebufferColorSampleCounts &= kSamples;
  limits.framebufferDepthSampleCounts &= kSamples;
}

} // namespace switchport::nvn

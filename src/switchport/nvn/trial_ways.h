#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_device.h"

#include <cstdint>
#include <memory>

namespace switchport::nvn {

/// The trial's shaders and what they read, handed to the driver in one of the two ways of `ShaderUse`.
class TrialWay {
public:
  static constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_UNORM;
  static constexpr VkExtent2D kPicture{.width = 16, .height = 16};

  enum class Compute : std::uint8_t { Copy, Fill, Spill };
  /// The two sets of descriptors: the card's own memory, and memory shared with the program.
  enum class Set : std::uint8_t { Own, Shared };

  TrialWay() = default;
  virtual ~TrialWay() = default;
  TrialWay(const TrialWay &) = delete;
  TrialWay &operator=(const TrialWay &) = delete;

  virtual void buffer(Set set,
                      std::uint32_t binding,
                      VkBuffer buffer,
                      VkDeviceAddress address,
                      VkDeviceSize offset,
                      VkDeviceSize bytes) = 0;
  virtual void image(Set set, std::uint32_t binding, VkImageView view) = 0;

  virtual void dispatch(VkCommandBuffer commands, Compute shader, Set set) = 0;
  /// A triangle over the whole picture, with a color from the own set.
  virtual void draw(VkCommandBuffer commands) = 0;
};

[[nodiscard]] std::unique_ptr<TrialWay> make_trial_way(const GpuDevice &device, const DescriptorLayout &layout);

} // namespace switchport::nvn

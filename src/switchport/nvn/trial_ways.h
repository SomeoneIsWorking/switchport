#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/descriptor_sets.h"
#include "switchport/nvn/gpu_device.h"

#include <cstdint>
#include <memory>

namespace switchport::nvn {

class TrialShaders;
class TrialSets;

/// The trial's shaders and what they read, handed to the driver in the way of `ShaderUse` the device was opened for.
class TrialWay {
public:
  static constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_UNORM;
  static constexpr VkExtent2D kPicture{.width = 16, .height = 16};

  enum class Compute : std::uint8_t { Copy, Fill, Spill };
  /// The two sets of descriptors: the card's own memory, and memory shared with the program.
  enum class Set : std::uint8_t { Own, Shared };

  TrialWay(const GpuDevice &device, const DescriptorLayout &layout);
  ~TrialWay();
  TrialWay(const TrialWay &) = delete;
  TrialWay &operator=(const TrialWay &) = delete;

  void buffer(Set set, std::uint32_t binding, const BufferPlace &place);
  void image(Set set, std::uint32_t binding, VkImageView view);

  void dispatch(VkCommandBuffer commands, Compute shader, Set set) const;
  /// A triangle over the whole picture, with a color from the own set.
  void draw(VkCommandBuffer commands) const;

private:
  std::unique_ptr<TrialShaders> shaders_;
  std::unique_ptr<TrialSets> sets_;
};

} // namespace switchport::nvn

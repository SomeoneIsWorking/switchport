#pragma once

#include "switchport/nvn/gpu_device.h"

#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace switchport::nvn {

/// Where images are in the graphics card's memory, to name an address in the account of a lost card.
class ImageAddresses {
public:
  explicit ImageAddresses(const GpuDevice &device) : device_(device) {}

  void add(VkImage image, VmaAllocation allocation, bool is_storage, VkExtent3D extent);
  void remove(VkImage image);

  /// The image an address is in, also a freed one, or one whose address has the same lower 32 bits.
  [[nodiscard]] std::optional<std::string> name(VkDeviceAddress address) const;
  /// A line for each image that shaders write.
  [[nodiscard]] std::vector<std::string> describe_written() const;

private:
  struct Place {
    VkDeviceAddress address = 0;
    std::uint64_t bytes = 0;
    VkExtent3D extent{};
    bool is_storage = false;
    bool is_freed = false;
  };
  [[nodiscard]] static std::string describe(const Place &place);
  [[nodiscard]] VkDeviceAddress find_address(VmaAllocation allocation) const;

  const GpuDevice &device_;
  mutable std::mutex mutex_;
  std::unordered_map<VkImage, Place> places_;
  /// The last ones freed.
  std::deque<Place> freed_;
};

} // namespace switchport::nvn

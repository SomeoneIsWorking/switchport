#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/pools.h"
#include "switchport/nvn/trial_ways.h"
#include "switchport/nvn/trial_work.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace switchport::nvn {

/// Small work of each kind on an opened graphics card, with shaders and pictures of its own.
class TrialBench {
public:
  TrialBench(const GpuDevice &device, const DescriptorLayout &layout);
  ~TrialBench();
  TrialBench(const TrialBench &) = delete;
  TrialBench &operator=(const TrialBench &) = delete;

  /// Whether the driver can do the work at all.
  [[nodiscard]] bool can(TrialWork work) const;
  /// Has the card do it; false when that loses the card.
  bool survives(TrialWork work);
  /// Does everything the driver can; the first work that loses the card, or nothing.
  std::optional<TrialWork> lost_with();

private:
  /// An image with its memory and a view of all of it.
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
  };
  /// Memory as the program gets it.
  class ProgramPages {
  public:
    ProgramPages();
    ~ProgramPages();
    ProgramPages(const ProgramPages &) = delete;
    ProgramPages &operator=(const ProgramPages &) = delete;
    [[nodiscard]] std::uint8_t *data() const;

  private:
    std::uint64_t base_;
  };

  [[nodiscard]] Image make_image(
      VkImageType type, VkFormat format, VkExtent3D extent, VkImageCreateFlags flags, VkImageUsageFlags usage) const;
  void make_images();
  void write_descriptors();
  void make_commands();
  void record(TrialWork work);
  void make_writable(VkImage image);
  void draw();

  const GpuDevice &device_;
  std::unique_ptr<TrialWay> way_;
  Image picture_;
  Image volume_;
  GpuBuffer source_;
  GpuBuffer target_;
  ProgramPages pages_;
  std::optional<SharedMemory> shared_;
  VkCommandPool command_pool_ = VK_NULL_HANDLE;
  VkCommandBuffer commands_ = VK_NULL_HANDLE;
  VkFence fence_ = VK_NULL_HANDLE;
};

} // namespace switchport::nvn

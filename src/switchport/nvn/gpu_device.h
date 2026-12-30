#pragma once

#include "switchport/nvn/shader_use.h"

#include <volk.h>

#include <vk_mem_alloc.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace switchport::nvn {

/// Throws `std::runtime_error` naming `what` unless the call succeeded.
void check(VkResult result, const char *what);

/// How the program and the graphics card come to use the same bytes.
enum class SharedPages : std::uint8_t {
  /// Vulkan memory takes the place of the program's pages (VK_EXT_map_memory_placed).
  Placed,
  /// The driver takes the program's own pages (VK_EXT_external_memory_host), where it cannot place memory: on Windows.
  Imported,
  /// They have a copy each, which `PoolCopy` keeps alike.
  None,
};

/// What opening a graphics card asks of its driver.
enum class DriverNeeds : std::uint8_t {
  /// All that the renderer draws with in one of the ways of `ShaderUse`.
  Renderer,
  /// Vulkan 1.3 and the way shaders are used, to try the card with. What else is there is opened as well.
  Trial,
};

/// An extension the renderer looks for.
struct DriverExtension {
  std::string_view name;
  /// What it is for when it is not needed in every case.
  std::string_view use;
  bool present = false;
};

/// The Vulkan device everything here draws with.
class GpuDevice {
public:
  /// Without a `wish` the driver decides how shaders are used.
  explicit GpuDevice(std::span<const char *const> instance_extensions,
                     std::optional<ShaderUse> wish = {},
                     DriverNeeds needs = DriverNeeds::Renderer);
  ~GpuDevice();
  GpuDevice(const GpuDevice &) = delete;
  GpuDevice &operator=(const GpuDevice &) = delete;

  [[nodiscard]] VkInstance instance() const {
    return instance_;
  }
  [[nodiscard]] VkPhysicalDevice physical() const {
    return physical_;
  }
  [[nodiscard]] VkDevice handle() const {
    return device_;
  }
  [[nodiscard]] VkQueue queue() const {
    return queue_;
  }
  [[nodiscard]] std::uint32_t queue_family() const {
    return queue_family_;
  }
  [[nodiscard]] VmaAllocator allocator() const {
    return allocator_;
  }
  [[nodiscard]] const VkPhysicalDeviceLimits &limits() const {
    return limits_;
  }
  [[nodiscard]] const VkPhysicalDeviceDescriptorBufferPropertiesEXT &descriptor_sizes() const {
    return descriptor_;
  }
  [[nodiscard]] ShaderUse shader_use() const {
    return shader_use_;
  }
  [[nodiscard]] SharedPages shared_pages() const {
    return shared_pages_;
  }
  /// The card fetches the program's memory over the bus at every use, so a copy of its own is much faster.
  [[nodiscard]] bool rereads_shared_memory() const {
    return rereads_shared_memory_;
  }
  /// The driver can say why the graphics card was lost (VK_EXT_device_fault).
  [[nodiscard]] bool explains_faults() const {
    return explains_faults_;
  }
  /// The driver can say which command it had reached (VK_NV_device_diagnostic_checkpoints).
  [[nodiscard]] bool marks_commands() const {
    return marks_commands_;
  }
  /// Shaders may use numbers of 64 bits.
  /// Shaders can ask that a number that is none stays what it is, which the console's programs count on.
  [[nodiscard]] bool preserves_nan() const {
    return preserves_nan_;
  }
  [[nodiscard]] bool computes_doubles() const {
    return computes_doubles_;
  }
  [[nodiscard]] std::uint32_t subgroup_size() const {
    return subgroup_size_;
  }
  /// Every extension the renderer looks for, whether the driver has it or not.
  [[nodiscard]] std::vector<DriverExtension> extensions() const;
  [[nodiscard]] VkFormatProperties3 format_properties(VkFormat format) const;
  void wait_idle() const {
    vkDeviceWaitIdle(device_);
  }

private:
  void create_instance(std::span<const char *const> extensions);
  void pick_physical_device(std::optional<ShaderUse> wish, DriverNeeds needs);
  void create_device(DriverNeeds needs);
  void create_allocator();

  VkInstance instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  std::uint32_t queue_family_ = 0;
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkPhysicalDeviceLimits limits_{};
  VkPhysicalDeviceDescriptorBufferPropertiesEXT descriptor_{};
  std::uint32_t subgroup_size_ = 0;
  ShaderUse shader_use_ = ShaderUse::Objects;
  /// The driver fails with shader objects and descriptor buffers together.
  bool avoids_object_buffers_ = false;
  SharedPages shared_pages_ = SharedPages::Placed;
  bool rereads_shared_memory_ = false;
  bool explains_faults_ = false;
  bool marks_commands_ = false;
  bool computes_doubles_ = false;
  bool preserves_nan_ = false;
};

/// A buffer the renderer owns, with its address and, when the CPU can write it, its mapping.
class GpuBuffer {
public:
  enum class Access : std::uint8_t {
    /// Only the GPU touches it.
    Device,
    /// Written by the CPU in order, read by the GPU.
    Upload,
    /// Written by the GPU, read by the CPU.
    Readback,
  };

  GpuBuffer() = default;
  GpuBuffer(const GpuDevice &device, std::uint64_t size, VkBufferUsageFlags usage, Access access);
  ~GpuBuffer();
  GpuBuffer(GpuBuffer &&other) noexcept {
    swap(other);
  }
  GpuBuffer &operator=(GpuBuffer &&other) noexcept {
    swap(other);
    return *this;
  }
  GpuBuffer(const GpuBuffer &) = delete;
  GpuBuffer &operator=(const GpuBuffer &) = delete;

  [[nodiscard]] VkBuffer handle() const {
    return buffer_;
  }
  [[nodiscard]] std::uint64_t size() const {
    return size_;
  }
  [[nodiscard]] VkDeviceAddress address() const {
    return address_;
  }
  [[nodiscard]] std::uint8_t *mapped() const {
    return mapped_;
  }
  explicit operator bool() const {
    return buffer_ != VK_NULL_HANDLE;
  }

private:
  void swap(GpuBuffer &other) noexcept {
    std::swap(device_, other.device_);
    std::swap(buffer_, other.buffer_);
    std::swap(allocation_, other.allocation_);
    std::swap(size_, other.size_);
    std::swap(address_, other.address_);
    std::swap(mapped_, other.mapped_);
  }

  const GpuDevice *device_ = nullptr;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VmaAllocation allocation_ = VK_NULL_HANDLE;
  std::uint64_t size_ = 0;
  VkDeviceAddress address_ = 0;
  std::uint8_t *mapped_ = nullptr;
};

} // namespace switchport::nvn

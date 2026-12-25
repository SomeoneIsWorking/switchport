#pragma once

#include "switchport/nvn/shader_use.h"

#include <volk.h>

#include <vk_mem_alloc.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace switchport::nvn {

/// Throws `std::runtime_error` naming `what` unless the call succeeded.
void check(VkResult result, const char *what);

/// How the program and the graphics card come to use the same bytes.
enum class SharedPages : std::uint8_t {
  /// Vulkan memory takes the place of the program's pages (VK_EXT_map_memory_placed).
  Placed,
  /// The driver takes the program's own pages (VK_EXT_external_memory_host), where it cannot place memory: on Windows.
  Imported,
};

/// The Vulkan device everything here draws with.
class GpuDevice {
public:
  /// Without a `wish` the driver decides how shaders are used.
  explicit GpuDevice(std::span<const char *const> instance_extensions, std::optional<ShaderUse> wish = {});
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
  /// The driver can say why the graphics card was lost (VK_EXT_device_fault).
  [[nodiscard]] bool explains_faults() const {
    return explains_faults_;
  }
  /// The driver can say which command it had reached (VK_NV_device_diagnostic_checkpoints).
  [[nodiscard]] bool marks_commands() const {
    return marks_commands_;
  }
  [[nodiscard]] std::uint32_t subgroup_size() const {
    return subgroup_size_;
  }
  [[nodiscard]] VkFormatProperties3 format_properties(VkFormat format) const;
  void wait_idle() const {
    vkDeviceWaitIdle(device_);
  }

private:
  void create_instance(std::span<const char *const> extensions);
  void pick_physical_device(std::optional<ShaderUse> wish);
  void create_device();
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
  SharedPages shared_pages_ = SharedPages::Placed;
  bool explains_faults_ = false;
  bool marks_commands_ = false;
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

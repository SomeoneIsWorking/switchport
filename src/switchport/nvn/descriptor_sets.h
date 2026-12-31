#pragma once

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/nothing_bound.h"

#include <array>
#include <cstdint>
#include <memory>

namespace switchport::nvn {

/// A part of a buffer; nothing when it has no bytes.
struct BufferPlace {
  VkBuffer buffer = VK_NULL_HANDLE;
  std::uint64_t offset = 0;
  VkDeviceAddress address = 0;
  std::uint64_t size = 0;
};

/// A texture with its sampler, ready to be put into sets.
struct PreparedTexture {
  static constexpr std::size_t kLargestDescriptor = 128;
  VkSampler sampler = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  /// The driver's own form of it, where sets are written as bytes.
  std::array<std::uint8_t, kLargestDescriptor> bytes{};
};

/// Makes and binds the sets of descriptors that shaders read, in the way the device was opened for. A set is written
/// between `begin` and `end` and is good until the batch is sent.
class DescriptorSets {
public:
  enum class Kind : std::uint8_t {
    /// Binding 0 alone.
    Support,
    /// One stage's bindings.
    Stage
  };

  DescriptorSets() = default;
  virtual ~DescriptorSets() = default;
  DescriptorSets(const DescriptorSets &) = delete;
  DescriptorSets &operator=(const DescriptorSets &) = delete;

  /// Changes when the sets made before can no longer be bound with new ones; 0 before the first of a batch.
  [[nodiscard]] virtual std::uint64_t memory() const = 0;
  /// The batch was sent.
  virtual void forget() = 0;

  virtual void begin(Kind kind, std::uint32_t bytes) = 0;
  virtual void buffer(std::uint32_t binding, const BufferPlace &place) = 0;
  virtual void texels(std::uint32_t binding, const BufferPlace &place, VkFormat format) = 0;
  virtual void image(std::uint32_t binding, VkImageView view) = 0;
  /// Once after the texture's view or sampler changed.
  virtual void prepare(PreparedTexture &texture) const = 0;
  virtual void texture(std::uint32_t binding, const PreparedTexture &texture) = 0;
  /// What `bind` knows the set by.
  [[nodiscard]] virtual std::uint64_t end() = 0;

  /// Before the first set after `memory` changed.
  virtual void bind_memory(VkCommandBuffer commands) const = 0;
  virtual void
  bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, std::uint64_t set) const = 0;
};

[[nodiscard]] std::unique_ptr<DescriptorSets> make_descriptor_sets(const GpuDevice &device,
                                                                   const DescriptorLayout &layout,
                                                                   GpuStream &stream,
                                                                   const NothingBound &nothing);

} // namespace switchport::nvn

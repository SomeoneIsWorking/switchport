#pragma once

#include "switchport/nvn/gpu_stream.h"

#include <cstdint>
#include <optional>
#include <unordered_map>

namespace switchport::nvn {

/// What takes the place of a resource the program did not bind. Null handles where the driver takes them; otherwise,
/// with `ShaderUse::Narrow`, small resources full of zeros.
class NothingBound {
public:
  NothingBound(const GpuDevice &device, GpuStream &stream);
  ~NothingBound();
  NothingBound(const NothingBound &) = delete;
  NothingBound &operator=(const NothingBound &) = delete;

  /// Vertices.
  [[nodiscard]] VkBuffer buffer() const {
    return zeros_ ? zeros_->handle() : VK_NULL_HANDLE;
  }
  [[nodiscard]] VkBuffer buffer(VkDescriptorType type) const;
  [[nodiscard]] VkBufferView texels(VkDescriptorType type) const {
    return type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER ? written_texels_ : texels_;
  }
  /// For a texture a shader reads as this `SamplerKind`.
  [[nodiscard]] VkImageView sampled(std::uint16_t kind) {
    return view(kind, false);
  }
  [[nodiscard]] VkImageView storage(std::uint16_t kind) {
    return view(kind, true);
  }

private:
  struct Picture {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
  };
  [[nodiscard]] VkImageView view(std::uint16_t kind, bool storage);
  [[nodiscard]] Picture make(std::uint16_t kind, bool storage);
  [[nodiscard]] VkBufferView make_texels(const GpuBuffer &buffer) const;

  const GpuDevice &device_;
  GpuStream &stream_;
  std::optional<GpuBuffer> zeros_;
  /// Apart from the zeros, since a shader may write there.
  std::optional<GpuBuffer> written_;
  VkBufferView texels_ = VK_NULL_HANDLE;
  VkBufferView written_texels_ = VK_NULL_HANDLE;
  std::unordered_map<std::uint32_t, Picture> pictures_;
};

} // namespace switchport::nvn

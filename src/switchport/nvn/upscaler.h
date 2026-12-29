#pragma once

#include "switchport/nvn/bindings.h"

#include <array>
#include <functional>
#include <memory>

namespace switchport::nvn {

/// Enlarges a picture with FSR 1: one pass that finds edges and one that sharpens.
class Upscaler {
public:
  /// Runs one of the port's own compute shaders, after everything before it.
  using Dispatch = std::function<void(const ShaderVariant &shader,
                                      const std::function<void(DescriptorSets &sets)> &describe,
                                      const std::array<std::uint32_t, 3> &groups)>;

  Upscaler(const GpuDevice &device, GpuStream &stream, ShaderStore &shaders);
  ~Upscaler();
  Upscaler(const Upscaler &) = delete;
  Upscaler &operator=(const Upscaler &) = delete;

  /// The picture at the wanted size, good until the next call; null when the driver refused the shaders.
  const PreparedTexture *enlarge(
      VkImageView picture, VkExtent2D size, VkExtent2D wanted, const DescriptorSets &sets, const Dispatch &dispatch);

private:
  /// What one pass writes.
  struct Result {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    PreparedTexture texture;
  };
  void resize(VkExtent2D size, const DescriptorSets &sets);
  void create(Result &result, const DescriptorSets &sets);
  /// Once the graphics card is done with them.
  void release();
  void run(const ShaderVariant &shader,
           const PreparedTexture &picture,
           const Result &result,
           std::span<const float> constants,
           const Dispatch &dispatch);

  const GpuDevice &device_;
  GpuStream &stream_;
  ShaderStore &shaders_;
  SamplerStore samplers_;
  const SamplerInfo *sampler_;
  std::unique_ptr<ShaderVariant> enlarge_;
  std::unique_ptr<ShaderVariant> sharpen_;
  VkExtent2D size_{};
  Result enlarged_;
  Result sharpened_;
};

} // namespace switchport::nvn

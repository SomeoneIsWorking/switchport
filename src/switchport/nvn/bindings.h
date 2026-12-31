#pragma once

#include "switchport/nvn/commands.h"
#include "switchport/nvn/descriptor_sets.h"
#include "switchport/nvn/frame_sample.h"
#include "switchport/nvn/frame_trace.h"
#include "switchport/nvn/images.h"
#include "switchport/nvn/nothing_bound.h"
#include "switchport/nvn/samplers.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace switchport::nvn {

/// The buffers, textures and images bound to each stage, and the descriptor sets made from them.
class Bindings {
public:
  Bindings(const GpuDevice &device,
           const DescriptorLayout &layout,
           GpuStream &stream,
           NothingBound &nothing,
           PoolStore &pools,
           ImageStore &images,
           ShaderStore &shaders,
           FrameTrace &trace,
           FrameSample &sample);

  void take(const BindBuffers &command);
  void take(const BindHandles &command);
  void take(const SetDescriptorPool &command);
  /// A new command buffer or frame: textures are looked at again.
  void forget();

  struct Stage {
    std::array<NVNbufferRange, 14> uniform{};
    std::array<NVNbufferRange, 16> storage{};
    std::array<std::uint64_t, 32> textures{};
    std::array<std::uint64_t, kImageSlots> images{};
    std::array<std::uint64_t, 128> separate_textures{};
    std::array<std::uint64_t, 32> separate_samplers{};
    bool dirty = true;
    const ShaderVariant *variant = nullptr;
    std::uint64_t set = 0;
  };

  struct Set {
    const ShaderVariant *variant = nullptr;
    /// What `DescriptorSets` knows it by.
    std::uint64_t set = 0;
    bool changed = false;
  };
  /// Picks the stage's translation and brings its descriptor set up to date. Images it reads are ready afterwards.
  Set prepare(NVNshaderStage stage,
              ShaderCode &code,
              const ShaderState &state,
              const std::array<std::uint32_t, 3> &groups = {});
  [[nodiscard]] const DescriptorSets &sets() const {
    return *sets_;
  }
  /// The last binding a shader of the port's own may have: its first texture.
  static constexpr std::uint32_t kLastOwnBinding = 75;
  /// A stage's set for one of the port's own shaders.
  std::uint64_t write_set(const std::function<void(DescriptorSets &sets)> &describe);
  /// The textures a stage has, by slot.
  [[nodiscard]] const std::array<std::uint64_t, 32> &textures(NVNshaderStage stage) const {
    return stages_.at(stage).textures;
  }
  /// Shaders read `texture` where the program bound `handle`, until it is null again.
  void stand_in(std::uint64_t handle, const PreparedTexture *texture);
  /// A set with a uniform buffer alone, for the translator's support buffer.
  std::uint64_t write_support_set(const BufferPlace &buffer);

  [[nodiscard]] const std::array<NVNbufferRange, kVertexStreams> &vertex_buffers() const {
    return vertex_buffers_;
  }
  [[nodiscard]] bool take_vertex_buffers_changed() {
    return std::exchange(vertex_buffers_changed_, false);
  }
  /// The texture and view a handle names, or null.
  [[nodiscard]] const TextureDescriptor *texture(std::uint64_t handle) const;
  [[nodiscard]] const SamplerInfo *sampler(std::uint64_t handle) const;

private:
  class Slots;
  struct CachedDescriptor {
    TextureDescriptor texture{};
    const SamplerInfo *sampler = nullptr;
    std::uint64_t image = 0;
    PreparedTexture prepared;
  };
  struct HandleHash {
    std::size_t operator()(std::uint64_t handle) const {
      return handle * 0x9E3779B97F4A7C15 >> 20;
    }
  };

  void
  describe(Stage &stage, const ShaderVariant &variant, ShaderCode &code, const std::array<std::uint32_t, 3> &groups);
  void describe_uniform(const Stage &stage,
                        const ShaderResource &resource,
                        ShaderCode &code,
                        const std::array<std::uint32_t, 3> &groups);
  void trace_constants(const ShaderCode &code);
  void trace_buffer(std::string_view kind, const ShaderResource &resource, VkDeviceAddress address, std::uint64_t size);
  void describe_storage(const Stage &stage, const ShaderResource &resource, NVNshaderStage which);
  /// Where a texture belongs.
  void describe_nothing(const ShaderResource &resource);
  void describe_texture(const Stage &stage, const ShaderResource &resource);
  void describe_image(const Stage &stage, const ShaderResource &resource);
  void describe_texels(const ShaderResource &resource, const TextureDescriptor &texture);
  [[nodiscard]] std::uint32_t handle_word(const Stage &stage, std::uint32_t buffer, std::uint32_t offset) const;
  [[nodiscard]] std::uint64_t handle_of(const Stage &stage, const ShaderResource &resource) const;
  [[nodiscard]] Transient
  driver_constants(const Stage &stage, NVNshaderStage which, const std::array<std::uint32_t, 3> &groups);
  [[nodiscard]] Transient handle_table(const Stage &stage);
  /// The part of a range that is inside its memory pool.
  /// The buffer behind an address for the draw or dispatch being prepared, which may also write it.
  [[nodiscard]] BufferPlace place(VkDeviceAddress address, std::uint64_t size, bool is_written) const;
  void begin_set(DescriptorSets::Kind kind, std::uint32_t bytes);

  const GpuDevice &device_;
  GpuStream &stream_;
  PoolStore &pools_;
  ImageStore &images_;
  ShaderStore &shaders_;
  FrameTrace &trace_;
  FrameSample &sample_;
  std::unique_ptr<DescriptorSets> sets_;
  SamplerStore samplers_;
  /// Goes with a texture the program bound without one.
  VkSampler no_sampler_;
  /// Of a texture with its sampler only the texture may be left out.
  PreparedTexture null_texture_;
  NothingBound &nothing_;
  std::array<Stage, kStages> stages_{};
  std::array<NVNbufferRange, kVertexStreams> vertex_buffers_{};
  bool vertex_buffers_changed_ = true;
  const TextureDescriptor *texture_pool_ = nullptr;
  const SamplerDescriptor *sampler_pool_ = nullptr;
  std::uint64_t seen_generation_ = 0;
  std::unordered_map<std::uint64_t, CachedDescriptor, HandleHash> cache_;
  /// Of a set for a shader of the port's own, up to its texture.
  std::uint32_t own_set_bytes_;
  std::uint64_t replaced_handle_ = 0;
  const PreparedTexture *stand_in_ = nullptr;
};

} // namespace switchport::nvn

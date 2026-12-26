#pragma once

// NVN objects as the guest holds them. The program allocates each one with its own SDK's size, so a record here must
// fit the smallest known; what does not fit lives in host tables the record points into.

#include "switchport/nvn/texture_layout.h"

#include <nvn.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace switchport::nvn {

class CommandRecorder;
struct Pool;
struct TextureInfo;
struct ProgramInfo;

template <typename Record, typename Guest> Record *record(Guest *object) {
  static_assert(sizeof(Record) <= sizeof(Guest));
  return reinterpret_cast<Record *>(object);
}
template <typename Record, typename Guest> const Record *record(const Guest *object) {
  static_assert(sizeof(Record) <= sizeof(Guest));
  return reinterpret_cast<const Record *>(object);
}

struct DeviceRecord {
  NVNwindowOriginMode origin = NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT;
  NVNdepthMode depth_mode = NVN_DEPTH_MODE_NEAR_IS_MINUS_W;
};

struct PoolBuilderRecord {
  NVNdevice *device = nullptr;
  std::uint8_t *memory = nullptr;
  std::uint64_t size = 0;
  std::uint32_t flags = NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_GPU_CACHED;
};
struct PoolRecord {
  Pool *pool = nullptr;
};

struct BufferBuilderRecord {
  NVNdevice *device = nullptr;
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
  std::uint64_t size = 0;
};
/// Some engines retarget a buffer by storing its offset and size themselves, at 0x18 and 0x20.
struct BufferRecord {
  NVNmemoryPool *pool = nullptr;
  Pool *host_pool = nullptr;
  std::uint64_t reserved = 0;
  std::int64_t offset = 0;
  std::uint64_t size = 0;
};
static_assert(offsetof(BufferRecord, offset) == 0x18 && offsetof(BufferRecord, size) == 0x20);

using Swizzle = std::array<std::uint8_t, 4>;
inline constexpr Swizzle kIdentitySwizzle = {
    NVN_TEXTURE_SWIZZLE_R, NVN_TEXTURE_SWIZZLE_G, NVN_TEXTURE_SWIZZLE_B, NVN_TEXTURE_SWIZZLE_A};

struct TextureBuilderRecord {
  NVNdevice *device = nullptr;
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
  const void *packaged_data = nullptr;
  TextureShape shape;
  Swizzle swizzle = kIdentitySwizzle;
  std::uint8_t reads_stencil = 0;
};
struct TextureRecord {
  TextureInfo *texture = nullptr;
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
};
struct TextureViewRecord {
  enum Set : std::uint8_t { kLevels = 1, kLayers = 2, kFormat = 4, kTarget = 8, kSwizzle = 16, kStencilMode = 32 };
  std::uint8_t set = 0;
  std::uint8_t target = 0;
  std::uint8_t first_level = 0;
  std::uint8_t level_count = 0;
  std::uint16_t format = 0;
  std::uint16_t first_layer = 0;
  std::uint16_t layer_count = 0;
  Swizzle swizzle = kIdentitySwizzle;
  std::uint8_t reads_stencil = 0;
  std::uint8_t reserved = 0;

  bool operator==(const TextureViewRecord &) const = default;

  /// How many of a texture's levels and layers the view has. A count of 0 stands for all from the first on.
  [[nodiscard]] std::uint32_t levels_of(std::uint32_t all) const {
    return (set & kLevels) == 0 ? all : count_of(all, first_level, level_count);
  }
  [[nodiscard]] std::uint32_t layers_of(std::uint32_t all) const {
    return (set & kLayers) == 0 ? all : count_of(all, first_layer, layer_count);
  }

private:
  static std::uint32_t count_of(std::uint32_t all, std::uint32_t first, std::uint32_t count) {
    const std::uint32_t rest = all > first ? all - first : 1;
    return count == 0 ? rest : std::min(count, rest);
  }
};
static_assert(sizeof(TextureViewRecord) == 16);

/// Programs tell samplers apart by their bytes from 8 on, so every field and all padding is written.
struct SamplerState {
  std::uint8_t min_filter = NVN_MIN_FILTER_LINEAR;
  std::uint8_t mag_filter = NVN_MAG_FILTER_LINEAR;
  std::array<std::uint8_t, 3> wrap = {NVN_WRAP_MODE_CLAMP, NVN_WRAP_MODE_CLAMP, NVN_WRAP_MODE_CLAMP};
  std::uint8_t compare_mode = NVN_COMPARE_MODE_NONE;
  std::uint8_t compare_function = NVN_COMPARE_FUNC_LESS;
  std::uint8_t reduction = NVN_SAMPLER_REDUCTION_AVERAGE;
  float min_lod = 0;
  float max_lod = 1000;
  float lod_bias = 0;
  float anisotropy = 1;
  std::array<std::uint32_t, 4> border{};

  bool operator==(const SamplerState &) const = default;
};
struct SamplerBuilderRecord {
  NVNdevice *device = nullptr;
  SamplerState state;
  float lod_snap = 0;
};
struct SamplerRecord {
  std::uint64_t reserved = 0;
  SamplerState state;
};
static_assert(sizeof(SamplerRecord) == 0x30 && offsetof(SamplerRecord, state) == 8);

struct DescriptorPoolRecord {
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
  std::int32_t size = 0;
};

struct ProgramRecord {
  const ProgramInfo *program = nullptr;
};

/// The last fence put in a queue for this sync; 0 before the first.
struct SyncRecord {
  std::uint64_t ticket = 0;
};
struct EventBuilderRecord {
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
};
struct EventRecord {
  NVNmemoryPool *pool = nullptr;
  std::int64_t offset = 0;
  std::uint32_t *value = nullptr;
  std::uint64_t address = 0;
};

inline constexpr std::size_t kMaxWindowTextures = 4;
struct WindowBuilderRecord {
  NVNdevice *device = nullptr;
  void *native_window = nullptr;
  std::array<NVNtexture *, kMaxWindowTextures> textures{};
  std::int32_t texture_count = 0;
  std::int32_t active_count = 0;
  std::int32_t present_interval = 1;
};
struct WindowRecord {
  WindowBuilderRecord setup;
  NVNrectangle crop{};
  std::uint32_t next_texture = 0;
  /// The device's origin when the window was made: later changes leave the window alone.
  bool upper_left = false;
};

struct QueueBuilderRecord {
  NVNdevice *device = nullptr;
  void *memory = nullptr;
  std::uint64_t memory_size = 0;
  std::uint32_t flags = 0;
  enum Size : std::uint8_t { kCommand, kCompute, kControl, kFlushThreshold, kSizeCount };
  std::array<std::uint32_t, kSizeCount> sizes{};
  std::array<bool, kSizeCount> given{};
};
struct QueueRecord {
  NVNdevice *device = nullptr;
};

/// Inlined SDK code writes a flag at 0x10, so nothing is kept there.
struct CommandBufferRecord {
  CommandRecorder *recorder = nullptr;
  NVNdevice *device = nullptr;
  std::uint64_t written_by_guest = 0;
};

struct ColorStateRecord {
  std::uint32_t blend_enable : 8;
  std::uint32_t logic_op : 4;
  std::uint32_t alpha_test : 4;
};
struct ChannelMaskRecord {
  /// Four bits for each target: red is the lowest.
  std::uint32_t mask;
};
struct BlendStateRecord {
  std::uint8_t target : 4;
  std::uint8_t color_equation : 4;
  std::uint8_t source_color;
  std::uint8_t destination_color;
  std::uint8_t source_alpha;
  std::uint8_t destination_alpha;
  std::uint8_t alpha_equation : 4;
  std::uint8_t advanced_overlap : 4;
  std::uint8_t advanced_mode;
  std::uint8_t premultiplied_source : 1;
  std::uint8_t normalized_destination : 1;
};
static_assert(sizeof(BlendStateRecord) == 8);
struct MultisampleRecord {
  std::uint8_t enable = 1;
  std::uint8_t samples = 0;
  std::uint8_t alpha_to_coverage = 0;
  std::uint8_t alpha_to_coverage_dither = 1;
  std::uint8_t raster_samples = 0;
  std::uint8_t coverage_modulation = 0;
  std::uint8_t coverage_to_color = 0;
  std::uint8_t coverage_to_color_output = 0;
  std::uint8_t sample_locations = 0;
  std::uint8_t sample_locations_grid = 0;
};
struct PolygonRecord {
  std::uint8_t cull_face;
  std::uint8_t front_face;
  std::uint8_t mode;
  std::uint8_t offset_enables;
};
struct DepthStencilRecord {
  struct Face {
    std::uint16_t function : 4;
    std::uint16_t fail : 4;
    std::uint16_t depth_fail : 4;
    std::uint16_t depth_pass : 4;
  };
  std::uint8_t depth_test : 1;
  std::uint8_t depth_write : 1;
  std::uint8_t stencil_test : 1;
  std::uint8_t depth_function : 4;
  std::uint8_t reserved;
  Face front;
  Face back;
};
static_assert(sizeof(DepthStencilRecord) == 6);
struct VertexAttributeRecord {
  std::uint32_t format : 8;
  std::uint32_t offset : 19;
  std::uint32_t stream : 5;
};
struct VertexStreamRecord {
  std::uint32_t stride;
  std::uint32_t divisor;
};

} // namespace switchport::nvn

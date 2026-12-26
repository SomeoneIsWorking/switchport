#include "switchport/nvn/driver_context.h"

#include <lucent/log.h>

#include <algorithm>
#include <cstring>

namespace switchport::nvn {

std::uint64_t command_memory_place(const NVNmemoryPool *pool, std::int64_t offset) {
  return reinterpret_cast<std::uint64_t>(record<PoolRecord>(pool)->pool->memory) + static_cast<std::uint64_t>(offset);
}

std::uint64_t descriptor_pool_place(const DescriptorPoolRecord &pool) {
  return command_memory_place(pool.pool, pool.offset);
}

namespace {

constexpr NVNboolean kTrue = 1;
constexpr NVNboolean kFalse = 0;

/// Zeroes a record's place before its fields are set: programs hand over memory with anything in it.
template <typename Record, typename Guest> Record &reset(Guest *object) {
  static_assert(sizeof(Record) <= sizeof(Guest));
  return *new (object) Record();
}

Pool *pool_of(const NVNmemoryPool *pool) {
  return pool == nullptr ? nullptr : record<PoolRecord>(pool)->pool;
}

void note_flush(Pool &pool, std::int64_t offset, std::uint64_t size) {
  pool.note_write(static_cast<std::uint64_t>(offset), size);
}

void add_pools(Functions &f, DriverContext c) {
  f.add("nvnMemoryPoolBuilderSetDefaults", [](NVNmemoryPoolBuilder *builder) {
    NVNdevice *device = record<PoolBuilderRecord>(builder)->device;
    reset<PoolBuilderRecord>(builder).device = device;
  });
  f.add("nvnMemoryPoolBuilderSetDevice", [](NVNmemoryPoolBuilder *builder, NVNdevice *device) {
    record<PoolBuilderRecord>(builder)->device = device;
  });
  f.add("nvnMemoryPoolBuilderSetStorage", [](NVNmemoryPoolBuilder *builder, std::uint8_t *memory, std::uint64_t size) {
    record<PoolBuilderRecord>(builder)->memory = memory;
    record<PoolBuilderRecord>(builder)->size = size;
  });
  f.add("nvnMemoryPoolBuilderSetFlags", [](NVNmemoryPoolBuilder *builder, std::uint32_t flags) {
    record<PoolBuilderRecord>(builder)->flags = flags;
  });
  f.add("nvnMemoryPoolBuilderGetDevice", [](const NVNmemoryPoolBuilder *builder) {
    return record<PoolBuilderRecord>(builder)->device;
  });
  f.add("nvnMemoryPoolBuilderGetMemory", [](const NVNmemoryPoolBuilder *builder) {
    return record<PoolBuilderRecord>(builder)->memory;
  });
  f.add("nvnMemoryPoolBuilderGetSize", [](const NVNmemoryPoolBuilder *builder) {
    return record<PoolBuilderRecord>(builder)->size;
  });
  f.add("nvnMemoryPoolBuilderGetFlags", [](const NVNmemoryPoolBuilder *builder) {
    return record<PoolBuilderRecord>(builder)->flags;
  });

  f.add("nvnMemoryPoolInitialize", [c](NVNmemoryPool *pool, const NVNmemoryPoolBuilder *builder) {
    const auto &from = *record<PoolBuilderRecord>(builder);
    lucent::debug("nvn",
                  "memory pool {:#x}+{:#x} flags {:#x}",
                  reinterpret_cast<std::uint64_t>(from.memory),
                  from.size,
                  from.flags);
    reset<PoolRecord>(pool).pool = c.renderer.pools().create(from.memory, from.size, from.flags);
    return kTrue;
  });
  f.add("nvnMemoryPoolFinalize", [c](NVNmemoryPool *pool) {
    if (Pool *gone = std::exchange(record<PoolRecord>(pool)->pool, nullptr); gone != nullptr) {
      c.renderer.images().pool_gone(*gone);
      c.thread.run_now([c, gone] {
        c.renderer.drain();
        c.renderer.pools().remove(gone);
      });
    }
  });
  f.add("nvnMemoryPoolMap", [](const NVNmemoryPool *pool) -> std::uint8_t * {
    return pool_of(pool)->cpu_visible() ? pool_of(pool)->memory : nullptr;
  });
  f.add("nvnMemoryPoolGetBufferAddress", [c](const NVNmemoryPool *pool) {
    return c.renderer.pools().address(*pool_of(pool));
  });
  f.add("nvnMemoryPoolGetSize", [](const NVNmemoryPool *pool) {
    return pool_of(pool)->size;
  });
  f.add("nvnMemoryPoolGetFlags", [](const NVNmemoryPool *pool) {
    return pool_of(pool)->flags;
  });
  f.add("nvnMemoryPoolMapVirtual", [c](NVNmemoryPool *pool, int count, const MappingRequest *requests) {
    Pool &target = *pool_of(pool);
    c.renderer.pools().map(target, {requests, static_cast<std::size_t>(count)});
    for (int i = 0; i < count; ++i) {
      c.renderer.images().storage_changed(target.identity + static_cast<std::uint64_t>(requests[i].virtual_offset),
                                          requests[i].size);
    }
    return kTrue;
  });
  f.add("nvnMemoryPoolFlushMappedRange", [](const NVNmemoryPool *pool, std::int64_t offset, std::uint64_t size) {
    note_flush(*pool_of(pool), offset, size);
  });
  f.add("nvnMemoryPoolInvalidateMappedRange", [](const NVNmemoryPool *, std::int64_t, std::uint64_t) {});
}

void add_buffers(Functions &f, DriverContext c) {
  f.add("nvnBufferBuilderSetDefaults", [](NVNbufferBuilder *builder) {
    NVNdevice *device = record<BufferBuilderRecord>(builder)->device;
    reset<BufferBuilderRecord>(builder).device = device;
  });
  f.add("nvnBufferBuilderSetDevice", [](NVNbufferBuilder *builder, NVNdevice *device) {
    record<BufferBuilderRecord>(builder)->device = device;
  });
  f.add("nvnBufferBuilderSetStorage",
        [](NVNbufferBuilder *builder, NVNmemoryPool *pool, std::int64_t offset, std::uint64_t size) {
          auto &to = *record<BufferBuilderRecord>(builder);
          to.pool = pool;
          to.offset = offset;
          to.size = size;
        });
  f.add("nvnBufferBuilderGetDevice", [](const NVNbufferBuilder *builder) {
    return record<BufferBuilderRecord>(builder)->device;
  });
  f.add("nvnBufferBuilderGetMemoryPool", [](const NVNbufferBuilder *builder) {
    return record<BufferBuilderRecord>(builder)->pool;
  });
  f.add("nvnBufferBuilderGetMemoryOffset", [](const NVNbufferBuilder *builder) {
    return record<BufferBuilderRecord>(builder)->offset;
  });
  f.add("nvnBufferBuilderGetSize", [](const NVNbufferBuilder *builder) {
    return record<BufferBuilderRecord>(builder)->size;
  });

  f.add("nvnBufferInitialize", [](NVNbuffer *buffer, const NVNbufferBuilder *builder) {
    const auto &from = *record<BufferBuilderRecord>(builder);
    Pool *pool = pool_of(from.pool);
    if (pool == nullptr || (pool->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) != 0) {
      return kFalse;
    }
    auto &to = reset<BufferRecord>(buffer);
    to.pool = from.pool;
    to.host_pool = pool;
    to.offset = from.offset;
    to.size = from.size;
    return kTrue;
  });
  f.add("nvnBufferFinalize", [](NVNbuffer *) {});
  f.add("nvnBufferMap", [](const NVNbuffer *buffer) -> std::uint8_t * {
    const auto &from = *record<BufferRecord>(buffer);
    return from.host_pool->cpu_visible() ? from.host_pool->memory + from.offset : nullptr;
  });
  f.add("nvnBufferGetAddress", [c](const NVNbuffer *buffer) {
    const auto &from = *record<BufferRecord>(buffer);
    return c.renderer.pools().address(*from.host_pool) + static_cast<std::uint64_t>(from.offset);
  });
  f.add("nvnBufferGetMemoryPool", [](const NVNbuffer *buffer) {
    return record<BufferRecord>(buffer)->pool;
  });
  f.add("nvnBufferGetMemoryOffset", [](const NVNbuffer *buffer) {
    return record<BufferRecord>(buffer)->offset;
  });
  f.add("nvnBufferGetSize", [](const NVNbuffer *buffer) {
    return record<BufferRecord>(buffer)->size;
  });
  f.add("nvnBufferGetDebugID", [](const NVNbuffer *buffer) {
    return reinterpret_cast<std::uint64_t>(buffer);
  });
  f.add("nvnBufferFlushMappedRange", [](const NVNbuffer *buffer, std::int64_t offset, std::uint64_t size) {
    const auto &from = *record<BufferRecord>(buffer);
    note_flush(*from.host_pool, from.offset + offset, size);
  });
  f.add("nvnBufferInvalidateMappedRange", [](const NVNbuffer *, std::int64_t, std::uint64_t) {});
}

/// A field of the builder's shape with its setter, and getters on the builder and the texture.
template <auto Field> void add_shape_field(Functions &f, const std::string &name) {
  f.add("nvnTextureBuilderSet" + name, [](NVNtextureBuilder *builder, std::int64_t value) {
    auto &field = record<TextureBuilderRecord>(builder)->shape.*Field;
    field = static_cast<std::remove_reference_t<decltype(field)>>(value & 0xFFFFFFFF);
  });
  f.add("nvnTextureBuilderGet" + name, [](const NVNtextureBuilder *builder) {
    return static_cast<std::int64_t>(record<TextureBuilderRecord>(builder)->shape.*Field);
  });
  f.add("nvnTextureGet" + name, [](const NVNtexture *texture) {
    return static_cast<std::int64_t>(record<TextureRecord>(texture)->texture->shape.*Field);
  });
}

std::uint64_t compression_area(const TextureShape &shape) {
  // Never none: programs give an empty area the place of a live one.
  const std::uint64_t tiles =
      std::uint64_t{(shape.width + 31) / 32} * ((shape.height + 31) / 32) * std::max(shape.depth, 1U);
  return std::max<std::uint64_t>((tiles * 8 + 0xFF) & ~0xFFULL, 0x100);
}

std::int64_t view_offset(const TextureLayout &layout, const NVNtextureView *view) {
  if (view == nullptr) {
    return 0;
  }
  const auto &from = *record<TextureViewRecord>(view);
  std::uint64_t offset = (from.set & TextureViewRecord::kLevels) != 0 ? layout.level_offset(from.first_level) : 0;
  if ((from.set & TextureViewRecord::kLayers) != 0) {
    offset += from.first_layer * layout.layer_size();
  }
  return static_cast<std::int64_t>(offset);
}

void write_swizzle(const Swizzle &swizzle, int *r, int *g, int *b, int *a) {
  *r = swizzle[0];
  *g = swizzle[1];
  *b = swizzle[2];
  *a = swizzle[3];
}
Swizzle read_swizzle(int r, int g, int b, int a) {
  return {static_cast<std::uint8_t>(r),
          static_cast<std::uint8_t>(g),
          static_cast<std::uint8_t>(b),
          static_cast<std::uint8_t>(a)};
}

void add_texture_builder(Functions &f) {
  const auto shape = [](NVNtextureBuilder *builder) -> TextureShape & {
    return record<TextureBuilderRecord>(builder)->shape;
  };
  const auto layout = [](const NVNtextureBuilder *builder) {
    return TextureLayout(record<TextureBuilderRecord>(builder)->shape);
  };
  f.add("nvnTextureBuilderSetDefaults", [](NVNtextureBuilder *builder) {
    NVNdevice *device = record<TextureBuilderRecord>(builder)->device;
    reset<TextureBuilderRecord>(builder).device = device;
  });
  f.add("nvnTextureBuilderSetDevice", [](NVNtextureBuilder *builder, NVNdevice *device) {
    record<TextureBuilderRecord>(builder)->device = device;
  });
  f.add("nvnTextureBuilderGetDevice", [](const NVNtextureBuilder *builder) {
    return record<TextureBuilderRecord>(builder)->device;
  });
  add_shape_field<&TextureShape::target>(f, "Target");
  add_shape_field<&TextureShape::format>(f, "Format");
  add_shape_field<&TextureShape::flags>(f, "Flags");
  add_shape_field<&TextureShape::samples>(f, "Samples");
  add_shape_field<&TextureShape::width>(f, "Width");
  add_shape_field<&TextureShape::height>(f, "Height");
  add_shape_field<&TextureShape::depth>(f, "Depth");
  add_shape_field<&TextureShape::levels>(f, "Levels");
  add_shape_field<&TextureShape::stride>(f, "Stride");
  f.add("nvnTextureBuilderSetSize1D", [shape](NVNtextureBuilder *builder, std::uint32_t width) {
    shape(builder).width = width;
    shape(builder).height = 1;
    shape(builder).depth = 1;
  });
  f.add("nvnTextureBuilderSetSize2D", [shape](NVNtextureBuilder *builder, std::uint32_t width, std::uint32_t height) {
    shape(builder).width = width;
    shape(builder).height = height;
    shape(builder).depth = 1;
  });
  f.add("nvnTextureBuilderSetSize3D",
        [shape](NVNtextureBuilder *builder, std::uint32_t width, std::uint32_t height, std::uint32_t depth) {
          shape(builder).width = width;
          shape(builder).height = height;
          shape(builder).depth = depth;
        });
  f.add("nvnTextureBuilderSetSwizzle", [](NVNtextureBuilder *builder, int r, int g, int b, int a) {
    record<TextureBuilderRecord>(builder)->swizzle = read_swizzle(r, g, b, a);
  });
  f.add("nvnTextureBuilderGetSwizzle", [](const NVNtextureBuilder *builder, int *r, int *g, int *b, int *a) {
    write_swizzle(record<TextureBuilderRecord>(builder)->swizzle, r, g, b, a);
  });
  f.add("nvnTextureBuilderSetDepthStencilMode", [](NVNtextureBuilder *builder, std::uint32_t mode) {
    record<TextureBuilderRecord>(builder)->reads_stencil = static_cast<std::uint8_t>(mode);
  });
  f.add("nvnTextureBuilderGetDepthStencilMode", [](const NVNtextureBuilder *builder) {
    return std::uint32_t{record<TextureBuilderRecord>(builder)->reads_stencil};
  });
  f.add("nvnTextureBuilderSetStorage", [](NVNtextureBuilder *builder, NVNmemoryPool *pool, std::int64_t offset) {
    record<TextureBuilderRecord>(builder)->pool = pool;
    record<TextureBuilderRecord>(builder)->offset = offset;
  });
  f.add("nvnTextureBuilderGetMemoryPool", [](const NVNtextureBuilder *builder) {
    return record<TextureBuilderRecord>(builder)->pool;
  });
  f.add("nvnTextureBuilderGetMemoryOffset", [](const NVNtextureBuilder *builder) {
    return record<TextureBuilderRecord>(builder)->offset;
  });
  f.add("nvnTextureBuilderSetPackagedTextureData", [](NVNtextureBuilder *builder, const void *data) {
    record<TextureBuilderRecord>(builder)->packaged_data = data;
  });
  f.add("nvnTextureBuilderGetPackagedTextureData", [](const NVNtextureBuilder *builder) {
    return record<TextureBuilderRecord>(builder)->packaged_data;
  });
  f.add("nvnTextureBuilderSetPackagedTextureLayout",
        [shape](NVNtextureBuilder *builder, const NVNpackagedTextureLayout *packaged) {
          shape(builder).packaged =
              packaged == nullptr ? 0 : (packaged->layout[0] | (packaged->layout[1] & 0xFU) << 8) + 1;
        });
  f.add("nvnTextureBuilderSetGLTextureName", [](NVNtextureBuilder *, std::uint32_t) {});
  f.add("nvnTextureBuilderGetGLTextureName", [](const NVNtextureBuilder *) {
    return 0U;
  });
  f.add("nvnTextureBuilderGetStorageSize", [layout](const NVNtextureBuilder *builder) {
    return layout(builder).size();
  });
  f.add("nvnTextureBuilderGetStorageAlignment", [layout](const NVNtextureBuilder *builder) {
    return std::uint64_t{layout(builder).alignment()};
  });
  f.add("nvnTextureBuilderGetStorageClass", [](const NVNtextureBuilder *builder) {
    return storage_class(record<TextureBuilderRecord>(builder)->shape);
  });
  f.add("nvnTextureBuilderGetRawStorageClass", [](const NVNtextureBuilder *) {
    return 1;
  });
  f.add("nvnTextureBuilderGetZCullStorageSize", [](const NVNtextureBuilder *builder) {
    return compression_area(record<TextureBuilderRecord>(builder)->shape);
  });
  f.add("nvnTextureBuilderGetViewOffset", [layout](const NVNtextureBuilder *builder, const NVNtextureView *view) {
    return view_offset(layout(builder), view);
  });
  f.add("nvnTextureBuilderGetSparseTileLayout", [](const NVNtextureBuilder *builder, NVNtextureSparseTileLayout *out) {
    *out = TextureLayout(record<TextureBuilderRecord>(builder)->shape).sparse_tiles();
  });
}

/// Copies texels between a texture's storage and plain rows of the program's.
void copy_texels(const NVNtexture *texture,
                 const NVNtextureView *view,
                 const NVNcopyRegion *region,
                 std::uint8_t *data,
                 std::int64_t row,
                 std::int64_t image,
                 bool write) {
  TextureInfo &what = *record<TextureRecord>(texture)->texture;
  Pool *pool = what.pool;
  if (pool == nullptr || pool->memory == nullptr) {
    lucent::error("nvn", "the program copies texels of a texture without memory of its own");
    return;
  }
  const FormatInfo &format = format_info(what.shape.format);
  const std::uint32_t level =
      view != nullptr && (record<TextureViewRecord>(view)->set & TextureViewRecord::kLevels) != 0
          ? record<TextureViewRecord>(view)->first_level
          : 0;
  const std::uint32_t first_layer =
      view != nullptr && (record<TextureViewRecord>(view)->set & TextureViewRecord::kLayers) != 0
          ? record<TextureViewRecord>(view)->first_layer
          : 0;
  const auto width = static_cast<std::uint32_t>(region->width);
  const auto height = static_cast<std::uint32_t>(std::max(region->height, 1));
  const auto depth = static_cast<std::uint32_t>(std::max(region->depth, 1));
  const std::size_t row_bytes =
      row != 0 ? static_cast<std::size_t>(row)
               : std::size_t{(width + format.block_width - 1U) / format.block_width} * format.block_bytes;
  const std::size_t slice_bytes = image != 0 ? static_cast<std::size_t>(image)
                                             : row_bytes * ((height + format.block_height - 1U) / format.block_height);
  std::uint8_t *storage = pool->memory + what.offset;
  const auto copy = [&](std::uint32_t layer, const Region &part, const TextureLayout::Rows &rows) {
    if (write) {
      what.layout.write(storage, level, layer, part, rows);
    } else {
      what.layout.read(storage, level, layer, part, rows);
    }
  };
  Region part{.x = static_cast<std::uint32_t>(region->xoffset),
              .y = static_cast<std::uint32_t>(region->yoffset),
              .z = 0,
              .width = width,
              .height = height,
              .depth = 1};
  if (what.shape.dimensions() == 3) {
    part.z = static_cast<std::uint32_t>(region->zoffset);
    part.depth = depth;
    copy(0, part, {.data = data, .row_bytes = row_bytes, .slice_bytes = slice_bytes});
  } else {
    for (std::uint32_t i = 0; i < depth; ++i) {
      copy(first_layer + static_cast<std::uint32_t>(region->zoffset) + i,
           part,
           {.data = data + i * slice_bytes, .row_bytes = row_bytes, .slice_bytes = slice_bytes});
    }
  }
  if (write) {
    pool->note_write(what.offset, what.layout.size());
    ++what.revision;
  }
}

void add_textures(Functions &f, DriverContext c) {
  const auto info = [](const NVNtexture *texture) -> TextureInfo & {
    return *record<TextureRecord>(texture)->texture;
  };
  f.add("nvnTextureInitialize", [c](NVNtexture *texture, const NVNtextureBuilder *builder) {
    const auto &from = *record<TextureBuilderRecord>(builder);
    Pool *pool = pool_of(from.pool);
    if (pool == nullptr) {
      return kFalse;
    }
    auto &to = reset<TextureRecord>(texture);
    to.pool = from.pool;
    to.offset = from.offset;
    to.texture = c.renderer.images().intern(
        from.shape, from.swizzle, from.reads_stencil, *pool, static_cast<std::uint64_t>(from.offset));
    if (from.packaged_data != nullptr && pool->memory != nullptr) {
      std::memcpy(pool->memory + from.offset, from.packaged_data, to.texture->layout.size());
      pool->note_write(static_cast<std::uint64_t>(from.offset), to.texture->layout.size());
    }
    return kTrue;
  });
  f.add("nvnTextureFinalize", [](NVNtexture *texture) {
    if (TextureInfo *gone = std::exchange(record<TextureRecord>(texture)->texture, nullptr); gone != nullptr) {
      gone->pool = nullptr;
    }
  });
  f.add("nvnTextureGetMemoryPool", [](const NVNtexture *texture) {
    return record<TextureRecord>(texture)->pool;
  });
  f.add("nvnTextureGetMemoryOffset", [](const NVNtexture *texture) {
    return record<TextureRecord>(texture)->offset;
  });
  f.add("nvnTextureGetStorageSize", [info](const NVNtexture *texture) {
    return info(texture).layout.size();
  });
  f.add("nvnTextureGetStorageClass", [info](const NVNtexture *texture) {
    return storage_class(info(texture).shape);
  });
  f.add("nvnTextureGetRawStorageClass", [](const NVNtexture *) {
    return 1;
  });
  f.add("nvnTextureGetZCullStorageSize", [info](const NVNtexture *texture) {
    return compression_area(info(texture).shape);
  });
  f.add("nvnTextureGetViewOffset", [info](const NVNtexture *texture, const NVNtextureView *view) {
    return view_offset(info(texture).layout, view);
  });
  f.add("nvnTextureGetSparseTileLayout", [info](const NVNtexture *texture, NVNtextureSparseTileLayout *out) {
    *out = info(texture).layout.sparse_tiles();
  });
  f.add("nvnTextureGetSwizzle", [info](const NVNtexture *texture, int *r, int *g, int *b, int *a) {
    write_swizzle(info(texture).swizzle, r, g, b, a);
  });
  f.add("nvnTextureGetDepthStencilMode", [info](const NVNtexture *texture) {
    return std::uint32_t{info(texture).reads_stencil};
  });
  f.add("nvnTextureGetTextureAddress", [info](const NVNtexture *texture) {
    return info(texture).storage;
  });
  f.add("nvnTextureGetDebugID", [info](const NVNtexture *texture) {
    return reinterpret_cast<std::uint64_t>(&info(texture));
  });
  f.add("nvnTextureCompare", [info](const NVNtexture *a, const NVNtexture *b) -> NVNboolean {
    return &info(a) == &info(b) ? kTrue : kFalse;
  });
  f.add("nvnTextureFlushTexels", [info](const NVNtexture *texture, const NVNtextureView *, const NVNcopyRegion *) {
    ++info(texture).revision;
  });
  f.add("nvnTextureInvalidateTexels", [](const NVNtexture *, const NVNtextureView *, const NVNcopyRegion *) {});
  f.add("nvnTextureWriteTexels",
        [](const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region, std::uint8_t *data) {
          copy_texels(texture, view, region, data, 0, 0, true);
        });
  f.add("nvnTextureWriteTexelsStrided",
        [](const NVNtexture *texture,
           const NVNtextureView *view,
           const NVNcopyRegion *region,
           std::uint8_t *data,
           std::int64_t row,
           std::int64_t image) {
          copy_texels(texture, view, region, data, row, image, true);
        });
  f.add("nvnTextureReadTexels",
        [](const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region, std::uint8_t *data) {
          copy_texels(texture, view, region, data, 0, 0, false);
        });
  f.add("nvnTextureReadTexelsStrided",
        [](const NVNtexture *texture,
           const NVNtextureView *view,
           const NVNcopyRegion *region,
           std::uint8_t *data,
           std::int64_t row,
           std::int64_t image) {
          copy_texels(texture, view, region, data, row, image, false);
        });
}

void add_views(Functions &f) {
  const auto change = [](NVNtextureView *view, TextureViewRecord::Set bit) -> TextureViewRecord & {
    auto &to = *record<TextureViewRecord>(view);
    to.set |= bit;
    return to;
  };
  const auto has = [](const NVNtextureView *view, TextureViewRecord::Set bit) -> NVNboolean {
    return (record<TextureViewRecord>(view)->set & bit) != 0 ? kTrue : kFalse;
  };
  f.add("nvnTextureViewSetDefaults", [](NVNtextureView *view) {
    reset<TextureViewRecord>(view);
  });
  f.add("nvnTextureViewSetLevels", [change](NVNtextureView *view, int first, int count) {
    auto &to = change(view, TextureViewRecord::kLevels);
    to.first_level = static_cast<std::uint8_t>(first);
    to.level_count = static_cast<std::uint8_t>(count);
  });
  f.add("nvnTextureViewSetLayers", [change](NVNtextureView *view, int first, int count) {
    auto &to = change(view, TextureViewRecord::kLayers);
    to.first_layer = static_cast<std::uint16_t>(first);
    to.layer_count = static_cast<std::uint16_t>(count);
  });
  f.add("nvnTextureViewSetFormat", [change](NVNtextureView *view, int format) {
    change(view, TextureViewRecord::kFormat).format = static_cast<std::uint16_t>(format);
  });
  f.add("nvnTextureViewSetTarget", [change](NVNtextureView *view, int target) {
    change(view, TextureViewRecord::kTarget).target = static_cast<std::uint8_t>(target);
  });
  f.add("nvnTextureViewSetSwizzle", [change](NVNtextureView *view, int r, int g, int b, int a) {
    change(view, TextureViewRecord::kSwizzle).swizzle = read_swizzle(r, g, b, a);
  });
  f.add("nvnTextureViewSetDepthStencilMode", [change](NVNtextureView *view, int mode) {
    change(view, TextureViewRecord::kStencilMode).reads_stencil = static_cast<std::uint8_t>(mode);
  });
  f.add("nvnTextureViewGetLevels", [has](const NVNtextureView *view, int *first, int *count) {
    *first = record<TextureViewRecord>(view)->first_level;
    *count = record<TextureViewRecord>(view)->level_count;
    return has(view, TextureViewRecord::kLevels);
  });
  f.add("nvnTextureViewGetLayers", [has](const NVNtextureView *view, int *first, int *count) {
    *first = record<TextureViewRecord>(view)->first_layer;
    *count = record<TextureViewRecord>(view)->layer_count;
    return has(view, TextureViewRecord::kLayers);
  });
  f.add("nvnTextureViewGetFormat", [has](const NVNtextureView *view, int *format) {
    *format = record<TextureViewRecord>(view)->format;
    return has(view, TextureViewRecord::kFormat);
  });
  f.add("nvnTextureViewGetTarget", [has](const NVNtextureView *view, int *target) {
    *target = record<TextureViewRecord>(view)->target;
    return has(view, TextureViewRecord::kTarget);
  });
  f.add("nvnTextureViewGetSwizzle", [has](const NVNtextureView *view, int *r, int *g, int *b, int *a) {
    write_swizzle(record<TextureViewRecord>(view)->swizzle, r, g, b, a);
    return has(view, TextureViewRecord::kSwizzle);
  });
  f.add("nvnTextureViewGetDepthStencilMode", [has](const NVNtextureView *view, int *mode) {
    *mode = record<TextureViewRecord>(view)->reads_stencil;
    return has(view, TextureViewRecord::kStencilMode);
  });
  f.add("nvnTextureViewCompare", [](const NVNtextureView *a, const NVNtextureView *b) -> NVNboolean {
    return *record<TextureViewRecord>(a) == *record<TextureViewRecord>(b) ? kTrue : kFalse;
  });
}

/// The getters samplers and their builders share.
template <typename Record, typename Guest> void add_sampler_getters(Functions &f, const std::string &prefix) {
  const auto state = [](const Guest *object) -> const SamplerState & {
    return record<Record>(object)->state;
  };
  f.add(prefix + "GetMinMagFilter", [state](const Guest *object, int *min, int *mag) {
    *min = state(object).min_filter;
    *mag = state(object).mag_filter;
  });
  f.add(prefix + "GetWrapMode", [state](const Guest *object, int *s, int *t, int *r) {
    *s = state(object).wrap[0];
    *t = state(object).wrap[1];
    *r = state(object).wrap[2];
  });
  f.add(prefix + "GetLodClamp", [state](const Guest *object, float *min, float *max) {
    *min = state(object).min_lod;
    *max = state(object).max_lod;
  });
  f.add(prefix + "GetLodBias", [state](const Guest *object) {
    return state(object).lod_bias;
  });
  f.add(prefix + "GetCompare", [state](const Guest *object, int *mode, int *function) {
    *mode = state(object).compare_mode;
    *function = state(object).compare_function;
  });
  f.add(prefix + "GetMaxAnisotropy", [state](const Guest *object) {
    return state(object).anisotropy;
  });
  f.add(prefix + "GetReductionFilter", [state](const Guest *object) {
    return std::uint32_t{state(object).reduction};
  });
  for (const auto *suffix : {"", "i", "ui"}) {
    f.add(prefix + "GetBorderColor" + suffix, [state](const Guest *object, void *color) {
      std::memcpy(color, state(object).border.data(), sizeof(SamplerState::border));
    });
  }
}

void add_samplers(Functions &f, DriverContext c) {
  const auto state = [](NVNsamplerBuilder *builder) -> SamplerState & {
    return record<SamplerBuilderRecord>(builder)->state;
  };
  f.add("nvnSamplerBuilderSetDefaults", [](NVNsamplerBuilder *builder) {
    NVNdevice *device = record<SamplerBuilderRecord>(builder)->device;
    reset<SamplerBuilderRecord>(builder).device = device;
  });
  f.add("nvnSamplerBuilderSetDevice", [](NVNsamplerBuilder *builder, NVNdevice *device) {
    record<SamplerBuilderRecord>(builder)->device = device;
  });
  f.add("nvnSamplerBuilderGetDevice", [](const NVNsamplerBuilder *builder) {
    return record<SamplerBuilderRecord>(builder)->device;
  });
  f.add("nvnSamplerBuilderSetMinMagFilter", [state](NVNsamplerBuilder *builder, int min, int mag) {
    state(builder).min_filter = static_cast<std::uint8_t>(min);
    state(builder).mag_filter = static_cast<std::uint8_t>(mag);
  });
  f.add("nvnSamplerBuilderSetWrapMode", [state](NVNsamplerBuilder *builder, int s, int t, int r) {
    state(builder).wrap = {static_cast<std::uint8_t>(s), static_cast<std::uint8_t>(t), static_cast<std::uint8_t>(r)};
  });
  f.add("nvnSamplerBuilderSetLodClamp", [state](NVNsamplerBuilder *builder, float min, float max) {
    state(builder).min_lod = min;
    state(builder).max_lod = max;
  });
  f.add("nvnSamplerBuilderSetLodBias", [state](NVNsamplerBuilder *builder, float bias) {
    state(builder).lod_bias = bias;
  });
  f.add("nvnSamplerBuilderSetCompare", [state](NVNsamplerBuilder *builder, int mode, int function) {
    state(builder).compare_mode = static_cast<std::uint8_t>(mode);
    state(builder).compare_function = static_cast<std::uint8_t>(function);
  });
  f.add("nvnSamplerBuilderSetMaxAnisotropy", [state](NVNsamplerBuilder *builder, float value) {
    state(builder).anisotropy = value;
  });
  f.add("nvnSamplerBuilderSetReductionFilter", [state](NVNsamplerBuilder *builder, int mode) {
    state(builder).reduction = static_cast<std::uint8_t>(mode);
  });
  f.add("nvnSamplerBuilderSetLodSnap", [](NVNsamplerBuilder *builder, float snap) {
    record<SamplerBuilderRecord>(builder)->lod_snap = snap;
  });
  f.add("nvnSamplerBuilderGetLodSnap", [](const NVNsamplerBuilder *builder) {
    return record<SamplerBuilderRecord>(builder)->lod_snap;
  });
  for (const auto *suffix : {"", "i", "ui"}) {
    f.add(std::string("nvnSamplerBuilderSetBorderColor") + suffix,
          [state](NVNsamplerBuilder *builder, const void *color) {
            std::memcpy(state(builder).border.data(), color, sizeof(SamplerState::border));
          });
  }
  add_sampler_getters<SamplerBuilderRecord, NVNsamplerBuilder>(f, "nvnSamplerBuilder");
  add_sampler_getters<SamplerRecord, NVNsampler>(f, "nvnSampler");
  f.add("nvnSamplerInitialize", [](NVNsampler *sampler, const NVNsamplerBuilder *builder) {
    reset<SamplerRecord>(sampler).state = record<SamplerBuilderRecord>(builder)->state;
    return kTrue;
  });
  f.add("nvnSamplerFinalize", [](NVNsampler *) {});
  f.add("nvnSamplerCompare", [](const NVNsampler *a, const NVNsampler *b) -> NVNboolean {
    return record<SamplerRecord>(a)->state == record<SamplerRecord>(b)->state ? kTrue : kFalse;
  });
  f.add("nvnSamplerGetDebugID", [](const NVNsampler *sampler) {
    return reinterpret_cast<std::uint64_t>(sampler);
  });
  const auto store = [c](const NVNsamplerPool *pool, int id, const SamplerState &from) {
    auto *slots = reinterpret_cast<SamplerDescriptor *>(
        descriptor_pool_place(*record<DescriptorPoolRecord>(pool))); // NOLINT(performance-no-int-to-ptr)
    slots[id].sampler = c.samplers.intern(from);
  };
  f.add("nvnSamplerPoolRegisterSampler", [store](const NVNsamplerPool *pool, int id, const NVNsampler *sampler) {
    store(pool, id, record<SamplerRecord>(sampler)->state);
  });
  f.add("nvnSamplerPoolRegisterSamplerBuilder",
        [store](const NVNsamplerPool *pool, int id, const NVNsamplerBuilder *builder) {
          store(pool, id, record<SamplerBuilderRecord>(builder)->state);
        });
}

template <typename Guest> void add_descriptor_pool(Functions &f, const std::string &prefix) {
  f.add(prefix + "Initialize", [](Guest *pool, NVNmemoryPool *memory, std::int64_t offset, int size) {
    auto &to = reset<DescriptorPoolRecord>(pool);
    to.pool = memory;
    to.offset = offset;
    to.size = size;
    std::memset(reinterpret_cast<void *>(descriptor_pool_place(to)),
                0,
                static_cast<std::size_t>(size) * sizeof(TextureDescriptor)); // NOLINT(performance-no-int-to-ptr)
    return kTrue;
  });
  f.add(prefix + "Finalize", [](Guest *) {});
  f.add(prefix + "GetMemoryPool", [](const Guest *pool) {
    return record<DescriptorPoolRecord>(pool)->pool;
  });
  f.add(prefix + "GetMemoryOffset", [](const Guest *pool) {
    return record<DescriptorPoolRecord>(pool)->offset;
  });
  f.add(prefix + "GetSize", [](const Guest *pool) {
    return record<DescriptorPoolRecord>(pool)->size;
  });
}

void add_descriptor_pools(Functions &f) {
  add_descriptor_pool<NVNtexturePool>(f, "nvnTexturePool");
  add_descriptor_pool<NVNsamplerPool>(f, "nvnSamplerPool");
  const auto store = [](const NVNtexturePool *pool, int id, const NVNtexture *texture, const NVNtextureView *view) {
    auto *slots = reinterpret_cast<TextureDescriptor *>(
        descriptor_pool_place(*record<DescriptorPoolRecord>(pool))); // NOLINT(performance-no-int-to-ptr)
    slots[id] = {.texture = record<TextureRecord>(texture)->texture,
                 .view = view == nullptr ? TextureViewRecord{} : *record<TextureViewRecord>(view),
                 .reserved = 0};
  };
  f.add("nvnTexturePoolRegisterTexture", store);
  f.add("nvnTexturePoolRegisterImage", store);
}

struct ShaderDataExt {
  std::uint64_t code;
  const std::uint8_t *control;
  std::uint64_t reserved;
};

void add_programs(Functions &f, DriverContext c) {
  const auto set_shaders =
      [c](NVNprogram *program, int count, const auto *stages, const auto code_of, const auto control_of) -> NVNboolean {
    ProgramInfo info;
    bool complete = true;
    for (int i = 0; i < count; ++i) {
      const std::uint8_t *control = control_of(stages[i]);
      const std::uint8_t *code = c.renderer.pools().memory(code_of(stages[i]), shader_code_bytes(control));
      ShaderCode *stage = c.renderer.shaders().intern(control, code);
      if (stage == nullptr) {
        complete = false;
        continue;
      }
      info.stages.at(stage->stage) = stage;
    }
    record<ProgramRecord>(program)->program = c.renderer.shaders().add_program(info);
    return complete ? kTrue : kFalse;
  };
  f.add("nvnProgramInitialize", [](NVNprogram *program, NVNdevice *) {
    reset<ProgramRecord>(program);
    return kTrue;
  });
  f.add("nvnProgramFinalize", [](NVNprogram *) {});
  f.add("nvnProgramSetShaders", [set_shaders](NVNprogram *program, int count, const NVNshaderData *stages) {
    return set_shaders(
        program,
        count,
        stages,
        [](const NVNshaderData &stage) {
          return stage.data;
        },
        [](const NVNshaderData &stage) {
          return static_cast<const std::uint8_t *>(stage.control);
        });
  });
  f.add("nvnProgramSetShadersExt", [set_shaders](NVNprogram *program, int count, const ShaderDataExt *stages) {
    return set_shaders(
        program,
        count,
        stages,
        [](const ShaderDataExt &stage) {
          return stage.code;
        },
        [](const ShaderDataExt &stage) {
          return stage.control;
        });
  });
  f.add("nvnProgramSetSubroutineLinkage", [](NVNprogram *, int, const void *) {
    return kFalse;
  });
  f.add("nvnProgramSetSampleShading", [](NVNprogram *, int) {
    return kTrue;
  });
  f.add("nvnProgramGetSubtileSize", [](const NVNprogram *) {
    return 0;
  });
}

} // namespace

void add_resource_functions(Functions &functions, DriverContext context) {
  add_pools(functions, context);
  add_buffers(functions, context);
  add_texture_builder(functions);
  add_textures(functions, context);
  add_views(functions);
  add_samplers(functions, context);
  add_descriptor_pools(functions);
  add_programs(functions, context);
  for (const auto *name : {"MemoryPool", "Buffer", "Texture", "Sampler", "TexturePool", "SamplerPool", "Program"}) {
    functions.add(std::string("nvn") + name + "SetDebugLabel", [](void *, const char *) {});
  }
}

} // namespace switchport::nvn

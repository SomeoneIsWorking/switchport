// The layout rules follow deko3d's dk_image.cpp (zlib licence, Copyright (C) 2018-2020 fincs) and nxnative's
// nvn_tex.c (MIT licence), which measured where NVN's driver differs.
#include "switchport/nvn/texture_layout.h"

#include <algorithm>
#include <cstring>

namespace switchport::nvn {

namespace {

constexpr std::uint32_t kGobBytes = 512;
constexpr std::uint32_t kGobWidth = 64;
constexpr std::uint32_t kGobRows = 8;
constexpr std::uint32_t kSparseTileBytes = 0x10000;

constexpr std::uint32_t divide_up(std::uint32_t value, std::uint32_t unit) {
    return (value + unit - 1) / unit;
}
constexpr std::uint64_t align_up(std::uint64_t value, std::uint64_t unit) {
    return (value + unit - 1) / unit * unit;
}
constexpr std::uint32_t level_size(std::uint32_t size, std::uint32_t level) {
    return std::max(size >> level, 1U);
}
constexpr unsigned block_log2(std::uint32_t gobs) {
    return gobs >= 16 ? 4 : gobs >= 8 ? 3 : gobs >= 4 ? 2 : gobs >= 2 ? 1 : 0;
}
/// A level smaller than half a block uses smaller blocks.
constexpr unsigned shrink_block(unsigned log2, std::uint32_t unit, std::uint32_t size) {
    while (log2 > 0 && (unit << (log2 - 1)) >= size) {
        --log2;
    }
    return log2;
}

struct SampleGrid {
    std::uint32_t x = 1;
    std::uint32_t y = 1;
};
constexpr SampleGrid sample_grid(std::uint32_t samples) {
    switch (samples) {
    case 2:
        return {2, 1};
    case 4:
        return {2, 2};
    case 8:
        return {4, 2};
    default:
        return {};
    }
}

/// A sparse texture's 64 KB tiles have a fixed shape for each block size.
constexpr unsigned sparse_block_height_log2(std::uint32_t block_bytes) {
    return block_bytes == 1 ? 5 : block_bytes <= 4 ? 4 : 3;
}
constexpr unsigned sparse_volume_height_log2(std::uint32_t block_bytes) {
    return block_bytes <= 4 ? 2 : 1;
}
constexpr unsigned sparse_volume_depth_log2(std::uint32_t block_bytes) {
    return block_bytes <= 2 ? 5 : 4;
}

/// Byte position inside a GOB of a 16-byte span: the bits of x and the row interleave.
constexpr std::uint32_t gob_offset(std::uint32_t x, std::uint32_t row) {
    return ((x & 0x3F) >> 5) << 8 | ((row & 7) >> 1) << 6 | ((x & 0x1F) >> 4) << 5 | (row & 1) << 4 | (x & 0xF);
}

} // namespace

unsigned TextureShape::dimensions() const {
    switch (target) {
    case NVN_TEXTURE_TARGET_1D:
    case NVN_TEXTURE_TARGET_1D_ARRAY:
        return 1;
    case NVN_TEXTURE_TARGET_3D:
        return 3;
    default:
        return 2;
    }
}

std::uint32_t TextureShape::layers() const {
    switch (target) {
    case NVN_TEXTURE_TARGET_1D_ARRAY:
        return std::max(height, 1U);
    case NVN_TEXTURE_TARGET_2D_ARRAY:
    case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY:
        return std::max(depth, 1U);
    case NVN_TEXTURE_TARGET_CUBEMAP:
        return 6;
    default:
        return 1;
    }
}

VkExtent3D TextureShape::extent(std::uint32_t level) const {
    return {level_size(width, level), dimensions() >= 2 ? level_size(height, level) : 1, dimensions() == 3 ? level_size(depth, level) : 1};
}

TextureLayout::TextureLayout(const TextureShape& shape) : shape_(shape), format_(format_info(shape.format)) {
    if (format_.block_bytes == 0) {
        return;
    }
    if (shape_.target == NVN_TEXTURE_TARGET_BUFFER) {
        size_ = layer_size_ = std::uint64_t{format_.block_bytes} * shape_.width;
        alignment_ = format_.block_bytes == 12 ? 4 : format_.block_bytes;
        return;
    }
    if (shape_.linear()) {
        alignment_ = (shape_.flags & NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET) != 0 ? 128 : 32;
        row_bytes_ = shape_.stride != 0 ? shape_.stride
                                        : static_cast<std::uint32_t>(align_up(
                                              std::uint64_t{format_.block_bytes} * divide_up(shape_.width, format_.block_width), alignment_));
        size_ = layer_size_ = std::uint64_t{row_bytes_} * std::max(shape_.height, 1U);
        return;
    }
    lay_out_blocks();
}

void TextureLayout::lay_out_blocks() {
    const SampleGrid grid = sample_grid(shape_.samples);
    const unsigned dimensions = shape_.dimensions();
    const std::uint32_t depth = std::max(shape_.depth, 1U);
    const std::uint32_t bytes = format_.block_bytes;
    const std::uint32_t row_bytes = divide_up(shape_.width * grid.x, format_.block_width) * bytes;
    const std::uint32_t rows = dimensions >= 2 ? divide_up(shape_.height * grid.y, format_.block_height) : 1;
    const auto fills_tile = [&](unsigned height_log2, unsigned depth_log2) {
        return row_bytes >= (128U >> (height_log2 + depth_log2)) * kGobWidth && rows >= kGobRows << height_log2 && depth >= 1U << depth_log2;
    };

    unsigned height_log2 = 0;
    unsigned depth_log2 = 0;
    if (shape_.packaged != 0) {
        const std::uint32_t layout = (shape_.packaged - 1) & 0xFF;
        height_log2 = dimensions >= 2 ? layout & 0xF : 0;
        depth_log2 = dimensions == 3 ? layout >> 4 : 0;
    } else if (dimensions == 2) {
        const unsigned tile = sparse_block_height_log2(bytes);
        height_log2 = shape_.sparse() && fills_tile(tile, 0) ? tile : block_log2(rows * 3 / 16);
    } else if (dimensions == 3) {
        const unsigned tile_height = sparse_volume_height_log2(bytes);
        const unsigned tile_depth = sparse_volume_depth_log2(bytes);
        if (shape_.sparse() && fills_tile(tile_height, tile_depth)) {
            height_log2 = tile_height;
            depth_log2 = tile_depth;
        } else {
            depth_log2 = block_log2(depth + depth / 2);
        }
    }

    layer_size_ = walk_levels(height_log2, depth_log2);
    const bool minimal = (shape_.flags & NVN_TEXTURE_FLAGS_MINIMAL_LAYOUT) != 0;
    if (minimal && shape_.packaged == 0 && !shape_.sparse() && (height_log2 | depth_log2) != 0) {
        const std::uint64_t automatic = layer_size_;
        layer_size_ = walk_levels(0, 0);
        if (layer_size_ == automatic) {
            walk_levels(height_log2, depth_log2);
        }
    }
    size_ = layer_size_ * shape_.layers();
    alignment_ = shape_.sparse() ? kSparseTileBytes : kGobBytes;
}

std::uint64_t TextureLayout::walk_levels(unsigned block_height_log2, unsigned block_depth_log2) {
    const SampleGrid grid = sample_grid(shape_.samples);
    const unsigned dimensions = shape_.dimensions();
    const std::uint32_t depth = dimensions == 3 ? std::max(shape_.depth, 1U) : 1;
    const std::uint32_t bytes = format_.block_bytes;
    const unsigned packaged_width = shape_.packaged != 0 ? ((shape_.packaged - 1) >> 8) & 0xF : 0;
    const unsigned tile_height = dimensions == 2 && shape_.packaged == 0 ? sparse_block_height_log2(bytes) : block_height_log2;
    const std::uint32_t tile_gobs = packaged_width != 0 ? 1U << packaged_width : std::max(128U >> (tile_height + block_depth_log2), 1U);
    bool tiled = shape_.sparse() || packaged_width != 0;
    tile_ = {.gobs_wide = tile_gobs, .height_log2 = tile_height, .depth_log2 = block_depth_log2, .levels = 0};

    std::uint64_t offset = 0;
    for (std::uint32_t level = 0; level < std::clamp<std::uint32_t>(shape_.levels, 1, kMaxLevels); ++level) {
        const std::uint32_t row_bytes = divide_up(level_size(shape_.width * grid.x, level), format_.block_width) * bytes;
        const std::uint32_t rows = dimensions >= 2 ? divide_up(level_size(shape_.height * grid.y, level), format_.block_height) : 1;
        const std::uint32_t slices = level_size(depth, level);
        const unsigned height_log2 = shrink_block(block_height_log2, kGobRows, rows);
        const unsigned depth_log2 = shrink_block(block_depth_log2, 1, slices);
        std::uint32_t gobs_wide = divide_up(row_bytes, kGobWidth);
        tiled = tiled && row_bytes >= tile_gobs * kGobWidth && rows >= kGobRows << tile_height && slices >= 1U << block_depth_log2;
        if (tiled) {
            gobs_wide = static_cast<std::uint32_t>(align_up(gobs_wide, tile_gobs));
            ++tile_.levels;
        }
        levels_[level] = {.offset = offset,
                          .gobs_wide = gobs_wide,
                          .block_height_log2 = height_log2,
                          .block_depth_log2 = depth_log2,
                          .rows = rows};
        const std::uint32_t blocks_high = divide_up(divide_up(rows, kGobRows), 1U << height_log2);
        const std::uint32_t blocks_deep = divide_up(slices, 1U << depth_log2);
        offset += (std::uint64_t{gobs_wide} * blocks_high * blocks_deep * kGobBytes) << (height_log2 + depth_log2);
    }
    if (shape_.sparse()) {
        offset = align_up(offset, kSparseTileBytes);
    }
    if (shape_.layers() > 1) {
        const std::uint32_t rows = divide_up(dimensions >= 2 ? shape_.height : 1, format_.block_height);
        const std::uint64_t unit = packaged_width != 0
                                       ? std::uint64_t{kGobBytes} << (packaged_width + block_height_log2 + block_depth_log2)
                                       : std::uint64_t{kGobBytes} << shrink_block(block_height_log2, kGobRows, rows);
        offset = align_up(offset, unit);
    }
    return offset;
}

NVNtextureSparseTileLayout TextureLayout::sparse_tiles() const {
    NVNtextureSparseTileLayout tiles{};
    if (shape_.sparse()) {
        const SampleGrid grid = sample_grid(shape_.samples);
        const unsigned dimensions = shape_.dimensions();
        tiles.numTiledLevels = static_cast<int>(tile_.levels);
        tiles.tileWidth = static_cast<int>(tile_.gobs_wide * kGobWidth / format_.block_bytes * format_.block_width / grid.x);
        tiles.tileHeight = dimensions >= 2 ? static_cast<int>((kGobRows << tile_.height_log2) * format_.block_height / grid.y) : 1;
        tiles.tileDepth = dimensions == 3 ? 1 << tile_.depth_log2 : 1;
    }
    return tiles;
}

template <typename Copy>
void TextureLayout::visit(std::uint32_t level_index, std::uint32_t layer, const Region& region, const Rows& rows, Copy&& copy) const {
    const std::uint32_t bytes = format_.block_bytes;
    const std::uint32_t first_byte = region.x / format_.block_width * bytes;
    const std::uint32_t row_bytes = divide_up(region.width, format_.block_width) * bytes;
    const std::uint32_t first_row = region.y / format_.block_height;
    const std::uint32_t row_count = divide_up(region.height, format_.block_height);
    if (shape_.linear()) {
        for (std::uint32_t row = 0; row < row_count; ++row) {
            copy(std::uint64_t{first_row + row} * row_bytes_ + first_byte, rows.data + row * rows.row_bytes, row_bytes);
        }
        return;
    }
    const Level& level = levels_[level_index];
    const std::uint64_t layer_base = layer * layer_size_ + level.offset;
    const unsigned block_log2 = level.block_height_log2 + level.block_depth_log2;
    const std::uint32_t blocks_high = divide_up(divide_up(level.rows, kGobRows), 1U << level.block_height_log2);
    for (std::uint32_t slice = 0; slice < region.depth; ++slice) {
        const std::uint32_t z = region.z + slice;
        const std::uint64_t slice_base =
            layer_base +
            ((std::uint64_t{z >> level.block_depth_log2} * blocks_high * level.gobs_wide * kGobBytes) << block_log2) +
            ((std::uint64_t{z & ((1U << level.block_depth_log2) - 1)} * kGobBytes) << level.block_height_log2);
        for (std::uint32_t row = 0; row < row_count; ++row) {
            const std::uint32_t y = first_row + row;
            const std::uint32_t gob_row = y / kGobRows;
            const std::uint64_t row_base =
                slice_base + ((std::uint64_t{gob_row >> level.block_height_log2} * level.gobs_wide * kGobBytes) << block_log2) +
                std::uint64_t{gob_row & ((1U << level.block_height_log2) - 1)} * kGobBytes;
            std::uint8_t* plain = rows.data + slice * rows.slice_bytes + row * rows.row_bytes;
            for (std::uint32_t done = 0; done < row_bytes;) {
                const std::uint32_t x = first_byte + done;
                const std::uint32_t span = std::min(16 - (x & 0xF), row_bytes - done);
                copy(row_base + ((std::uint64_t{x / kGobWidth} * kGobBytes) << block_log2) + gob_offset(x, y), plain + done, span);
                done += span;
            }
        }
    }
}

void TextureLayout::read(const std::uint8_t* storage, std::uint32_t level, std::uint32_t layer, const Region& region, const Rows& rows) const {
    visit(level, layer, region, rows, [storage](std::uint64_t offset, std::uint8_t* plain, std::uint32_t size) {
        // Most spans are a whole 16 bytes; a constant size compiles to one load and store.
        size == 16 ? std::memcpy(plain, storage + offset, 16) : std::memcpy(plain, storage + offset, size);
    });
}

void TextureLayout::write(std::uint8_t* storage, std::uint32_t level, std::uint32_t layer, const Region& region, const Rows& rows) const {
    visit(level, layer, region, rows, [storage](std::uint64_t offset, const std::uint8_t* plain, std::uint32_t size) {
        size == 16 ? std::memcpy(storage + offset, plain, 16) : std::memcpy(storage + offset, plain, size);
    });
}

int storage_class(const TextureShape& shape) {
    constexpr int kRows = 0x100;
    constexpr int kBlocks = 0x1FE;
    if (shape.target == NVN_TEXTURE_TARGET_BUFFER || shape.linear()) {
        return kRows;
    }
    if ((shape.flags & NVN_TEXTURE_FLAGS_COMPRESSIBLE) == 0) {
        return kBlocks;
    }
    const int samples = shape.samples >= 8 ? 3 : shape.samples >= 4 ? 2 : shape.samples >= 2 ? 1 : 0;
    const FormatInfo& format = format_info(shape.format);
    if (format.is_depth || format.has_stencil) {
        return 0x120 + (shape.format - NVN_FORMAT_STENCIL8) * 4 + samples;
    }
    return 0x140 + (format.block_bytes & 0x1F) * 4 + samples;
}

} // namespace switchport::nvn

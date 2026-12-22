#pragma once

#include "switchport/nvn/formats.h"

#include <array>
#include <cstdint>
#include <span>

namespace switchport::nvn {

/// What a texture is, by value: everything its storage layout depends on.
struct TextureShape {
    NVNtextureTarget target = NVN_TEXTURE_TARGET_2D;
    NVNformat format = NVN_FORMAT_NONE;
    std::uint32_t flags = 0;
    std::uint32_t samples = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t levels = 1;
    std::uint32_t stride = 0;
    /// 1 + the first two bytes of a packaged layout, 0 for the automatic one.
    std::uint32_t packaged = 0;

    bool operator==(const TextureShape&) const = default;

    [[nodiscard]] bool linear() const {
        return (flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) != 0;
    }
    [[nodiscard]] bool sparse() const {
        return (flags & NVN_TEXTURE_FLAGS_SPARSE) != 0 && !linear() && target != NVN_TEXTURE_TARGET_BUFFER;
    }
    [[nodiscard]] unsigned dimensions() const;
    [[nodiscard]] std::uint32_t layers() const;
    /// Size of a level in texels, samples not counted.
    [[nodiscard]] VkExtent3D extent(std::uint32_t level) const;
};

struct Region {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
};

/// Where a texture's texels are in its storage: Tegra X1 block-linear, or rows.
class TextureLayout {
public:
    explicit TextureLayout(const TextureShape& shape);

    [[nodiscard]] std::uint64_t size() const {
        return size_;
    }
    [[nodiscard]] std::uint64_t layer_size() const {
        return layer_size_;
    }
    [[nodiscard]] std::uint32_t alignment() const {
        return alignment_;
    }
    /// Bytes between rows of a linear texture.
    [[nodiscard]] std::uint32_t row_bytes() const {
        return row_bytes_;
    }
    [[nodiscard]] std::uint64_t level_offset(std::uint32_t level) const {
        return levels_[level].offset;
    }

    /// How a sparse texture's levels are cut into 64 KB tiles.
    [[nodiscard]] NVNtextureSparseTileLayout sparse_tiles() const;

    struct Rows {
        std::uint8_t* data = nullptr;
        std::size_t row_bytes = 0;
        std::size_t slice_bytes = 0;
    };
    /// Copies texels of one level and layer between the storage and plain rows; `region` is in texels.
    void read(const std::uint8_t* storage, std::uint32_t level, std::uint32_t layer, const Region& region, const Rows& rows) const;
    void write(std::uint8_t* storage, std::uint32_t level, std::uint32_t layer, const Region& region, const Rows& rows) const;

private:
    struct Level {
        std::uint64_t offset = 0;
        std::uint32_t gobs_wide = 0;
        std::uint32_t block_height_log2 = 0;
        std::uint32_t block_depth_log2 = 0;
        std::uint32_t rows = 0;
    };
    static constexpr std::size_t kMaxLevels = 16;

    void lay_out_blocks();
    std::uint64_t walk_levels(unsigned block_height_log2, unsigned block_depth_log2);
    template <typename Copy>
    void visit(std::uint32_t level, std::uint32_t layer, const Region& region, const Rows& rows, Copy&& copy) const;

    TextureShape shape_;
    FormatInfo format_;
    std::array<Level, kMaxLevels> levels_{};
    struct Tile {
        std::uint32_t gobs_wide = 0;
        std::uint32_t height_log2 = 0;
        std::uint32_t depth_log2 = 0;
        /// Levels laid out in whole tiles.
        std::uint32_t levels = 0;
    };
    Tile tile_;
    std::uint64_t size_ = 0;
    std::uint64_t layer_size_ = 0;
    std::uint32_t alignment_ = 512;
    std::uint32_t row_bytes_ = 0;
};

/// The kind of pool a texture may be stored in.
[[nodiscard]] int storage_class(const TextureShape& shape);

} // namespace switchport::nvn

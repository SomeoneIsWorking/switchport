#pragma once

#include <nvn.h>
#include <vulkan/vulkan_core.h>

#include <cstdint>

namespace switchport::nvn {

/// How a component is read in a shader.
enum class NumberKind : std::uint8_t { Float, Sint, Uint, Sscaled, Uscaled };

struct FormatInfo {
    /// `*_UI2F` and `*_I2F` formats are the integer format here: the shader converts.
    VkFormat vulkan = VK_FORMAT_UNDEFINED;
    /// Bytes of one texel, or of one block of a compressed format.
    std::uint8_t block_bytes = 0;
    std::uint8_t block_width = 1;
    std::uint8_t block_height = 1;
    NumberKind kind = NumberKind::Float;
    bool is_depth = false;
    bool has_stencil = false;
    /// The format has no alpha of its own: it reads as 1.
    bool opaque = false;
    /// The shader translator's number for a storage image of this format, 0 when it has none.
    std::uint8_t image_format = 0;

    [[nodiscard]] bool compressed() const {
        return block_width > 1;
    }
    [[nodiscard]] VkImageAspectFlags aspects() const {
        if (vulkan == VK_FORMAT_S8_UINT) {
            return VK_IMAGE_ASPECT_STENCIL_BIT;
        }
        if (is_depth) {
            return VK_IMAGE_ASPECT_DEPTH_BIT | (has_stencil ? VkImageAspectFlags{VK_IMAGE_ASPECT_STENCIL_BIT} : 0);
        }
        return VK_IMAGE_ASPECT_COLOR_BIT;
    }
};

[[nodiscard]] const FormatInfo& format_info(NVNformat format);

} // namespace switchport::nvn

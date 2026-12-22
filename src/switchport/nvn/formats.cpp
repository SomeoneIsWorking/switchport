#include "switchport/nvn/formats.h"

#include <array>

namespace switchport::nvn {

namespace {

constexpr std::array<FormatInfo, 0xA3> kFormats = {{
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                 // 0x00 NONE
    {VK_FORMAT_R8_UNORM, 1, 1, 1, NumberKind::Float, false, false, false, 1},                  // 0x01 R8
    {VK_FORMAT_R8_SNORM, 1, 1, 1, NumberKind::Float, false, false, false, 2},                  // 0x02 R8SN
    {VK_FORMAT_R8_UINT, 1, 1, 1, NumberKind::Uint, false, false, false, 3},                    // 0x03 R8UI
    {VK_FORMAT_R8_SINT, 1, 1, 1, NumberKind::Sint, false, false, false, 4},                    // 0x04 R8I
    {VK_FORMAT_R16_SFLOAT, 2, 1, 1, NumberKind::Float, false, false, false, 5},                // 0x05 R16F
    {VK_FORMAT_R16_UNORM, 2, 1, 1, NumberKind::Float, false, false, false, 6},                 // 0x06 R16
    {VK_FORMAT_R16_SNORM, 2, 1, 1, NumberKind::Float, false, false, false, 7},                 // 0x07 R16SN
    {VK_FORMAT_R16_UINT, 2, 1, 1, NumberKind::Uint, false, false, false, 8},                   // 0x08 R16UI
    {VK_FORMAT_R16_SINT, 2, 1, 1, NumberKind::Sint, false, false, false, 9},                   // 0x09 R16I
    {VK_FORMAT_R32_SFLOAT, 4, 1, 1, NumberKind::Float, false, false, false, 10},               // 0x0a R32F
    {VK_FORMAT_R32_UINT, 4, 1, 1, NumberKind::Uint, false, false, false, 11},                  // 0x0b R32UI
    {VK_FORMAT_R32_SINT, 4, 1, 1, NumberKind::Sint, false, false, false, 12},                  // 0x0c R32I
    {VK_FORMAT_R8G8_UNORM, 2, 1, 1, NumberKind::Float, false, false, false, 13},               // 0x0d RG8
    {VK_FORMAT_R8G8_SNORM, 2, 1, 1, NumberKind::Float, false, false, false, 14},               // 0x0e RG8SN
    {VK_FORMAT_R8G8_UINT, 2, 1, 1, NumberKind::Uint, false, false, false, 15},                 // 0x0f RG8UI
    {VK_FORMAT_R8G8_SINT, 2, 1, 1, NumberKind::Sint, false, false, false, 16},                 // 0x10 RG8I
    {VK_FORMAT_R16G16_SFLOAT, 4, 1, 1, NumberKind::Float, false, false, false, 17},            // 0x11 RG16F
    {VK_FORMAT_R16G16_UNORM, 4, 1, 1, NumberKind::Float, false, false, false, 18},             // 0x12 RG16
    {VK_FORMAT_R16G16_SNORM, 4, 1, 1, NumberKind::Float, false, false, false, 19},             // 0x13 RG16SN
    {VK_FORMAT_R16G16_UINT, 4, 1, 1, NumberKind::Uint, false, false, false, 20},               // 0x14 RG16UI
    {VK_FORMAT_R16G16_SINT, 4, 1, 1, NumberKind::Sint, false, false, false, 21},               // 0x15 RG16I
    {VK_FORMAT_R32G32_SFLOAT, 8, 1, 1, NumberKind::Float, false, false, false, 22},            // 0x16 RG32F
    {VK_FORMAT_R32G32_UINT, 8, 1, 1, NumberKind::Uint, false, false, false, 23},               // 0x17 RG32UI
    {VK_FORMAT_R32G32_SINT, 8, 1, 1, NumberKind::Sint, false, false, false, 24},               // 0x18 RG32I
    {VK_FORMAT_R8G8B8_UNORM, 3, 1, 1, NumberKind::Float, false, false, false, 0},              // 0x19 RGB8
    {VK_FORMAT_R8G8B8_SNORM, 3, 1, 1, NumberKind::Float, false, false, false, 0},              // 0x1a RGB8SN
    {VK_FORMAT_R8G8B8_UINT, 3, 1, 1, NumberKind::Uint, false, false, false, 0},                // 0x1b RGB8UI
    {VK_FORMAT_R8G8B8_SINT, 3, 1, 1, NumberKind::Sint, false, false, false, 0},                // 0x1c RGB8I
    {VK_FORMAT_R16G16B16_SFLOAT, 6, 1, 1, NumberKind::Float, false, false, false, 0},          // 0x1d RGB16F
    {VK_FORMAT_R16G16B16_UNORM, 6, 1, 1, NumberKind::Float, false, false, false, 0},           // 0x1e RGB16
    {VK_FORMAT_R16G16B16_SNORM, 6, 1, 1, NumberKind::Float, false, false, false, 0},           // 0x1f RGB16SN
    {VK_FORMAT_R16G16B16_UINT, 6, 1, 1, NumberKind::Uint, false, false, false, 0},             // 0x20 RGB16UI
    {VK_FORMAT_R16G16B16_SINT, 6, 1, 1, NumberKind::Sint, false, false, false, 0},             // 0x21 RGB16I
    {VK_FORMAT_R32G32B32_SFLOAT, 12, 1, 1, NumberKind::Float, false, false, false, 0},         // 0x22 RGB32F
    {VK_FORMAT_R32G32B32_UINT, 12, 1, 1, NumberKind::Uint, false, false, false, 0},            // 0x23 RGB32UI
    {VK_FORMAT_R32G32B32_SINT, 12, 1, 1, NumberKind::Sint, false, false, false, 0},            // 0x24 RGB32I
    {VK_FORMAT_R8G8B8A8_UNORM, 4, 1, 1, NumberKind::Float, false, false, false, 25},           // 0x25 RGBA8
    {VK_FORMAT_R8G8B8A8_SNORM, 4, 1, 1, NumberKind::Float, false, false, false, 26},           // 0x26 RGBA8SN
    {VK_FORMAT_R8G8B8A8_UINT, 4, 1, 1, NumberKind::Uint, false, false, false, 27},             // 0x27 RGBA8UI
    {VK_FORMAT_R8G8B8A8_SINT, 4, 1, 1, NumberKind::Sint, false, false, false, 28},             // 0x28 RGBA8I
    {VK_FORMAT_R16G16B16A16_SFLOAT, 8, 1, 1, NumberKind::Float, false, false, false, 29},      // 0x29 RGBA16F
    {VK_FORMAT_R16G16B16A16_UNORM, 8, 1, 1, NumberKind::Float, false, false, false, 30},       // 0x2a RGBA16
    {VK_FORMAT_R16G16B16A16_SNORM, 8, 1, 1, NumberKind::Float, false, false, false, 31},       // 0x2b RGBA16SN
    {VK_FORMAT_R16G16B16A16_UINT, 8, 1, 1, NumberKind::Uint, false, false, false, 32},         // 0x2c RGBA16UI
    {VK_FORMAT_R16G16B16A16_SINT, 8, 1, 1, NumberKind::Sint, false, false, false, 33},         // 0x2d RGBA16I
    {VK_FORMAT_R32G32B32A32_SFLOAT, 16, 1, 1, NumberKind::Float, false, false, false, 34},     // 0x2e RGBA32F
    {VK_FORMAT_R32G32B32A32_UINT, 16, 1, 1, NumberKind::Uint, false, false, false, 35},        // 0x2f RGBA32UI
    {VK_FORMAT_R32G32B32A32_SINT, 16, 1, 1, NumberKind::Sint, false, false, false, 36},        // 0x30 RGBA32I
    {VK_FORMAT_S8_UINT, 1, 1, 1, NumberKind::Uint, false, true, false, 0},                     // 0x31 STENCIL8
    {VK_FORMAT_D16_UNORM, 2, 1, 1, NumberKind::Float, true, false, false, 0},                  // 0x32 DEPTH16
    {VK_FORMAT_D32_SFLOAT, 4, 1, 1, NumberKind::Float, true, false, false, 0},                 // 0x33 DEPTH24
    {VK_FORMAT_D32_SFLOAT, 4, 1, 1, NumberKind::Float, true, false, false, 0},                 // 0x34 DEPTH32F
    {VK_FORMAT_D32_SFLOAT_S8_UINT, 4, 1, 1, NumberKind::Float, true, true, false, 0},          // 0x35 DEPTH24_STENCIL8
    {VK_FORMAT_D32_SFLOAT_S8_UINT, 8, 1, 1, NumberKind::Float, true, true, false, 0},          // 0x36 DEPTH32F_STENCIL8
    {VK_FORMAT_R8G8B8A8_SRGB, 4, 1, 1, NumberKind::Float, false, false, true, 25},             // 0x37 RGBX8_SRGB
    {VK_FORMAT_R8G8B8A8_SRGB, 4, 1, 1, NumberKind::Float, false, false, false, 25},            // 0x38 RGBA8_SRGB
    {VK_FORMAT_A4B4G4R4_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},     // 0x39 RGBA4
    {VK_FORMAT_A1B5G5R5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, true, 0},      // 0x3a RGB5
    {VK_FORMAT_A1B5G5R5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},     // 0x3b RGB5A1
    {VK_FORMAT_B5G6R5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},       // 0x3c RGB565
    {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4, 1, 1, NumberKind::Float, false, false, false, 37}, // 0x3d RGB10A2
    {VK_FORMAT_A2B10G10R10_UINT_PACK32, 4, 1, 1, NumberKind::Uint, false, false, false, 38},   // 0x3e RGB10A2UI
    {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4, 1, 1, NumberKind::Float, false, false, false, 39},  // 0x3f R11G11B10F
    {VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, 4, 1, 1, NumberKind::Float, false, false, false, 0},    // 0x40 RGB9E5F
    {VK_FORMAT_BC1_RGB_UNORM_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},       // 0x41 RGB_DXT1
    {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},      // 0x42 RGBA_DXT1
    {VK_FORMAT_BC2_UNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},          // 0x43 RGBA_DXT3
    {VK_FORMAT_BC3_UNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},          // 0x44 RGBA_DXT5
    {VK_FORMAT_BC1_RGB_SRGB_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},        // 0x45 RGB_DXT1_SRGB
    {VK_FORMAT_BC1_RGBA_SRGB_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},       // 0x46 RGBA_DXT1_SRGB
    {VK_FORMAT_BC2_SRGB_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},           // 0x47 RGBA_DXT3_SRGB
    {VK_FORMAT_BC3_SRGB_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},           // 0x48 RGBA_DXT5_SRGB
    {VK_FORMAT_BC4_UNORM_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},           // 0x49 RGTC1_UNORM
    {VK_FORMAT_BC4_SNORM_BLOCK, 8, 4, 4, NumberKind::Float, false, false, false, 0},           // 0x4a RGTC1_SNORM
    {VK_FORMAT_BC5_UNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},          // 0x4b RGTC2_UNORM
    {VK_FORMAT_BC5_SNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},          // 0x4c RGTC2_SNORM
    {VK_FORMAT_BC7_UNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},          // 0x4d BPTC_UNORM
    {VK_FORMAT_BC7_SRGB_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},           // 0x4e BPTC_UNORM_SRGB
    {VK_FORMAT_BC6H_SFLOAT_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},        // 0x4f BPTC_SFLOAT
    {VK_FORMAT_BC6H_UFLOAT_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},        // 0x50 BPTC_UFLOAT
    {VK_FORMAT_R8_UINT, 1, 1, 1, NumberKind::Uscaled, false, false, false, 0},                 // 0x51 R8_UI2F
    {VK_FORMAT_R8_SINT, 1, 1, 1, NumberKind::Sscaled, false, false, false, 0},                 // 0x52 R8_I2F
    {VK_FORMAT_R16_UINT, 2, 1, 1, NumberKind::Uscaled, false, false, false, 0},                // 0x53 R16_UI2F
    {VK_FORMAT_R16_SINT, 2, 1, 1, NumberKind::Sscaled, false, false, false, 0},                // 0x54 R16_I2F
    {VK_FORMAT_R32_UINT, 4, 1, 1, NumberKind::Uscaled, false, false, false, 0},                // 0x55 R32_UI2F
    {VK_FORMAT_R32_SINT, 4, 1, 1, NumberKind::Sscaled, false, false, false, 0},                // 0x56 R32_I2F
    {VK_FORMAT_R8G8_UINT, 2, 1, 1, NumberKind::Uscaled, false, false, false, 0},               // 0x57 RG8_UI2F
    {VK_FORMAT_R8G8_SINT, 2, 1, 1, NumberKind::Sscaled, false, false, false, 0},               // 0x58 RG8_I2F
    {VK_FORMAT_R16G16_UINT, 4, 1, 1, NumberKind::Uscaled, false, false, false, 0},             // 0x59 RG16_UI2F
    {VK_FORMAT_R16G16_SINT, 4, 1, 1, NumberKind::Sscaled, false, false, false, 0},             // 0x5a RG16_I2F
    {VK_FORMAT_R32G32_UINT, 8, 1, 1, NumberKind::Uscaled, false, false, false, 0},             // 0x5b RG32_UI2F
    {VK_FORMAT_R32G32_SINT, 8, 1, 1, NumberKind::Sscaled, false, false, false, 0},             // 0x5c RG32_I2F
    {VK_FORMAT_R8G8B8_UINT, 3, 1, 1, NumberKind::Uscaled, false, false, false, 0},             // 0x5d RGB8_UI2F
    {VK_FORMAT_R8G8B8_SINT, 3, 1, 1, NumberKind::Sscaled, false, false, false, 0},             // 0x5e RGB8_I2F
    {VK_FORMAT_R16G16B16_UINT, 6, 1, 1, NumberKind::Uscaled, false, false, false, 0},          // 0x5f RGB16_UI2F
    {VK_FORMAT_R16G16B16_SINT, 6, 1, 1, NumberKind::Sscaled, false, false, false, 0},          // 0x60 RGB16_I2F
    {VK_FORMAT_R32G32B32_UINT, 12, 1, 1, NumberKind::Uscaled, false, false, false, 0},         // 0x61 RGB32_UI2F
    {VK_FORMAT_R32G32B32_SINT, 12, 1, 1, NumberKind::Sscaled, false, false, false, 0},         // 0x62 RGB32_I2F
    {VK_FORMAT_R8G8B8A8_UINT, 4, 1, 1, NumberKind::Uscaled, false, false, false, 0},           // 0x63 RGBA8_UI2F
    {VK_FORMAT_R8G8B8A8_SINT, 4, 1, 1, NumberKind::Sscaled, false, false, false, 0},           // 0x64 RGBA8_I2F
    {VK_FORMAT_R16G16B16A16_UINT, 8, 1, 1, NumberKind::Uscaled, false, false, false, 0},       // 0x65 RGBA16_UI2F
    {VK_FORMAT_R16G16B16A16_SINT, 8, 1, 1, NumberKind::Sscaled, false, false, false, 0},       // 0x66 RGBA16_I2F
    {VK_FORMAT_R32G32B32A32_UINT, 16, 1, 1, NumberKind::Uscaled, false, false, false, 0},      // 0x67 RGBA32_UI2F
    {VK_FORMAT_R32G32B32A32_SINT, 16, 1, 1, NumberKind::Sscaled, false, false, false, 0},      // 0x68 RGBA32_I2F
    {VK_FORMAT_A2B10G10R10_SNORM_PACK32, 4, 1, 1, NumberKind::Float, false, false, false, 0},  // 0x69 RGB10A2SN
    {VK_FORMAT_A2B10G10R10_SINT_PACK32, 4, 1, 1, NumberKind::Sint, false, false, false, 0},    // 0x6a RGB10A2I
    {VK_FORMAT_A2B10G10R10_UINT_PACK32, 4, 1, 1, NumberKind::Uscaled, false, false, false, 0}, // 0x6b RGB10A2_UI2F
    {VK_FORMAT_A2B10G10R10_SINT_PACK32, 4, 1, 1, NumberKind::Sscaled, false, false, false, 0}, // 0x6c RGB10A2_I2F
    {VK_FORMAT_R8G8B8A8_UNORM, 4, 1, 1, NumberKind::Float, false, false, true, 25},            // 0x6d RGBX8
    {VK_FORMAT_R8G8B8A8_SNORM, 4, 1, 1, NumberKind::Float, false, false, true, 26},            // 0x6e RGBX8SN
    {VK_FORMAT_R8G8B8A8_UINT, 4, 1, 1, NumberKind::Uint, false, false, true, 27},              // 0x6f RGBX8UI
    {VK_FORMAT_R8G8B8A8_SINT, 4, 1, 1, NumberKind::Sint, false, false, true, 28},              // 0x70 RGBX8I
    {VK_FORMAT_R16G16B16A16_SFLOAT, 8, 1, 1, NumberKind::Float, false, false, true, 29},       // 0x71 RGBX16F
    {VK_FORMAT_R16G16B16A16_UNORM, 8, 1, 1, NumberKind::Float, false, false, true, 30},        // 0x72 RGBX16
    {VK_FORMAT_R16G16B16A16_SNORM, 8, 1, 1, NumberKind::Float, false, false, true, 31},        // 0x73 RGBX16SN
    {VK_FORMAT_R16G16B16A16_UINT, 8, 1, 1, NumberKind::Uint, false, false, true, 32},          // 0x74 RGBX16UI
    {VK_FORMAT_R16G16B16A16_SINT, 8, 1, 1, NumberKind::Sint, false, false, true, 33},          // 0x75 RGBX16I
    {VK_FORMAT_R32G32B32A32_SFLOAT, 16, 1, 1, NumberKind::Float, false, false, true, 34},      // 0x76 RGBX32F
    {VK_FORMAT_R32G32B32A32_UINT, 16, 1, 1, NumberKind::Uint, false, false, true, 35},         // 0x77 RGBX32UI
    {VK_FORMAT_R32G32B32A32_SINT, 16, 1, 1, NumberKind::Sint, false, false, true, 36},         // 0x78 RGBX32I
    {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},     // 0x79 RGBA_ASTC_4x4
    {VK_FORMAT_ASTC_5x4_UNORM_BLOCK, 16, 5, 4, NumberKind::Float, false, false, false, 0},     // 0x7a RGBA_ASTC_5x4
    {VK_FORMAT_ASTC_5x5_UNORM_BLOCK, 16, 5, 5, NumberKind::Float, false, false, false, 0},     // 0x7b RGBA_ASTC_5x5
    {VK_FORMAT_ASTC_6x5_UNORM_BLOCK, 16, 6, 5, NumberKind::Float, false, false, false, 0},     // 0x7c RGBA_ASTC_6x5
    {VK_FORMAT_ASTC_6x6_UNORM_BLOCK, 16, 6, 6, NumberKind::Float, false, false, false, 0},     // 0x7d RGBA_ASTC_6x6
    {VK_FORMAT_ASTC_8x5_UNORM_BLOCK, 16, 8, 5, NumberKind::Float, false, false, false, 0},     // 0x7e RGBA_ASTC_8x5
    {VK_FORMAT_ASTC_8x6_UNORM_BLOCK, 16, 8, 6, NumberKind::Float, false, false, false, 0},     // 0x7f RGBA_ASTC_8x6
    {VK_FORMAT_ASTC_8x8_UNORM_BLOCK, 16, 8, 8, NumberKind::Float, false, false, false, 0},     // 0x80 RGBA_ASTC_8x8
    {VK_FORMAT_ASTC_10x5_UNORM_BLOCK, 16, 10, 5, NumberKind::Float, false, false, false, 0},   // 0x81 RGBA_ASTC_10x5
    {VK_FORMAT_ASTC_10x6_UNORM_BLOCK, 16, 10, 6, NumberKind::Float, false, false, false, 0},   // 0x82 RGBA_ASTC_10x6
    {VK_FORMAT_ASTC_10x8_UNORM_BLOCK, 16, 10, 8, NumberKind::Float, false, false, false, 0},   // 0x83 RGBA_ASTC_10x8
    {VK_FORMAT_ASTC_10x10_UNORM_BLOCK, 16, 10, 10, NumberKind::Float, false, false, false, 0}, // 0x84 RGBA_ASTC_10x10
    {VK_FORMAT_ASTC_12x10_UNORM_BLOCK, 16, 12, 10, NumberKind::Float, false, false, false, 0}, // 0x85 RGBA_ASTC_12x10
    {VK_FORMAT_ASTC_12x12_UNORM_BLOCK, 16, 12, 12, NumberKind::Float, false, false, false, 0}, // 0x86 RGBA_ASTC_12x12
    {VK_FORMAT_ASTC_4x4_SRGB_BLOCK, 16, 4, 4, NumberKind::Float, false, false, false, 0},   // 0x87 RGBA_ASTC_4x4_SRGB
    {VK_FORMAT_ASTC_5x4_SRGB_BLOCK, 16, 5, 4, NumberKind::Float, false, false, false, 0},   // 0x88 RGBA_ASTC_5x4_SRGB
    {VK_FORMAT_ASTC_5x5_SRGB_BLOCK, 16, 5, 5, NumberKind::Float, false, false, false, 0},   // 0x89 RGBA_ASTC_5x5_SRGB
    {VK_FORMAT_ASTC_6x5_SRGB_BLOCK, 16, 6, 5, NumberKind::Float, false, false, false, 0},   // 0x8a RGBA_ASTC_6x5_SRGB
    {VK_FORMAT_ASTC_6x6_SRGB_BLOCK, 16, 6, 6, NumberKind::Float, false, false, false, 0},   // 0x8b RGBA_ASTC_6x6_SRGB
    {VK_FORMAT_ASTC_8x5_SRGB_BLOCK, 16, 8, 5, NumberKind::Float, false, false, false, 0},   // 0x8c RGBA_ASTC_8x5_SRGB
    {VK_FORMAT_ASTC_8x6_SRGB_BLOCK, 16, 8, 6, NumberKind::Float, false, false, false, 0},   // 0x8d RGBA_ASTC_8x6_SRGB
    {VK_FORMAT_ASTC_8x8_SRGB_BLOCK, 16, 8, 8, NumberKind::Float, false, false, false, 0},   // 0x8e RGBA_ASTC_8x8_SRGB
    {VK_FORMAT_ASTC_10x5_SRGB_BLOCK, 16, 10, 5, NumberKind::Float, false, false, false, 0}, // 0x8f RGBA_ASTC_10x5_SRGB
    {VK_FORMAT_ASTC_10x6_SRGB_BLOCK, 16, 10, 6, NumberKind::Float, false, false, false, 0}, // 0x90 RGBA_ASTC_10x6_SRGB
    {VK_FORMAT_ASTC_10x8_SRGB_BLOCK, 16, 10, 8, NumberKind::Float, false, false, false, 0}, // 0x91 RGBA_ASTC_10x8_SRGB
    {VK_FORMAT_ASTC_10x10_SRGB_BLOCK, 16, 10, 10, NumberKind::Float, false, false, false, 0}, // 0x92
                                                                                              // RGBA_ASTC_10x10_SRGB
    {VK_FORMAT_ASTC_12x10_SRGB_BLOCK, 16, 12, 10, NumberKind::Float, false, false, false, 0}, // 0x93
                                                                                              // RGBA_ASTC_12x10_SRGB
    {VK_FORMAT_ASTC_12x12_SRGB_BLOCK, 16, 12, 12, NumberKind::Float, false, false, false, 0}, // 0x94
                                                                                              // RGBA_ASTC_12x12_SRGB
    {VK_FORMAT_R5G6B5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},      // 0x95 BGR565
    {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, true, 0},     // 0x96 BGR5
    {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},    // 0x97 BGR5A1
    {VK_FORMAT_R5G5B5A1_UNORM_PACK16, 2, 1, 1, NumberKind::Float, false, false, false, 0},    // 0x98 A1BGR5
    {VK_FORMAT_B8G8R8A8_UNORM, 4, 1, 1, NumberKind::Float, false, false, true, 25},           // 0x99 BGRX8
    {VK_FORMAT_B8G8R8A8_UNORM, 4, 1, 1, NumberKind::Float, false, false, false, 25},          // 0x9a BGRA8
    {VK_FORMAT_B8G8R8A8_SRGB, 4, 1, 1, NumberKind::Float, false, false, true, 25},            // 0x9b BGRX8_SRGB
    {VK_FORMAT_B8G8R8A8_SRGB, 4, 1, 1, NumberKind::Float, false, false, false, 25},           // 0x9c BGRA8_SRGB
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                // 0x9d -
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                // 0x9e -
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                // 0x9f -
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                // 0xa0 -
    {VK_FORMAT_UNDEFINED, 0, 1, 1, NumberKind::Float, false, false, false, 0},                // 0xa1 -
    {VK_FORMAT_R64_UINT, 8, 1, 1, NumberKind::Uint, false, false, false, 0},                  // 0xa2 R64UI
}};

} // namespace

const FormatInfo &format_info(NVNformat format) {
  const auto index = static_cast<std::size_t>(format);
  return kFormats[index < kFormats.size() ? index : 0];
}

} // namespace switchport::nvn

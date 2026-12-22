#include "switchport/nvn/functions.h"
#include "switchport/nvn/objects.h"

namespace switchport::nvn {

namespace {

/// NVN's booleans arrive in a whole register of which only the low byte counts.
bool truth(std::uint32_t value) {
  return (value & 0xFF) != 0;
}

void add_blend(Functions &f) {
  f.add("nvnBlendStateSetDefaults", [](NVNblendState *state) {
    *record<BlendStateRecord>(state) = {.target = 0,
                                        .color_equation = NVN_BLEND_EQUATION_ADD,
                                        .source_color = NVN_BLEND_FUNC_ONE,
                                        .destination_color = NVN_BLEND_FUNC_ZERO,
                                        .source_alpha = NVN_BLEND_FUNC_ONE,
                                        .destination_alpha = NVN_BLEND_FUNC_ZERO,
                                        .alpha_equation = NVN_BLEND_EQUATION_ADD,
                                        .advanced_overlap = NVN_BLEND_ADVANCED_OVERLAP_UNCORRELATED,
                                        .advanced_mode = NVN_BLEND_ADVANCED_MODE_NONE,
                                        .premultiplied_source = 1,
                                        .normalized_destination = 1};
  });
  f.add("nvnBlendStateSetBlendTarget", [](NVNblendState *state, int target) {
    record<BlendStateRecord>(state)->target = static_cast<std::uint8_t>(target & 0xF);
  });
  f.add("nvnBlendStateSetBlendFunc",
        [](NVNblendState *state, int source_color, int destination_color, int source_alpha, int destination_alpha) {
          auto *blend = record<BlendStateRecord>(state);
          blend->source_color = static_cast<std::uint8_t>(source_color);
          blend->destination_color = static_cast<std::uint8_t>(destination_color);
          blend->source_alpha = static_cast<std::uint8_t>(source_alpha);
          blend->destination_alpha = static_cast<std::uint8_t>(destination_alpha);
        });
  f.add("nvnBlendStateSetBlendEquation", [](NVNblendState *state, int color, int alpha) {
    auto *blend = record<BlendStateRecord>(state);
    blend->color_equation = static_cast<std::uint8_t>(color & 0xF);
    blend->alpha_equation = static_cast<std::uint8_t>(alpha & 0xF);
  });
  f.add("nvnBlendStateSetAdvancedMode", [](NVNblendState *state, int mode) {
    record<BlendStateRecord>(state)->advanced_mode = static_cast<std::uint8_t>(mode);
  });
  f.add("nvnBlendStateSetAdvancedOverlap", [](NVNblendState *state, int overlap) {
    record<BlendStateRecord>(state)->advanced_overlap = static_cast<std::uint8_t>(overlap & 0xF);
  });
  f.add("nvnBlendStateSetAdvancedPremultipliedSrc", [](NVNblendState *state, std::uint32_t on) {
    record<BlendStateRecord>(state)->premultiplied_source = truth(on);
  });
  f.add("nvnBlendStateSetAdvancedNormalizedDst", [](NVNblendState *state, std::uint32_t on) {
    record<BlendStateRecord>(state)->normalized_destination = truth(on);
  });
  f.add("nvnBlendStateGetBlendTarget", [](const NVNblendState *state) {
    return int{record<BlendStateRecord>(state)->target};
  });
  f.add("nvnBlendStateGetBlendFunc",
        [](const NVNblendState *state,
           int *source_color,
           int *destination_color,
           int *source_alpha,
           int *destination_alpha) {
          const auto *blend = record<BlendStateRecord>(state);
          *source_color = blend->source_color;
          *destination_color = blend->destination_color;
          *source_alpha = blend->source_alpha;
          *destination_alpha = blend->destination_alpha;
        });
  f.add("nvnBlendStateGetBlendEquation", [](const NVNblendState *state, int *color, int *alpha) {
    *color = record<BlendStateRecord>(state)->color_equation;
    *alpha = record<BlendStateRecord>(state)->alpha_equation;
  });
  f.add("nvnBlendStateGetAdvancedMode", [](const NVNblendState *state) {
    return int{record<BlendStateRecord>(state)->advanced_mode};
  });
  f.add("nvnBlendStateGetAdvancedOverlap", [](const NVNblendState *state) {
    return int{record<BlendStateRecord>(state)->advanced_overlap};
  });
  f.add("nvnBlendStateGetAdvancedPremultipliedSrc", [](const NVNblendState *state) {
    return std::uint8_t{record<BlendStateRecord>(state)->premultiplied_source};
  });
  f.add("nvnBlendStateGetAdvancedNormalizedDst", [](const NVNblendState *state) {
    return std::uint8_t{record<BlendStateRecord>(state)->normalized_destination};
  });
}

void add_color(Functions &f) {
  f.add("nvnColorStateSetDefaults", [](NVNcolorState *state) {
    *record<ColorStateRecord>(state) = {
        .blend_enable = 0, .logic_op = NVN_LOGIC_OP_COPY, .alpha_test = NVN_ALPHA_FUNC_ALWAYS};
  });
  f.add("nvnColorStateSetBlendEnable", [](NVNcolorState *state, int target, std::uint32_t on) {
    auto *color = record<ColorStateRecord>(state);
    const std::uint32_t bit = 1U << (target & 7);
    color->blend_enable = (truth(on) ? color->blend_enable | bit : color->blend_enable & ~bit) & 0xFF;
  });
  f.add("nvnColorStateSetLogicOp", [](NVNcolorState *state, std::uint32_t op) {
    record<ColorStateRecord>(state)->logic_op = op & 0xF;
  });
  f.add("nvnColorStateSetAlphaTest", [](NVNcolorState *state, std::uint32_t function) {
    record<ColorStateRecord>(state)->alpha_test = function & 0xF;
  });
  f.add("nvnColorStateGetBlendEnable", [](const NVNcolorState *state, int target) {
    return static_cast<std::uint8_t>(record<ColorStateRecord>(state)->blend_enable >> (target & 7) & 1);
  });
  f.add("nvnColorStateGetLogicOp", [](const NVNcolorState *state) {
    return std::uint32_t{record<ColorStateRecord>(state)->logic_op};
  });
  f.add("nvnColorStateGetAlphaTest", [](const NVNcolorState *state) {
    return std::uint32_t{record<ColorStateRecord>(state)->alpha_test};
  });

  f.add("nvnChannelMaskStateSetDefaults", [](NVNchannelMaskState *state) {
    record<ChannelMaskRecord>(state)->mask = 0xFFFFFFFF;
  });
  f.add("nvnChannelMaskStateSetChannelMask",
        [](NVNchannelMaskState *state, int target, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
          const int shift = (target & 7) * 4;
          const std::uint32_t bits =
              (truth(r) ? 1U : 0) | (truth(g) ? 2U : 0) | (truth(b) ? 4U : 0) | (truth(a) ? 8U : 0);
          auto &mask = record<ChannelMaskRecord>(state)->mask;
          mask = (mask & ~(0xFU << shift)) | bits << shift;
        });
  f.add("nvnChannelMaskStateGetChannelMask",
        [](const NVNchannelMaskState *state,
           int target,
           std::uint8_t *r,
           std::uint8_t *g,
           std::uint8_t *b,
           std::uint8_t *a) {
          const std::uint32_t bits = record<ChannelMaskRecord>(state)->mask >> ((target & 7) * 4);
          *r = bits & 1;
          *g = bits >> 1 & 1;
          *b = bits >> 2 & 1;
          *a = bits >> 3 & 1;
        });
}

/// A setter and getter for one field of the multisample state.
template <auto Field, typename Argument> void add_multisample_field(Functions &f, std::string_view name) {
  f.add("nvnMultisampleStateSet" + std::string(name), [](NVNmultisampleState *state, Argument value) {
    record<MultisampleRecord>(state)->*Field = static_cast<std::uint8_t>(value & 0xFF);
  });
  f.add("nvnMultisampleStateGet" + std::string(name), [](const NVNmultisampleState *state) {
    return static_cast<Argument>(record<MultisampleRecord>(state)->*Field);
  });
}

void add_multisample(Functions &f) {
  f.add("nvnMultisampleStateSetDefaults", [](NVNmultisampleState *state) {
    *record<MultisampleRecord>(state) = {};
  });
  add_multisample_field<&MultisampleRecord::enable, std::uint32_t>(f, "MultisampleEnable");
  add_multisample_field<&MultisampleRecord::samples, int>(f, "Samples");
  add_multisample_field<&MultisampleRecord::alpha_to_coverage, std::uint32_t>(f, "AlphaToCoverageEnable");
  add_multisample_field<&MultisampleRecord::alpha_to_coverage_dither, std::uint32_t>(f, "AlphaToCoverageDither");
  add_multisample_field<&MultisampleRecord::raster_samples, int>(f, "RasterSamples");
  add_multisample_field<&MultisampleRecord::coverage_modulation, int>(f, "CoverageModulationMode");
  add_multisample_field<&MultisampleRecord::coverage_to_color, std::uint32_t>(f, "CoverageToColorEnable");
  add_multisample_field<&MultisampleRecord::coverage_to_color_output, int>(f, "CoverageToColorOutput");
  add_multisample_field<&MultisampleRecord::sample_locations, std::uint32_t>(f, "SampleLocationsEnable");
  add_multisample_field<&MultisampleRecord::sample_locations_grid, std::uint32_t>(f, "SampleLocationsGridEnable");
}

void add_polygon(Functions &f) {
  f.add("nvnPolygonStateSetDefaults", [](NVNpolygonState *state) {
    *record<PolygonRecord>(state) = {.cull_face = NVN_FACE_NONE,
                                     .front_face = NVN_FRONT_FACE_CCW,
                                     .mode = NVN_POLYGON_MODE_FILL,
                                     .offset_enables = 0};
  });
  f.add("nvnPolygonStateSetCullFace", [](NVNpolygonState *state, int face) {
    record<PolygonRecord>(state)->cull_face = static_cast<std::uint8_t>(face);
  });
  f.add("nvnPolygonStateSetFrontFace", [](NVNpolygonState *state, int face) {
    record<PolygonRecord>(state)->front_face = static_cast<std::uint8_t>(face);
  });
  f.add("nvnPolygonStateSetPolygonMode", [](NVNpolygonState *state, int mode) {
    record<PolygonRecord>(state)->mode = static_cast<std::uint8_t>(mode);
  });
  f.add("nvnPolygonStateSetPolygonOffsetEnables", [](NVNpolygonState *state, int enables) {
    record<PolygonRecord>(state)->offset_enables = static_cast<std::uint8_t>(enables);
  });
  f.add("nvnPolygonStateGetCullFace", [](const NVNpolygonState *state) {
    return int{record<PolygonRecord>(state)->cull_face};
  });
  f.add("nvnPolygonStateGetFrontFace", [](const NVNpolygonState *state) {
    return int{record<PolygonRecord>(state)->front_face};
  });
  f.add("nvnPolygonStateGetPolygonMode", [](const NVNpolygonState *state) {
    return int{record<PolygonRecord>(state)->mode};
  });
  f.add("nvnPolygonStateGetPolygonOffsetEnables", [](const NVNpolygonState *state) {
    return int{record<PolygonRecord>(state)->offset_enables};
  });
}

void add_depth_stencil(Functions &f) {
  f.add("nvnDepthStencilStateSetDefaults", [](NVNdepthStencilState *state) {
    constexpr DepthStencilRecord::Face kKeep = {.function = NVN_STENCIL_FUNC_ALWAYS,
                                                .fail = NVN_STENCIL_OP_KEEP,
                                                .depth_fail = NVN_STENCIL_OP_KEEP,
                                                .depth_pass = NVN_STENCIL_OP_KEEP};
    *record<DepthStencilRecord>(state) = {.depth_test = 0,
                                          .depth_write = 1,
                                          .stencil_test = 0,
                                          .depth_function = NVN_DEPTH_FUNC_LESS,
                                          .reserved = 0,
                                          .front = kKeep,
                                          .back = kKeep};
  });
  f.add("nvnDepthStencilStateSetDepthTestEnable", [](NVNdepthStencilState *state, std::uint32_t on) {
    record<DepthStencilRecord>(state)->depth_test = truth(on);
  });
  f.add("nvnDepthStencilStateSetDepthWriteEnable", [](NVNdepthStencilState *state, std::uint32_t on) {
    record<DepthStencilRecord>(state)->depth_write = truth(on);
  });
  f.add("nvnDepthStencilStateSetStencilTestEnable", [](NVNdepthStencilState *state, std::uint32_t on) {
    record<DepthStencilRecord>(state)->stencil_test = truth(on);
  });
  f.add("nvnDepthStencilStateSetDepthFunc", [](NVNdepthStencilState *state, int function) {
    record<DepthStencilRecord>(state)->depth_function = static_cast<std::uint8_t>(function & 0xF);
  });
  f.add("nvnDepthStencilStateSetStencilFunc", [](NVNdepthStencilState *state, int faces, int function) {
    auto *depth = record<DepthStencilRecord>(state);
    if ((faces & NVN_FACE_FRONT) != 0) {
      depth->front.function = static_cast<std::uint16_t>(function & 0xF);
    }
    if ((faces & NVN_FACE_BACK) != 0) {
      depth->back.function = static_cast<std::uint16_t>(function & 0xF);
    }
  });
  f.add("nvnDepthStencilStateSetStencilOp",
        [](NVNdepthStencilState *state, int faces, int fail, int depth_fail, int depth_pass) {
          const auto set = [&](DepthStencilRecord::Face &face) {
            face.fail = static_cast<std::uint16_t>(fail & 0xF);
            face.depth_fail = static_cast<std::uint16_t>(depth_fail & 0xF);
            face.depth_pass = static_cast<std::uint16_t>(depth_pass & 0xF);
          };
          auto *depth = record<DepthStencilRecord>(state);
          if ((faces & NVN_FACE_FRONT) != 0) {
            set(depth->front);
          }
          if ((faces & NVN_FACE_BACK) != 0) {
            set(depth->back);
          }
        });
  f.add("nvnDepthStencilStateGetDepthTestEnable", [](const NVNdepthStencilState *state) {
    return std::uint8_t{record<DepthStencilRecord>(state)->depth_test};
  });
  f.add("nvnDepthStencilStateGetDepthWriteEnable", [](const NVNdepthStencilState *state) {
    return std::uint8_t{record<DepthStencilRecord>(state)->depth_write};
  });
  f.add("nvnDepthStencilStateGetStencilTestEnable", [](const NVNdepthStencilState *state) {
    return std::uint8_t{record<DepthStencilRecord>(state)->stencil_test};
  });
  f.add("nvnDepthStencilStateGetDepthFunc", [](const NVNdepthStencilState *state) {
    return int{record<DepthStencilRecord>(state)->depth_function};
  });
  f.add("nvnDepthStencilStateGetStencilFunc", [](const NVNdepthStencilState *state, int face) {
    const auto *depth = record<DepthStencilRecord>(state);
    return int{face == NVN_FACE_BACK ? depth->back.function : depth->front.function};
  });
  f.add("nvnDepthStencilStateGetStencilOp",
        [](const NVNdepthStencilState *state, int side, int *fail, int *depth_fail, int *depth_pass) {
          const auto *depth = record<DepthStencilRecord>(state);
          const auto &face = side == NVN_FACE_BACK ? depth->back : depth->front;
          *fail = face.fail;
          *depth_fail = face.depth_fail;
          *depth_pass = face.depth_pass;
        });
}

void add_vertex(Functions &f) {
  f.add("nvnVertexAttribStateSetDefaults", [](NVNvertexAttribState *state) {
    *record<VertexAttributeRecord>(state) = {.format = NVN_FORMAT_NONE, .offset = 0, .stream = 0};
  });
  f.add("nvnVertexAttribStateSetFormat", [](NVNvertexAttribState *state, std::uint32_t format, std::int64_t offset) {
    record<VertexAttributeRecord>(state)->format = format & 0xFF;
    record<VertexAttributeRecord>(state)->offset = static_cast<std::uint32_t>(offset) & 0x7FFFF;
  });
  f.add("nvnVertexAttribStateSetStreamIndex", [](NVNvertexAttribState *state, std::uint32_t stream) {
    record<VertexAttributeRecord>(state)->stream = stream & 0x1F;
  });
  f.add("nvnVertexAttribStateGetFormat", [](const NVNvertexAttribState *state, int *format, std::int64_t *offset) {
    *format = static_cast<int>(record<VertexAttributeRecord>(state)->format);
    *offset = record<VertexAttributeRecord>(state)->offset;
  });
  f.add("nvnVertexAttribStateGetStreamIndex", [](const NVNvertexAttribState *state) {
    return std::uint32_t{record<VertexAttributeRecord>(state)->stream};
  });
  f.add("nvnVertexStreamStateSetDefaults", [](NVNvertexStreamState *state) {
    *record<VertexStreamRecord>(state) = {.stride = 0, .divisor = 0};
  });
  f.add("nvnVertexStreamStateSetStride", [](NVNvertexStreamState *state, std::int64_t stride) {
    record<VertexStreamRecord>(state)->stride = static_cast<std::uint32_t>(stride);
  });
  f.add("nvnVertexStreamStateSetDivisor", [](NVNvertexStreamState *state, std::uint32_t divisor) {
    record<VertexStreamRecord>(state)->divisor = divisor;
  });
  f.add("nvnVertexStreamStateGetStride", [](const NVNvertexStreamState *state) {
    return std::int64_t{record<VertexStreamRecord>(state)->stride};
  });
  f.add("nvnVertexStreamStateGetDivisor", [](const NVNvertexStreamState *state) {
    return record<VertexStreamRecord>(state)->divisor;
  });
}

} // namespace

void add_state_functions(Functions &functions) {
  add_blend(functions);
  add_color(functions);
  add_multisample(functions);
  add_polygon(functions);
  add_depth_stencil(functions);
  add_vertex(functions);
}

} // namespace switchport::nvn

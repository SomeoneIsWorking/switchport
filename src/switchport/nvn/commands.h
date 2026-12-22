#pragma once

#include "switchport/nvn/objects.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace switchport::nvn {

inline constexpr std::size_t kStages = 6;
inline constexpr std::size_t kColorTargets = 8;
inline constexpr std::size_t kViewports = 16;
inline constexpr std::size_t kVertexAttributes = 32;
inline constexpr std::size_t kVertexStreams = 16;

/// What a recorded command does. Commands are plain values: the program may reuse its objects at once.
enum class Op : std::uint32_t {
    SetRenderTargets,
    ClearColor,
    ClearDepthStencil,
    BindProgram,
    BindBlend,
    BindColor,
    BindChannelMask,
    BindMultisample,
    BindPolygon,
    BindDepthStencil,
    BindVertexAttributes,
    BindVertexStreams,
    BindBuffers,
    BindHandles,
    SetDescriptorPool,
    Draw,
    DrawIndirect,
    DrawTexture,
    Dispatch,
    Barrier,
    SetViewports,
    SetScissors,
    SetDepthRanges,
    SetStencil,
    SetValue,
    SetPolygonOffset,
    SetBlendColor,
    SetDepthBounds,
    SetPrimitiveRestart,
    CopyBuffer,
    CopyBufferTexture,
    CopyTexture,
    ClearBuffer,
    ClearTexture,
    UpdateBuffer,
    ReportCounter,
    ResetCounter,
    ReportValue,
    FenceSync,
    Call,
};

struct CommandHeader {
    Op op;
    std::uint32_t bytes;
};

struct TextureUse {
    TextureInfo* texture = nullptr;
    TextureViewRecord view;
};
struct SetRenderTargets {
    static constexpr Op kOp = Op::SetRenderTargets;
    std::uint32_t color_count = 0;
    std::array<TextureUse, kColorTargets> color;
    TextureUse depth;
};
struct ClearColor {
    static constexpr Op kOp = Op::ClearColor;
    std::uint32_t target = 0;
    std::uint32_t mask = 0;
    std::array<std::uint32_t, 4> value{};
};
struct ClearDepthStencil {
    static constexpr Op kOp = Op::ClearDepthStencil;
    float depth = 0;
    std::uint32_t clear_depth = 0;
    std::uint32_t stencil = 0;
    std::uint32_t stencil_mask = 0;
};
struct BindProgram {
    static constexpr Op kOp = Op::BindProgram;
    const ProgramInfo* program = nullptr;
    std::uint32_t stages = 0;
};
template <Op kKind, typename Record> struct BindState {
    static constexpr Op kOp = kKind;
    Record state;
};
using BindBlend = BindState<Op::BindBlend, BlendStateRecord>;
using BindColor = BindState<Op::BindColor, ColorStateRecord>;
using BindChannelMask = BindState<Op::BindChannelMask, ChannelMaskRecord>;
using BindMultisample = BindState<Op::BindMultisample, MultisampleRecord>;
using BindPolygon = BindState<Op::BindPolygon, PolygonRecord>;
using BindDepthStencil = BindState<Op::BindDepthStencil, DepthStencilRecord>;

/// Commands with `count` values after them say so with `Trailing`.
struct BindVertexAttributes {
    static constexpr Op kOp = Op::BindVertexAttributes;
    using Trailing = VertexAttributeRecord;
    std::uint64_t count = 0;
};
struct BindVertexStreams {
    static constexpr Op kOp = Op::BindVertexStreams;
    using Trailing = VertexStreamRecord;
    std::uint64_t count = 0;
};
enum class BufferKind : std::uint32_t { Vertex, Uniform, Storage };
struct BindBuffers {
    static constexpr Op kOp = Op::BindBuffers;
    using Trailing = NVNbufferRange;
    BufferKind kind = BufferKind::Vertex;
    std::uint32_t stage = 0;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
enum class HandleKind : std::uint32_t { Texture, Image, SeparateTexture, SeparateSampler };
struct BindHandles {
    static constexpr Op kOp = Op::BindHandles;
    using Trailing = std::uint64_t;
    HandleKind kind = HandleKind::Texture;
    std::uint32_t stage = 0;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
struct SetDescriptorPool {
    static constexpr Op kOp = Op::SetDescriptorPool;
    /// The pool's place in memory names it.
    std::uint64_t address = 0;
    bool samplers = false;
};
struct Draw {
    static constexpr Op kOp = Op::Draw;
    static constexpr std::uint32_t kNoIndices = ~0U;
    std::uint32_t primitive = 0;
    std::uint32_t index_type = kNoIndices;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::int32_t base_vertex = 0;
    std::uint32_t base_instance = 0;
    std::uint32_t instances = 1;
    std::uint64_t indices = 0;
};
struct DrawIndirect {
    static constexpr Op kOp = Op::DrawIndirect;
    std::uint32_t primitive = 0;
    std::uint32_t index_type = Draw::kNoIndices;
    std::uint64_t indices = 0;
    std::uint64_t arguments = 0;
    /// Address of the number of draws, 0 for a single one.
    std::uint64_t draw_count = 0;
    std::uint32_t max_draws = 1;
    std::uint32_t stride = 0;
};
struct DrawTexture {
    static constexpr Op kOp = Op::DrawTexture;
    std::uint64_t handle = 0;
    NVNdrawTextureRegion target{};
    NVNdrawTextureRegion source{};
};
struct Dispatch {
    static constexpr Op kOp = Op::Dispatch;
    std::array<std::uint32_t, 3> groups{};
    std::uint64_t arguments = 0;
};
struct Barrier {
    static constexpr Op kOp = Op::Barrier;
    std::uint64_t bits = 0;
};
struct Viewport {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
};
struct SetViewports {
    static constexpr Op kOp = Op::SetViewports;
    using Trailing = Viewport;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
struct SetScissors {
    static constexpr Op kOp = Op::SetScissors;
    using Trailing = NVNrectangle;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
struct DepthRange {
    float near_value = 0;
    float far_value = 1;
};
struct SetDepthRanges {
    static constexpr Op kOp = Op::SetDepthRanges;
    using Trailing = DepthRange;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
struct SetStencil {
    static constexpr Op kOp = Op::SetStencil;
    enum Field : std::uint32_t { kReference, kWriteMask, kCompareMask };
    std::uint32_t field = 0;
    std::uint32_t faces = 0;
    std::uint32_t value = 0;
};
/// The states that are a single number.
struct SetValue {
    static constexpr Op kOp = Op::SetValue;
    enum Field : std::uint32_t { kDepthClamp, kLineWidth, kPointSize, kPatchSize, kSampleMask, kRasterizerDiscard, kAlphaReference, kRenderEnable };
    std::uint32_t field = 0;
    std::uint32_t bits = 0;
};
struct SetPolygonOffset {
    static constexpr Op kOp = Op::SetPolygonOffset;
    float factor = 0;
    float units = 0;
    float clamp = 0;
};
struct SetBlendColor {
    static constexpr Op kOp = Op::SetBlendColor;
    std::array<float, 4> color{};
};
struct SetDepthBounds {
    static constexpr Op kOp = Op::SetDepthBounds;
    std::uint32_t enable = 0;
    float minimum = 0;
    float maximum = 1;
};
struct SetPrimitiveRestart {
    static constexpr Op kOp = Op::SetPrimitiveRestart;
    std::uint32_t enable = 0;
    std::uint32_t index = 0;
};
struct CopyBuffer {
    static constexpr Op kOp = Op::CopyBuffer;
    std::uint64_t source = 0;
    std::uint64_t destination = 0;
    std::uint64_t size = 0;
};
struct CopyBufferTexture {
    static constexpr Op kOp = Op::CopyBufferTexture;
    TextureUse texture;
    NVNcopyRegion region{};
    std::uint64_t buffer = 0;
    std::uint64_t row_stride = 0;
    std::uint64_t image_stride = 0;
    bool to_texture = false;
};
struct CopyTexture {
    static constexpr Op kOp = Op::CopyTexture;
    TextureUse source;
    TextureUse destination;
    NVNcopyRegion source_region{};
    NVNcopyRegion destination_region{};
    std::uint32_t flags = 0;
    bool resolve = false;
};
struct ClearBuffer {
    static constexpr Op kOp = Op::ClearBuffer;
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    std::uint32_t value = 0;
};
struct ClearTexture {
    static constexpr Op kOp = Op::ClearTexture;
    TextureUse texture;
    NVNcopyRegion region{};
    std::array<std::uint32_t, 4> value{};
    std::uint32_t mask = 0;
};
struct UpdateBuffer {
    static constexpr Op kOp = Op::UpdateBuffer;
    using Trailing = std::uint32_t;
    std::uint64_t buffer = 0;
    std::uint64_t buffer_size = 0;
    std::uint64_t offset = 0;
    std::uint64_t count = 0;
};
struct ReportCounter {
    static constexpr Op kOp = Op::ReportCounter;
    std::uint64_t address = 0;
    std::uint32_t counter = 0;
};
struct ResetCounter {
    static constexpr Op kOp = Op::ResetCounter;
    std::uint32_t counter = 0;
};
struct ReportValue {
    static constexpr Op kOp = Op::ReportValue;
    enum Mode : std::uint32_t { kWrite, kAdd };
    std::uint64_t address = 0;
    std::uint32_t value = 0;
    std::uint32_t mode = kWrite;
};
struct FenceSync {
    static constexpr Op kOp = Op::FenceSync;
    /// Which of the recording's fences: the queue gives each its ticket.
    std::uint64_t index = 0;
};
struct Call {
    static constexpr Op kOp = Op::Call;
    std::uint64_t index = 0;
};

/// A finished command buffer: immutable, shared by its handle and every submission that runs it.
class Recording {
public:
    template <typename Command> void append(const Command& command, const typename Command::Trailing* values, std::size_t count) {
        const std::size_t trailing = count * sizeof(*values);
        std::memcpy(allocate(Command::kOp, sizeof(Command), trailing) + sizeof(Command), values, trailing);
        std::memcpy(last_, &command, sizeof(Command));
    }
    template <typename Command> void append(const Command& command) {
        std::memcpy(allocate(Command::kOp, sizeof(Command), 0), &command, sizeof(Command));
    }

    /// Calls `visit(header, payload)` for each command in order.
    template <typename Visit> void for_each(Visit&& visit) const {
        const std::uint8_t* cursor = reinterpret_cast<const std::uint8_t*>(words_.data());
        const std::uint8_t* const end = cursor + words_.size() * sizeof(std::uint64_t);
        while (cursor < end) {
            const auto* header = reinterpret_cast<const CommandHeader*>(cursor);
            visit(*header, cursor + sizeof(CommandHeader));
            cursor += header->bytes;
        }
    }

    std::vector<std::shared_ptr<const Recording>> calls;
    std::vector<SyncRecord*> fences;

private:
    std::uint8_t* allocate(Op op, std::size_t fixed, std::size_t trailing) {
        const std::size_t words = (sizeof(CommandHeader) + fixed + trailing + 7) / 8;
        const std::size_t start = words_.size();
        words_.resize(start + words);
        auto* header = reinterpret_cast<CommandHeader*>(words_.data() + start);
        *header = {.op = op, .bytes = static_cast<std::uint32_t>(words * 8)};
        last_ = reinterpret_cast<std::uint8_t*>(header + 1);
        return last_;
    }

    std::vector<std::uint64_t> words_;
    std::uint8_t* last_ = nullptr;
};

template <typename Command> const Command& payload(const std::uint8_t* data) {
    return *reinterpret_cast<const Command*>(data);
}
template <typename Command> const typename Command::Trailing* trailing(const Command& command) {
    return reinterpret_cast<const typename Command::Trailing*>(&command + 1);
}

} // namespace switchport::nvn

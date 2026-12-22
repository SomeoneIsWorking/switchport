#include "switchport/services/opus.h"

#include <opus.h>
#include <opus_multistream.h>

#include <array>
#include <mutex>

namespace switchport::services {

namespace {

inline constexpr Result kInvalidLength{111, 3};
inline constexpr Result kInvalidPacket{111, 17};
inline constexpr Result kInvalidParameters{111, 1001};
/// Room the program sets aside for a decoder; nothing is kept there.
inline constexpr std::uint32_t kWorkBufferBytes = 0x10000;

struct Shape {
    std::int32_t sample_rate = 0;
    std::int32_t channels = 0;
    std::int32_t streams = 0;
    std::int32_t stereo_streams = 0;
    std::array<std::uint8_t, 0x100> mapping{};
};

std::uint32_t big_endian(const std::uint8_t* data) {
    return std::uint32_t{data[0]} << 24 | std::uint32_t{data[1]} << 16 | std::uint32_t{data[2]} << 8 | data[3];
}

/// Every stream layout goes through the multistream decoder; a plain one is a single stream.
class OpusStream final : public ipc::Service {
public:
    OpusStream(const Shape& shape, OpusMSDecoder* decoder) : Service("IHardwareOpusDecoder"), shape_(shape), decoder_(decoder) {
        accept(1, "SetContext");
        accept(3, "SetContextForMultiStream");
        for (const std::uint32_t id : {0U, 2U}) {
            on(id, "DecodeInterleavedOld", [this](ipc::Request& request) { return decode(request, false, false); });
        }
        for (const std::uint32_t id : {4U, 5U}) {
            on(id, "DecodeInterleavedWithPerfOld", [this](ipc::Request& request) { return decode(request, true, false); });
        }
        for (const std::uint32_t id : {6U, 7U, 8U, 9U}) {
            on(id, "DecodeInterleaved", [this](ipc::Request& request) { return decode(request, true, request.in<std::uint8_t>() != 0); });
        }
    }

private:
    struct Destroy {
        void operator()(OpusMSDecoder* decoder) const {
            opus_multistream_decoder_destroy(decoder);
        }
    };

    Result decode(ipc::Request& request, bool with_time, bool reset) {
        constexpr std::size_t kHeaderBytes = 8;
        const auto input = request.input();
        const auto output = request.output();
        if (input.size() < kHeaderBytes || big_endian(input.data()) > input.size() - kHeaderBytes) {
            return kInvalidLength;
        }
        const std::uint32_t length = big_endian(input.data());
        const std::lock_guard lock(mutex_);
        if (reset) {
            opus_multistream_decoder_ctl(decoder_.get(), OPUS_RESET_STATE);
        }
        const auto room = output.size() / sizeof(opus_int16) / static_cast<std::size_t>(shape_.channels);
        const int samples = opus_multistream_decode(decoder_.get(), input.data() + kHeaderBytes, static_cast<opus_int32>(length),
                                                    reinterpret_cast<opus_int16*>(output.data()), static_cast<int>(room), 0);
        if (samples < 0) {
            return samples == OPUS_BUFFER_TOO_SMALL ? kInvalidLength : kInvalidPacket;
        }
        request.out(static_cast<std::uint32_t>(length + kHeaderBytes));
        request.out(static_cast<std::uint32_t>(samples));
        if (with_time) {
            request.out(std::uint64_t{0});
        }
        return kSuccess;
    }

    Shape shape_;
    std::mutex mutex_;
    std::unique_ptr<OpusMSDecoder, Destroy> decoder_;
};

Shape plain_shape(ipc::Request& request) {
    Shape shape;
    shape.sample_rate = request.in<std::int32_t>();
    shape.channels = request.in<std::int32_t>();
    shape.streams = 1;
    shape.stereo_streams = shape.channels == 2 ? 1 : 0;
    shape.mapping = {0, 1};
    return shape;
}

class OpusDecoders final : public ipc::Service {
public:
    OpusDecoders() : Service("hwopus") {
        const auto open_stream = [](ipc::Request& request, const Shape& shape) {
            int error = OPUS_OK;
            OpusMSDecoder* decoder = opus_multistream_decoder_create(shape.sample_rate, shape.channels, shape.streams, shape.stereo_streams,
                                                                     shape.mapping.data(), &error);
            if (decoder == nullptr) {
                return kInvalidParameters;
            }
            request.move_object(std::make_shared<OpusStream>(shape, decoder));
            return kSuccess;
        };
        const auto open_plain = [open_stream](ipc::Request& request) { return open_stream(request, plain_shape(request)); };
        const auto open_many = [open_stream](ipc::Request& request) {
            Shape shape;
            const auto source = request.input();
            // The larger form has its flags between the counts and the mapping.
            constexpr std::size_t kCountsBytes = 16;
            constexpr std::size_t kPlainBytes = 0x110;
            const std::size_t mapping = source.size() > kPlainBytes ? kCountsBytes + 8 : kCountsBytes;
            if (source.size() < mapping + shape.mapping.size()) {
                return kInvalidParameters;
            }
            std::memcpy(&shape, source.data(), kCountsBytes);
            std::memcpy(shape.mapping.data(), source.data() + mapping, shape.mapping.size());
            return open_stream(request, shape);
        };
        on(0, "OpenHardwareOpusDecoder", open_plain);
        on(2, "OpenHardwareOpusDecoderForMultiStream", open_many);
        on(4, "OpenHardwareOpusDecoderEx", open_plain);
        on(6, "OpenHardwareOpusDecoderForMultiStreamEx", open_many);
        for (const std::uint32_t id : {1U, 3U, 5U, 7U, 8U, 9U}) {
            answer(id, "GetWorkBufferSize", kWorkBufferBytes);
        }
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_opus_decoders() {
    return std::make_shared<OpusDecoders>();
}

} // namespace switchport::services

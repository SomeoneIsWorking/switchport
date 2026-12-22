#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace switchport::audio {

inline constexpr std::size_t kWaveBuffers = 4;

enum class SampleFormat : std::uint8_t { Invalid = 0, Pcm8 = 1, Pcm16 = 2, Pcm24 = 3, Pcm32 = 4, Float = 5, Adpcm = 6 };

/// A stretch of sound in the program's memory.
struct WaveBuffer {
    const std::uint8_t* data = nullptr;
    std::uint64_t size = 0;
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::uint32_t loop_start = 0;
    std::uint32_t loop_end = 0;
    std::int32_t loop_count = 0;
    bool loops = false;
    bool ends_stream = false;
    /// The ADPCM decoder's state at the start, null when the voice's own continues.
    const std::uint8_t* adpcm_context = nullptr;
};

struct AdpcmState {
    std::uint16_t scale = 0;
    std::int16_t last = 0;
    std::int16_t before_last = 0;
};

/// What a voice plays, the same for all its channels.
struct VoiceSource {
    SampleFormat format = SampleFormat::Invalid;
    std::uint32_t channels = 0;
    /// Source samples for each output sample.
    float rate = 1;
    bool restarts_count_on_loop = false;
    std::span<const std::int16_t> adpcm_coefficients;
    std::array<WaveBuffer, kWaveBuffers> buffers;
};

/// One channel's place in its voice's wave buffers.
class ChannelReader {
public:
    void reset() {
        *this = {};
    }
    /// The program filled this buffer and wants it played.
    void queue(std::size_t buffer) {
        queued_.at(buffer) = true;
    }
    [[nodiscard]] bool queued(std::size_t buffer) const {
        return queued_.at(buffer);
    }
    /// Gives a buffer back unplayed.
    void skip(std::size_t buffer);
    /// Gives all buffers back and forgets the position.
    void stop();

    /// Fills `output` with samples in the 16-bit range, silence where the voice has none.
    void read(const VoiceSource& source, std::uint32_t channel, std::span<float> output);

    [[nodiscard]] std::uint32_t buffers_played() const {
        return played_buffers_;
    }
    [[nodiscard]] std::uint64_t samples_played() const {
        return played_samples_;
    }

private:
    static constexpr std::size_t kTaps = 4;

    std::size_t decode(const VoiceSource& source, std::uint32_t channel, std::span<float> output);
    std::size_t decode_adpcm(const VoiceSource& source, const WaveBuffer& buffer, std::uint32_t first, std::span<float> output);
    void finish_buffer(const WaveBuffer& buffer);

    std::array<bool, kWaveBuffers> queued_{};
    std::size_t buffer_ = 0;
    std::uint32_t offset_ = 0;
    std::int32_t loops_done_ = 0;
    std::uint32_t played_buffers_ = 0;
    std::uint64_t played_samples_ = 0;
    float fraction_ = 0;
    std::array<float, kTaps> history_{};
    AdpcmState adpcm_;
    std::vector<float> decoded_;
};

} // namespace switchport::audio

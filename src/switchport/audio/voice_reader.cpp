#include "switchport/audio/voice_reader.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace switchport::audio {

namespace {

constexpr std::uint32_t kAdpcmFrameSamples = 14;
constexpr std::uint32_t kAdpcmFrameBytes = 8;
constexpr float kSampleRange = 32768.0F;

template <typename Sample> Sample sample_at(const WaveBuffer& buffer, std::uint64_t index) {
    Sample value{};
    const std::uint64_t offset = index * sizeof(Sample);
    if (offset + sizeof(Sample) <= buffer.size) {
        std::memcpy(&value, buffer.data + offset, sizeof(Sample));
    }
    return value;
}

/// Catmull-Rom through four neighbours.
float interpolate(const float* s, float t) {
    const float a = (3 * (s[1] - s[2]) - s[0] + s[3]) * 0.5F;
    const float b = s[0] - 2.5F * s[1] + 2 * s[2] - 0.5F * s[3];
    const float c = (s[2] - s[0]) * 0.5F;
    return ((a * t + b) * t + c) * t + s[1];
}

} // namespace

void ChannelReader::skip(std::size_t buffer) {
    queued_.at(buffer) = false;
    buffer_ = (buffer_ + 1) % kWaveBuffers;
    ++played_buffers_;
    offset_ = 0;
    loops_done_ = 0;
}

void ChannelReader::stop() {
    for (std::size_t buffer = 0; buffer < kWaveBuffers; ++buffer) {
        if (queued_.at(buffer)) {
            skip(buffer);
        }
    }
    offset_ = 0;
    played_samples_ = 0;
    fraction_ = 0;
    history_ = {};
    adpcm_ = {};
}

void ChannelReader::finish_buffer(const WaveBuffer& buffer) {
    skip(buffer_);
    if (buffer.ends_stream) {
        played_samples_ = 0;
    }
}

std::size_t ChannelReader::decode_adpcm(const VoiceSource& source, const WaveBuffer& buffer, std::uint32_t first, std::span<float> output) {
    if (offset_ == 0 && buffer.adpcm_context != nullptr) {
        std::memcpy(&adpcm_, buffer.adpcm_context, sizeof(adpcm_));
    }
    for (std::size_t i = 0; i < output.size(); ++i) {
        const std::uint32_t position = first + static_cast<std::uint32_t>(i);
        const std::uint64_t frame = std::uint64_t{position / kAdpcmFrameSamples} * kAdpcmFrameBytes;
        const std::uint32_t inside = position % kAdpcmFrameSamples;
        const std::uint64_t place = frame + 1 + inside / 2;
        if (place >= buffer.size) {
            return i;
        }
        if (inside == 0) {
            adpcm_.scale = buffer.data[frame];
        }
        const std::uint8_t pair = buffer.data[place];
        const int nibble = (inside & 1) != 0 ? pair & 0xF : pair >> 4;
        const int difference = (nibble ^ 8) - 8;
        const std::size_t coefficients = (adpcm_.scale >> 4 & 0xF) * std::size_t{2};
        const auto coefficient = [&](std::size_t index) { return index < source.adpcm_coefficients.size() ? int{source.adpcm_coefficients[index]} : 0; };
        const int predicted = coefficient(coefficients) * adpcm_.last + coefficient(coefficients + 1) * adpcm_.before_last;
        const int value = (difference * (2048 << (adpcm_.scale & 0xF)) + predicted + 1024) >> 11;
        adpcm_.before_last = adpcm_.last;
        adpcm_.last = static_cast<std::int16_t>(std::clamp(value, -32768, 32767));
        output[i] = adpcm_.last;
    }
    return output.size();
}

std::size_t ChannelReader::decode(const VoiceSource& source, std::uint32_t channel, std::span<float> output) {
    std::size_t done = 0;
    while (done < output.size() && queued_.at(buffer_)) {
        const WaveBuffer& buffer = source.buffers.at(buffer_);
        const bool in_loop = loops_done_ > 0 && buffer.loop_start != 0 && buffer.loop_end != 0 && buffer.loop_start <= buffer.loop_end;
        const std::uint32_t start = in_loop ? buffer.loop_start : buffer.start;
        const std::uint32_t end = in_loop ? buffer.loop_end : buffer.end;
        const std::uint32_t length = end > start ? end - start : 0;
        const std::size_t wanted = std::min<std::size_t>(output.size() - done, length - std::min(offset_, length));
        const std::span<float> target = output.subspan(done, wanted);
        std::size_t read = 0;
        if (buffer.data != nullptr && source.format == SampleFormat::Adpcm) {
            read = decode_adpcm(source, buffer, start + offset_, target);
        } else if (buffer.data != nullptr && (source.format == SampleFormat::Pcm16 || source.format == SampleFormat::Float)) {
            const std::uint64_t first = std::uint64_t{start + offset_} * source.channels + channel;
            for (float& value : target) {
                const std::uint64_t index = first + read++ * source.channels;
                value = source.format == SampleFormat::Pcm16 ? sample_at<std::int16_t>(buffer, index) : sample_at<float>(buffer, index) * kSampleRange;
            }
        }
        done += read;
        offset_ += static_cast<std::uint32_t>(read);
        played_samples_ += read;
        if (read != 0 && offset_ < length) {
            continue;
        }
        if (!buffer.loops || read == 0) {
            finish_buffer(buffer);
            continue;
        }
        offset_ = 0;
        ++loops_done_;
        if (buffer.loop_count >= 0 && loops_done_ > buffer.loop_count) {
            finish_buffer(buffer);
        } else if (source.restarts_count_on_loop) {
            played_samples_ = 0;
        }
    }
    return done;
}

void ChannelReader::read(const VoiceSource& source, std::uint32_t channel, std::span<float> output) {
    const float reach = fraction_ + source.rate * static_cast<float>(output.size());
    const auto needed = static_cast<std::size_t>(std::max(reach, 0.0F));
    decoded_.assign(needed + kTaps, 0.0F);
    std::ranges::copy(history_, decoded_.begin());
    decode(source, channel, std::span(decoded_).subspan(kTaps));
    for (std::size_t i = 0; i < output.size(); ++i) {
        const float position = fraction_ + source.rate * static_cast<float>(i);
        const auto index = static_cast<std::size_t>(position);
        output[i] = interpolate(decoded_.data() + index, position - static_cast<float>(index));
    }
    fraction_ = reach - static_cast<float>(needed);
    std::copy_n(decoded_.end() - kTaps, kTaps, history_.begin());
}

} // namespace switchport::audio

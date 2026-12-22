#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>

struct SDL_AudioStream;

namespace switchport::audio {

/// Where finished sound goes: the host's speakers, or nowhere at the same pace.
class Output {
public:
    /// Falls back to silence when the host has no device.
    Output(std::uint32_t sample_rate, std::uint32_t channels, bool audible);

    /// True when it wants more sound now.
    [[nodiscard]] bool wants_more() const;
    void push(std::span<const std::int16_t> samples);

private:
    static constexpr std::chrono::milliseconds kQueued{20};

    struct CloseStream {
        void operator()(SDL_AudioStream* stream) const;
    };
    using Clock = std::chrono::steady_clock;

    std::uint32_t sample_rate_;
    std::uint32_t channels_;
    std::unique_ptr<SDL_AudioStream, CloseStream> stream_;
    /// When everything pushed so far has been played, without a device.
    Clock::time_point silent_until_ = Clock::now();
};

} // namespace switchport::audio

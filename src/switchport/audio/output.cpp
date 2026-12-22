#include "switchport/audio/output.h"

#include <SDL3/SDL.h>
#include <lucent/log.h>

#include <algorithm>

namespace switchport::audio {

void Output::CloseStream::operator()(SDL_AudioStream* stream) const {
    SDL_DestroyAudioStream(stream);
}

Output::Output(std::uint32_t sample_rate, std::uint32_t channels, bool audible) : sample_rate_(sample_rate), channels_(channels) {
    if (!audible) {
        return;
    }
    const SDL_AudioSpec format{.format = SDL_AUDIO_S16, .channels = static_cast<int>(channels), .freq = static_cast<int>(sample_rate)};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        stream_.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr));
    }
    if (stream_ == nullptr) {
        lucent::warn("audio", "no sound: {}", SDL_GetError());
        return;
    }
    SDL_ResumeAudioStreamDevice(stream_.get());
}

bool Output::wants_more() const {
    if (stream_ == nullptr) {
        return silent_until_ < Clock::now() + kQueued;
    }
    const std::int64_t bytes = std::int64_t{sample_rate_} * channels_ * static_cast<std::int64_t>(sizeof(std::int16_t)) * kQueued.count() / 1000;
    return SDL_GetAudioStreamQueued(stream_.get()) < bytes;
}

void Output::push(std::span<const std::int16_t> samples) {
    if (stream_ != nullptr) {
        SDL_PutAudioStreamData(stream_.get(), samples.data(), static_cast<int>(samples.size_bytes()));
        return;
    }
    const std::chrono::nanoseconds length{std::int64_t{1'000'000'000} * static_cast<std::int64_t>(samples.size() / channels_) / sample_rate_};
    silent_until_ = std::max(silent_until_, Clock::now()) + length;
}

} // namespace switchport::audio

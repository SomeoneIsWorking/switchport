#include "switchport/audio/output.h"

#include <SDL3/SDL.h>
#include <lucent/log.h>

#include <algorithm>

namespace switchport::audio {

void Output::CloseStream::operator()(SDL_AudioStream *stream) const {
  SDL_DestroyAudioStream(stream);
}

Output::Output(std::uint32_t sample_rate, std::uint32_t channels, const OutputOptions &options)
    : sample_rate_(sample_rate), channels_(channels) {
  if (!options.record_folder.empty()) {
    recording_.emplace(options.record_folder, sample_rate, channels);
  }
  if (!options.audible) {
    return;
  }
  const SDL_AudioSpec format{
      .format = SDL_AUDIO_S16, .channels = static_cast<int>(channels), .freq = static_cast<int>(sample_rate)};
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
    return played_until_ < Clock::now() + kQueued;
  }
  const std::int64_t bytes =
      std::int64_t{sample_rate_} * channels_ * static_cast<std::int64_t>(sizeof(std::int16_t)) * kQueued.count() / 1000;
  return SDL_GetAudioStreamQueued(stream_.get()) < bytes;
}

void Output::push(std::span<const std::int16_t> samples) {
  if (stream_ != nullptr) {
    SDL_PutAudioStreamData(stream_.get(), samples.data(), static_cast<int>(samples.size_bytes()));
  }
  const Clock::time_point now = Clock::now();
  const std::chrono::duration<double> late = now - played_until_;
  if (late.count() > 0) {
    lucent::debug("audio", "the program's sound comes {:.1f} ms late", late.count() * 1000);
    if (recording_) {
      recording_->add_silence(static_cast<std::uint64_t>(late.count() * sample_rate_));
    }
  }
  if (recording_) {
    recording_->add(samples);
  }
  const std::chrono::nanoseconds length{std::int64_t{1'000'000'000} *
                                        static_cast<std::int64_t>(samples.size() / channels_) / sample_rate_};
  played_until_ = std::max(played_until_, now) + length;
}

} // namespace switchport::audio

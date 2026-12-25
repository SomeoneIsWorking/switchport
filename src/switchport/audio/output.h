#pragma once

#include "switchport/audio/recording.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>

struct SDL_AudioStream;

namespace switchport::audio {

struct OutputOptions {
  bool audible = true;
  /// A folder that gets everything played as `<n>.wav`, with the moments the program was late as silence; empty for
  /// none.
  std::filesystem::path record_folder;
};

/// Where finished sound goes: the host's speakers, or nowhere at the same pace.
class Output {
public:
  /// Falls back to silence when the host has no device.
  Output(std::uint32_t sample_rate, std::uint32_t channels, const OutputOptions &options);

  /// True when it wants more sound now.
  [[nodiscard]] bool wants_more() const;
  void push(std::span<const std::int16_t> samples);

private:
  /// Kept beside what the device takes at once, for the time until the next look.
  static constexpr std::chrono::milliseconds kSpare{10};

  [[nodiscard]] std::chrono::nanoseconds taken_at_once() const;

  struct CloseStream {
    void operator()(SDL_AudioStream *stream) const;
  };
  using Clock = std::chrono::steady_clock;

  std::uint32_t sample_rate_;
  std::uint32_t channels_;
  std::unique_ptr<SDL_AudioStream, CloseStream> stream_;
  std::optional<Recording> recording_;
  /// When everything pushed so far has been played, by the host's clock.
  Clock::time_point played_until_ = Clock::now();
};

} // namespace switchport::audio

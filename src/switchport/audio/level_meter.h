#pragma once

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace switchport::audio {

/// Logs the loudest sample of each channel once a second of sound, so that a silent program can be told from a silent
/// device.
class LevelMeter {
public:
  /// `rate` and `channels` of the 16-bit samples to come.
  LevelMeter(std::uint32_t rate, std::uint32_t channels) : period_(std::size_t{rate} * channels), channels_(channels) {}

  void add(std::span<const std::int16_t> samples) {
    for (const std::int16_t sample : samples) {
      int &peak = peaks_.at(seen_ % channels_ % peaks_.size());
      peak = std::max(peak, std::abs(int{sample}));
      if (++seen_ == period_) {
        lucent::debug("audio",
                      "loudest samples of the second: {} {} {} {} {} {}",
                      peaks_[0],
                      peaks_[1],
                      peaks_[2],
                      peaks_[3],
                      peaks_[4],
                      peaks_[5]);
        peaks_ = {};
        seen_ = 0;
      }
    }
  }

private:
  std::size_t period_;
  std::uint32_t channels_;
  std::size_t seen_ = 0;
  std::array<int, 6> peaks_{};
};

} // namespace switchport::audio

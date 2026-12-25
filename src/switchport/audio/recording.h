#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

namespace switchport::audio {

/// A WAV file of 16-bit samples that is whole after each call, so a run that is killed leaves a good one.
class Recording {
public:
  /// Makes the next free `<n>.wav` in the folder.
  Recording(const std::filesystem::path &folder, std::uint32_t sample_rate, std::uint32_t channels);

  void add(std::span<const std::int16_t> samples);
  /// So many samples of each channel in which nothing was heard.
  void add_silence(std::uint64_t length);

private:
  void write(std::span<const std::int16_t> samples);
  void write_header();

  std::ofstream file_;
  std::uint32_t sample_rate_;
  std::uint32_t channels_;
  std::uint32_t bytes_ = 0;
};

} // namespace switchport::audio

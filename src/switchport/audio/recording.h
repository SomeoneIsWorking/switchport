#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace switchport::audio {

/// A WAV file of 16-bit samples that is whole after each write, so a run that is killed leaves a good one. A thread of
/// its own writes it, because a busy drive would hold up the sound.
class Recording {
public:
  /// Makes the next free `<n>.wav` in the folder.
  Recording(const std::filesystem::path &folder, std::uint32_t sample_rate, std::uint32_t channels);
  ~Recording();
  Recording(const Recording &) = delete;
  Recording &operator=(const Recording &) = delete;

  void add(std::span<const std::int16_t> samples);
  /// So many samples of each channel in which nothing was heard.
  void add_silence(std::uint64_t length);

private:
  void run();
  void write_header();

  std::ofstream file_;
  std::uint32_t sample_rate_;
  std::uint32_t channels_;
  std::uint32_t bytes_ = 0;

  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::int16_t> waiting_;
  bool stopping_ = false;
  std::thread thread_;
};

} // namespace switchport::audio

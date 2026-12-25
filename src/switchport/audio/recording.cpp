#include "switchport/audio/recording.h"

#include <lucent/log.h>

#include <array>
#include <string>
#include <vector>

namespace switchport::audio {

namespace {

inline constexpr std::uint32_t kSampleBytes = sizeof(std::int16_t);

struct Header {
  std::array<char, 4> riff{'R', 'I', 'F', 'F'};
  std::uint32_t rest = 0;
  std::array<char, 8> wave_format{'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
  std::uint32_t format_bytes = 16;
  std::uint16_t whole_numbers = 1;
  std::uint16_t channels = 0;
  std::uint32_t sample_rate = 0;
  std::uint32_t bytes_per_second = 0;
  std::uint16_t frame_bytes = 0;
  std::uint16_t sample_bits = kSampleBytes * 8;
  std::array<char, 4> data{'d', 'a', 't', 'a'};
  std::uint32_t data_bytes = 0;
};
static_assert(sizeof(Header) == 44);

std::filesystem::path free_name(const std::filesystem::path &folder) {
  std::filesystem::create_directories(folder);
  for (int number = 0;; ++number) {
    std::filesystem::path file = folder / (std::to_string(number) + ".wav");
    if (!std::filesystem::exists(file)) {
      return file;
    }
  }
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): in the order of every sound interface here
Recording::Recording(const std::filesystem::path &folder, std::uint32_t sample_rate, std::uint32_t channels)
    : file_(free_name(folder), std::ios::binary), sample_rate_(sample_rate), channels_(channels) {
  if (!file_) {
    lucent::warn("audio", "the sound cannot be recorded in {}", folder.string());
  }
  thread_ = std::thread([this] {
    run();
  });
}

Recording::~Recording() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  changed_.notify_one();
  thread_.join();
}

void Recording::add(std::span<const std::int16_t> samples) {
  {
    const std::lock_guard lock(mutex_);
    waiting_.insert(waiting_.end(), samples.begin(), samples.end());
  }
  changed_.notify_one();
}

void Recording::add_silence(std::uint64_t length) {
  const std::lock_guard lock(mutex_);
  waiting_.resize(waiting_.size() + length * channels_);
}

void Recording::run() {
  write_header();
  std::vector<std::int16_t> samples;
  std::unique_lock lock(mutex_);
  while (!stopping_ || !waiting_.empty()) {
    changed_.wait(lock, [this] {
      return stopping_ || !waiting_.empty();
    });
    samples.clear();
    samples.swap(waiting_);
    lock.unlock();
    const std::span<const std::int16_t> all(samples);
    file_.write(reinterpret_cast<const char *>(all.data()), static_cast<std::streamsize>(all.size_bytes()));
    bytes_ += static_cast<std::uint32_t>(all.size_bytes());
    write_header();
    lock.lock();
  }
}

void Recording::write_header() {
  const std::uint32_t frame_bytes = channels_ * kSampleBytes;
  const Header header{.rest = static_cast<std::uint32_t>(sizeof(Header) - 8) + bytes_,
                      .channels = static_cast<std::uint16_t>(channels_),
                      .sample_rate = sample_rate_,
                      .bytes_per_second = sample_rate_ * frame_bytes,
                      .frame_bytes = static_cast<std::uint16_t>(frame_bytes),
                      .data_bytes = bytes_};
  file_.seekp(0);
  file_.write(reinterpret_cast<const char *>(&header), sizeof(header));
  file_.seekp(0, std::ios::end);
}

} // namespace switchport::audio

#include "switchport/audio/recording.h"

#include <lucent/log.h>

#include <algorithm>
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
  write_header();
}

void Recording::add(std::span<const std::int16_t> samples) {
  write(samples);
  write_header();
}

void Recording::add_silence(std::uint64_t length) {
  const std::vector<std::int16_t> second(std::size_t{sample_rate_} * channels_);
  for (std::uint64_t left = length * channels_; left > 0;) {
    const auto part = std::min<std::uint64_t>(left, second.size());
    write(std::span(second).first(part));
    left -= part;
  }
  write_header();
}

void Recording::write(std::span<const std::int16_t> samples) {
  file_.write(reinterpret_cast<const char *>(samples.data()), static_cast<std::streamsize>(samples.size_bytes()));
  bytes_ += static_cast<std::uint32_t>(samples.size_bytes());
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

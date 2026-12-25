// Plays an even level into a file through the sound output, for devices that take different amounts at once. A sample
// of silence between the first and the last means the device found nothing to play.

#include "switchport/audio/output.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

namespace switchport::audio {

namespace {

constexpr std::uint32_t kRate = 48000;
constexpr std::uint32_t kChannels = 2;
constexpr std::int16_t kLevel = 1000;
constexpr std::chrono::milliseconds kLength{1500};

void play(const std::filesystem::path &file, const char *frames) {
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
  SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, file.string().c_str());
  SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);
  {
    Output output(kRate, kChannels, {});
    const std::vector<std::int16_t> piece(std::size_t{kRate} / 200 * kChannels, kLevel);
    const auto end = std::chrono::steady_clock::now() + kLength;
    while (std::chrono::steady_clock::now() < end) {
      if (output.wants_more()) {
        output.push(piece);
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
      }
    }
  }
  SDL_Quit();
}

/// Samples of silence inside what was played; all of it when nothing was.
std::size_t silence_in(const std::filesystem::path &file) {
  std::ifstream input(file, std::ios::binary);
  const std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {});
  std::vector<bool> heard(bytes.size() / sizeof(std::int16_t));
  for (std::size_t i = 0; i < heard.size(); ++i) {
    heard[i] = bytes[2 * i] != 0 || bytes[2 * i + 1] != 0;
  }
  const auto first = std::ranges::find(heard, true);
  if (first == heard.end()) {
    return heard.size() + 1;
  }
  const auto last = std::find(heard.rbegin(), heard.rend(), true).base();
  return static_cast<std::size_t>(std::count(first, last, false));
}

int run(const std::filesystem::path &folder) {
  int failures = 0;
  constexpr std::array kFrames = {"240", "480", "1024", "2048"};
  for (const char *frames : kFrames) {
    const std::filesystem::path file = folder / "sound_output_test.raw";
    play(file, frames);
    const std::size_t silence = silence_in(file);
    std::filesystem::remove(file);
    std::printf("%s frames at once: %zu samples of silence\n", frames, silence);
    failures += silence == 0 ? 0 : 1;
  }
  return failures;
}

} // namespace

} // namespace switchport::audio

int main(int count, char **arguments) {
  return switchport::audio::run(count > 1 ? arguments[1] : ".");
}

// Translates the code a recorded run reached, in its order and on as many threads as there were cores, without running
// the game. See docs/translation.md.

#include "switchport/cpu/core.h"
#include "switchport/loader/game_packages.h"
#include "switchport/loader/module_placement.h"

#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace switchport::tools {

namespace {

using Clock = std::chrono::steady_clock;

inline constexpr std::size_t kCores = 4;
/// Work of one window has to be done before the next begins, as the game waits for a picture.
inline constexpr std::uint64_t kWindowTicks = cpu::kTicksPerSecond / 20;

inline constexpr std::chrono::milliseconds kWindow{50};

inline constexpr std::uint64_t kRuntimeCodeBytes = 0x100000;

inline constexpr std::string_view kHelp =
    R"(usage: switchport_replay_translation KEYS BLOCKS HISTORY SHIPPED PACKAGE...

Translates the blocks a recorded run translated and prints what it cost.

KEYS      the console's prod.keys
BLOCKS    text, one block a line: system tick, core, location in hexadecimal
HISTORY   a file for the blocks reached, translated in the background when it is there from an earlier call; - for none
SHIPPED   a list of blocks as the port brings one, from switchport_merge_history; - for none
PACKAGE   the game's XCI and NSP files

Prints the time each core's thread spent translating, and the windows of 50 ms in which a core lost the most. Each window takes its
50 ms, as in the recorded run.
)";

struct Recording {
  /// For each window, what each core reached.
  std::vector<std::array<std::vector<std::uint64_t>, kCores>> windows;
};

Recording read_recording(const std::filesystem::path &file) {
  std::ifstream input(file);
  if (!input) {
    throw std::runtime_error(std::format("cannot read {}", file.string()));
  }
  Recording recording;
  std::uint64_t tick = 0;
  std::size_t core = 0;
  std::uint64_t location = 0;
  std::uint64_t first = 0;
  while (input >> std::dec >> tick >> core >> std::hex >> location) {
    if (recording.windows.empty()) {
      first = tick;
    }
    const std::size_t window = tick < first ? 0 : (tick - first) / kWindowTicks;
    if (window >= recording.windows.size()) {
      recording.windows.resize(window + 1);
    }
    recording.windows[window].at(core).push_back(location);
  }
  return recording;
}

double milliseconds(Clock::duration time) {
  return std::chrono::duration<double, std::milli>(time).count();
}

void replay(std::span<char *> arguments) {
  const std::vector<std::filesystem::path> files(arguments.begin() + 4, arguments.end());
  const loader::GamePackages packages(arguments[0], files);
  memory::AddressSpace memory;
  const std::string key = loader::code_identity(loader::place_modules(packages, memory));
  // The runtime puts its own small pieces of guest code at the end; here they are empty.
  memory.commit(memory.code().end() - kRuntimeCodeBytes, kRuntimeCodeBytes, memory::Kind::Shared, memory::kRead);
  const Recording recording = read_recording(arguments[1]);

  cpu::Exclusives exclusives(kCores);
  cpu::TranslatedCode code(exclusives, memory.code());
  if (std::string_view(arguments[2]) != "-") {
    code.remember({.own = arguments[2], .shipped = arguments[3]}, key);
  }

  std::vector<std::array<Clock::duration, kCores>> spent(recording.windows.size());
  std::array<std::size_t, kCores> reached{};
  std::array<std::size_t, kCores> translated{};
  auto next_window = Clock::now();
  std::barrier window_end(static_cast<std::ptrdiff_t>(kCores), [&]() noexcept {
    next_window = std::max(next_window + kWindow, Clock::now());
    std::this_thread::sleep_until(next_window);
  });
  {
    std::vector<std::jthread> threads;
    threads.reserve(kCores);
    for (std::size_t core = 0; core < kCores; ++core) {
      threads.emplace_back([&, core] {
        for (std::size_t window = 0; window < recording.windows.size(); ++window) {
          const auto begin = Clock::now();
          for (const std::uint64_t location : recording.windows[window][core]) {
            translated[core] += code.translate(location) ? 1U : 0U;
          }
          spent[window][core] = Clock::now() - begin;
          reached[core] += recording.windows[window][core].size();
          window_end.arrive_and_wait();
        }
      });
    }
  }

  std::array<Clock::duration, kCores> totals{};
  std::vector<std::pair<Clock::duration, std::size_t>> worst;
  Clock::duration waited{};
  for (std::size_t window = 0; window < spent.size(); ++window) {
    for (std::size_t core = 0; core < kCores; ++core) {
      totals[core] += spent[window][core];
    }
    const Clock::duration longest = *std::ranges::max_element(spent[window]);
    waited += longest;
    worst.emplace_back(longest, window);
  }
  std::ranges::sort(worst, std::greater{});
  for (std::size_t core = 0; core < kCores; ++core) {
    std::cout << std::format("core {}: {:.0f} ms, {} blocks reached, {} of them not translated yet\n",
                             core,
                             milliseconds(totals[core]),
                             reached[core],
                             translated[core]);
  }
  std::cout << std::format("{} MB of code\n", code.size() >> 20U);
  std::cout << std::format("the slowest core of each window, together: {:.0f} ms\n", milliseconds(waited));
  for (const int limit : {2, 5, 15, 50}) {
    const auto over = std::ranges::count_if(worst, [&](const auto &window) {
      return window.first > std::chrono::milliseconds(limit);
    });
    std::cout << std::format("windows over {} ms: {}\n", limit, over);
  }
  for (std::size_t place = 0; place < std::min<std::size_t>(worst.size(), 10); ++place) {
    std::cout << std::format("window at {:.2f} s: {:.1f} ms\n",
                             static_cast<double>(worst[place].second) / 20,
                             milliseconds(worst[place].first));
  }
}

} // namespace

} // namespace switchport::tools

int main(int count, char **arguments) {
  const std::span<char *> given(arguments + 1, static_cast<std::size_t>(count - 1));
  if (given.size() < 5 || std::string_view(given[0]) == "--help") {
    std::cout << switchport::tools::kHelp;
    return given.empty() || std::string_view(given[0]) == "--help" ? 0 : 2;
  }
  try {
    switchport::tools::replay(given);
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}

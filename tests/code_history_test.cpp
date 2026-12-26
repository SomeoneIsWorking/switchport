// The list of a program's code leaves out what the port added, whose place changes with its version.

#include "switchport/cpu/block_list.h"
#include "switchport/cpu/code_history.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace switchport::cpu {

namespace {

constexpr memory::Range kProgram{.base = 0x80000000, .size = 0x1000};
constexpr std::uint64_t kAdded = 0xFFFE5000;
/// A way to round, above the address.
constexpr std::uint64_t kRounding = std::uint64_t{1} << 61U;
constexpr std::string_view kKey = "a program";

using Locations = std::vector<std::uint64_t>;

/// What a run with this file translates in advance.
Locations translated(const history::Files &files, const Locations &reached) {
  std::mutex mutex;
  Locations found;
  {
    CodeHistory run(files, kKey, kProgram, [&](std::uint64_t location) {
      const std::lock_guard lock(mutex);
      found.push_back(location);
    });
    for (const std::uint64_t location : reached) {
      run.reached(location);
    }
    // Longer than a run keeps what it did not write down yet.
    std::this_thread::sleep_for(reached.empty() ? std::chrono::seconds(1) : std::chrono::seconds(6));
  }
  std::ranges::sort(found);
  return found;
}

bool is_equal(const char *what, const Locations &found, const Locations &wanted) {
  const bool equal = found == wanted;
  std::printf("%s: %s, %zu blocks\n", equal ? "ok" : "WRONG", what, found.size());
  return equal;
}

} // namespace

} // namespace switchport::cpu

int main(int count, char **arguments) {
  using namespace switchport;
  using namespace switchport::cpu;
  if (count != 2) {
    std::puts("code_history_test <folder>: writes lists of code there and reads them again");
    return 0;
  }
  const history::Files own{.own = std::filesystem::path(arguments[1]) / "code-history-own", .shipped = {}};
  const history::Files old{.own = std::filesystem::path(arguments[1]) / "code-history-old", .shipped = {}};
  std::filesystem::remove(own.own);
  std::filesystem::remove(old.own);
  const Locations program{0x80000000, 0x80000FFC, 0x80000010 | kRounding};

  static_cast<void>(translated(own, {0x80000000, 0x80000FFC, 0x80000010 | kRounding, 0x80001000, kAdded}));
  bool right = is_equal("a run writes down the program's blocks alone", translated(own, {}), program);

  // As earlier versions wrote it.
  history::RecordFile(old.own, std::string(kBlockFormat).append(kKey))
      .append(pack_blocks({0x80000000, 0x80000FFC, 0x80000010 | kRounding, kAdded}));
  right = is_equal("other blocks of an old list are not translated", translated(old, {}), program) && right;
  return right ? 0 : 1;
}

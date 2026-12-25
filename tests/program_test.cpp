#include "switchport/kernel/process.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <thread>

namespace switchport::kernel {

namespace {

/// Long enough that the program is in a call when it is told to end.
constexpr std::chrono::milliseconds kCallTime{20};

struct Counts {
  std::atomic<int> calls = 0;
  std::atomic<int> late = 0;
};

/// What a host function uses, such as a settings menu; notes when it is gone.
class Owner {
public:
  explicit Owner(std::atomic<bool> &there) : there_(there) {
    there_ = true;
  }
  ~Owner() {
    there_ = false;
  }
  Owner(const Owner &) = delete;
  Owner &operator=(const Owner &) = delete;

private:
  std::atomic<bool> &there_;
};

/// A program that calls the host function at `function` for ever.
std::uint64_t write_program(Process &process, std::uint64_t function) {
  const std::uint64_t entry = process.add_page();
  const auto half = [function](std::uint32_t index) {
    return static_cast<std::uint32_t>(function >> (16 * index) & 0xFFFFU) << 5U | 19U;
  };
  process.write_code(entry,
                     std::array<std::uint32_t, 6>{
                         0xD2800000U | half(0), // movz x19, #
                         0xF2A00000U | half(1), // movk x19, #, lsl 16
                         0xF2C00000U | half(2), // movk x19, #, lsl 32
                         0xF2E00000U | half(3), // movk x19, #, lsl 48
                         0xD63F0260U,           // blr x19
                         0x17FFFFFFU,           // b to the call
                     });
  return entry;
}

/// Closes a program in the middle of a call; the calls that found their owner gone are counted.
void close(Counts &counts, bool owner_first) {
  std::atomic<bool> there = false;
  Process process({.memory_limit = std::uint64_t{64} << 20U}, [](std::string_view) {
    return nullptr;
  });
  std::optional<Owner> owner(there);
  const std::uint64_t function = process.expose("test", [&](cpu::Core &) {
    ++counts.calls;
    std::this_thread::sleep_for(kCallTime);
    counts.late += there ? 0 : 1;
  });
  const RunningProgram running(process, write_program(process, function));
  while (counts.calls < 3 && !process.wait(std::chrono::milliseconds(1))) {
  }
  if (owner_first) {
    owner.reset();
  }
}

bool refuses_late_functions() {
  Process process({.memory_limit = std::uint64_t{64} << 20U}, [](std::string_view) {
    return nullptr;
  });
  const std::uint64_t function = process.expose("test", [](cpu::Core &) {});
  const RunningProgram running(process, write_program(process, function));
  try {
    process.expose("late", [](cpu::Core &) {});
  } catch (const std::logic_error &) {
    return true;
  }
  return false;
}

int check(bool holds, const char *what) {
  std::printf("%s: %s\n", holds ? "holds" : "FAILS", what);
  return holds ? 0 : 1;
}

int run() {
  Counts right;
  close(right, false);
  Counts wrong;
  close(wrong, true);
  return check(right.calls >= 3 && right.late == 0, "no call runs once the program is gone") +
         check(wrong.late > 0, "an owner destroyed before the program ends is found") +
         check(refuses_late_functions(), "a host function made after the start is refused");
}

} // namespace

} // namespace switchport::kernel

int main() {
  return switchport::kernel::run();
}

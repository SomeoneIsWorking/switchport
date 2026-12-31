#include "switchport/kernel/process.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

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

/// movz and three movk: `value` into a register.
template <std::uint32_t kTo> void load_register(std::vector<std::uint32_t> &code, std::uint64_t value) {
  for (std::uint32_t half = 0; half < 4; ++half) {
    const auto part = static_cast<std::uint32_t>(value >> (16 * half) & 0xFFFFU);
    code.push_back((half == 0 ? 0xD2800000U : 0xF2800000U) | half << 21U | part << 5U | kTo);
  }
}

/// The floating-point mode of a thread whose creator flushes tiny numbers to zero.
std::uint64_t mode_of_new_thread() {
  constexpr std::uint64_t kNone = ~std::uint64_t{0};
  std::atomic<std::uint64_t> mode = kNone;
  Process process({.memory_limit = std::uint64_t{64} << 20U}, [](std::string_view) {
    return nullptr;
  });
  const std::uint64_t idle = process.expose("idle", [](cpu::Core &) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  });
  const std::uint64_t note = process.expose("note", [&](cpu::Core &core) {
    mode = core.x(0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  });
  std::vector<std::uint32_t> code;
  load_register<19>(code, idle);
  load_register<2>(code, note);
  code.insert(code.end(),
              {
                  0xD2A02000U, // mov x0, #0x1000000
                  0xD51B4400U, // msr fpcr, x0
                  0x10000141U, // adr x1, the new thread
                  0xD2800003U, // mov x3, #0
                  0x52800584U, // mov w4, #44
                  0x52800025U, // mov w5, #1
                  0xD4000101U, // svc CreateThread
                  0x2A0103E0U, // mov w0, w1
                  0xD4000121U, // svc StartThread
                  0xD503201FU, // nop
                  0xD63F0260U, // blr x19
                  0x17FFFFFFU, // b to the call
                  0xAA0003F4U, // mov x20, x0
                  0xD53B4400U, // mrs x0, fpcr
                  0xD63F0280U, // blr x20
                  0x17FFFFFEU, // b to mrs
              });
  const std::uint64_t entry = process.add_page();
  process.write_code(entry, code);
  const RunningProgram running(process, entry);
  while (mode == kNone && !process.wait(std::chrono::milliseconds(1))) {
  }
  return mode;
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
         check(refuses_late_functions(), "a host function made after the start is refused") +
         check(mode_of_new_thread() == 0x1000000, "a new thread flushes tiny numbers to zero as its creator does");
}

} // namespace

} // namespace switchport::kernel

int main() {
  return switchport::kernel::run();
}

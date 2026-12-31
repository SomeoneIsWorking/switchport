#include "shared_space.h"
#include "virtual_machine.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <sys/mman.h>
#include <thread>

namespace try_mac {

namespace {

// What macOS leaves free of the console's addresses.
constexpr std::uint64_t kSpace = 0x7000000000;
constexpr std::uint64_t kSpaceSize = 0x1000000000;
constexpr std::uint64_t kGigabyte = std::uint64_t{1} << 30U;
constexpr std::uint64_t kHostPage = 0x4000;
constexpr std::uint32_t kAddressBits = 40;

// The first gigabyte has pages of its own, the others are data.
constexpr std::uint64_t kLevel1 = kSpace;
constexpr std::uint64_t kLevel2 = kSpace + 0x1000;
constexpr std::uint64_t kLevel3 = kSpace + 0x2000;
constexpr std::uint64_t kLevel2Host = kSpace + 0x3000;
constexpr std::uint64_t kLevel3Host = kSpace + 0x4000;
constexpr std::uint64_t kVectors = kSpace + 0x8000;
constexpr std::uint64_t kEnter = kVectors + 0x800;
constexpr std::uint64_t kCode = kSpace + 0xC000;
constexpr std::uint64_t kCount = kCode + 0x100;
constexpr std::uint64_t kCallFunction = kCode + 0x200;
constexpr std::uint64_t kCallVectors = kCode + 0x300;
constexpr std::uint64_t kStart = 0x10000;
/// Data far away that gets its memory after the virtual machine has it.
constexpr std::uint64_t kData = kSpace + 9 * kGigabyte;

constexpr std::uint32_t kFromProgram = 0x400;
constexpr std::uint64_t kCounts = 1'000'000;
constexpr std::uint64_t kLocalCalls = 10'000'000;

std::uint64_t &word(std::uint64_t address) {
  return *reinterpret_cast<std::uint64_t *>(address);
}

void write(std::uint64_t address, std::span<const std::uint32_t> code) {
  std::memcpy(reinterpret_cast<void *>(address), code.data(), code.size_bytes());
}

/// What the port's own functions stand for: compiled as part of this program, run by the virtual processor.
[[gnu::noinline]] std::uint64_t add_to(std::uint64_t *place, std::uint64_t value) {
  *place += value;
  return *place ^ value;
}

class Space {
public:
  Space() {
    void *const got = mmap(
        reinterpret_cast<void *>(kSpace), kSpaceSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (got != reinterpret_cast<void *>(kSpace)) {
      throw std::runtime_error("the addresses are not free");
    }
    commit(kSpace, kStart);
    write_tables();
    write_code();
  }
  ~Space() {
    munmap(reinterpret_cast<void *>(kSpace), kSpaceSize);
  }
  Space(const Space &) = delete;
  Space &operator=(const Space &) = delete;

  static void commit(std::uint64_t base, std::uint64_t size) {
    if (mprotect(reinterpret_cast<void *>(base), size, PROT_READ | PROT_WRITE) != 0) {
      throw std::runtime_error("no memory");
    }
  }

  /// Lets the program run the host pages with a function of this process.
  static void share_function(std::uint64_t function) {
    const std::uint64_t first = function / kHostPage * kHostPage;
    word(kLevel1 + 8 * (first / kGigabyte)) = kLevel2Host | kTable;
    word(kLevel2Host + 8 * (first % kGigabyte >> 21U)) = kLevel3Host | kTable;
    for (std::uint64_t page = first; page < first + kHostPage; page += 0x1000) {
      word(kLevel3Host + 8 * (page >> 12U & 511U)) = page | kUserCode;
    }
    require(hv_vm_map(reinterpret_cast<void *>(first), first, kHostPage, HV_MEMORY_READ | HV_MEMORY_EXEC),
            "map a page of this program");
  }

private:
  static void write_tables() {
    for (std::uint64_t place = kSpace + kGigabyte; place < kSpace + kSpaceSize; place += kGigabyte) {
      word(kLevel1 + 8 * (place / kGigabyte)) = place | (kUserData & ~std::uint64_t{3}) | kBlock;
    }
    word(kLevel1 + 8 * (kSpace / kGigabyte)) = kLevel2 | kTable;
    word(kLevel2) = kLevel3 | kTable;
    word(kLevel3 + 8 * ((kVectors - kSpace) >> 12U)) = kVectors | kKernelCode;
    word(kLevel3 + 8 * ((kCode - kSpace) >> 12U)) = kCode | kUserCode;
  }

  static void write_code() {
    for (std::uint32_t vector = 0; vector < 0x800; vector += 0x80) {
      write(kVectors + vector, std::array{kCallHost, kReturn});
    }
    write(kEnter, std::array{kReturn});
    // Call 16 of the program ends in the vectors, the others go to the host.
    write(kVectors + kFromProgram,
          std::array{
              0xD5385210U, // mrs x16, esr_el1
              0x92403E10U, // and x16, x16, #0xffff
              0xF100421FU, // cmp x16, #16
              0x54000041U, // b.ne to the call
              kReturn,
              kCallHost,
              kReturn,
          });
    write(kCode,
          std::array{
              0xF9400001U, // ldr x1, [x0]
              0x91000421U, // add x1, x1, #1
              0xF9000001U, // str x1, [x0]
              0xD4000021U, // svc #1
          });
    write(kCount,
          std::array{
              0xC85FFC01U, // ldaxr x1, [x0]
              0x91000421U, // add x1, x1, #1
              0xC803FC01U, // stlxr w3, x1, [x0]
              0x35FFFFA3U, // cbnz w3 to ldaxr
              0xF1000442U, // subs x2, x2, #1
              0x54FFFF61U, // b.ne to ldaxr
              0xD4000041U, // svc #2
          });
    write(kCallFunction,
          std::array{
              0xD63F0120U, // blr x9
              0xD4000061U, // svc #3
          });
    write(kCallVectors,
          std::array{
              0xD4000201U, // svc #16
              0xF1000442U, // subs x2, x2, #1
              0x54FFFFC1U, // b.ne to svc
              0xD4000081U, // svc #4
          });
  }
};

bool came_by(const Stop &stop, std::uint32_t call) {
  if (stop.exception == kClassSupervisorCall && stop.detail == call) {
    return true;
  }
  std::printf("  stopped by class %#x detail %#x address %#llx\n",
              stop.exception,
              stop.detail,
              static_cast<unsigned long long>(stop.address));
  return false;
}

/// Both sides count up the same number, as two threads of a program would.
void count_together(VirtualCore &core) {
  word(kData + 0x100) = 0;
  core.set_reg(HV_REG_X0, kData + 0x100);
  core.set_reg(HV_REG_X2, kCounts);
  std::thread other([] {
    std::atomic_ref<std::uint64_t> number(word(kData + 0x100));
    for (std::uint64_t count = 0; count < kCounts; ++count) {
      ++number;
    }
  });
  const Stop stop = core.start(kCount);
  other.join();
  check(came_by(stop, 2) && word(kData + 0x100) == 2 * kCounts, "exclusive access works between it and a thread here");
}

} // namespace

void try_shared_space() {
  try {
    const Space space;
    const Machine machine(kAddressBits);
    require(
        hv_vm_map(
            reinterpret_cast<void *>(kSpace), kSpace, kSpaceSize, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC),
        "map all 64 GB at once");
    check(true, "all 64 GB go to the virtual machine at once, without memory behind them yet");
    VirtualCore core({.vectors = kVectors, .enter = kEnter, .tables = kLevel1});
    Space::commit(kData, kHostPage);
    word(kData) = 41;
    core.set_reg(HV_REG_X0, kData);
    check(came_by(core.start(kCode), 1) && word(kData) == 42, "memory given later is the same on both sides");
    count_together(core);

    core.set_reg(HV_REG_X2, kLocalCalls);
    const auto before = std::chrono::steady_clock::now();
    const Stop stop = core.start(kCallVectors);
    const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - before;
    check(came_by(stop, 4), "a system call can end inside the virtual machine");
    std::printf("  such a call: %.1f ns\n", spent.count() / static_cast<double>(kLocalCalls));

    const auto function = reinterpret_cast<std::uint64_t>(&add_to);
    Space::share_function(function);
    core.set_reg(HV_REG_X0, kData);
    core.set_reg(HV_REG_X1, 100);
    core.set_reg(HV_REG_X9, function);
    check(came_by(core.start(kCallFunction), 3) && word(kData) == 142 && core.reg(HV_REG_X0) == (142U ^ 100U),
          "a function of this program runs inside the virtual machine");
  } catch (const std::exception &error) {
    std::printf("no shared space: %s\n", error.what());
  }
}

} // namespace try_mac

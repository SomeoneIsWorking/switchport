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
constexpr std::uint64_t kGigabyte = std::uint64_t{1} << 30U;
/// The machine's 64 GB without the first, where this process's own pages go.
constexpr std::uint64_t kSpaceSize = 63 * kGigabyte;
constexpr std::uint64_t kHostPage = 0x4000;
constexpr std::uint32_t kAddressBits = 36;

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
constexpr std::uint64_t kLoop = kCode + 0x400;
constexpr std::uint64_t kClock = kCode + 0x480;
constexpr std::uint64_t kStart = 0x10000;
/// Data far away that gets its memory after the virtual machine has it.
constexpr std::uint64_t kData = kSpace + 9 * kGigabyte;

constexpr std::uint32_t kFromProgram = 0x400;
/// A trapped access to a system register.
constexpr std::uint32_t kClassRegister = 0x18;
constexpr std::uint64_t kCounts = 1'000'000;
constexpr std::uint64_t kLocalCalls = 10'000'000;

/// Where the machine has an address of the space.
constexpr std::uint64_t machine_address(std::uint64_t address) {
  return address - kSpace + kGigabyte;
}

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
    word(kLevel1 + 8 * (first / kGigabyte)) = machine_address(kLevel2Host) | kTable;
    word(kLevel2Host + 8 * (first % kGigabyte >> 21U)) = machine_address(kLevel3Host) | kTable;
    for (std::uint64_t page = first; page < first + kHostPage; page += 0x1000) {
      word(kLevel3Host + 8 * (page >> 12U & 511U)) = page % kGigabyte | kUserCode;
    }
    require(hv_vm_map(reinterpret_cast<void *>(first), first % kGigabyte, kHostPage, HV_MEMORY_READ | HV_MEMORY_EXEC),
            "map a page of this program");
  }

private:
  static void write_tables() {
    for (std::uint64_t place = kSpace + kGigabyte; place < kSpace + kSpaceSize; place += kGigabyte) {
      word(kLevel1 + 8 * (place / kGigabyte)) = machine_address(place) | (kUserData & ~std::uint64_t{3}) | kBlock;
    }
    word(kLevel1 + 8 * (kSpace / kGigabyte)) = machine_address(kLevel2) | kTable;
    word(kLevel2) = machine_address(kLevel3) | kTable;
    word(kLevel3 + 8 * ((kVectors - kSpace) >> 12U)) = machine_address(kVectors) | kKernelCode;
    word(kLevel3 + 8 * ((kCode - kSpace) >> 12U)) = machine_address(kCode) | kUserCode;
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
    write(kLoop,
          std::array{
              0x91000421U, // add x1, x1, #1
              0x17FFFFFFU, // b to add
          });
    write(kClock,
          std::array{
              0xD53BE021U, // mrs x1, cntpct_el0
              0xD4000101U, // svc #8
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

std::uint64_t read_by(VirtualCore &core, std::uint64_t address) {
  // The code adds one to what is there and leaves it in x1.
  core.set_reg(HV_REG_X0, address);
  return came_by(core.start(kCode), 1) ? core.reg(HV_REG_X1) - 1 : ~std::uint64_t{0};
}

/// The port gives memory back by putting an empty mapping in its place.
void replace_memory(VirtualCore &core) {
  constexpr std::uint64_t kPlace = kData + 0x10 * kHostPage;
  auto *const place = reinterpret_cast<void *>(kPlace);
  Space::commit(kPlace, kHostPage);
  word(kPlace) = 70;
  check(read_by(core, kPlace) == 70, "a page of its own is read");
  if (mmap(place, kHostPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != place) {
    throw std::runtime_error("no replacement");
  }
  word(kPlace) = 80;
  check(read_by(core, kPlace) == 80, "a replaced page is seen without telling the hypervisor");
  require(hv_vm_unmap(machine_address(kPlace), kHostPage), "take a page from the virtual machine");
  require(hv_vm_map(place, machine_address(kPlace), kHostPage, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC),
          "give it back");
  word(kPlace) = 90;
  check(read_by(core, kPlace) == 90, "a replaced page is seen once it was mapped again");
}

void stop_from_outside(VirtualCore &core) {
  core.set_reg(HV_REG_X1, 0);
  std::thread other([&core] {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    core.interrupt();
  });
  const Stop stop = core.start(kLoop);
  other.join();
  check(stop.by == Stop::By::Request && core.reg(HV_REG_X1) > 1000, "another thread can stop it");
  std::printf(
      "  at %#llx, program status %#llx\n", static_cast<unsigned long long>(stop.address), core.reg(HV_REG_CPSR));
}

void read_clock(VirtualCore &core) {
  core.set(HV_SYS_REG_CNTKCTL_EL1, 0);
  const Stop stop = core.start(kClock);
  check(stop.by == Stop::By::Vectors && stop.exception == kClassRegister, "reading the clock can be caught");
  std::printf("  class %#x detail %#x\n", stop.exception, stop.detail);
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
    require(hv_vm_map(reinterpret_cast<void *>(kSpace),
                      machine_address(kSpace),
                      kSpaceSize,
                      HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC),
            "map all 63 GB at once");
    check(true, "all 63 GB go to the virtual machine at once, without memory behind them yet");
    VirtualCore core({.vectors = kVectors, .enter = kEnter, .tables = machine_address(kLevel1)});
    Space::commit(kData, kHostPage);
    word(kData) = 41;
    core.set_reg(HV_REG_X0, kData);
    check(came_by(core.start(kCode), 1) && word(kData) == 42, "memory given later is the same on both sides");
    count_together(core);
    replace_memory(core);
    stop_from_outside(core);
    read_clock(core);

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
    core.set_reg(HV_REG_X0, kSpace + 20 * kGigabyte);
    const Stop missing = core.start(kCode);
    check(missing.by == Stop::By::Machine && missing.address == kSpace + 20 * kGigabyte,
          "memory the program does not have stops it");
    std::printf("  class %#x detail %#x address %#llx\n",
                missing.exception,
                missing.detail,
                static_cast<unsigned long long>(missing.address));
  } catch (const std::exception &error) {
    std::printf("no shared space: %s\n", error.what());
  }
}

} // namespace try_mac

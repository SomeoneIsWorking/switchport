#include "virtual_core.h"

#include <Hypervisor/Hypervisor.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>

namespace try_mac {

namespace {

constexpr std::size_t kPage = 0x1000;
constexpr std::size_t kMemorySize = 0x40000;
/// Where the guest sees its physical memory.
constexpr std::uint64_t kPhysical = 0x40000000;
/// The privileged page: exception vectors, then a lone `eret` that enters the program.
constexpr std::uint64_t kVectors = 0x10000;
constexpr std::uint64_t kEnter = kVectors + 0x800;
/// Where the console's programs begin, on a page of 4 KB that is not one of 16 KB with its neighbours.
constexpr std::uint64_t kProgram = 0x80000000;
constexpr std::uint64_t kWriteToCode = kProgram + 0x100;
constexpr std::uint64_t kReadUnmapped = kProgram + 0x200;
constexpr std::uint64_t kLongLoop = kProgram + 0x300;
constexpr std::uint64_t kMarker = 0x1818;

// Offsets of the pages inside the guest's physical memory.
constexpr std::size_t kLevel1 = 0x0000;
constexpr std::size_t kLevel2Low = 0x1000;
constexpr std::size_t kLevel3Low = 0x2000;
constexpr std::size_t kLevel2Program = 0x3000;
constexpr std::size_t kLevel3Program = 0x4000;
constexpr std::size_t kVectorPage = 0x5000;
constexpr std::size_t kCodePage = 0x6000;
constexpr std::size_t kDataPage = 0x7000;

constexpr std::uint64_t kTable = 3;
constexpr std::uint64_t kPageBase = 3 | 3U << 8U | 1U << 10U; // valid, inner shareable, accessed
constexpr std::uint64_t kNoUserExecute = std::uint64_t{1} << 54U;
constexpr std::uint64_t kNoKernelExecute = std::uint64_t{1} << 53U;
constexpr std::uint64_t kKernelCode = kPageBase | 0x80U | kNoUserExecute;
constexpr std::uint64_t kUserCode = kPageBase | 0xC0U | kNoKernelExecute;
constexpr std::uint64_t kUserData = kPageBase | 0x40U | kNoUserExecute | kNoKernelExecute;

constexpr std::uint32_t kCallHost = 0xD4000002; // hvc #0
constexpr std::uint32_t kReturn = 0xD69F03E0;   // eret

constexpr std::uint32_t kClassSupervisorCall = 0x15;
constexpr std::uint32_t kClassHostCall = 0x16;
constexpr std::uint32_t kClassInstructionAbort = 0x20;
constexpr std::uint32_t kClassDataAbort = 0x24;

void require(hv_return_t result, const char *what) {
  if (result != HV_SUCCESS) {
    std::array<char, 96> text{};
    std::snprintf(text.data(), text.size(), "%s: %#x", what, static_cast<unsigned>(result));
    throw std::runtime_error(text.data());
  }
}

struct Freed {
  void operator()(std::byte *memory) const {
    std::free(memory);
  }
};

class Machine {
public:
  Machine() {
    require(hv_vm_create(nullptr), "hv_vm_create");
  }
  ~Machine() {
    hv_vm_destroy();
  }
  Machine(const Machine &) = delete;
  Machine &operator=(const Machine &) = delete;
};

/// The guest's memory with its page tables and code.
class Memory {
public:
  Memory() : bytes_(static_cast<std::byte *>(std::aligned_alloc(0x4000, kMemorySize))) {
    std::memset(bytes_.get(), 0, kMemorySize);
    entry(kLevel1, 0) = kPhysical + kLevel2Low + kTable;
    entry(kLevel2Low, 0) = kPhysical + kLevel3Low + kTable;
    entry(kLevel3Low, kVectors / kPage) = (kPhysical + kVectorPage) | kKernelCode;
    entry(kLevel1, kProgram >> 30U) = kPhysical + kLevel2Program + kTable;
    entry(kLevel2Program, 0) = kPhysical + kLevel3Program + kTable;
    entry(kLevel3Program, 0) = (kPhysical + kCodePage) | kUserCode;
    entry(kLevel3Program, 1) = (kPhysical + kDataPage) | kUserData;

    for (std::size_t vector = 0; vector < 0x800; vector += 0x80) {
      write(kVectorPage + vector, std::array{kCallHost, kReturn});
    }
    write(kVectorPage + (kEnter - kVectors), std::array{kReturn});
    write(kCodePage,
          std::array{
              0xD2830312U, // mov x18, #0x1818
              0xD2B00001U, // mov x1, #0x80000000
              0x91400422U, // add x2, x1, #0x1000
              0xF9000052U, // str x18, [x2]
              0xF9400043U, // ldr x3, [x2]
              0xD4000021U, // svc #1
              0xD4000041U, // svc #2
              0x17FFFFFFU, // b to svc #2
          });
    write(kCodePage + (kWriteToCode - kProgram), std::array{0xF9000032U});  // str x18, [x1]
    write(kCodePage + (kReadUnmapped - kProgram), std::array{0xF9500023U}); // ldr x3, [x1, #0x2000]
    write(kCodePage + (kLongLoop - kProgram),
          std::array{
              0xF1000400U, // subs x0, x0, #1
              0x54FFFFE1U, // b.ne to subs
              0xD4000061U, // svc #3
          });
    require(hv_vm_map(bytes_.get(), kPhysical, kMemorySize, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC),
            "hv_vm_map");
  }

private:
  std::uint64_t &entry(std::size_t table, std::size_t index) {
    return reinterpret_cast<std::uint64_t *>(bytes_.get() + table)[index];
  }
  void write(std::size_t offset, std::span<const std::uint32_t> code) {
    std::memcpy(bytes_.get() + offset, code.data(), code.size_bytes());
  }

  std::unique_ptr<std::byte, Freed> bytes_;
};

/// Why the program stopped: its own exception, seen from the privileged side.
struct Stop {
  std::uint32_t exception;
  std::uint32_t detail;
  std::uint64_t address;
};

class VirtualCore {
public:
  VirtualCore() {
    require(hv_vcpu_create(&core_, &exit_, nullptr), "hv_vcpu_create");
    set(HV_SYS_REG_VBAR_EL1, kVectors);
    set(HV_SYS_REG_TTBR0_EL1, kPhysical + kLevel1);
    set(HV_SYS_REG_MAIR_EL1, 0xFF);
    // 39-bit addresses in 4 KB pages, the upper half unused; the values Ryujinx uses (MIT).
    set(HV_SYS_REG_TCR_EL1, 0x00000011B5193519 | 1U << 23U);
    set(HV_SYS_REG_SCTLR_EL1, 0x0000000034D5D925);
    set(HV_SYS_REG_CPACR_EL1, 3U << 20U);
    set(HV_SYS_REG_SPSR_EL1, 0);
    require(hv_vcpu_set_reg(core_, HV_REG_CPSR, 0x3C5), "cpsr");
    require(hv_vcpu_set_vtimer_mask(core_, true), "vtimer");
  }
  ~VirtualCore() {
    hv_vcpu_destroy(core_);
  }
  VirtualCore(const VirtualCore &) = delete;
  VirtualCore &operator=(const VirtualCore &) = delete;

  /// Enters the program at an address.
  Stop start(std::uint64_t address) {
    set(HV_SYS_REG_ELR_EL1, address);
    require(hv_vcpu_set_reg(core_, HV_REG_PC, kEnter), "pc");
    return resume();
  }
  Stop resume() {
    do {
      require(hv_vcpu_run(core_), "hv_vcpu_run");
    } while (exit_->reason == HV_EXIT_REASON_CANCELED || exit_->reason == HV_EXIT_REASON_VTIMER_ACTIVATED);
    const auto host = static_cast<std::uint32_t>(exit_->exception.syndrome >> 26U);
    if (exit_->reason != HV_EXIT_REASON_EXCEPTION || host != kClassHostCall) {
      std::printf("  unexpected stop: reason %u class %#x address %#llx pc %#llx\n",
                  exit_->reason,
                  host,
                  exit_->exception.virtual_address,
                  reg(HV_REG_PC));
      throw std::runtime_error("the program did not come back through its vectors");
    }
    const std::uint64_t syndrome = get(HV_SYS_REG_ESR_EL1);
    return {static_cast<std::uint32_t>(syndrome >> 26U & 0x3FU),
            static_cast<std::uint32_t>(syndrome & 0xFFFFU),
            get(HV_SYS_REG_FAR_EL1)};
  }
  [[nodiscard]] unsigned long long reg(hv_reg_t name) const {
    std::uint64_t value = 0;
    require(hv_vcpu_get_reg(core_, name, &value), "hv_vcpu_get_reg");
    return value;
  }
  void set_reg(hv_reg_t name, std::uint64_t value) {
    require(hv_vcpu_set_reg(core_, name, value), "hv_vcpu_set_reg");
  }

private:
  void set(hv_sys_reg_t name, std::uint64_t value) {
    require(hv_vcpu_set_sys_reg(core_, name, value), "hv_vcpu_set_sys_reg");
  }
  [[nodiscard]] std::uint64_t get(hv_sys_reg_t name) const {
    std::uint64_t value = 0;
    require(hv_vcpu_get_sys_reg(core_, name, &value), "hv_vcpu_get_sys_reg");
    return value;
  }

  hv_vcpu_t core_ = 0;
  hv_vcpu_exit_t *exit_ = nullptr;
};

void check(bool holds, const char *what) {
  std::printf("%s: %s\n", holds ? "holds" : "FAILS", what);
}

void measure_calls(VirtualCore &core) {
  constexpr int kCalls = 200'000;
  const auto before = std::chrono::steady_clock::now();
  for (int call = 0; call < kCalls; ++call) {
    core.resume();
  }
  const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - before;
  std::printf("a system call to the host and back: %.0f ns\n", spent.count() / kCalls);
}

} // namespace

void try_virtual_core() {
  try {
    const Machine machine;
    const Memory memory;
    VirtualCore core;
    Stop stop = core.start(kProgram);
    if (stop.exception == kClassInstructionAbort) {
      std::printf("  the program's page was not reachable: detail %#x\n", stop.detail);
    }
    check(stop.exception == kClassSupervisorCall && stop.detail == 1,
          "a program at 0x80000000 runs and calls the host");
    check(core.reg(HV_REG_X18) == kMarker && core.reg(HV_REG_X3) == kMarker,
          "x18 is an ordinary register and the next 4 KB page can be written");
    core.resume();
    measure_calls(core);
    stop = core.start(kWriteToCode);
    check(stop.exception == kClassDataAbort && stop.address == kProgram && (stop.detail & 0x3CU) == 0x0C,
          "the 4 KB page of code beside it refuses writing");
    stop = core.start(kReadUnmapped);
    check(stop.exception == kClassDataAbort && stop.address == kProgram + 2 * kPage && (stop.detail & 0x3CU) == 0x04,
          "the 4 KB page after it is not there");
    core.set_reg(HV_REG_X0, 6'000'000'000);
    core.set_reg(HV_REG_X18, kMarker);
    const auto before = std::chrono::steady_clock::now();
    stop = core.start(kLongLoop);
    const std::chrono::duration<double> spent = std::chrono::steady_clock::now() - before;
    check(stop.exception == kClassSupervisorCall && core.reg(HV_REG_X18) == kMarker, "x18 is kept through a long loop");
    std::printf("  the loop ran %.1f s\n", spent.count());
  } catch (const std::exception &error) {
    std::printf("no virtual core: %s\n", error.what());
  }
}

} // namespace try_mac

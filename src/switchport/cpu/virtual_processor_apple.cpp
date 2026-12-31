#include "switchport/cpu/virtual_processor_apple.h"

#include "switchport/memory/host_pages.h"

#include <cstring>
#include <format>
#include <stdexcept>

#include <libkern/OSCacheControl.h>
#include <os/object.h>

namespace switchport::cpu {

namespace {

constexpr std::uint64_t kHostPage = 0x4000;
constexpr std::uint64_t kTableOffset = 0x1000;
/// What every Apple processor offers. The first gigabyte is for this process's own pages, the program has the others.
constexpr std::uint32_t kAddressBits = 36;
constexpr std::uint64_t kGigabyte = std::uint64_t{1} << 30U;

// An entry of the table for a gigabyte: valid, inner shareable, accessed.
constexpr std::uint64_t kBlock = 1 | 3U << 8U | 1U << 10U;
constexpr std::uint64_t kUnprivileged = 1U << 6U;
constexpr std::uint64_t kReadOnly = 1U << 7U;
constexpr std::uint64_t kNoPrivilegedExecute = std::uint64_t{1} << 53U;
constexpr std::uint64_t kNoUnprivilegedExecute = std::uint64_t{1} << 54U;
constexpr std::uint64_t kProgramBlock = kBlock | kUnprivileged | kNoPrivilegedExecute;
constexpr std::uint64_t kOwnBlock = kBlock | kReadOnly | kNoUnprivilegedExecute;

constexpr std::uint32_t kCallHost = 0xD4000002; // hvc #0
constexpr std::uint32_t kReturn = 0xD69F03E0;   // eret
constexpr std::uint64_t kVectorBytes = 0x80;
constexpr std::uint64_t kVectorsBytes = 0x800;

/// Privileged with its own stack, no interrupts.
constexpr std::uint64_t kPrivileged = 0x3C5;
constexpr std::uint64_t kReturnOffset = 4;
constexpr std::uint32_t kModeMask = 0xF;
constexpr std::uint32_t kFlags = 0xF0000000;

constexpr std::uint32_t kClassSupervisorCall = 0x15;
constexpr std::uint32_t kClassHostCall = 0x16;
constexpr std::uint32_t kClassSystemRegister = 0x18;
constexpr std::uint32_t kClassInstructionAbort = 0x20;
constexpr std::uint32_t kClassBadPc = 0x22;
constexpr std::uint32_t kClassDataAbort = 0x24;

void require(hv_return_t result, const char *what) {
  if (result != HV_SUCCESS) {
    throw std::runtime_error(std::format("{}: {:#x}", what, static_cast<std::uint32_t>(result)));
  }
}

void create_machine() {
  hv_vm_config_t config = hv_vm_config_create();
  const hv_return_t sized = hv_vm_config_set_ipa_size(config, kAddressBits);
  const hv_return_t made = sized == HV_SUCCESS ? hv_vm_create(config) : sized;
  os_release(config);
  require(made, "macOS gives no virtual machine");
}

void share(std::uint64_t base, std::uint64_t at, std::uint64_t size, hv_memory_flags_t rights) {
  require(hv_vm_map(reinterpret_cast<void *>(base), at, size, rights), // NOLINT(performance-no-int-to-ptr)
          "macOS shares no memory with the virtual machine");
}

} // namespace

VirtualMachine::VirtualMachine(std::span<const memory::host::Reservation> program)
    : own_(memory::host::allocate(kHostPage)) {
  auto *const code = reinterpret_cast<std::uint32_t *>(own_); // NOLINT(performance-no-int-to-ptr)
  for (std::uint64_t vector = 0; vector < kVectorsBytes; vector += kVectorBytes) {
    code[vector / sizeof(*code)] = kCallHost;
    code[vector / sizeof(*code) + 1] = kReturn;
  }
  sys_icache_invalidate(code, kVectorsBytes);
  auto *const table = reinterpret_cast<std::uint64_t *>(own_ + kTableOffset); // NOLINT(performance-no-int-to-ptr)
  table[own_ / kGigabyte] = kOwnBlock;
  create_machine();
  share(own_, own_ % kGigabyte, kHostPage, HV_MEMORY_READ | HV_MEMORY_EXEC);
  std::uint64_t at = kGigabyte;
  for (const memory::host::Reservation &piece : program) {
    share(piece.base, at + piece.base % kGigabyte, piece.size, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC);
    for (std::uint64_t place = piece.base / kGigabyte; place * kGigabyte < piece.base + piece.size; ++place) {
      table[place] = at | kProgramBlock;
      at += kGigabyte;
    }
  }
}

VirtualMachine::~VirtualMachine() {
  hv_vm_destroy();
  memory::host::unreserve(own_, kHostPage);
}

std::uint64_t VirtualMachine::tables() const {
  return own_ % kGigabyte + kTableOffset;
}

VirtualProcessor::VirtualProcessor(const VirtualMachine &machine) : vectors_(machine.vectors()) {
  require(hv_vcpu_create(&processor_, &exit_, nullptr), "macOS gives no virtual processor");
  set(HV_SYS_REG_VBAR_EL1, vectors_);
  set(HV_SYS_REG_TTBR0_EL1, machine.tables());
  set(HV_SYS_REG_MAIR_EL1, 0xFF);
  // 39-bit addresses in 4 KB pages, the upper half unused, and 36-bit ones of the machine; Ryujinx (MIT) has the
  // same values with 40.
  set(HV_SYS_REG_TCR_EL1, 0x00000011B5193519 | 1U << 23U);
  set(HV_SYS_REG_SCTLR_EL1, 0x0000000034D5D925);
  set(HV_SYS_REG_CPACR_EL1, 3U << 20U);
  // The clock of a Mac counts 24 MHz where the console's has 19.2, so the host answers.
  set(HV_SYS_REG_CNTKCTL_EL1, 0);
  // As after a call of the program's, ready to go on in it.
  set(HV_REG_CPSR, kPrivileged);
  set(HV_REG_PC, vectors_ + kReturnOffset);
  require(hv_vcpu_set_vtimer_mask(processor_, true), "macOS keeps a virtual processor's timer");
}

VirtualProcessor::~VirtualProcessor() {
  hv_vcpu_destroy(processor_);
}

bool VirtualProcessor::in_vectors() const {
  return (get(HV_REG_CPSR) & kModeMask) != 0;
}

Stop VirtualProcessor::run() {
  while (true) {
    require(hv_vcpu_run(processor_), "a virtual processor does not run");
    if (exit_->reason == HV_EXIT_REASON_CANCELED) {
      // Between an exception and the call to the host, which comes first.
      if (in_vectors() && (get(HV_REG_PC) - vectors_) % kVectorBytes == 0) {
        continue;
      }
      return {.why = Stop::Why::Interrupted};
    }
    if (exit_->reason != HV_EXIT_REASON_EXCEPTION) {
      continue;
    }
    const auto kind = static_cast<std::uint32_t>(exit_->exception.syndrome >> 26U);
    if (kind == kClassHostCall && in_vectors()) {
      return exception_of_program();
    }
    // The machine has nothing at an address the table allows.
    return {.why = kind == kClassInstructionAbort ? Stop::Why::BadJump
                   : kind == kClassDataAbort      ? Stop::Why::BadMemory
                                                  : Stop::Why::BadInstruction,
            .detail = kind,
            .address = exit_->exception.virtual_address};
  }
}

Stop VirtualProcessor::exception_of_program() const {
  const std::uint64_t syndrome = get(HV_SYS_REG_ESR_EL1);
  switch (const auto kind = static_cast<std::uint32_t>(syndrome >> 26U & 0x3FU)) {
  case kClassSupervisorCall:
    return {.why = Stop::Why::SupervisorCall, .detail = static_cast<std::uint32_t>(syndrome & 0xFFFFU)};
  case kClassSystemRegister:
    return {.why = Stop::Why::SystemRegister, .detail = static_cast<std::uint32_t>(syndrome & 0x1FFFFFFU)};
  case kClassInstructionAbort:
  case kClassBadPc:
    return {.why = Stop::Why::BadJump, .detail = kind, .address = get(HV_SYS_REG_FAR_EL1)};
  case kClassDataAbort:
    return {.why = Stop::Why::BadMemory, .detail = kind, .address = get(HV_SYS_REG_FAR_EL1)};
  default:
    return {.why = Stop::Why::BadInstruction, .detail = kind, .address = pc()};
  }
}

void VirtualProcessor::interrupt() {
  hv_vcpus_exit(&processor_, 1);
}

std::uint64_t VirtualProcessor::pc() const {
  return in_vectors() ? get(HV_SYS_REG_ELR_EL1) : get(HV_REG_PC);
}

void VirtualProcessor::set_pc(std::uint64_t address) {
  if (in_vectors()) {
    set(HV_SYS_REG_ELR_EL1, address);
  } else {
    set(HV_REG_PC, address);
  }
}

std::uint32_t VirtualProcessor::pstate() const {
  return static_cast<std::uint32_t>(in_vectors() ? get(HV_SYS_REG_SPSR_EL1) : get(HV_REG_CPSR)) & kFlags;
}

void VirtualProcessor::set_pstate(std::uint32_t value) {
  if (in_vectors()) {
    set(HV_SYS_REG_SPSR_EL1, value & kFlags);
  } else {
    set(HV_REG_CPSR, value & kFlags);
  }
}

std::uint64_t VirtualProcessor::get(hv_reg_t name) const {
  std::uint64_t value = 0;
  require(hv_vcpu_get_reg(processor_, name, &value), "a register is not read");
  return value;
}

void VirtualProcessor::set(hv_reg_t name, std::uint64_t value) {
  require(hv_vcpu_set_reg(processor_, name, value), "a register is not set");
}

std::uint64_t VirtualProcessor::get(hv_sys_reg_t name) const {
  std::uint64_t value = 0;
  require(hv_vcpu_get_sys_reg(processor_, name, &value), "a system register is not read");
  return value;
}

void VirtualProcessor::set(hv_sys_reg_t name, std::uint64_t value) {
  require(hv_vcpu_set_sys_reg(processor_, name, value), "a system register is not set");
}

std::array<std::uint64_t, 2> VirtualProcessor::vector(std::size_t index) const {
  hv_simd_fp_uchar16_t held;
  require(hv_vcpu_get_simd_fp_reg(processor_, static_cast<hv_simd_fp_reg_t>(HV_SIMD_FP_REG_Q0 + index), &held),
          "a vector is not read");
  std::array<std::uint64_t, 2> value{};
  std::memcpy(value.data(), &held, sizeof(value));
  return value;
}

void VirtualProcessor::set_vector(std::size_t index, const std::array<std::uint64_t, 2> &value) {
  hv_simd_fp_uchar16_t held;
  std::memcpy(&held, value.data(), sizeof(held));
  require(hv_vcpu_set_simd_fp_reg(processor_, static_cast<hv_simd_fp_reg_t>(HV_SIMD_FP_REG_Q0 + index), held),
          "a vector is not set");
}

} // namespace switchport::cpu

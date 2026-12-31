#include "virtual_machine.h"

#include <array>
#include <cstdio>
#include <os/object.h>
#include <stdexcept>

namespace try_mac {

void require(hv_return_t result, const char *what) {
  if (result != HV_SUCCESS) {
    std::array<char, 96> text{};
    std::snprintf(text.data(), text.size(), "%s: %#x", what, static_cast<unsigned>(result));
    throw std::runtime_error(text.data());
  }
}

void check(bool holds, const char *what) {
  std::printf("%s: %s\n", holds ? "holds" : "FAILS", what);
}

Machine::Machine(std::uint32_t address_bits) {
  hv_vm_config_t config = nullptr;
  if (address_bits != 0) {
    std::uint32_t usual = 0;
    std::uint32_t most = 0;
    require(hv_vm_config_get_default_ipa_size(&usual), "hv_vm_config_get_default_ipa_size");
    require(hv_vm_config_get_max_ipa_size(&most), "hv_vm_config_get_max_ipa_size");
    std::printf("  addresses of a machine: %u bits, at most %u\n", usual, most);
    config = hv_vm_config_create();
    require(hv_vm_config_set_ipa_size(config, address_bits), "hv_vm_config_set_ipa_size");
  }
  const hv_return_t made = hv_vm_create(config);
  if (config != nullptr) {
    os_release(config);
  }
  require(made, "hv_vm_create");
}

Machine::~Machine() {
  hv_vm_destroy();
}

VirtualCore::VirtualCore(const Entry &entry) : enter_(entry.enter) {
  require(hv_vcpu_create(&core_, &exit_, nullptr), "hv_vcpu_create");
  set(HV_SYS_REG_VBAR_EL1, entry.vectors);
  set(HV_SYS_REG_TTBR0_EL1, entry.tables);
  set(HV_SYS_REG_MAIR_EL1, 0xFF);
  // 39-bit addresses in 4 KB pages, the upper half unused, and 36-bit ones of the machine; Ryujinx (MIT) has the
  // same values with 40.
  set(HV_SYS_REG_TCR_EL1, 0x00000011B5193519 | 1U << 23U);
  set(HV_SYS_REG_SCTLR_EL1, 0x0000000034D5D925);
  set(HV_SYS_REG_CPACR_EL1, 3U << 20U);
  set(HV_SYS_REG_SPSR_EL1, 0);
  require(hv_vcpu_set_reg(core_, HV_REG_CPSR, 0x3C5), "cpsr");
  require(hv_vcpu_set_vtimer_mask(core_, true), "vtimer");
}

VirtualCore::~VirtualCore() {
  hv_vcpu_destroy(core_);
}

Stop VirtualCore::start(std::uint64_t address) {
  // It may have been stopped inside the program.
  set_reg(HV_REG_CPSR, 0x3C5);
  set(HV_SYS_REG_ELR_EL1, address);
  require(hv_vcpu_set_reg(core_, HV_REG_PC, enter_), "pc");
  return resume();
}

Stop VirtualCore::resume() {
  do {
    require(hv_vcpu_run(core_), "hv_vcpu_run");
  } while (exit_->reason == HV_EXIT_REASON_VTIMER_ACTIVATED);
  if (exit_->reason == HV_EXIT_REASON_CANCELED) {
    return {.by = Stop::By::Request, .exception = 0, .detail = 0, .address = reg(HV_REG_PC)};
  }
  const auto host = static_cast<std::uint32_t>(exit_->exception.syndrome >> 26U);
  if (exit_->reason == HV_EXIT_REASON_EXCEPTION && (host == kClassDataAbort || host == kClassInstructionAbort)) {
    return {.by = Stop::By::Machine,
            .exception = host,
            .detail = static_cast<std::uint32_t>(exit_->exception.syndrome & 0xFFFFU),
            .address = exit_->exception.virtual_address};
  }
  if (exit_->reason != HV_EXIT_REASON_EXCEPTION || host != kClassHostCall) {
    std::printf("  unexpected stop: reason %u class %#x address %#llx pc %#llx\n",
                exit_->reason,
                host,
                exit_->exception.virtual_address,
                reg(HV_REG_PC));
    throw std::runtime_error("the program did not come back through its vectors");
  }
  const std::uint64_t syndrome = get(HV_SYS_REG_ESR_EL1);
  return {.by = Stop::By::Vectors,
          .exception = static_cast<std::uint32_t>(syndrome >> 26U & 0x3FU),
          .detail = static_cast<std::uint32_t>(syndrome & 0xFFFFU),
          .address = get(HV_SYS_REG_FAR_EL1)};
}

void VirtualCore::interrupt() {
  require(hv_vcpus_exit(&core_, 1), "hv_vcpus_exit");
}

unsigned long long VirtualCore::reg(hv_reg_t name) const {
  std::uint64_t value = 0;
  require(hv_vcpu_get_reg(core_, name, &value), "hv_vcpu_get_reg");
  return value;
}

void VirtualCore::set_reg(hv_reg_t name, std::uint64_t value) {
  require(hv_vcpu_set_reg(core_, name, value), "hv_vcpu_set_reg");
}

void VirtualCore::set(hv_sys_reg_t name, std::uint64_t value) {
  require(hv_vcpu_set_sys_reg(core_, name, value), "hv_vcpu_set_sys_reg");
}

std::uint64_t VirtualCore::get(hv_sys_reg_t name) const {
  std::uint64_t value = 0;
  require(hv_vcpu_get_sys_reg(core_, name, &value), "hv_vcpu_get_sys_reg");
  return value;
}

} // namespace try_mac

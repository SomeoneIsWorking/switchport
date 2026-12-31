#pragma once

#include "switchport/memory/address_space.h"

#include <Hypervisor/Hypervisor.h>

#include <array>
#include <cstdint>
#include <span>

namespace switchport::cpu {

/// Apple's hypervisor with the program's memory in it, at the addresses it has here. A process has one at a time.
/// The program runs unprivileged; whatever it cannot do itself goes to small vectors that only call the host.
class VirtualMachine {
public:
  explicit VirtualMachine(std::span<const memory::host::Reservation> program);
  ~VirtualMachine();
  VirtualMachine(const VirtualMachine &) = delete;
  VirtualMachine &operator=(const VirtualMachine &) = delete;

  [[nodiscard]] std::uint64_t vectors() const {
    return own_;
  }
  /// Where the machine has them, unlike every other address here.
  [[nodiscard]] std::uint64_t tables() const;

private:
  /// The vectors, and then the table of the program's addresses.
  std::uint64_t own_;
};

/// Why a processor stopped.
struct Stop {
  enum class Why : std::uint8_t {
    SupervisorCall,
    /// A read of a system register that the host answers.
    SystemRegister,
    BadMemory,
    BadJump,
    BadInstruction,
    /// `interrupt` was called.
    Interrupted,
  };
  Why why = Why::Interrupted;
  /// Of a supervisor call its number, of a system register what the processor says about the access.
  std::uint32_t detail = 0;
  std::uint64_t address = 0;
};

/// One of its processors, for the thread that makes it.
class VirtualProcessor {
public:
  explicit VirtualProcessor(const VirtualMachine &machine);
  ~VirtualProcessor();
  VirtualProcessor(const VirtualProcessor &) = delete;
  VirtualProcessor &operator=(const VirtualProcessor &) = delete;

  /// Until there is something for the host.
  [[nodiscard]] Stop run();
  /// Makes `run` return soon, the next one if none is under way. Callable from any thread.
  void interrupt();

  /// The program's own registers, whichever way it stopped.
  [[nodiscard]] std::uint64_t pc() const;
  void set_pc(std::uint64_t address);
  [[nodiscard]] std::uint32_t pstate() const;
  void set_pstate(std::uint32_t value);

  [[nodiscard]] std::uint64_t get(hv_reg_t name) const;
  void set(hv_reg_t name, std::uint64_t value);
  [[nodiscard]] std::uint64_t get(hv_sys_reg_t name) const;
  void set(hv_sys_reg_t name, std::uint64_t value);
  [[nodiscard]] std::array<std::uint64_t, 2> vector(std::size_t index) const;
  void set_vector(std::size_t index, const std::array<std::uint64_t, 2> &value);

private:
  /// Stopped in the vectors, which keep the program's place for it.
  [[nodiscard]] bool in_vectors() const;
  [[nodiscard]] Stop exception_of_program() const;

  std::uint64_t vectors_;
  hv_vcpu_t processor_ = 0;
  hv_vcpu_exit_t *exit_ = nullptr;
};

} // namespace switchport::cpu

#pragma once

#include <Hypervisor/Hypervisor.h>

#include <cstdint>

namespace try_mac {

// Descriptors of the guest's page tables, pages of 4 KB.
inline constexpr std::uint64_t kTable = 3;
inline constexpr std::uint64_t kPageBase = 3 | 3U << 8U | 1U << 10U; // valid, inner shareable, accessed
inline constexpr std::uint64_t kNoUserExecute = std::uint64_t{1} << 54U;
inline constexpr std::uint64_t kNoKernelExecute = std::uint64_t{1} << 53U;
inline constexpr std::uint64_t kKernelCode = kPageBase | 0x80U | kNoUserExecute;
inline constexpr std::uint64_t kUserCode = kPageBase | 0xC0U | kNoKernelExecute;
inline constexpr std::uint64_t kUserData = kPageBase | 0x40U | kNoUserExecute | kNoKernelExecute;
inline constexpr std::uint64_t kBlock = 1; // in place of a page's 3

inline constexpr std::uint32_t kCallHost = 0xD4000002; // hvc #0
inline constexpr std::uint32_t kReturn = 0xD69F03E0;   // eret

inline constexpr std::uint32_t kClassSupervisorCall = 0x15;
inline constexpr std::uint32_t kClassHostCall = 0x16;
inline constexpr std::uint32_t kClassInstructionAbort = 0x20;
inline constexpr std::uint32_t kClassDataAbort = 0x24;

/// Throws `std::runtime_error` unless a call of the hypervisor went well.
void require(hv_return_t result, const char *what);
void check(bool holds, const char *what);

/// The virtual machine; a process has one at a time.
class Machine {
public:
  /// `address_bits` 0 for the machine's usual size.
  explicit Machine(std::uint32_t address_bits = 0);
  ~Machine();
  Machine(const Machine &) = delete;
  Machine &operator=(const Machine &) = delete;
};

/// Why the program stopped: its own exception, seen from the privileged side, or one of the machine's memory.
struct Stop {
  enum class By : std::uint8_t { Vectors, Machine, Request };
  By by;
  std::uint32_t exception;
  std::uint32_t detail;
  std::uint64_t address;
};

/// Where a core finds what it starts with, all addresses of the guest.
struct Entry {
  std::uint64_t vectors;
  /// A lone `eret` there enters the program.
  std::uint64_t enter;
  std::uint64_t tables;
};

/// A virtual processor, for the thread that makes it.
class VirtualCore {
public:
  explicit VirtualCore(const Entry &entry);
  ~VirtualCore();
  VirtualCore(const VirtualCore &) = delete;
  VirtualCore &operator=(const VirtualCore &) = delete;

  /// Enters the program at an address, and runs it until it calls the host.
  Stop start(std::uint64_t address);
  Stop resume();
  /// Makes `start` or `resume` return. Callable from any thread.
  void interrupt();
  [[nodiscard]] unsigned long long reg(hv_reg_t name) const;
  void set_reg(hv_reg_t name, std::uint64_t value);
  void set(hv_sys_reg_t name, std::uint64_t value);

private:
  [[nodiscard]] std::uint64_t get(hv_sys_reg_t name) const;

  std::uint64_t enter_;
  hv_vcpu_t core_ = 0;
  hv_vcpu_exit_t *exit_ = nullptr;
};

} // namespace try_mac

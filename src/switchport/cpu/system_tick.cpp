#include "switchport/cpu/core.h"

#include <chrono>

namespace switchport::cpu {

std::uint64_t system_tick() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  const auto nanoseconds =
      static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
  // 19.2 MHz is 12 ticks every 625 ns.
  return nanoseconds / 625 * 12 + nanoseconds % 625 * 12 / 625;
}

} // namespace switchport::cpu

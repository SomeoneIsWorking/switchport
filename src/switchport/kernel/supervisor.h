#pragma once

#include "switchport/cpu/core.h"
#include "switchport/kernel/process.h"

#include <cstdint>

namespace switchport::kernel {

/// Carries out a Horizon supervisor call made by the thread running on `core`.
void supervisor_call(Process& process, cpu::Core& core, std::uint32_t number);

} // namespace switchport::kernel

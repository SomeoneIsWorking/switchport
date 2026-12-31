#pragma once

namespace try_mac {

/// Runs a few instructions the way a game would run in Apple's hypervisor: 4 KB pages of its own, unprivileged,
/// with x18 as an ordinary register. Prints what holds.
void try_virtual_core();

} // namespace try_mac

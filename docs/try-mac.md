# What a Mac allows

`tools/try_mac` is a small program of its own that tells what a Mac lets a console's ARM64 code do when it runs as it is. It needs no game and builds only
on a Mac: `cmake -S tools/try_mac -B build/try_mac`, `cmake --build build/try_mac`, `build/try_mac/try_mac`. The build signs it ad hoc with the
right to use Apple's hypervisor (`src/switchport/cpu/hypervisor.entitlements`).

| It tries | Because |
|---|---|
| the addresses taken and free below 0x8000000000 | the port gives a program the console's own addresses |
| code written while running | loaded programs and translated code both need it |
| x18 over five seconds, as it is and with `os_set_custom_x18_abi_enabled` | programs use it as an ordinary register, macOS keeps it for itself; since macOS 26.4 a thread can ask for it |
| a virtual processor of Apple's hypervisor with 4 KB pages | there a program has its own addresses, page size and registers; what a system call to the host costs decides whether it is fast enough |
| the same memory at the same addresses on both sides, exclusive access between them, a function of this program run inside, memory replaced or missing, a stop from another thread, a caught read of the clock | the port reads a program's memory where the program has it, and the functions a game calls most have to run without leaving the virtual machine |

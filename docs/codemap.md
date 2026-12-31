# Codemap

Dependencies point down this list: a module uses only those below it.

| Module | Owns | Entry point |
|---|---|---|
| `src/switchport/game` | One game put together: packages, modules, system | `game/game.h` |
| `src/switchport/services` | The system services a game talks to; `sound` is audren:u and audout:u, `opus` is hwopus, `internet` the socket and account-network services, `guest_log` the game's own log lines | `services/system.h` |
| `src/switchport/nvn` | NVN on Vulkan: objects, command recording, translation of state and shaders, presentation | `nvn/driver.h`, [nvn.md](nvn.md) |
| `src/switchport/audio` | Mixing what the audio services play, the output device, and recording what goes there | `audio/output.h` |
| `src/switchport/input` | Host controllers and keyboard as console controllers | `input/controllers.h` |
| `src/switchport/host` | The window, its events and the surface pictures appear on | `host/window.h` |
| `src/switchport/ipc` | The message format between guest and services | `ipc/service.h` |
| `src/switchport/kernel` | Threads, scheduling, handles, supervisor calls | `kernel/process.h`, [threads.md](threads.md) |
| `src/switchport/loader` | Game packages, program modules and their place in memory, metadata; a package's files by name, for the port's own use | `loader/game_packages.h`, `loader/package_files.h` |
| `src/switchport/cpu` | ARM64 execution: translated (dynarmic), or on a Mac as it is in Apple's hypervisor (`core_apple.cpp`) | `cpu/core.h`, [translation.md](translation.md) |
| `src/switchport/timeline` | What the cores, the renderer and the graphics card did in the last seconds | `timeline/timeline.h` |
| `src/switchport/history` | Files of what earlier runs needed, and the threads that prepare from them | `history/record_file.h`, `history/background_work.h` |
| `src/switchport/memory` | The guest address space, at the same addresses in the host | `memory/address_space.h` |
| `managed/packages` | Native library over LibHac | `PackageExports.cs` |
| `managed/shaders` | Native library over the shader translator | `ShaderExports.cs` |
| `managed/packagetool` | Maintainer tool: look inside packages | `--help` |
| `tools/replay_translation.cpp` | Maintainer tool: a recorded run's translation without the game | `--help` |
| `tests` | Tests of single parts with made-up data: the target `switchport_tests`, then `ctest` or the program itself | |
| `tools/try_card.cpp` | Maintainer tool: the graphics card tried in every way the renderer uses one, without a game | `nvn/card_report.h` |
| `tools/try_mac/` | Maintainer tool with a build of its own: what a Mac lets a program's ARM64 code do, `docs/try-mac.md` | nothing of switchport |
| `android/card-trial` | The same report as an Android app, built by `tools/build_card_trial.py` | `--help`, [nvn.md](nvn.md) |
| `tools/check_sound.py` | Maintainer tool: silence, gaps and clipping in a recorded run | `--help` |
| `tools/merge_history.cpp` | Maintainer tool: the lists a port brings, from the history folders of runs | `--help` |

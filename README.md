# switchport

A runtime for PC ports of Nintendo Switch games. A port hands it the player's own game packages; it runs the game's
original ARM64 program through a dynamic recompiler and answers what the program asks of the console: the operating
system, its services, and the NVN graphics API, which is implemented on Vulkan. No GPU is emulated, no code is generated
from a game ahead of time, and no game file, key or derived asset is part of this repository.

Early work: see [docs/project-state.md](docs/project-state.md). [docs/codemap.md](docs/codemap.md) says where each
concept lives. [docs/porting-a-game.md](docs/porting-a-game.md) is the way from a game file to a released port.

## Build

Clang, CMake 3.24, Ninja, the .NET 10 SDK, and the development packages of Vulkan (headers, loader, utility libraries)
and SDL3.

```sh
git submodule update --init --recursive
uv run --frozen python tools/build_managed.py
cmake -S . -B build/agent -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang -DSWITCHPORT_LUCENT_DIR=<lucent>
cmake --build build/agent
```

## Built from

dynarmic (0BSD), mimalloc (MIT, for Windows), Opus (BSD), astc-encoder (Apache-2.0), the package reader out of LibHac (MIT, without any keys) and Ryubing's shader translator (MIT) are pinned submodules. AMD's two headers of FSR 1 (MIT) are in `src/switchport/nvn/upscaler_shaders`. `external/nvn/nvn.h` is
h1k421's reconstruction of the NVN types (MIT). nxnative (MIT) is prior art for many findings about NVN and the system
services, named where they are used.

This repository's code is MIT. Built with AI assistance (Claude and other LLMs).

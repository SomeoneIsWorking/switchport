# switchport

The title-neutral Switch runtime. Global rules come from re-harness; this file holds only this repository's facts.

- A new game: `docs/porting-a-game.md`, which gets what each new port teaches.
- Where code goes: `docs/codemap.md`. NVN's own contracts: `docs/nvn.md`.
- A title's repository holds everything about that title. No title checks here.
- `tools/build_managed.py [packages|shaders]` publishes the two .NET libraries into `build/managed/lib`; run it after
  changing `managed/` or their submodules. `managed/shaders/Translation.cs` and `nvn/descriptor_layout.*` name the same
  binding numbers.
- The runtime is built inside a title's tree: `-DSWITCHPORT_DIR=<this checkout>` there.
- Memory needed: about 600 MB for two compile jobs, 2.5 GB for `build_managed.py`.
- Pins: `external/dynarmic` (the fork's `switchport` branch), `external/libhac`, `external/ryujinx-shader`, `external/volk`, `external/vma`.
- Windows is cross-compiled with the title, by target-platform's `windows` tools. `tools/build_managed.py --runtime win-x64` makes the .NET
  libraries for it, from Microsoft's libraries fetched with xwin. The executable needs `target_platform_utf8_manifest(<target>)`
  and an 8 MB stack (`-Wl,--stack,8388608`), which every thread gets.
  `new` goes to mimalloc there: the translator asks for millions of small pieces, and a world then took minutes to load.

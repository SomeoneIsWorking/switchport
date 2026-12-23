# switchport

The title-neutral Switch runtime. Global rules come from re-harness; this file holds only this repository's facts.

- Where code goes: `docs/codemap.md`. NVN's own contracts: `docs/nvn.md`.
- A title's repository holds everything about that title. No title checks here.
- `tools/build_managed.py [packages|shaders]` publishes the two .NET libraries into `build/managed/lib`; run it after
  changing `managed/` or their submodules. `managed/shaders/Translation.cs` and `nvn/descriptor_layout.*` name the same
  binding numbers.
- The runtime is built inside a title's tree: `-DSWITCHPORT_DIR=<this checkout>` there.
- Memory needed: about 600 MB for two compile jobs, 2.5 GB for `build_managed.py`.
- Pins: `external/dynarmic` (the fork's `switchport` branch), `external/libhac`, `external/ryujinx-shader`, `external/volk`, `external/vma`.
- When Windows is supported, the executable needs target-platform's `target_platform_utf8_manifest(<target>)`, tested
  as a user named Łukasz.

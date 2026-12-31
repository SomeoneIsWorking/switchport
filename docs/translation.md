# Translated code

`cpu/core.h` runs ARM64 code through dynarmic (`external/dynarmic`, the fork's branch `switchport`).

## One set of translations for all cores

- `TranslatedCode` holds the code of this machine that all cores run (`Dynarmic::A64::Translations`, up to 1 GB). A block that one core
  translated is there for the others. What differs between cores (registers, thread pointer, callbacks, exclusive monitor, return
  stack, dispatch table) is reached through the state register, never written into the code.
- Threads translate at the same time, each with an emitter and 8 MB of the cache of its own; only making a finished block known
  takes the lock. Two threads can translate the same block; the second one's is thrown away.
- A jump between blocks is one aligned 32-bit displacement, written while others run the code. Until its target is known it leads back
  to the dispatcher.
- `invalidate` forgets code for all cores and makes them leave it. Each core then clears its return stack and its
  dispatch table, so it is for module loads, not for every picture. A full cache starts over once every core has left it.

## How the code is made cheap

Most of a program's time is in blocks of a few instructions, so what surrounds each one counts as much as the instruction itself.

- **Flags** stay in the processor. A compare followed by its branch or select is a compare and a jump; the guest's flags are stored only when
  something may still read them. `flag_liveness` looks up to 48 instructions into what follows a block to find out. It takes for granted
  that code which is replaced is invalidated together with the code that jumps to it, and it is off with cycle counting, which can stop a core
  between any two blocks.
- **Addresses** are folded (`instruction_folding`): a constant offset goes into the load or store, a small shift into the addition.
- **Loads and stores** are one move at the guest's address. One that faults continues in a fallback that keeps the processor's flags.
- **Single floats** stay in vector registers, from the load to the store. The rest of the register is cleared only when the guest's register is written.
- **What rarely runs** (fallbacks, ways back to the dispatcher) lies in the last quarter of each emitter's region, away from what does.
- **Jumps to computed addresses** go through a table of 32,768 places for each core, each with a second one beside it, and returns through a
  stack of 32. The table was 16 MB before: programs jump to so many places that looking into it was a cache miss nearly every time.
- **No halt check on forward jumps**: every loop has a backward one, so a core still leaves soon.

`env-assets/unicorn/test.sh` runs dynarmic's tests, which compare random programs with Unicorn; those that let accesses fault (`[.a64faults]`) run
alone, since the test framework takes the signal handler back.

`env-assets/unicorn/test_windows.sh "[a64]"` runs those that need no Unicorn as a Windows program under Wine. A change to the emitters or the register allocator passes both:
Windows keeps other registers across a call.

## Translated in advance

What earlier runs needed is translated in the background, by threads of low priority, while the program runs. The program never waits
for them; what is missing is translated when it is reached, as before. Two sources:

- **This player's own runs.** `CodeHistory` (`cpu/code_history.h`) writes down where each block starts that a core had to translate, and
  `ShaderHistory` (`nvn/shader_history.h`) what went into each shader's translation: code, state, kinds of textures.
  With `ShaderUse::Pipelines` and `Plain` the driver compiles a shader only when a pipeline is made, so `PipelineHistory`
  (`nvn/pipeline_history.h`) writes those down too: the shaders by `ShaderVariant::identity` and the state. One is made in advance once all its shaders are there. The
  renderer waits for one that is being made and makes one that nobody began. The two ways hold different state, so each starts the file over.
- **Lists that come with a port**, from other runs: the same files, but shaders without their code. Those wait until the program loads
  a shader with the same hash, and then are translated from the program's code before it draws with it.

All are `history::RecordFile`s: a key, then records with a checksum, added as the run goes. A damaged end is cut off, another key starts
over, and a file that cannot be written only costs the time it would have saved. The key of code is the modules' names, builds and
addresses. Only code of those modules is kept: what a port adds may lie elsewhere in its next version. Blocks are sorted within a record and kept as distances, about a byte each. No results are kept, so a change of a translator
needs no care here. Up to 384 MB of code is translated in advance.

`switchport_merge_history` makes the lists of a port from the history folders of runs.

Measured on the ROG Ally with recorded first starts of Sparks of Hope: time lost to translating 6.7 s without anything, 1.1 s with a list made from
another, shorter run, and 0.5 s with the run's own. Translating 900,000 blocks takes 4 to 5 s on six threads; the 180 MB of code they make
could be kept instead, which would save those seconds of background work and need code without fixed addresses.

## On a Mac

Apple's processors run the console's code themselves, so `cpu/core_apple.cpp` stands behind the same `cpu/core.h` and nothing is translated or kept. A program needs its own x18, 4 KB pages
and a clock of 19.2 MHz, which a Mac's process cannot have, so it runs in a virtual machine (`cpu/virtual_processor_apple.h`):

- `VirtualMachine` maps what `AddressSpace` holds at the same addresses, once. A Mac may give a virtual machine no more than 64 GB: the program has 63 of them, and the first is for pages of the port, so its table leads
  to other addresses inside the machine. Memory given back keeps its mapping (`host_pages_apple.cpp`) and only its pages go. All of it can be read, written
  and run by the program; the rights the console would give are only kept in `AddressSpace`. Memory that is missing still stops the program.
- `VirtualProcessor` runs the program unprivileged. The vectors only call the host, for a system call, a read of the clock or a fault. It belongs to the thread that makes it: `Core::load` makes
  it, `Core::leave` ends it, and other threads see no registers.
- A program that uses it has to be signed with `cpu/hypervisor.entitlements` (`switchport_sign` in CMake).
- A call to the host costs 770 ns on an M2 ([try-mac.md](try-mac.md)), of which a battle in Sparks of Hope makes 28,000 a picture; the most called ones have to run inside. Not done, and nothing of
  this has run yet (2026-12-31).

## Looking inside

- The log channel `first` has everything done for the first time, with the system tick: `code <core> <location> <ns>`,
  `loaded <stage> <hash>`, `shader <stage> <hash> <translating> <building>`, `pipeline <time>` for one the renderer made and `prepared pipeline <time>` for one it took, `texture <format> <bytes> <time>`, and `picture <n>` for the pictures around them.
- `switchport_replay_translation` repeats the translation of a recorded run without the game: its `code` lines, on four threads, in windows
  of 50 ms. It prints what the slowest core of each window lost. Compare changes to the translator with it.
- dynarmic's own tests (`-DDYNARMIC_TESTS=ON`) have cases for several processors on one set of translations: `[shared]`.

## Tried

Translating ahead along the direct branches of what was reached: the cores had 30% fewer blocks left but lost the same time, for 40%
more code. The rest of the blocks is reached through pointers.

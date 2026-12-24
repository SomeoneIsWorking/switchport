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
- `invalidate` forgets code for all cores and makes them leave it. Each core then clears its return stack and its 16 MB
  dispatch table, so it is for module loads, not for every picture. A full cache starts over once every core has left it.

## Kept between runs

- `CodeHistory` (`cpu/code_history.h`) writes down where each block starts that a core had to translate. The next start translates those on
  half of the PC's threads, at low priority, up to 384 MB of code. The key is the modules' names, builds and addresses.
- `ShaderHistory` (`nvn/shader_history.h`) does the same with what went into each shader's translation: code, state, kinds of textures.
- Both files are `history::RecordFile`: records with a checksum, added as the run goes. A damaged end is cut off, another key starts
  over, and a file that cannot be written only costs the time it would have saved.
- No results are kept, so a change of a translator needs no care here.

## Looking inside

- The log channel `first` has everything done for the first time, with the system tick: `code <core> <location> <ns>`,
  `shader <stage> <hash> <translating> <building>`, `texture <format> <bytes> <time>`, and `picture <n>` for the pictures around them.
- `switchport_replay_translation` repeats the translation of a recorded run without the game: its `code` lines, on four threads, in windows
  of 50 ms. It prints what the slowest core of each window lost. Compare changes to the translator with it.
- dynarmic's own tests (`-DDYNARMIC_TESTS=ON`) have cases for several processors on one set of translations: `[shared]`.

## Tried

Translating ahead along the direct branches of what was reached: the cores had 30% fewer blocks left but lost the same time, for 40%
more code. The rest of the blocks is reached through pointers.

---
id: 0037
title: Translated code gives wrong results on Windows
status: resolved
symptom: Sparks of Hope for Windows stands still when a saved file is loaded, with one of the game's threads calculating without an end
state_items: [S010]
tags: [cpu, windows]
created: 2026-12-31
updated: 2026-12-31
---

Seen in the check of the packages for 0.6.6, before the release; no released version has it.

**Cause.** With issue 0036, `RegAlloc::FindFreeRegister` (dynarmic, `reg_alloc.cpp`) moves a value aside into a free register, before a call into one that calls keep.
Emitters that call a function release their registers first and go on using them, so such a register looked free and was overwritten. Windows keeps
xmm6 to xmm15 across a call and Linux no vector register, so only Windows had it.

**Fix** (`446da066`): what an instruction released counts as free only when the instruction is over (`RegAlloc::EndOfInstruction`).

The test "A64: Random programs do the same as a block and one by one" failed within its first programs on Windows before the fix. The tests had only run on Linux.

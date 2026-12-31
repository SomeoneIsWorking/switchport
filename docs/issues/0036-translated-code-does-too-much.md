---
id: 0036
title: Translated code does much that no program asked for
status: resolved
symptom: a processor with few cores is the limit in play; a picture of Sparks of Hope takes 200 million instructions
state_items: [S010]
tags: [cpu, speed]
created: 2026-12-31
updated: 2026-12-31
---

A profile of play in Sparks of Hope (2026-12-31): a quarter of the translated code's time went to writing registers back to memory, and much of the rest to what surrounds an instruction: flags
taken out of the processor and put back, addresses worked out apart, single floats that went through a general register, and lookups in a 16 MB table for jumps to computed addresses.

**Fix**, in the fork of dynarmic (`dbbcfd9e`, `6bb17bd0`), described in `docs/translation.md`, How the code is made cheap.

Measured standing in a battle on Beacon Beach on a PC with other work, two builds one after the other, millions for a picture:

| | before | after |
|---|---|---|
| instructions | 201 to 203 | 141 to 144 |
| cycles | 195 to 199 | 132 to 165 |
| instruction lines fetched from the second cache | 4.08 | 2.65 to 2.73 |
| and from beyond it | 1.65 to 1.69 | 1.05 to 1.10 |

dynarmic's tests against Unicorn pass: 102 cases, 3,066,305 assertions, and the case with faulting accesses apart. One full run stopped inside Unicorn with "Invalid memory mapping"; the same case passed with that seed and
with five others.

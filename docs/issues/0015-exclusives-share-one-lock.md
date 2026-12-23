---
id: 0015
title: Exclusive accesses all wait for one lock
status: resolved
symptom: a game's worker threads slow each other down; more emulated cores bring no speed
state_items: [S002]
tags: [cpu, performance]
created: 2026-12-23
updated: 2026-12-23
---

On Beacon Beach in Sparks of Hope (ROG Ally) a third of the processor time went to the game's spin locks, counters and mutexes.

Cause: dynarmic took one lock shared by all emulated cores for every `LDXR` and `STXR`, about eight serialising operations a
pair, and turned every `LDAR` into a locked write, which takes the cache line away from the other cores.

Fix, in the `switchport` branch of the dynarmic fork (`a37cfcf0`): a pair with only register work between its read and its write is
a compare-and-swap by value and needs no monitor; ordered reads of up to 64 bits are plain loads. Other pairs keep the
monitor. `tests/A64/test_exclusive.cpp` runs counters, a lock and a list on four cores at once.

Shown by the same walk, two builds, nothing else on the machine: standing 48 to 60 pictures a second (the limit), walking 43-45 to
54-56, processor cycles a picture down a fifth.

`Unsafe_IgnoreGlobalMonitor` is not the answer: a list that reads a node between the two breaks when the node comes back.

---
id: 0038
title: New threads did not flush tiny numbers to zero as their creator does
status: resolved
symptom: none seen by a player; physics and animation on worker threads could differ from the console's
state_items: []
tags: [cpu, kernel]
created: 2026-12-31
updated: 2026-12-31
---

Both games set the processor to flush tiny numbers to zero (FPCR bit 24) and then start worker threads. The console's kernel copies the creator's FPCR
and FPSR to a new thread (`CloneFpuStatus` in Atmosphère's `kern_svc_thread.cpp`); `kernel/supervisor.cpp:create_thread` left both zero.
nxnative (MIT) found the same in another game with the same physics library, whose objects then hung in the air.

Fix: `create_thread` copies both. `switchport_program_test` starts a thread from one that flushes, and reads its mode; it failed before.

A translation belongs to one floating-point mode, so what earlier runs wrote down for worker threads is learned once again.

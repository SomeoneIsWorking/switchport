---
id: "0022"
title: The program's threads still run while what they call into is destroyed
status: resolved
symptom: "a segmentation fault while the port closes, in a title's hook"
state_items: [S003]
tags: [shutdown, threads]
created: 2026-12-25
updated: 2026-12-25
---

Only `Game::~Game` ended the program's threads. A title makes its hooks after its `Game`, so they were destroyed first, while the
threads could still call them.

Fix: a program runs as long as its `kernel::RunningProgram` exists, the only way to start one, and all threads have ended when that is
gone. It is made after everything host functions use: `Process` refuses a host function made after the start and names it.

`switchport_program_test` closes a small program in the middle of a call, without a game: with the old order the call finds its owner gone
each time, with the new one never.

---
id: 0027
title: A run with many watched places can crash
status: open
symptom: "Unhandled SIGSEGV" within seconds, with 57 places in GameOptions::watches
tags: [tools]
created: 2026-12-26
updated: 2026-12-26
---

Seen once on 2026-12-26, in the one run with 57 watched places of Sparks of Hope, four of them reached at every picture. The same start without them ran
through. A watch puts one instruction elsewhere and reads nine arguments as text (`Process::watch`, `describe_argument`).

Not traced. Next: a small program in `tests/program_test.cpp` that watches the kinds of instruction those places have, among them a lone `ret`, and arguments
that point into memory another thread frees.

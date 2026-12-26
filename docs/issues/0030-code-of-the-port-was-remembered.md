---
id: "0030"
title: Code that a port adds was remembered for the next run
status: resolved
symptom: "crash within two seconds of the start, in MemoryReadCode on a thread of CodeHistory, after an older version of the port ran with a newer one's history"
state_items: [S004]
tags: [cpu, history]
created: 2026-12-26
updated: 2026-12-26
---

`CodeHistory` wrote down every block the cores reached, also those in pages a port adds with `Process::add_page`. The file's key names the
program's modules only, so another version of the port read the same list. Where that version adds fewer pages, `CodeHistory::prepare` translated an
address without memory and the process ended. Seen with Sparks of Hope: Revamped 0.3.0 after a later build had run.

The list now holds blocks of the program's modules only, both when written and when read, so files of earlier versions are safe as well.
`switchport_code_history_test` covers both. An older version that reads a list from before this change can still end that way.

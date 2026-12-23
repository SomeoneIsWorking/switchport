---
id: "0012"
title: A game runs out of memory 2 GB too early
status: resolved
symptom: "write to unmapped memory right after a refused map; Sparks of Hope when a journey starts"
state_items: [S003]
tags: [kernel, memory]
created: 2026-12-23
updated: 2026-12-23
---

Cause: `AddressSpace::committed_bytes` counted the inaccessible 2 GB below the program as taken, so the game saw little
memory left and a map was refused at 1.2 GB really used. Fix: only what is mapped counts. A refused map is now logged.
Found beside it: `GetInfo` answered "debugger attached" and "system resource used" with an address; both are 0 now.

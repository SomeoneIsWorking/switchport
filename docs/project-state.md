# Project state

Current focus: S004.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | partial | none | G001 | Sparks of Hope's start-up code runs; no other title, no code replaced while running |
| S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope runs until it opens the graphics driver; sound services are absent |
| S004 | NVN draws on Vulkan | missing | S003 | G001 | |
| S005 | Sound | missing | S003 | G001 | |
| S006 | Controllers | missing | S003 | G001 | |
| S007 | Saves | partial | S003 | G001 | The account save is created and opened; nothing has been saved yet |
| S008 | Windows | missing | S004 | G001 | |

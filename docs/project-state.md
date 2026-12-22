# Project state

Current focus: S003.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | missing | none | G001 | |
| S003 | A game starts: modules, threads, services | missing | S002 | G001 | |
| S004 | NVN draws on Vulkan | missing | S003 | G001 | |
| S005 | Sound | missing | S003 | G001 | |
| S006 | Controllers | missing | S003 | G001 | |
| S007 | Saves | missing | S003 | G001 | |
| S008 | Windows | missing | S004 | G001 | |

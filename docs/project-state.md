# Project state

Current focus: S004.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | partial | none | G001 | Sparks of Hope's start-up code runs; no other title, no code replaced while running |
| S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope runs to its title room; no other title tried |
| S004 | NVN draws on Vulkan | partial | S003 | G001 | Sparks of Hope shows its warning screen and title room; ASTC textures, some shaders and text are wrong: issues 0003, 0004, 0005 |
| S005 | Sound | partial | S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope runs to its title room; no other title tried |
| S006 | Controllers | missing | S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope runs to its title room; no other title tried |
| S007 | Saves | partial | S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope runs to its title room; no other title tried |
| S008 | Windows | missing | S004 | NVN draws on Vulkan | partial | S003 | G001 | Sparks of Hope shows its warning screen and title room; ASTC textures, some shaders and text are wrong: issues 0003, 0004, 0005 |

# Project state

Current focus: S004.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | partial | none | G001 | Sparks of Hope's start-up code runs; no other title, no code replaced while running |
| S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope starts its graphics and sound, then its sound thread never rests: [0001](issues/0001-sound-thread-spins.md) |
| S004 | NVN draws on Vulkan | partial | S003 | G001 | Command buffers run on the GPU and fences complete with no validation errors; nothing has been drawn or shown yet |
| S005 | Sound | partial | S003 | G001 | audout:u plays and returns buffers without a device; the renderer, Opus and real output are unproven |
| S006 | Controllers | missing | S003 | G001 | |
| S007 | Saves | partial | S003 | G001 | The account save is created and opened; nothing has been saved yet |
| S008 | Windows | missing | S004 | G001 | |

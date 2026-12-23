# Project state

Current focus: S004.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | partial | none | G001 | Sparks of Hope's start-up code runs; no other title, no code replaced while running |
| S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope plays through its opening and first planet's start; no other title tried |
| S004 | NVN draws on Vulkan | partial | S003 | G001 | Sparks of Hope shows its start-up films, title screen and main menu, Peach's Castle and Beacon Beach, the story scene aboard the ship and a battle; what is missing is listed in nvn.md |
| S005 | Sound | partial | S003 | G001 | audout:u plays and returns buffers without a device; the renderer, Opus and real output are unproven |
| S006 | Controllers and keyboard | missing | S003 | G001 | Written (`input/controllers.h`), not tried yet |
| S009 | A window | verified | S004 | G001 | Sparks of Hope in a headless Gamescope: opens, F11 to full screen, closes (`host/window.h`) |
| S007 | Saves | partial | S003 | G001 | Sparks of Hope writes a save and lists it at the next start; loads it; an interrupted write is untried |
| S008 | Windows | missing | S004 | G001 | |

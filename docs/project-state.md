# Project state

Current focus: S004.

Comparison baseline: the console's own system software and graphics driver, as a game sees them.

| ID | Capability | State | Depends on | Goals | Evidence or gap |
|---|---|---|---|---|---|
| S001 | Packages read in place: base, update, add-ons | verified | none | G001 | `packagetool list` on Sparks of Hope: program, update and seven add-ons |
| S002 | ARM64 code runs through the recompiler | partial | none | G001 | Sparks of Hope's start-up code runs; no other title, no code replaced while running |
| S003 | A game starts: modules, threads, services | partial | S002 | G001 | Sparks of Hope plays through its opening and first planet's start, there with threads on all four cores; no other title tried |
| S004 | NVN draws on Vulkan | partial | S003 | G001 | Sparks of Hope shows its start-up films, title screen and main menu, Peach's Castle and Beacon Beach, the story scene aboard the ship and a battle; what is missing is listed in nvn.md |
| S005 | Sound | partial | S003 | G001 | Sparks of Hope: audout:u to a device without gaps whatever it takes at once (`switchport_sound_test`), and Opus. Kingdom Battle: the renderer's voices carry its films, recorded without gaps or clipping, not listened to |
| S006 | Controllers and keyboard | partial | S003 | G001 | Sparks of Hope played with the keyboard; the four right buttons go by place; a controller is not tried yet |
| S009 | A window | verified | S004 | G001 | Sparks of Hope in a headless Gamescope: opens, F11 to full screen, closes, and says why it cannot start (`host/window.h`) |
| S007 | Saves | partial | S003 | G001 | Sparks of Hope writes a save and lists it at the next start; loads it; an interrupted write is untried |
| S008 | Windows | partial | S004 | G001 | Sparks of Hope under Wine 11: title, a world, a battle; on real PCs only as players report it: an AMD card, and a GeForce RTX 3080 with `pipelines`; not with Intel graphics |
| S010 | Translations and shaders kept between runs | verified | S002, S004 | G001 | Two starts of Sparks of Hope on the ROG Ally: 8.6 s of translating, 485 shaders in the way and a worst pause of 1250 ms at the first; 0.05 s, 16 and 153 ms at the second (translation.md) |
| S011 | A Mac with Apple's processor | missing | S002, S004 | G001 | Library builds there, code does not run yet; the hypervisor is on trial ([try-mac.md](try-mac.md)); the way `narrow` draws the trial of `switchport_try_card` on an M2 with MoltenVK 1.4.2 ([nvn.md](nvn.md)), no game yet |

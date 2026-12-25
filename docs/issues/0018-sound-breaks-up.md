---
id: "0018"
title: Sound breaks up on devices that take more than 20 ms at once
status: resolved
symptom: "the sound is distorted from the first logo on"
state_items: [S005]
tags: [audio]
created: 2026-12-25
updated: 2026-12-25
---

Reported on GitHub for the Sparks of Hope port on 2026-12-25 (CachyOS, a DualSense Edge connected).

`audio/output.cpp:Output::wants_more` kept 20 ms ready, 960 samples, whatever the device takes at once. SDL's usual step is 1024, so each
step ended in silence: 47 gaps a second, and half of the sound was gone with steps of 2048.

Fix: what is kept ready is one step of the current device and 10 ms, and SDL is asked for steps of 10 ms.

Checked by `switchport_sound_test`, which plays through the output into a file: silence at 1024 and 2048 before, none now.
Not heard yet on the reporter's PC.

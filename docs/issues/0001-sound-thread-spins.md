---
id: "0001"
title: The game's sound thread spins after its first buffers
status: resolved
symptom: Sparks of Hope presents nothing; IAudioOut.GetReleasedAudioOutBuffersAuto is called without end while the main thread waits for a mutex
state_items: [S003, S004, S005]
tags: [sound]
created: 2026-12-22
updated: 2026-12-23
---

`nn::audio::GetReleasedAudioOutBuffer` returns the first tag of its array without looking at the count, and the service left the
array untouched when nothing was released, so the program read an old value as another buffer. `AudioOut` in
`services/sound.cpp` now clears the array first.

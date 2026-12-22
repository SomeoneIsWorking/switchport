---
id: "0001"
title: The game's sound thread spins after its first buffers
status: investigating
symptom: Sparks of Hope presents nothing; IAudioOut.GetReleasedAudioOutBuffersAuto is called without end while the main thread waits for a mutex
state_items: [S003, S004, S005]
tags: [sound, scheduling]
created: 2026-12-22
updated: 2026-12-22
---

All four of the program's buffers are played and returned, and it never queues another. The loop is the sound library's
own (`main+0x34b2e04` counts the buffers a device wants).

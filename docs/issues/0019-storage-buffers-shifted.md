---
id: "0019"
title: Storage buffers are read from the wrong place on cards that align them to more than 4 bytes
status: investigating
symptom: "almost nothing is drawn on an NVIDIA card"
state_items: [S004]
tags: [nvn, shaders, nvidia]
created: 2026-12-25
updated: 2026-12-25
---

Reported on GitHub for the Sparks of Hope port on 2026-12-25 (GeForce RTX 4090); the port's issue 0014 has the report.

`nvn/bindings.cpp:describe_storage` binds a buffer at the card's alignment below its address, and the shader has to add the rest. The
translator does so only when `QueryHasUnalignedStorageBuffer` says yes, and `managed/shaders/Translation.cs` left that at its default, no.
AMD's alignment is 4 bytes, so there is never a rest; NVIDIA's and llvmpipe's is 16.

Fix: the answer is yes wherever the alignment is more than 4.

Still to show: that this is what the report is about, with the game on llvmpipe before and after.

---
id: "0019"
title: Storage buffers are read from the wrong place on cards that align them to more than 4 bytes
status: resolved
symptom: "a storage buffer whose address is not a multiple of the card's alignment is read some bytes too low"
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

It is not what the report is about: llvmpipe, with the same alignment of 16, draws the title the same with and without the fix. Closed as a
correction by Vulkan's rules; issue 0020 goes on with the report.

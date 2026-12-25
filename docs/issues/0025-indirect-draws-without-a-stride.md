---
id: "0025"
title: Indirect draws with a count pass a stride of 0
status: resolved
symptom: "validation: VUID-vkCmdDrawIndexedIndirectCount-stride-03142, stride 0 is invalid"
state_items: [S003]
tags: [graphics, vulkan, nvidia]
created: 2026-12-25
updated: 2026-12-25
---

Found by the validation layer in a battle of Sparks of Hope, under Wine. The console takes 0 for arguments that follow each other without a gap, and
`Renderer::draw` passed it on. Vulkan forbids it; AMD's driver takes it. The renderer
now passes the size of one draw's arguments.

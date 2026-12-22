---
id: "0009"
title: The graphics card is lost when a game frees a memory pool
status: resolved
symptom: "VK_ERROR_DEVICE_LOST; before it, seconds for every submit"
state_items: [S004]
tags: [nvn, memory]
created: 2026-12-23
updated: 2026-12-23
---

Cause: pools were guest pages imported with VK_EXT_external_memory_host. The kernel checked every page again at each
submit, and refused the submit once the program had freed one. Fix: a pool the CPU may touch is Vulkan memory placed at
the program's own address (VK_EXT_map_memory_placed); finalising the pool drains the renderer and puts ordinary pages
with the same content back.

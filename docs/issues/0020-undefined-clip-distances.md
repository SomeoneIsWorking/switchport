---
id: "0020"
title: Shaders declare clip distances they never write, and write images without the capability for it
status: investigating
symptom: "scenery and menus are missing on an NVIDIA card; only sky and particles are drawn"
state_items: [S004]
tags: [nvn, shaders, nvidia]
created: 2026-12-25
updated: 2026-12-25
---

The same report as issue 0019. Vulkan's validation layer named two faults in what the translator makes:

- Every shader before the rasterizer declared 8 clip distances and a cull distance, 9 where the limit is 8, whether it used them or not. A
  declared distance that is never written is undefined, and a card may clip by it.
- Shaders that write images of a format unknown to SPIR-V did not declare `StorageImageWriteWithoutFormat`, nor `StorageImageExtendedFormats`
  for the formats that need it.

Fixed in `external/ryujinx-shader`, `CodeGen/Spirv/Declarations.cs`. Shown on AMD with Sparks of Hope: all 608 shaders of a run pass
`spirv-val`, the validation layer has no complaint about a shader left, and the game draws as before.

With every dispatch that writes images left out, the scenery becomes one flat color with only particles on it, as the report describes, but
the menus stay. So lost writes alone do not explain the missing menus; the distances may.

Open until someone with an NVIDIA card says it draws.

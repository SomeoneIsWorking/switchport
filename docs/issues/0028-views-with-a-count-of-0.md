---
id: "0028"
title: A view with a count of 0 had one level and one layer
status: resolved
symptom: "shadows end in a straight line that moves with the camera; textures without their smaller levels"
state_items: [S004]
tags: [graphics, vulkan]
created: 2026-12-26
updated: 2026-12-26
---

Seen by the user in Sparks of Hope. The engine calls `nvnTextureViewSetLayers` and `nvnTextureViewSetLevels` with 0, 0 for every texture that shaders
read, and with a count of 1 for its render targets: 0 stands for all from the first on. `ImageStore::view` made 1 of it, so of the four layers of sun
shadow only the first was read, and of every texture only the largest level.

Found by repeating the shader's lookup on the processor from the captured depth, layers and constants: the layers were right, and reading the first one
for every pixel gave the picture on the screen.

`TextureViewRecord::layers_of` and `levels_of` now say what a view has, for reading and for drawing; `switchport_texture_view_test` checks them.

---
id: "0013"
title: Story scenes get almost no light
status: investigating
symptom: "dark picture, only glowing parts and flat colour, in Sparks of Hope's ship after Continue the journey"
state_items: [S004]
tags: [nvn, lighting]
created: 2026-12-23
updated: 2026-12-23
---

Seen in Sparks of Hope at 100 s of a run that loads the save with A at 48, 54, 60 and 70 s. The title scene and the
cockpit menu are lit.

First cause, fixed: the game draws ambient occlusion as 960x540 R8 and blurs the same memory as 240x540 RGBA8. `ImageStore::use`
kept one image per format and never carried one's texels to the other, so the blur read zeros, and the lighting shader
multiplies almost every light by the result. Fix: `ImageStore::take_newer` copies the first level over when the GPU
last wrote the storage as another texture with the same rows of bytes. Other shapes are only logged (`texture`).
Checked in a run: the picture of the occlusion has values around 247 of 255 where it had 0 before.

Still open: the scene stays dark. The picture before tone mapping has a median brightness of 0.003, so the lamps add
nothing. The lighting shader (`ebc269bd9e819d14`) reads the lamps from two buffer textures, one entry per 64x64 tile and
80 bytes per lamp. Beacon Beach, outdoors, looks much closer to right.

Ruled out from a recorded frame: the tile list (91% of the sampled pixels lie in its depth range), the lamps' zone mask
and position, the shadow map of the first lamp. Left: the shadow comparison and the lamps' falloff. `/draws` now lists
uniform and texel buffers as raw words and the samplers' comparison, and `/texture` returns the stencil values after the
depth, so that the shader can be worked out for one pixel.

---
id: "0013"
title: Story scenes get almost no light
status: resolved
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

Second cause, fixed: the brightness histogram was always empty, so the game kept its lowest exposure (0.33 where 21 is right).
The histogram shader counts with atomic additions and ignores what they return. `AstOptimizer` in the shader translator
deleted every assignment to an unused variable, the atomic operation with it. Fix: `InstructionInfo.HasSideEffects` is the one
list of such instructions; `AstOptimizer` leaves them where they are and drops only the variable.

Checked in the same scene: the 1024 counts add up to 360000, a quarter of the picture's pixels, and the scene is lit.

The lamps, the probe volume and the shadow maps were right all along. Two readings misled: `/texture` showed memory as it is
after the frame, when the game has reused it (`before=<shader>` reads it at a chosen draw), and a statistic taken from
every 97th texel of a 32x16 picture.

Kenji-NX at f16cbdd8c, by reading only (2026-12-23): its `AstOptimizer.Optimize` has the same second fault. It removes the
assignment to an unused variable whatever the source is, though its earlier `Optimizer` pass keeps atomics. Not run there.

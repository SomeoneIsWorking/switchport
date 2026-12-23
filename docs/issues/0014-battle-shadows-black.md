---
id: "0014"
title: Shade on some surfaces is pure black
status: resolved
symptom: "shadowed ground pure black in the first battle of Sparks of Hope, blocks beside it shaded normally"
state_items: [S004]
tags: [nvn, shaders]
created: 2026-12-23
updated: 2026-12-23
---

Seen on Beacon Beach's first battle: ambient light was multiplied by 0 on the battle floor and 1 elsewhere.

Cause: the floor's fragment shader scales the occlusion it stores by its vertex colour's alpha, and two of the vertex
shaders it is used with write only red, green and blue. The hardware gives an output component that is never written its default,
(0, 0, 0, 1); each stage was translated alone, so nothing wrote the default and the host read 0.

Fix: `unwritten_outputs` compares what the two stages' headers say they write and read when a program is bound, and the
translation writes the default for the difference (`ShaderState::unwritten`, `TranslatorContext.SetDefaultOutputs`).

Checked on the same screen: the vertex shaders now write alpha 1 and the shaded floor is lit.

Kenji-NX at f16cbdd8c, by reading only (2026-12-23): it does not have this fault. Its `ShaderCache` decodes the stages of a
program together and calls `SetNextStage`, which makes the translator write the defaults.

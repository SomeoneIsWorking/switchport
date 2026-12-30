---
id: "0034"
title: Textures of whole numbers were read and written as floats
status: resolved
symptom: undefined values in shaders that read lists of whole numbers, on drivers that do not forgive it
state_items: [S008]
tags: [graphics, shaders]
created: 2026-12-30
updated: 2026-12-30
---

The console's shaders read a texture of whole numbers and one of floats with the same instruction, and the translator declared every sampler as one of floats. Vulkan
leaves the result undefined when the image's format is of whole numbers (VUID 07753). Both of Snowdrop's games read lists of lights and probes that way, in R32UI, RGBA32UI and R16UI;
Mesa's driver returns the right bits all the same.

**Fix**: `Slots::texture_kind` tells the translator the kind of number in the bound texture (`kSamplerSigned`, `kSamplerUnsigned`), and the translator declares the sampler with it and
turns the result into the float register's bits (fork of the translator, `TextureDefinition.SampledType`).

Writes had the same fault: a formatted store asked for no format and was declared with floats. The passes that count particles for the next dispatch and that clear the histogram of the
exposure write R32UI so, and small whole numbers are denormal floats, which a driver may turn into zero. `ShaderProperties.GetTextureFormat` now gives integer formats, and leaves only
the others without one. With pipelines and the validation layer, Beacon Beach has no error left (RX 6700 XT, 2026-12-30).

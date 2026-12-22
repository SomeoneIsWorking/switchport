---
id: "0003"
title: ASTC textures cannot be read on AMD
status: resolved
symptom: "the graphics card cannot read texture format 0x79..0x91"; white or missing surfaces
state_items: [S004]
tags: [nvn, textures]
created: 2026-12-22
updated: 2026-12-23
---

Desktop AMD and NVIDIA cards have no ASTC. The textures need decoding, on the graphics card or on a worker, before upload.

Cause: no fallback for cards without ASTC. Fix: `nvn/astc_decoder` decodes on the processor and `ImageStore` keeps the
texture as RGBA8. This takes up to eight times the memory of the packed texture.

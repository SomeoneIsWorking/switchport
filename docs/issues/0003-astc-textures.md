---
id: "0003"
title: ASTC textures cannot be read on AMD
status: open
symptom: "the graphics card cannot read texture format 0x79..0x91"; white or missing surfaces
state_items: [S004]
tags: [nvn, textures]
created: 2026-12-22
updated: 2026-12-23
---

Desktop AMD and NVIDIA cards have no ASTC. The textures need decoding, on the graphics card or on a worker, before upload.

---
id: "0005"
title: Text loses pieces after a few seconds
status: resolved
symptom: Sparks of Hope warning screen: whole at first, later black pieces in two lines
state_items: [S004]
tags: [nvn, textures]
created: 2026-12-22
updated: 2026-12-23
---

The letters are right in the first frames and broken in later ones, so the glyph texture changes after it was first used.

Not the glyph texture: the screen behind the text was never cleared, because the shader branch that fills it was
unreachable (0006), so old and new letters piled up.

---
id: "0008"
title: 3D scenes run at 10 frames a second or fewer
status: resolved
symptom: "ROG Ally, Sparks of Hope title screen: 10 presents a second or fewer once the space scene starts; 1.6 in the cockpit menu behind it"
state_items: [S004]
tags: [nvn, performance, shaders]
created: 2026-12-23
updated: 2026-12-23
---

Cause: `ShaderStore::find` compared what is bound with the texture kind and format the translator reported back. Where the
two differ no variant ever fitted, so the shader was translated and compiled again at every draw (3764 translations of 118
shaders in 90 seconds). Fix: a variant remembers what was bound when it was made. Both scenes then hold the game's own
30 frames a second, with 125 translations; `Driver::describe` shows the number.

Left: the first draw with a new shader still waits for its compilation.

---
id: "0008"
title: 3D scenes run at 10 frames a second or fewer
status: open
symptom: "ROG Ally, Sparks of Hope title screen: 10 presents a second or fewer once the space scene starts; 1.6 in the cockpit menu behind it"
state_items: [S004]
tags: [nvn, performance]
created: 2026-12-23
updated: 2026-12-23
---

Known parts: shaders are compiled at their first draw, on the render thread; every texture the program may write is
hashed once a frame. Neither has been measured apart yet.

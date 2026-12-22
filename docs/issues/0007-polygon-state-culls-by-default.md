---
id: "0007"
title: Polygon state culls back faces by default
status: resolved
symptom: none seen yet; found while looking for 0006
state_items: [S004]
tags: [nvn]
created: 2026-12-23
updated: 2026-12-23
---

Cause: `nvnPolygonStateSetDefaults` and the queue's first state used back-face culling. The console's driver starts with
0x14: no culling, counter-clockwise front, filled. Fix: both defaults. The other state defaults match the driver.

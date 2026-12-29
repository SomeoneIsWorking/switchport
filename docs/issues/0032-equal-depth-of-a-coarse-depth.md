---
id: "0032"
title: A mesh drawn twice does not meet its own depth
status: resolved
symptom: "a far mesh that wobbles flickers, also with a camera that stands still"
state_items: [S008]
tags: [graphics, depth]
created: 2026-12-29
updated: 2026-12-29
---

Seen as the storm clouds over Beacon Beach in Sparks of Hope, on NVIDIA and AMD cards.

The program draws the clouds for their depth, then in colour where the depth is equal. Its two vertex shaders work out the same wobble in another order: `2 * (a * n) - a` and
`(2 * n - 1) * A * 0.1`. The last bit differs now and then, on the console too. There the depth has 24 bits, whose steps are a thousand times wider so far away,
so both land on the same one. `formats.cpp` keeps such a depth as a 32-bit float, and the two miss each other.

A small numeric model of the two shaders with a wide wobble: 3.2% of the depths differ as floats, 0.001% with 24 bits.

**Fix**: `CoarseDepth`, see [nvn.md](../nvn.md). Ruled out: a real 24-bit depth, which AMD's cards do not have; 256 steps of tolerance for every such test, which would fill the
holes of leaves whose second shader relies on the first one's discard.

Shown on 2026-12-29 on an RX 6700 XT, 148 pictures of the storm's sky with the camera still: 47 had black holes of up to 4,473 pixels before, none after.

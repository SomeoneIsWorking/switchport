---
id: "0006"
title: Shader branches behind an else-if never run
status: resolved
symptom: "Sparks of Hope: no logo, films, button pictures or backgrounds; only text"
state_items: [S004]
tags: [shaders]
created: 2026-12-23
updated: 2026-12-23
---

Cause: `AstOptimizer.RemoveEmptyBlocks` turned an `if` alone in an `else` into an else-if block, which only the GLSL
writer knows. `SpirvGenerator` wrote that block and everything after it behind a jump, so nothing reached it. The fault
is in upstream Ryubing at 2b929c553 as well. Fix in `ryujinx-shader`: the blocks are merged for GLSL only.

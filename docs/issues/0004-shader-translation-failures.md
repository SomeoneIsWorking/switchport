---
id: "0004"
title: Some shaders cannot be translated
status: resolved
symptom: "The given key AstOperand was not present in the dictionary" (stage 1) and "Specified cast is not valid" (stage 5)
state_items: [S004]
tags: [shaders]
created: 2026-12-22
updated: 2026-12-23
---

Sparks of Hope: 230a5d8bfde5da77 and 15b6f1e4277dbc2f (stage 1), 62034bffe4bc5e2b (stage 5).

Cause: the translator folded an expression into the argument of a call, while SPIR-V calls take pointers to local
variables. Fix in `ryujinx-shader`, `AstOptimizer.IsCallArgument`.

---
id: "0011"
title: The sources do not pass clang-tidy
status: open
symptom: "swappable parameters, signed bitwise operands, enum sizes, pointer conversions in kernel and nvn"
state_items: [S002, S003, S004]
tags: [lint]
created: 2026-12-23
updated: 2026-12-23
---

`clang-tidy -p build/agent` was first run on 2026-12-23. The findings seen are about style and none is a known defect.
They are to be fixed file by file, without turning checks off.

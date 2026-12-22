---
id: "0002"
title: Every prebuilt shader is refused by the program
status: resolved
symptom: No draws; a null shader object ends thread 15 at main+0x963c28 in Sparks of Hope 1.6
state_items: [S004]
tags: [nvn, shaders]
created: 2026-12-22
updated: 2026-12-23
---

The program compares each binary's version with device items 0x2e to 0x31. Its shaders are 1.16 and the table in
`nvn/device_functions.cpp` answered 1.14 as the newest. It now answers 1.16.

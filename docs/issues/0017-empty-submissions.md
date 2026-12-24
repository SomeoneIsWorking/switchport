---
id: "0017"
title: Waiting for the graphics card submits empty work
status: resolved
symptom: "the title screen nearly stops in the Windows build, and the driver spends its time in submissions"
state_items: [S004, S008]
tags: [nvn, submission, speed]
created: 2026-12-24
updated: 2026-12-24
---

The engine asks a fence again and again with no waiting time, and each question flushed the queue (`nvn/device_functions.cpp`), so an empty
submission went to the driver 500 to 670 times a second. With the guest's own pages lent to the driver, AMD's Linux driver looks through all
of them at each submission, about 1.5 ms.

Fix: a flush submits only when something came since the last one.

Checked on the ROG Ally: the title screen at 60 pictures a second in the Windows build under Wine and in the Linux build with lent pages.

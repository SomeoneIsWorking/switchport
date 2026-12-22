---
id: "0010"
title: A game stops for good at a random moment
status: open
symptom: "every guest thread waits, no fences outstanding; Sparks of Hope at frame 104 in one run, 865 in another"
state_items: [S003]
tags: [kernel, threads]
created: 2026-12-23
updated: 2026-12-23
---

Cause: `Scheduler::wait_condition` released the mutex before it marked the condition as waited on. A thread on another
core could take the mutex in between, read the mark as clear and leave out the signal. Fix: the mark is written first,
as Horizon does. Stays open until several long runs pass without a stop.

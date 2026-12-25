---
id: "0023"
title: Only the first controller plays when several are connected
status: open
symptom: "a game for one player ignores a controller that was connected after another one"
state_items: [S006]
tags: [input]
created: 2026-12-25
updated: 2026-12-25
---

`input/controllers.cpp:Controllers::update` gives each controller a player of its own, in the order they were connected. A game for one
player reads the first alone, so a second controller does nothing: a pad joined to a handheld PC, for one.

It also spoils runs by tools: with other pads on the machine, the one of `VirtualPad` was the third and the game never saw it. Until this
is settled such a run hides `/dev/input` (`bwrap --dev-bind / / --tmpfs /dev/input`).

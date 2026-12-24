---
id: "0016"
title: A save of another program is found
status: resolved
symptom: "Sparks of Hope says on a fresh start that the prologue was completed before and offers to skip it"
state_items: [S007]
tags: [services, saves]
created: 2026-12-24
updated: 2026-12-24
---

Seen with a new save folder on the ROG Ally. The program looks for the save of the game's demo, which has another program identifier.

Cause: `FileSystems` (`services/files.cpp`) did not look at whose save is asked for and opened the running program's own.

Fix: a save of another program is not there. Identifier 0 means the running program.

Checked on the ROG Ally: the program asks for the saves of two other programs, gets none, and a new game starts with the opening.

Seen in the same run: the log named the base game's version. The control data was chosen by SDK version, which base and update can share;
now the update package's own wins.

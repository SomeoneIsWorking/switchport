---
id: "0039"
title: Shaders that no recorded run drew with stop the picture when they are first drawn with
status: resolved
symptom: "freezes the first time an action or effect is seen, mostly in battles; worst where pipelines are used, as on Windows"
state_items: [S008]
tags: [graphics, performance, stutter]
created: 2026-12-31
updated: 2026-12-31
---

Reported for Sparks of Hope 0.6.7 on a ROG Ally with Windows (the port's issue 0058).

**Cause:** `ShaderHistory::loaded` and `PipelineHistory` prepare only what an earlier run drew with. Everything else is translated and compiled by `ShaderStore::find` and
`Pipelines::find` on the renderer's thread at its first draw. Compared on 2026-12-31: of 1594 translations in one player's file, 683 were not in the port's list of 1492, 562 of them vertex shaders.

**Fix:** programs hand over their shaders when they load them, long before they draw. `ShaderHistory::joined` now prepares each set the program puts together, after what is known,
with the state that `ShaderForesight` expects, and `PipelineHistory::together` makes pipelines for what others of the same kind are drawn into. That can be expected because it hardly varies: over 2385
recorded pipelines there are 17 states, and five of them have 94%. `ShaderOptions::foresees` turns it off for comparison.

`PauseLog` writes a line for each picture that took over 50 ms, with what was made meanwhile.

`switchport_try_foresight` compares the foresight with a player's file, without the game. On 1539 translations it finds 923 of 927 vertex shaders, whose inputs' kinds it is given, 452 of 573 fragment shaders
and 9 of 39 compute shaders. The rest read textures of integers, which the code does not tell, or images.

A translation is also taken now for another kind of texture than it was made with, where the translator never asked for the kind (`ShaderResource::depends_on_kind`): programs bind flat textures
where a shader reads several layers, and each such pair was translated anew.

**In the game (2026-12-31):** the same battle as a first start, with pipelines, no driver cache and 43% of the list taken out. Shaders translated while the picture waited fell
from 143 to 35, pipelines from 250 to 118, the longest single pipeline from 125 to 45 ms. The machine was busy with other work, so the counts are the evidence, not the times.
Which pipelines are still late was not traced.

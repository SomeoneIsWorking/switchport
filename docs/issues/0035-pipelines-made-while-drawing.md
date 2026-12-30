---
id: 0035
title: With pipelines the renderer waits for the driver at every first drawing
status: investigating
symptom: stalls of 20 to 40 ms and more when something is drawn for the first time, on NVIDIA cards
tags: [nvidia, performance, stutter]
created: 2026-12-30
updated: 2026-12-30
---

Shader objects are compiled in the background from what earlier runs needed. With `ShaderUse::Pipelines` and `Plain`, `ShaderStore::create` makes only a module there, and the driver compiles
when `Pipelines::graphics` makes a pipeline on the renderer's thread.

Seen with `SPARKS_SHADER_USE=pipelines` and `MESA_SHADER_CACHE_DISABLE=true` on an RX 6700 XT, Sparks of Hope from the start to 20 s into Beacon Beach, log channel `first`:
495 pipelines, 2.2 s of waiting in all, 20 of them longer than a picture at 60 (worst 42 ms).

**Fix:** `PipelineHistory` (`nvn/pipeline_history.h`), `docs/translation.md`.
The same run with a history: 516 pipelines ready in time and 6 made while drawing, 29 ms of waiting in all, none over 8 ms.

A first start with a port's list of 2272: 521 ready in time, none made while drawing, 1 ms of waiting.

Left: a player with an NVIDIA card has to say how it feels there.

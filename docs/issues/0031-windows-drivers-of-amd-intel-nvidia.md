---
id: "0031"
title: Drivers for Windows are refused, may draw black, or read the program's memory slowly
status: investigating
symptom: "an Intel Arc card is refused at the start, a Radeon 890M draws black in play, a GeForce RTX 3080 is kept busy at half the speed"
state_items: [S008]
tags: [graphics, windows]
created: 2026-12-29
updated: 2026-12-30
---

Three reports about Sparks of Hope: Revamped 0.4.0, all on Windows.

- **Refused**: each way asked for `extendedDynamicState2PatchControlPoints` or `VK_EXT_shader_object`. No Intel Arc driver for Windows has either
  (vulkan.gpuinfo.org). AMD's also lacks the logic operation and alpha to one as dynamic states. Pipelines now hold these, with the provoking vertex and the
  origin of patches, and the message for a refused card names what is missing.
- **Black**: the card drew with shader objects and descriptor buffers, the default for every driver but NVIDIA's, which has been seen to draw right with Mesa's
  driver only. Pipelines are now the default for all others. Whether that ends the black picture is for a player with such a card to say.
- **Slow**: a pool in the CPU's cache was read over PCI Express at every use. A card with memory of its own now gets a copy of each such pool (`PoolStore::copies`),
  which `PoolCopy` keeps alike. Lexyana82 measured 40.6 ms a picture without and 16.8 ms with copies on an RTX 3080.

AMD's cards share these pools as before. On an RX 6700 XT at 4K on 2026-12-29, two runs of each by turns on a busy PC: the graphics card 13.7 and 8.6 ms a picture shared, 10.0 and
13.3 copied, so no gain to see; the renderer's thread 3.5 and 2.0 ms shared, 7.6 and 8.8 copied; about 500 MB more memory with copies.

The 890M still draws black with pipelines (Sparks of Hope 0.5.0 or later, player's word of 2026-12-30), so shader objects were not the cause. `FrameSample` now writes a few values of
everything each pass of one frame made to the log, to be compared with the same scene on another card; `Driver::sample_frame` asks for it.

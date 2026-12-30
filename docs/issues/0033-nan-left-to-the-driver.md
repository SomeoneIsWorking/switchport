---
id: "0033"
title: What a shader makes of NaN was left to each driver
status: resolved
symptom: "flashes or black parts on one maker's cards only"
state_items: [S008]
tags: [graphics, nvidia]
created: 2026-12-30
updated: 2026-12-30
---

Found while looking for the flashes a player sees with a GeForce RTX 2080 in Sparks of Hope (that port's issue 0047).

The console's chip gives the other operand when one of a minimum, maximum or clamp is NaN, and programs count on it. The translator wrote `FMin`, `FMax` and `FClamp`, where SPIR-V
leaves the result open, and did not declare that NaN has to be preserved, so a driver may also compile as if there were none. Mesa's driver for AMD cards does what the console does.

Tried on an RX 6700 XT with shaders that pass NaN on: the whole scene of a world is black, so the game makes such numbers all the time and every one relies on this.

**Fix**: the translator writes `NMin`, `NMax` and `NClamp`, and declares `SignedZeroInfNanPreserve` for 32-bit floats where the driver has it (`GpuDevice::preserves_nan`). On that card the
picture and its cost are the same (4.0 million cycles a picture, two starts each). Not run on an NVIDIA card.

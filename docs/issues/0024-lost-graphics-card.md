---
id: "0024"
title: A lost graphics card leaves a black window, and unbound textures get no sampler
status: resolved
symptom: "the graphics card stopped answering in every batch, the window stays black and the game goes on unseen"
state_items: [S003]
tags: [graphics, vulkan, nvidia]
created: 2026-12-25
updated: 2026-12-25
---

Reported from a title on Windows with an NVIDIA card. Two faults of switchport's own were found on the way:

- `Bindings::describe_texture` asked for the descriptor of an unbound texture, or of one without a sampler, with a null
  `pCombinedImageSampler`. Vulkan allows null there only for descriptors without a sampler (VUID-VkDescriptorDataEXT-type-08034).
  Now a valid sampler always goes with it. The validation layer does not check this, and AMD's driver takes it.
- After a loss the renderer's thread ended and nobody was told. Now `Driver::stopped()` says so, and the log has the batch,
  its shaders and the driver's own account.

Whether the first one is what lost the card is not known; shaders that broke rules, corrected in 6f49d1b, are the likelier cause: the first batch with any
shader is the one it was lost in. `switchport_lost_device_test` loses a card while sending and while waiting.

A player's log (sparks-of-hope issue 0020) ends at refused work while earlier work was unfinished. The loss was then left to the wait for that
earlier work, which Vulkan lets succeed, so the log could stay without an account. Every loss is now reported where it is first seen, with all
unfinished batches (`switchport_lost_device_test`).

Some cards are lost once a certain shader exists, used or not, so the batches cannot name it. After a loss `explain_lost_card` opens the card
anew, makes the player's recorded shaders one at a time with a small draw and dispatch after each, and logs the one that loses it and whether it
does so alone. It loses the card twice at most, because Windows stops for good after five losses in a minute (`switchport_shader_trial_test`; with
a player's file as argument it tries the real card).

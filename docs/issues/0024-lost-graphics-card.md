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

A batch's shaders do not name the cause when the driver's own memory is at fault, so there are three more accounts (sparks-of-hope issue 0020):

- The last batches that count as finished are listed too: Vulkan lets the wait for the one that lost the card succeed.
- An address in the driver's report is looked up among the images too, freed ones included, and by its lower 32 bits (`ImageAddresses`). Images that
  shaders write are listed with their addresses.
- After the game is gone `explain_lost_card` opens the card anew. It writes a buffer, writes a small 3D image, draws, runs a shader
  that needs 4 KB of memory of its own and writes memory shared with the program, each by itself. Then it makes the player's recorded shaders one at
  a time with that work after each, and last all of them on four threads while the card works. What loses the card is one line, for the log and the
  player. That is two losses at most, because Windows stops for good after five in a minute. `switchport_shader_trial_test`; with a player's file as
  argument it tries the real card.
- A shader the port knew beforehand is in the player's file before the driver sees it, so the trial has the one that lost the card.
- Where the driver has VK_NV_device_diagnostic_checkpoints, each command that has the card work is marked (`CommandMarks`), and after a loss the log
  names the commands the card had begun and finished and those in between. Only the first 20000 batches: marks take time. Seen with a driver's
  answers put in by the test only, since AMD's driver lacks it (`switchport_lost_device_test`).

2026-12-26: a player's tests on a GeForce RTX 3080, driver 621.47 (sparks-of-hope issue 0014, found by GitHub user Lexyana82), show a driver fault with shader objects and descriptor buffers
together: a uniform texel buffer read in a vertex shader gives zeros. Either one alone works. It explains a missing picture. Since then `Objects` never uses that pair on NVIDIA's driver (docs/nvn.md, Four ways to the driver). That it also loses the card is likely and not proven.

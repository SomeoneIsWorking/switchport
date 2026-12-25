---
id: "0021"
title: A texture is destroyed while the graphics card copies from it
status: resolved
symptom: "the validation layer reports vkDestroyImage on an image in use, once while a game loads"
state_items: [S004]
tags: [nvn, textures]
created: 2026-12-25
updated: 2026-12-25
---

`nvn/images.cpp:make_storage` copies a texture into one that shaders may write, but did not note the copy as a use of the old image, so
`next_frame` destroyed it as soon as its use before that was finished.

Fix: the copy counts as a use.

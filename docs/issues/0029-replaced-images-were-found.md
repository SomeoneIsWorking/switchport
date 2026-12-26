---
id: "0029"
title: An image that was replaced could still be found
status: resolved
symptom: "crash in ImageStore::find_shared when a program makes a texture of another size in the same memory"
state_items: [S004]
tags: [graphics, vulkan]
created: 2026-12-26
updated: 2026-12-26
---

Found in Sparks of Hope as it changed the size of its pictures while running. When shaders first write a texture, `ImageStore::make_storage` gives it
another image. The old one lost its textures but stayed among the images of that memory until the frame's end, and `find_shared` and `take_newer`
read the first texture of each of those.

`make_storage` now retires the old image: no texture finds it, and it is freed once the graphics card is done with it.
`switchport_shared_images_test` makes two textures of different sizes in the same memory on the real card; it crashed before.

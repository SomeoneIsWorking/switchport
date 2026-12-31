# NVN on Vulkan

`nvn/driver.h` takes the place of `nvnBootstrapLoader` in the guest SDK. Every function the program looks up is a host
function working on the program's own NVN objects (`nvn/objects.h`).

## Data flow

1. The program's threads fill command buffers. `CommandRecorder` keeps the commands as plain values on the host and
   only counts the guest's command memory; `RecordingStore` keeps a finished recording until something else is recorded
   over the same command memory.
2. `nvnQueueSubmitCommands` numbers the fences inside and posts the recordings to the `RenderThread`.
3. `Renderer` runs them into a `GpuStream` batch. A batch goes to the graphics card at a flush, a present, or after a
   number of draws; its finished actions reach the fences.
4. `Presenter` times pictures like the console's display. `Swapchain` shows them on the window, if there is one: fitted
   with black borders, in the picture's own encoding, waiting for the display unless the window is hidden.

## Memory

| Pool | On the host |
|---|---|
| The CPU may touch it | Vulkan memory placed at the guest's own address; ordinary pages with the same content return when the pool ends. A driver that cannot place memory, as on Windows, takes the guest's own pages instead. `ShaderUse::Plain` shares nothing: the pool has a copy on the card, see below. A card with memory of its own gets such a copy of every pool in the CPU's cache, whatever the use, unless it is AMD's (`GpuDevice::rereads_shared_memory`) |
| No CPU access | A buffer on the graphics card, filled from the guest memory at first use |
| Virtual | Addresses only, with a table of what is mapped where |

- `PoolCopy` keeps a pool and its copy alike, batch by batch. The renderer says what a batch reads and writes of it (`PoolStore::will_read`,
  `will_write`); whatever binds or copies pool memory has to. `PoolChanges` compares those blocks of 4 KB with what the card has and sends the words that differ
  before the batch. What the batch wrote is copied back after it, before its fence counts as reached: all of a transfer's target, and of what a shader may write the words that changed.
- A program tells of its writes with a flush, and a flushed block is compared in every batch that uses it. Flushes alone are not enough: Sparks of
  Hope never flushes meshes it loads, which the console's card sees once the cache lets go of them. So every used block is compared at least once
  a picture. A pool outside the CPU's cache is compared in every batch.
- A word that a shader writes with the value it had is not brought back, so a program that resets such a word without a flush would not see it.
- A texture is a Vulkan image filled from its storage. Before a use its storage is compared by hash when the program may have written
  it: for a pool in the CPU's cache after a flush of that part (`nvn/flush_counts.h`), for one outside it once a frame. An image the GPU wrote goes back to storage at the end of the batch when the CPU may read it.
- Textures of different formats or shapes at one storage have an image each. Before one is used it takes over the first
  level of the image written last, if both hold the same rows of bytes.
- A shader comes as a control section and code (`nvn/shader_sections.h`). SDK 4 puts no header in front of compute code, later ones 256
  bytes with a mark; the control section names the stage in both.

- Descriptor pools hold this driver's own 32 bytes in each slot of the guest's memory.

- ASTC is decoded to RGBA8 on the processor (`nvn/astc_decoder.h`) where the graphics card has none. `nvn/stored_picture.h` does it for a
  picture out of a game's files while no game runs.
- A port can draw on ASTC pictures it knows by content (`nvn/redrawn_pictures.h`). Their format is then always decoded, and
  `redraw()` uploads them again from the program's memory, so a change shows while the program runs.

## Five ways to the driver

`ShaderUse` says how the card is used. `GpuDevice` opens it for one of the five, and nothing of the others is switched on.

| | Objects | ObjectsAndSets | Pipelines | Plain | Narrow |
|---|---|---|---|---|---|
| Name | `objects` | `objects-sets` | `pipelines` | `plain` | `narrow` |
| Shaders | `VkShaderEXT`, compiled in the background as soon as they are known | as Objects | modules; `Pipelines` compiles a pipeline at its first draw | as Pipelines | as Pipelines |
| What they read | bytes in a buffer; `DescriptorSets` hides the difference | sets from pools | sets from pools | as Pipelines | as Pipelines |
| Drawing state | set while drawing | set while drawing | logic operation, patch size and provoking vertex are part of the pipeline, the rest is set while drawing | `FixedState` is part of the pipeline, the rest is set while drawing | as Plain, and the vertices' layout is part of the pipeline as well |
| The program's memory | shared, or copied on a card with its own | as Objects | as Objects | copied | copied |
| Used for | Mesa's driver for AMD cards | NVIDIA's when objects are asked for | every other driver | drivers without what the others need | drivers that have not even that, such as MoltenVK on a Mac |

`Objects` is the default only where it has been seen to draw right. AMD's and Intel's drivers for Windows cannot set the logic operation, the patch size, the provoking
vertex or alpha to one while drawing (vulkan.gpuinfo.org), so pipelines hold these.

NVIDIA's driver (seen with 621.47) gives a vertex shader zeros from a uniform texel buffer when shader objects and descriptor buffers are used together, and
only then. Found by GitHub user Lexyana82 on a GeForce RTX 3080, in the port and in a small program of their own; NVIDIA's forum has it for another card (thread 392275). With the pair,
cards were also lost on Windows, probably for the same reason. So the renderer never opens such a card for that pair: `Objects` becomes `ObjectsAndSets` there. Only `card_report` still tries the
pair, to find out what a driver does with it.

`ObjectsAndSets` has not run on an NVIDIA card in this form. On a Radeon RX 6700 XT it draws both of a port's games as `Objects` does. What it has over `Pipelines` is that nothing is
compiled at the first draw: a battle there makes 353 pipelines, 226 ms together with the driver's cache already filled.

`ShaderOptions::use` overrides it. The validation layer sees what a shader reads only with pipelines, so those ways are also for finding faults.

`Plain` has no more than a phone's driver has, on every card: `PlainCard` cuts the features and limits down to those of an Adreno 722, whose full list is
[cards/adreno-722.json](cards/adreno-722.json), so nothing else can be used by accident. Shaders then compute with 32 bits where the program has 64.

Measured on 2026-12-26 on a Radeon RX 6700 XT with a Ryzen 7 5700X, two starts of each at 60 pictures a second, `Plain` against `Pipelines`: no more
pipelines (Sparks of Hope 326 in a world, 363 in a battle, the same compile time); 9 to 11% more instructions in the whole process; 2 to 5 ms a picture more on the
renderer's thread. A third of that thread's cycles compare 14 to 25 MB of memory a picture; helper threads and hashes in place of the comparison did not make it shorter.
The pictures came as evenly. So `Plain` is a choice and not the default on NVIDIA's cards; it has not been tried on one.

`Narrow` does without vertex input as dynamic state, null descriptors, border colours of the program's choice, a provoking vertex, and lists that restart; `GpuDevice` leaves them off on
every card, so the way can be proven on one that has them. `NothingBound` gives small resources full of zeros in place of null handles. What stays different from the console: a border takes the
nearest of transparent black, black and white, an input that is not blended between corners comes from a triangle's first corner instead of its last, and an index that restarts is an ordinary
one in a list. No pipelines are prepared from earlier runs, since `PipelineRecord` has no layout of vertices. Not seen to draw anywhere yet (2026-12-31).

## Enlarging the scene

`Upscaling` (`nvn/upscaling.h`, from `Driver::upscaling`) has FSR 1 enlarge a program's scene. The product gives it `find_scene`, which knows by sizes alone the draw of three vertices that
stretches the scene into the final picture. In front of that draw `Renderer::enlarge_scene` ends the pass, `Upscaler` computes the edge-aware enlargement and the sharpening into its own
image of the target's size, and the draw reads that image in the scene's place. So whatever else the draw does stays the program's. The way is the same for every `ShaderUse`.

## Looking inside

- `Driver::trace_frame` returns one frame as text: targets, draws with shaders, state, first vertex and uniform words,
  textures, constants, the first 2048 words of storage and texel buffers, and what is not bound. `TextureProbe` copies one
  layer of a texture at the end of the frame or before the first use of a shader; programs reuse memory within a frame, so
  the end shows only what came last. `Driver::read_memory` returns the graphics card's memory.
- `FrameSample` puts eight texels of every image and the first 64 bytes of every buffer that a pass or dispatch of one frame wrote into the log, with
  the shaders at work. It is for a card nobody here has: the first line that differs in kind from the same scene elsewhere is the fault. Texels are hexadecimal,
  formats are Vulkan's numbers; a port asks with `Driver::sample_frame`, for a player's run too.
- `Options::shader_folder` keeps every shader as SPIR-V, named by hash and stage.

## A lost graphics card

- `GpuStream` reports a loss once: every batch not finished then, the shaders bound in each and what the driver knows (`nvn/device_fault.h`, VK_EXT_device_fault).
  An address in that report is named by the memory pool it is in. `lost()` stays true, and later batches count as finished so that nobody
  waits for them.
- `CommandMarks`, through `GpuStream::mark`, goes in front of every command that has the card work. NVIDIA's driver says after a loss which it had reached.
- `Driver::stopped()` is true after a loss or an error in the renderer. The product then ends the program and tells the player.
- `Driver::lose_card()` causes one for a test. The `batch` log channel names every batch with its shaders, to find a player's batch in a run here.
- `ImageAddresses` knows where images are, to name an address in the report.
- `shader_trial` looks, after the game is gone, for the work or the shader that loses the card; `trial_shaders.h` holds its own shaders, made
  from `trial_shaders/`. `TrialBench` does the work, `TrialWay` hands it over in any way of `ShaderUse` but those two.
- `PlainTrial` tries `Plain` and `Narrow` with the renderer's own pools, pipelines, sets and drawing state, opens the device with all the renderer needs, and compares
  what the card made: memory both sides change over 40 batches, a draw with vertices, blending, a channel mask.
- `report_card` tries a card in every way without a game, for `switchport_try_card` and the Android app `android/card-trial`. It opens the device
  with `DriverNeeds::Trial`: an extension the driver lacks is a line of the report. For the first two ways the pipelines hold their own state, so a pass says nothing of the
  renderer's, which also need the extensions listed, and means only that the card was not lost.
- The app keeps its report in `files/report.txt` (`adb shell run-as io.github.someoneisworking.cardtrial cat files/report.txt`), since some phones
  silence logcat. A report without its end is shown as a failure at the next start.
- Seen on 2026-12-26 on a HONOR VKJ-NX9 (Adreno 722, Vulkan 1.3.284): pipelines and the plain way pass. The driver lacks shader objects, descriptor buffers,
  extended_dynamic_state3 and both ways to share the program's memory, so the plain way is the only one the renderer can use there. Not tried on it: textures,
  depth, indexed and indirect draws, texel buffers.

## Contracts

- A shader that reads layers where the program bound a texture without them, or the reverse, gets a view of the kind it reads: the console takes either.
- A view with a count of 0 has all levels or layers from its first on (`TextureViewRecord::levels_of`, `layers_of`).
  One of other dimensions, such as a flat texture for a volume, reads as nothing bound. Vulkan allows neither as it is.
- The renderer, its images and its stream belong to the render thread. Creating pools, textures, samplers and programs
  is safe from any guest thread.
- Commands run in submission order on one queue, so `nvnQueueWaitSync` has nothing to do.
- A texture without a sampler, or a slot without a texture, still gets a valid sampler in its descriptor: Vulkan lets only the texture be null.
- Images stay in the general layout. A full barrier goes before every dispatch and transfer; the program's own barriers
  are put off to the next draw.
- The console's 24-bit depths are 32-bit floats here, since AMD's cards have no others, and a float is finer far away. A mesh drawn for its depth and then in
  colour "where the depth is equal", by shaders that round differently, meets itself on the console only. `CoarseDepth` remembers which meshes laid down all of their
  depth, and such a second draw takes what is up to 256 steps of a float behind for equal (`DrawState::set_tolerance`). A mesh whose first draw leaves pixels
  out (a discard, a stencil test) keeps the exact test, which is what cuts its holes.
- A lower-left window origin is drawn as is and turned over when shown.

## Not there yet

Each logs one line when a program uses it: alpha test, `DrawTexture`, clears of some channels only, clears of part of a
texture, arrays of textures in shaders, transform feedback, conditional rendering, `WaitEvent`, viewport swizzles, occlusion counts, tessellation of anything but triangles, uploads to a depth and
stencil texture, carrying texels between shapes of one storage that differ in rows of bytes, virtual textures larger than what is mapped.

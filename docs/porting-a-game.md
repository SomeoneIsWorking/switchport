# Porting a Switch game

The way from a player's own game file to a released PC port, in the order that worked for the two games ported so far.
The worked example is [Sparks of Hope: Revamped](https://github.com/SomeoneIsWorking/sparks-of-hope-revamped), which plays two games:
where this guide says "see", look there for the code.

Both games use the same engine (Snowdrop) and draw with NVN. A game of another engine will ask for things neither did, so expect more work in
step 3 than the second game needed.

## How such a port works

| Part | Who does it |
|---|---|
| The game's own code | runs unchanged, translated while it runs ([translation.md](translation.md)) |
| `rtld`, `sdk` and the other modules in the package | run as part of the game; the line is drawn at supervisor calls and service messages |
| Operating system and services | `kernel`, `services` here |
| Graphics | `nvnBootstrapLoader` is replaced; each NVN call becomes Vulkan ([nvn.md](nvn.md)) |
| Shaders | the game's compiled ones, translated to SPIR-V |
| Game files | read in place out of the player's XCI and NSP; nothing is unpacked |
| Settings, repairs, higher frame rate and resolution | the port's own repository, tied to one version of the game |

Two rules decide where work goes:

- What any game could need goes here. No game is named here.
- What is known about one game's program goes into that game's decomp repository, and what the port does with it into the port.

## 1. Is this game a good candidate?

Found out by looking, with nothing run. Unpack the program into the port's gitignored `env-assets/`:

    dotnet run --project managed/packagetool -- list   <prod.keys> <game> <update>
    dotnet run --project managed/packagetool -- exefs  <prod.keys> <out folder> <game> <update>
    uv run --frozen python tools/survey_modules.py <out folder>/exefs      # in the port's repository

| Look for | Meaning |
|---|---|
| `nvnBootstrapLoader` among the imports | the graphics part applies. A game that draws with OpenGL or Vulkan has no graphics here yet: a large piece of work |
| 64-bit code | needed: only ARM64 is translated |
| The names of NVN functions in the program | compare them with what `nvn/` has and with "Not there yet" in [nvn.md](nvn.md) |
| The services it imports | compare them with `services/` |
| Several programs, or code loaded while it runs (`nn::ro`) | not tried by any port yet |
| Online play as the point of the game | not a goal here |

Compare the import list with a game that already runs. Kingdom Battle shared 461 of its 599 imports with Sparks of Hope and named only
two NVN functions the first game did not, which foretold a quick port.

Then look for other people's work: ports, decomps, emulator notes, frame rate and resolution mods. Their findings go in the decomp's
`docs/prior-art.md` with their licences. Known emulator faults of the game are worth a list: each says where to look closely later.

**Choose one version**, normally base plus last update, and write down its build identifier. Everything found later holds for that version only.

## 2. Set up the port

1. Create the repositories: `<title>-revamped` and `<title>-decomp`. Write the request, goals and state first (`project-state` skill).
2. Pin `switchport` as a submodule and add it in CMake. For work on both at once, configure with `-DSWITCHPORT_DIR=<checkout>`.
3. Take the title-neutral parts of the example: configuration, game files, setup window, controller, control channel, updates, packaging and
   `tools/`. A part that a second port takes unchanged belongs in a shared repository: move it there instead of copying it.
4. Fill in a `Title` (see `src/title.h`): program identifier, names, known build, and what makes its part.
5. Start it. The core of the program is short:

```cpp
switchport::Game game(options, controllers, window);   // packages open, program loaded
const auto part = title.make_part(...);                // every hook and code change, before the start
const switchport::kernel::RunningProgram running = game.run();
while (!game.process().wait(kInputPeriod)) { /* window, input, options */ }
```

What the example learned about this order: hooks are made after `Game` and before `run()`, and outlive the running program.

**Build the tools before the first bug.** Every later step stands on them:

- a hidden, silent run with a time limit and one log (`tools/run_hidden.py`);
- a loopback control channel with `/frame`, `/controller`, `/threads`, `/graphics`, `/draws`, `/texture`, `/memory`, `/timeline`, `/quit`;
- a save folder of its own for tests, never the player's;
- a `/state` that names the stage the game is in, and commands that load a save or enter a place directly. The example put this off
  (its plan 0019) and paid with minutes of timed button presses in every run. Look for them in the program's type information: Snowdrop's
  names every stage of the game's life, and one place runs the current one (see `src/sparks_of_hope/life_cycle.*`);
- `GameOptions::arguments`, the program's command line. Many programs still ask for their makers' switches there.

## 3. From first start to play

Work through these in order. Each has one question, and a run that answers it.

| Stage | Question | Usual trouble |
|---|---|---|
| Starts | Does the program reach its first picture? | a service command, `GetInfo` value or NVN function that is missing |
| First picture | Is the first film or logo right? | shader format, texture format, the shader binary's version |
| Title screen | Is a 3D scene right? | shader translation, stale textures, light |
| Menus | Do input, text and sound work? | controller style, fonts, sound that comes late |
| New game | Does play begin, and is it saved? | the save service, memory limit |
| Restart | Does the saved game load? | the same |
| First hour | One of each kind of scene: talk, fight, large place, film | speed, memory, rare scenes |

### When it stops or something is missing

- Read the log. A missing service, supervisor value, NVN function or picture state says so in one line. `--debug ipc,nvn,texture,memory,guest`
  opens more, and `guest` has the game's own log lines.
- A fault prints registers, call chain and all threads. A null pointer is mostly the late result of an answer that was wrong earlier:
  look at the last unusual answer before it.
- Nothing moves: `/threads` shows what each thread waits for.
- `SPARKS_WATCH=main+0x1234` (`GameOptions::watches`) logs the arguments each time the program reaches a place.
- Read the game's code around the place in Ghidra (`ghidra-re` skill). Its strings and asserts name more than one expects.
- Implement what the console does, not what makes this game go on. An answer invented to get past a screen returns as a stranger fault later.

### When a picture is wrong

1. Catch it with `/frame`, then list that picture's draws with `/draws`.
2. Find the first draw that is wrong. Look at its inputs with `/texture?...&before=<shader>`: games reuse memory within a picture, so
   the end of the picture shows something else.
3. If the inputs are right, read the shader (`GameOptions::shader_folder` keeps SPIR-V). If they are wrong, go back to the draw that made them.
4. Fix the rule, here or in the shader translator's fork, never the one shader.

Causes met so far, as a list to check a new fault against:

| Seen | Cause | Issue |
|---|---|---|
| No draws at all | shader binaries newer than the version the device reports | 0002 |
| Whole parts of pictures missing | a branch the translator made unreachable | 0006 |
| Scenes nearly without light | an atomic addition dropped by the translator; one memory used as two textures | 0013 |
| Shade pure black | an output that one shader never writes and the next reads; the console gives it (0, 0, 0, 1) | 0014 |
| Textures white | ASTC, which most PC cards cannot read | 0003 |
| The graphics card is lost | memory freed while the card uses it | 0009 |
| Out of memory too early | pages counted that the game cannot use | 0012 |
| A random standstill | a lost signal between threads | 0010 |
| Distorted sound | too little sound kept ready for the device's step | 0018 |

Run the Vulkan validation layer early and with `ShaderUse::Pipelines` or `Plain`: only then it sees what shaders read. Vulkan faults that one
driver forgives are black screens on another.

## 4. Make it better than the console

Correct first: compare with a console, or with an emulator known to be right there, before changing anything on purpose.

**Frame rate.** Look for the engine's own limit; many have one. Changing one number gave Sparks of Hope and Kingdom Battle 60 pictures a second.
Then check that game time follows real time: walk a fixed time and compare where it ends, time an animation, and play a film. Without such a limit
the game's logic may be tied to its pictures, and showing more takes interpolation (`replay-interpolation` skill).

**Resolution.** Find where the engine chooses the size of its pictures and change that before it starts. Its memory limit for pictures has to grow
too: without that the example ended at 1440p and 4K, and only in large battles. Look for a second scale; Kingdom Battle drew scenes at five sixths.

**Speed.** Measure first (`tools/read_timeline.py`, `perf-units` skill) and on the weakest machine the port is for. Most of what was slow
was in the runtime, not the game: locks, empty submissions, texture checks. Native replacements of game functions come last.

**No stutter.** `history_folder` lets each start prepare what earlier ones needed. For the very first start, ship lists made from test runs
(`shipped_history_folder`, `switchport_merge_history`). They hold addresses, hashes and state, and nothing of the game.

**Settings in the game's own menu**, with the PC's button pictures, are what makes it feel like a PC game. They need the most knowledge of the
game's program, so they come after everything above.

### Changing the program

| Tool | For |
|---|---|
| `Process::replace(address, name, function)` | a whole function done natively |
| `Process::write_code(address, code)` | a few instructions or a constant |
| `Process::add_page()` | room for new code near the program |
| `Process::expose(name, function)` | a native function the program can call |

- Addresses come from the decomp's symbol map through `symbol-constants`, never typed into the port.
- Check the build identifier before touching anything, and refuse other versions with words a player understands.
- Faults of the game itself turn up when it runs faster than on the console: threads that start before what they wait for, lists read past their end.
  Repair them in the port, each in a module and a note of its own.

## 5. Make it a product

The skills `first-run-setup`, `game-port-structure`, `port-release` and `release` have the rules. For a Switch game in particular:

- The player gives three files: the game, its update and `prod.keys`. Say in plain words what is wrong with a file: another game, another version, an
  add-on, keys that are too old. Accept names that end in a checksum, such as `.nsp_c04fcbeb`.
- No game file, key, extracted program or shader code enters git, a package or a log.
- Start in the computer's language where the game has it, and let the player choose another. A console's game has no such menu itself.
- Keep saves, history and lists apart for each game.
- When the graphics card is lost, end with a message and a log that a player can send. A black window teaches nobody anything.
- Windows: a UTF-8 manifest, 8 MB of stack for every thread, mimalloc, and the pictures' memory imported instead of placed (the repository's `AGENTS.md`).

Before the first release:

- [ ] each game starts, loads a save, reaches a scene of play and closes cleanly, from the packages themselves, on Linux and under Wine
- [ ] a new player's first start works with only the three files
- [ ] all three `ShaderUse` ways draw the same picture, without complaints of the validation layer that are not understood
- [ ] an Intel, an NVIDIA and an AMD card, or a release note that says which were not tried
- [ ] a real Windows PC, or a release note that says so
- [ ] a lost card, a missing file and a wrong version each show their message
- [ ] an update from the version before works

The first release of the example was tried on AMD alone, and players with NVIDIA cards on Windows met a black screen. Borrow another card before
the first release if there is any way to.

## 6. A second game

Put it in the same port when it shares the engine: a `Title` and a folder of its own for its addresses, the engine's common part beside it. Expect
the engine's ideas to be the same and every address to differ. Kingdom Battle showed its first picture on the day it was begun.

## Keep this guide true

When a new game meets something this guide did not foresee, add it here in the same change: a row in a table, not a story. The
story belongs in the issue.

# Changelog

## Unreleased

- **Faster on the PS5, not measured there yet** (`patches/rexglue-zzz-speed.patch`, `ps5/clock_ps5.c`): the heap checks are
  out of the build, threads that wait sleep instead of polling, the clock is read without a system call, and the GPU
  thread makes fewer allocations and submissions.
- The game's film grain is at 35%. `film_grain` in `kl2.toml` sets it, from 0 to 1 (the original's).
- PS5: two "reLynch perf" lines in the log every 10 s say where a frame's time goes.
- **Split-screen co-op starts:** player 2 counts as signed in as soon as their controller is there
  (`patches/rexglue-zz-dialogs-players.patch`). The game said "You need two signed in players".
- The game's message boxes can be read (every letter was a "?") and answered with a controller: Cross accepts, left and
  right choose. One that stayed open also held up the next level's loading.
- The Achievements menu crashed: the recompiler took 1 of a jump table's 13 entries (`patches/rexglue-recompiler.patch`).
- The recompiler gets through the whole of `default.xex` (title ID 534307F8, no title update), and the generated code
  compiles. Built for Linux, the game boots to its main menu with the right picture, and the
  first level loads and plays its opening scenes. It builds for the PS5 too, but hasn't run on one yet.
- `patches/rexglue-ps5.patch`: when one of the game's threads was cleaned up by another, the other lost its own fiber and the
  game crashed (a minute into the first level's gameplay).
- **The disc image is enough:** copy the `.iso` to `/data/relynch/` and the game plays from it, without extracting it
  (`patches/rexglue-zz-disc-image.patch`). Extracted files in `/data/relynch/game/` still work and go first.
- PS5: the game stayed at "Buffering 39%". Two of its threads could not be created, for lack of memory for their 16 MB
  stacks; they are smaller now, and threads that end give theirs back (`patches/rexglue-zz-thread-stacks.patch`).
- PS5: started without the game, the app says what to copy and where instead of crashing.
- PS5: a start-up picture of your own (`art/pic1.dds`) goes away once the game draws, and `art/name.txt` sets the name under
  the tile.
- `game/src/kl2_gpu.cpp`: Direct3D waits for a late GPU. It called the GPU hung after 5 seconds and never drew again.
- `game/src/kl2_scripts.cpp`: the game's script coroutines run on host fibers; loading a level crashed without it.
- From reEye: the fix for suspended threads that never started (the game stayed at "Buffering"), the guest clock, the
  log lines for unhandled faults, the GPU counters and the toolchain setup fixes.
- `game/kl2_config.toml`: the one analysis error and a function that was cut in two; setjmp and longjmp in the manifest.
- `game/kl2_functions.toml`: leaf functions only reached through pointers, which the recompiler's analysis misses.
- `patches/rexglue-recompiler.patch`: the `ldbrx` instruction, and `vspltw128` with a word index above 3.
- `patches/rexglue-graphics.patch`: textures with a level-of-detail bias were drawn 64 times too dark, because the shader
  translator took the texture's exponent bias from the wrong word of its fetch constant. It made the whole game black.

## 0.0.1 (2026-12-13)

- Started from reEye's PS5 runtime: its ReXGlue SDK and FFmpeg patches, the PS5 host (`ps5/`), the build, link and
  package script, and the crash tools, renamed to reLynch (`/data/relynch`, title ID PPSA99072).
- `game/`: a new ReXGlue project for Kane & Lynch 2: Dog Days (Xbox 360): manifest, empty recompiler configuration,
  app class. `setup.sh` copies it with your `default.xex` (or `XEX=`, a title-update-patched one) and keeps the
  recompiler's output in `work/codegen.log`.
- Four controllers for split-screen co-op: every PS5 user signed in gets the next 360 controller, also mid-game.
- `tools/xex-info.py`: title ID, version, encryption, compression, load address, imports of a XEX, read from its
  headers; setup.sh runs it first and warns about other executables on the disc.
- An original placeholder icon.

# Changelog

## Unreleased

- The recompiler gets through the whole of `default.xex` (title ID 534307F8, no title update), and the generated code
  compiles. Built for Linux, the game boots to its "Buffering" loading screen, and some runs get past it to a black screen
  and a green intro video (docs/PORTING.md). Not built for the PS5 yet.
- `game/kl2_config.toml`: the one analysis error and a function that was cut in two; setjmp and longjmp in the manifest.
- `game/kl2_functions.toml`: leaf functions only reached through pointers, which the recompiler's analysis misses.
- `patches/rexglue-recompiler.patch`: the `ldbrx` instruction, and `vspltw128` with a word index above 3.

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

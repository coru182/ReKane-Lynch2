# Porting notes

reLynch reuses reEye's PS5 port of the ReXGlue runtime, unchanged: `patches/rexglue-ps5.patch` and
`patches/ffmpeg-ps5.patch` are reEye's, with only names and the data folder changed (`/data/relynch`). The
runtime is game-independent, so every fix reEye found also applies here:

- guest memory as one PS5 direct-memory object, with the 0xE0000000 range's 4 KB host offset;
- fibers without ucontext (the PS5's `getcontext` overran every XThread's Fiber on the heap);
- the FreeBSD signal context, threads and CPU sets, `IPPROTO_UDP`, no `-mcmodel=large`;
- Vulkan through RADV linked in, presented on VideoOut through `VK_KHR_display`;
- sound through `sceAudioOut`, logging and crash files in `/data/relynch`, the heap checker.

When reEye's patches change, copy them over (and rename `reEye`/`reeye` the same way). reEye's open issue (the
GoldenEye render worker reading zeros in its command list) is in GoldenEye's own hooks, not in the runtime.

## What is new for Kane & Lynch 2

- **The game project** (`game/`): there is no PC recompile of this game to start from, unlike GoldenEye-Recomp.
  The recompiler's configuration comes from its analysis errors ([FIRST-CODEGEN.md](FIRST-CODEGEN.md)) and from a
  search for pointers to functions it missed (`game/kl2_functions.toml`). Game hooks and fixes go in `game/src/` once it runs.
- **Four controllers** (`ps5/input_ps5.cpp`): the 360's controllers 1-4 are the DualSenses of the users signed in
  on the PS5. Controller 1 is the user who started the app; the others take the next free controller in sign-in
  order, also while the game runs (the list is read again every second); signing out frees the controller. Tested
  on Linux with stand-in libScePad and user-service calls (sign-in, sign-in without a pad, pad arriving later,
  sign-out, the freed controller reused).
- **Title ID PPSA99072** (reKing 99063, reSplit2 99064, reSplitFP 99065, reEye 99070, reColossus 99071).

## Things to watch, from the other ports

- Split-screen doubles the draws: L4D2 needed `execute_unclipped_draw_vs_on_cpu = true`,
  `occlusion_query_enable = true`, and readback fixes (`l4d2-ps5-rendering-findings`).
- Glacier 1 streams from large archives: file reads through the guest filesystem from `/data/relynch/game`. A slow
  `/data` write path stalled reColossus (unbuffered logs); keep logging off hot paths.
- Thread stacks come from the title's flexible memory: 16 MB per thread, checked (reSplitFP).
- Check imports at build time (reColossus `tools/check_imports.py`), not on the console.

## Testing on Linux, without the console

After `./setup.sh`, the same generated code builds for Linux with the SDK's own window, sound and input:

```sh
cmake -S work/game -B work/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-20 \
    -DCMAKE_CXX_COMPILER=clang++-20 -DREXSDK_DIR=$PWD/deps/rexglue -DREXGLUE_USE_VULKAN=ON
cmake --build work/linux
LD_LIBRARY_PATH=deps/rexglue/out/linux-amd64 work/linux/kl2 --game_data_root=/path/to/disc-files
```

State, with software Vulkan (lavapipe) only:

- The game boots, opens `scenes/KaneAndLynch.zip` and gets to its main menu with the right picture; pressing Start
  creates the save, and the menus answer.
  Starts used to stay on the "Buffering" screen (40%) sometimes: a new thread the game had suspended could stay
  suspended for good (`patches/rexglue-thread-start.patch`).
- Story, Start Game, Medium loads the first level and plays its opening scenes. That crashed at 11% until
  `game/src/kl2_scripts.cpp`: the level's scripts are coroutines made of setjmp, longjmp and a copied guest stack, which
  the recompiled functions' host frames can't follow. Each script has a host fiber now.
- The picture was all black until `patches/rexglue-graphics.patch`: the SPIR-V shader translator took the exponent bias of
  a texture from word 4 of its fetch constant (the LOD bias) instead of word 3. This game sets a LOD bias of -11/32 on
  almost every texture, which read as 2^-6.
- In one run the GPU thread blocked for good in a lavapipe wait while presenting
  (`MESA_VK_WSI_PRESENT_MODE=immediate` was used after that).

## Order of work

1. Codegen without analysis errors (`work/codegen.log`): done.
2. Compile with the PS5 compiler; empty `build-ps5/compile-errors.txt`: done.
3. Link; no raw syscalls, no ucontext, no large-model sections (build-ps5.sh checks all three): done.
4. Boot to the game's first frame with logging to `/data/relynch/log.txt`.
5. Picture, input, sound; then split-screen with two controllers.

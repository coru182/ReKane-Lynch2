# reLynch

**Kane & Lynch 2: Dog Days, the Xbox 360 version, statically recompiled into a native app for homebrew-enabled
PS5 consoles, with the console version's split-screen co-op.**

> [!WARNING]
> **Work in progress: nothing to play yet.** The game's code is recompiled, and a Linux test build loads
> the first level and plays its opening scenes. It builds for the PS5, but hasn't run on one yet (see [docs/PORTING.md](docs/PORTING.md)).

> [!IMPORTANT]
> **Bring your own files.** The app contains none of the game's files: no XEX, textures, audio or generated code.
> Please don't ask for or share game files here.

## What it is

The Xbox 360 game's code is translated into C++ ahead of time and compiled for the PS5, as
[reEye](https://github.com/coru182/reEye) does for GoldenEye 007 XBLA and [reKing](https://github.com/coru182/reKing)
for The Return of the King. It's not an emulator. It uses the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)
(the same fork and PS5 patches as reEye) and reKing's PS5 pieces: RADV (Mesa's Vulkan driver) built for the PS5 by
reUndr-ps5's toolchain, presented on VideoOut.

The Xbox 360 version is used because the PC version has no split-screen co-op. reLynch maps up to four DualSenses to
the 360's four controllers, one for each PS5 user (or guest) signed in on the console.

## Requirements (once it runs)

- A PS5 that runs homebrew, with [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) and an FTP server.
- Your own Kane & Lynch 2: Dog Days Xbox 360 disc, dumped to an ISO. The console plays from the ISO copied to
  `/data/relynch/`; only building the app needs it extracted (`default.xex` and the rest).
- A second controller, and a second PS5 user or guest signed in, for co-op.

## Getting the game files

1. Dump your disc to an ISO (consolemods.org has guides for Xbox 360 disc dumping).
2. Extract it: `extract-xiso -x "Kane & Lynch 2.iso"`. You get a folder with `default.xex` and the game's data.
3. Optional: a title update is applied to `default.xex` beforehand (the recompiler can't apply one). Run
   `./setup.sh` with `XEX=/path/to/patched/default.xex` to use it. `tools/xex-info.py` shows a XEX's version.

## For developers

### Building

You need a Linux machine (Ubuntu 24.04; WSL 2 works) with:

```sh
sudo apt install git cmake ninja-build clang-18 lld-18 llvm-18 llvm-18-dev zlib1g-dev python3 python3-pip patch zip \
    pkg-config libgtk-3-dev libx11-xcb-dev clang-20
```

and Docker, for reUndr-ps5's PS5 toolchain. Then:

```sh
git clone https://github.com/coru182/ReKane-Lynch2.git reLynch
cd reLynch
python3 tools/xex-info.py /path/to/disc-files/default.xex   # check the dump first (seconds)
./setup.sh /path/to/disc-files      # dependencies, the ReXGlue CLI, then the game's code recompiled
./build-ps5.sh                      # the app: build-ps5/PPSA99072-<version>.zip
```

With reEye or reKing already built on the machine, reuse its toolchain (saves about an hour):

```sh
REUNDR=~/reKing/deps/reUndr-ps5 ./setup.sh /path/to/disc-files
REUNDR=~/reKing/deps/reUndr-ps5 ./build-ps5.sh
```

`./setup.sh` should generate the game's code without analysis errors from the original disc's `default.xex`. With
another version of it, [docs/FIRST-CODEGEN.md](docs/FIRST-CODEGEN.md) says how to read `work/codegen.log` and answer
each error in `game/kl2_config.toml`.

While the port is under way, `./build-ps5.sh compile` stops after compiling and writes
`build-ps5/compile-errors.txt`.

### When it crashes on the console

Everything goes to `/data/relynch`: `log.txt`, `crash.txt` (call stack on an abort) and `heapcheck.txt` (with
`HEAPCHECK=1`, the default). Copy them to the build machine and run `tools/symbolize-crash.sh crash.txt` against the
same build (it refuses a crash from another build).

### How it fits together

- `game/`: the ReXGlue project for Kane & Lynch 2: the recompiler's manifest and configuration
  (`kl2_manifest.toml`, `kl2_config.toml`) and the app (`src/`). setup.sh copies it to `work/game` with your XEX.
- `patches/`: reEye's changes to the ReXGlue SDK fork (SDK 0.8.0) and its FFmpeg, used as they are.
- `ps5/`: the PS5 host, from reEye and reKing: entry point, window on VideoOut, sound, heap checks, POSIX
  replacements, and the four-controller input (`input_ps5.cpp`).
- `tools/`: `xex-info.py` (what a XEX says about itself), `symbolize-crash.sh`.

## Licence

GPL-3.0 (`LICENSE`), like reEye and reKing; the parts it builds on keep their own licences (`package/licenses/`).
Kane & Lynch is a trademark of its owners; this is an unofficial fan project, not affiliated with them.

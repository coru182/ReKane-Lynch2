#!/usr/bin/env bash
# reLynch setup: the pinned dependencies, then Kane & Lynch 2's code recompiled from your own default.xex.
#
#   ./setup.sh /path/to/disc-files        the files extracted from your Xbox 360 disc image (default.xex and the rest)
#   ./setup.sh --toolchain                only the dependencies and the PS5 toolchain (no game files needed)
#
# deps/        the ReXGlue SDK fork reEye builds on (SDK 0.8.0, with submodules), and reUndr-ps5 with its PS5
#              toolchain (PayloadSDK, RADV built for the PS5, the packaging tool), as reKing pins it
# work/rexglue the ReXGlue CLI built for this Linux machine (it runs the recompiler)
# work/game/   this repository's game/ project (the recompiler's configuration and the app), your default.xex in
#              assets/, and generated/: the C++ the recompiler makes from it
# work/codegen.log  the recompiler's output, with its "=== ANALYSIS ERRORS ===" (docs/FIRST-CODEGEN.md)
# Run it again after changing game/kl2_config.toml to recompile; what was downloaded and built is kept.
# XEX=/path/to/default.xex uses that file instead of the folder's (a default.xex with a title update applied).
# REUNDR=/path/to/reUndr-ps5 uses a reUndr-ps5 checkout whose toolchain is already built (that build takes an hour
# or more and needs Docker); a reKing checkout's deps/reUndr-ps5 is one.
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
DEPS=$ROOT/deps
SRC=${1:-}
if [ "$SRC" != --toolchain ]; then
    if [ -z "$SRC" ] || [ ! -f "$SRC/default.xex" ]; then
        echo "usage: ./setup.sh /path/to/disc-files   (the folder with default.xex, extracted from your Kane & Lynch 2 disc)"
        echo "       ./setup.sh --toolchain           (the dependencies and the PS5 toolchain only)"
        exit 2
    fi
    SRC=$(cd "$SRC" && pwd)
    XEX=${XEX:-$SRC/default.xex}
    [ "$(head -c 4 "$XEX")" = XEX2 ] || { echo "setup: $XEX is not an Xbox 360 XEX2 file"; exit 2; }
    python3 "$ROOT/tools/xex-info.py" "$XEX" || { echo "setup: $XEX can't be used (see above)"; exit 2; }
    # other executables on the disc (DLLs) need their own [[modules]] entry: `rexglue init module`
    others=$(find "$SRC" -type f -size +4k ! -samefile "$XEX" ! -path "$SRC/default.xex" -exec sh -c 'head -c 4 "$1" | grep -q XEX2 && echo "$1"' _ {} \; 2>/dev/null || true)
    [ -z "$others" ] || { echo "setup: WARNING: more executables on the disc, not recompiled yet:"; echo "$others" | sed 's/^/         /'; }
fi
JOBS=${JOBS:-$(nproc)}
export PATH=/usr/lib/llvm-18/bin:$PATH
# the PS5 SDK's prospero-* wrappers take the newest LLVM they find; with clang 20 installed (below), keep them on 18
export LLVM_CONFIG=/usr/bin/llvm-config-18
for tool in git cmake ninja pkg-config clang-18 clang++-18 ld.lld llvm-objcopy-18 llvm-objdump-18 python3 patch zip; do
    command -v "$tool" >/dev/null || { echo "setup: $tool is missing (README.md, Building)"; exit 1; }
done
for tool in git cmake ninja pkg-config clang-18 clang++-18 ld.lld llvm-objcopy-18 llvm-objdump-18 python3 patch zip; do
    command -v "$tool" >/dev/null || { echo "setup: $tool is missing (README.md, Building)"; exit 1; }
done

# a repository at a pinned commit: name, url, commit
pin() {
    local dir=$DEPS/$1
    [ -d "$dir/.git" ] || git clone --filter=blob:none --no-checkout "$2" "$dir"
    git -C "$dir" checkout --quiet --detach "$3" 2>/dev/null ||
        { git -C "$dir" fetch --quiet origin && git -C "$dir" checkout --quiet --detach "$3"; }
}
mkdir -p "$DEPS"
# git refuses a repository another user owns: say so before it fails halfway (deps/ after a run with sudo)
if [ "$(id -u)" != 0 ] && [ -n "$(find "$DEPS" -maxdepth 2 ! -user "$(id -u)" -print -quit)" ]; then
    echo "setup: some of $DEPS belongs to another user (an earlier run with sudo?). Take it back, then run this again:"
    echo "       sudo chown -R $(id -u):$(id -g) '$DEPS'"
    exit 1
fi
pin rexglue https://github.com/SunJaycy/GoldenEye-Recomp-rexglue.git 2824a80ecaa541084e1e1fa3e16c77b0d2f6d9e4 # 0.8.0
# the SDK's submodules, all but the profiler (Tracy) and the tests (Catch2); its CMake always builds SDL3, which the
# PS5 build keeps until ps5/ replaces its input and sound (docs/PORTING.md)
SUBS=(libmspack glslang FFmpeg tomlplusplus simde xxHash spdlog fmt snappy utfcpp volk vulkan-headers
      vulkan-memory-allocator imgui spirv-tools spirv-headers cli11 o1heap inja sdl3)
git -C "$DEPS/rexglue" submodule update --init --depth 1 --jobs "$JOBS" -- "${SUBS[@]/#/thirdparty/}"
# this port's changes to the SDK, on a clean checkout each time (patches/rexglue-*.patch, docs/PORTING.md)
git -C "$DEPS/rexglue" checkout --quiet -- .
git -C "$DEPS/rexglue" clean --quiet -fd -- include src cmake thirdparty/crypto thirdparty/renderdoc
for p in "$ROOT"/patches/rexglue-*.patch; do [ -s "$p" ] && git -C "$DEPS/rexglue" apply "$p"; done
# and to its FFmpeg submodule (its own repository): patches/ffmpeg-*.patch
git -C "$DEPS/rexglue/thirdparty/FFmpeg" checkout --quiet -- .
git -C "$DEPS/rexglue/thirdparty/FFmpeg" clean --quiet -fd
for p in "$ROOT"/patches/ffmpeg-*.patch; do [ -s "$p" ] && git -C "$DEPS/rexglue/thirdparty/FFmpeg" apply "$p"; done

# reUndr-ps5's pinned PS5 toolchain, built by its own scripts (the same pin and steps as reKing's setup.sh)
REUNDR=${REUNDR:-$DEPS/reUndr-ps5}
[ "$REUNDR" != "$DEPS/reUndr-ps5" ] ||
    pin reUndr-ps5 https://github.com/bystritskiy/reUndr-ps5.git 91de6198be34c956069e9b5d9ce00aed532a73ab
VK=$REUNDR/build/deps/PS5_Vulkan
if [ ! -f "$VK/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" ] || [ ! -f "$VK/runtime/libc.prx" ] ||
   [ ! -f "$REUNDR/build/deps/compiler-rt/libclang_rt.builtins-x86_64.a" ]; then
    command -v docker >/dev/null || { echo "setup: building reUndr-ps5's toolchain needs Docker"; exit 1; }
    # PS5_Vulkan downloads zlib 1.3.2 from zlib.net, which refuses some machines (GitHub's runners get a page instead
    # of the archive: "computed checksum did NOT match"). zlib's own GitHub release is the same file, byte for byte:
    # check PS5_Vulkan out at reUndr-ps5's pin as rebuild-deps.py would, and put the archive where it looks first.
    read -r vk_url vk_rev < <(python3 -c 'import json,sys; print(*json.load(open(sys.argv[1]))["sources"]["PS5_Vulkan"])' \
        "$REUNDR/ps5/dependencies.json")
    if [ ! -d "$VK" ]; then
        git clone --quiet --filter=blob:none --no-checkout "$vk_url" "$VK"
        git -C "$VK" checkout --quiet --detach "$vk_rev"
    fi
    zv=$(sed -n 's/^zlib_version="\(.*\)"$/\1/p' "$VK/tools/setup-native-dependencies.sh")
    zh=$(sed -n 's/^zlib_hash="\(.*\)"$/\1/p' "$VK/tools/setup-native-dependencies.sh")
    za=$VK/.deps/native/zlib/zlib-$zv.tar.gz
    if [ -n "$zv" ] && [ -n "$zh" ] && ! echo "$zh  $za" | sha256sum --check --status 2>/dev/null; then
        mkdir -p "$(dirname "$za")"
        curl -fsSL --retry 3 -o "$za.download" "https://github.com/madler/zlib/releases/download/v$zv/zlib-$zv.tar.gz" &&
            echo "$zh  $za.download" | sha256sum --check --status && mv "$za.download" "$za" ||
            { rm -f "$za.download"; echo "setup: zlib $zv from GitHub didn't download or match; PS5_Vulkan tries zlib.net"; }
    fi
    # Its container builds as root in this folder, which belongs to you: git in there refuses the checkouts (PS5_Vulkan
    # hides git's message and says the SDK "does not have" its pinned commit), so tell that git they are fine.
    mkdir -p "$REUNDR/build"
    sed "s#'-e','BUILD_JOBS='#'-e','GIT_CONFIG_COUNT=1','-e','GIT_CONFIG_KEY_0=safe.directory','-e','GIT_CONFIG_VALUE_0=*',&#" \
        "$REUNDR/tools/rebuild-deps.py" > "$REUNDR/build/rebuild-deps-linux.py"
    grep -q safe.directory "$REUNDR/build/rebuild-deps-linux.py" ||
        { echo "setup: reUndr-ps5's tools/rebuild-deps.py changed; setup.sh can't adapt it"; exit 1; }
    built=0
    (cd "$REUNDR" && python3 build/rebuild-deps-linux.py --llvm-bin /usr/lib/llvm-18/bin --jobs "$JOBS") || built=$?
    # what the container wrote is root's: hand it to the folder's owner, after a failed build too
    if docker image inspect reundr-ps5-builder:local > /dev/null 2>&1; then
        docker run --rm -v "$(cd "$REUNDR" && pwd -P):/reundr" reundr-ps5-builder:local \
            chown -R --reference=/reundr /reundr/build ||
            echo "setup: some files in $REUNDR/build still belong to root"
    fi
    [ "$built" = 0 ] || { echo "setup: reUndr-ps5's toolchain build failed (above)"; exit "$built"; }
fi
if [ ! -x "$REUNDR/build/ps5-native-tool" ]; then
    mkdir -p "$REUNDR/build"
    sed "s#/opt/homebrew/opt/llvm@18/bin/clang++#$(command -v clang++-18)#" "$REUNDR/tools/build-native-tool.py" \
        > "$REUNDR/build/build-native-tool-linux.py"
    (cd "$REUNDR" && python3 build/build-native-tool-linux.py)
fi
if [ "$SRC" = --toolchain ]; then
    echo "setup: the toolchain is ready"
    exit 0
fi

# the ReXGlue CLI for this machine: it runs the recompiler (only the CLI target is built; its CMake still looks for
# GTK 3 and X11 on Linux: pkg-config libgtk-3-dev libx11-xcb-dev)
pkg-config --exists gtk+-3.0 x11-xcb || { echo "setup: sudo apt install pkg-config libgtk-3-dev libx11-xcb-dev"; exit 1; }
T=$ROOT/work/rexglue
# with clang 20: the SDK uses C++23 (std::expected, std::jthread, clock_time_conversion). clang 18 with Ubuntu 24.04's
# libstdc++ 13 hides std::expected, and libc++ 18 lacks the other two; clang 20 with libstdc++ 13 has all three.
command -v clang++-20 >/dev/null || { echo "setup: sudo apt install clang-20"; exit 1; }
# The CLI needs its shared libraries (librexruntime.so...), kept beside it in work/rexglue. It is rebuilt (only what
# changed) when a library is missing (0.0.1's PS5 build wrote into the same out/linux-amd64 folder) or when the SDK
# patches change: the code templates the recompiler writes from are compiled into it.
cli_ok() { [ -x "$T/rexglue" ] && ! LD_LIBRARY_PATH="$T" ldd "$T/rexglue" 2>/dev/null | grep -q 'not found'; }
stamp=$(cat "$ROOT"/patches/rexglue-*.patch 2>/dev/null | sha256sum | cut -c1-16)
if ! cli_ok || [ "$(cat "$T/.patches" 2>/dev/null)" != "$stamp" ]; then
    rm -rf "$T/build" "$T/build-libcxx"  # builds from earlier setup.sh versions can't be reused
    rm -rf "$DEPS/rexglue/out/linux-amd64"  # relinked from the objects already compiled, without the PS5 build's
    [ -f "$T/build-clang20/build.ninja" ] ||
        cmake -S "$DEPS/rexglue" -B "$T/build-clang20" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-20 \
            -DCMAKE_CXX_COMPILER=clang++-20 -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_BUILD_TESTS=OFF > /dev/null
    cmake --build "$T/build-clang20" --target rexglue -j "$JOBS"
    cli=$(find "$DEPS/rexglue/out/linux-amd64" "$T/build-clang20" -type f -name rexglue -perm -u+x 2>/dev/null | head -1)
    [ -n "$cli" ] || { echo "setup: the rexglue CLI was not built"; exit 1; }
    cp "$cli" "$T/rexglue"
    find "$DEPS/rexglue/out/linux-amd64" -maxdepth 1 -name '*.so*' -exec cp -P {} "$T/" \;
    cli_ok || { echo "setup: the rexglue CLI is missing libraries:"; LD_LIBRARY_PATH="$T" ldd "$T/rexglue" | grep 'not found'; exit 1; }
    echo "$stamp" > "$T/.patches"
fi

# the game's tree: this repository's game/ project and your default.xex
G=$ROOT/work/game
rm -rf "$G"
mkdir -p "$G/assets"
cp -r "$ROOT/game/." "$G/"
cp "$XEX" "$G/assets/default.xex"
# the recompiler's output is kept whole: its analysis errors are what game/kl2_config.toml has to answer
set +e
(cd "$G" && LD_LIBRARY_PATH="$T" "$T/rexglue" codegen kl2_manifest.toml) 2>&1 | tee "$ROOT/work/codegen.log"
rc=${PIPESTATUS[0]}
set -e
if grep -q "ANALYSIS ERRORS" "$ROOT/work/codegen.log"; then
    echo "setup: the recompiler reported analysis errors: work/codegen.log, from \"=== ANALYSIS ERRORS ===\" on"
    echo "       (docs/FIRST-CODEGEN.md says what to add to game/kl2_config.toml; then run ./setup.sh again)"
fi
[ "$rc" = 0 ] && [ -d "$G/generated" ] && ls "$G"/generated/*.cpp > /dev/null 2>&1 ||
    { echo "setup: the recompiler stopped (exit $rc) without generating the game's code"; exit 1; }
echo "setup: $(ls "$G"/generated/*.cpp | wc -l) generated sources; now ./build-ps5.sh"

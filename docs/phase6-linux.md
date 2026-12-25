# Phase 6: Linux and Steam Deck

Dev PC: RTX 5090, Windows 11, 3440x1440, scratch folders, the crashed bus of the opening level. **The game has not been run on
Linux or on a Steam Deck.** The Linux results come from a cloud container without a GPU.

## Linux host-only build

Commit 9574888 (Phase 5 and one fix). Ubuntu 24.04.5, clang 18.1.3, CMake 3.28.3, RelWithDebInfo, built in `/tmp`:
0 errors, 0 warnings; 17 tests, 16 passed, `xex_unpack_downpour` skipped (needs game data). Phase 5 as first pushed (36ec209)
did not build there: `command_processor_draw.cpp` lacked `#include <utility>`.

SDKs: 25 of 25 in place. Left out: NRD (needs CMake 3.30), and FSR, XeSS and Streamline (Windows only).

The patches, the runners and `game_main.cpp` are compiled in every host-only build and not linked (`DOWNPOURCompileCheck` in
`runtime/CMakeLists.txt`).

e0d9661 (Phase 6) built and tested the same: 689 steps, 0 warnings.

With `-Wall -Wextra` commit 9574888 gave 160 first-party warnings and e0d9661 gave 4. Those 4 (one more `VkStruct`, and
`[[maybe_unused]]` on three names in `imports.cpp` that only the import table uses) were changed with Phase 7.

CLAUDE.md's Linux pitfalls: per-component paths (`vfs_mods`), SDK archives (`fetch_sdks_git` and the fetch itself), skipping NRD on
an older CMake, and finding `libdxcompiler.so` (`present_shaders`) are covered by that build and its tests.

## `xex_unpack.py`

There is no XexTool on the dev PC. The image unpacked from `default.xex` was compared with the one XenonRecomp's own reader
(`XenonUtils/xex.cpp`) makes from the same file. Both have 25,690,112 bytes. They differ in 1,422 words: 294 import entries
(`0x82000400` to `0x82000898`) and 282 call stubs of four words (`0x8332F09C` to `0x83330238`), which that reader fills in itself.
Together they are the title's 576 import records (`phase0.md`).

ctest: `xex_unpack_self_test`, and `xex_unpack_downpour` against the recorded SHA-256.

## Steam Deck preset

* `Preset = auto`, `--simulate-gpu steamdeck`: "Graphics preset auto: AMD Custom GPU 0405 (simulated) -> Steam Deck". It writes
  Vulkan, borderless, automatic aspect ratio, 60 fps limit and no ray tracing. Vulkan applies from the second start.
* As on Linux (no upscaler), at 1280x800 in 16:10: "Scene buffers: 1280x800", swap chain "paced by present wait", 60.0 fps, main
  menu and level look right. `--gpu-validation`: only "Vertex attribute ... not consumed by vertex shader", a hint.
* As on Windows (FSR, `DynamicResolution = 60`): 60.0 fps in the level, and the resolution followed the load while it was loading:
  "1707x960 -> 1536x864 (GPU 17.46 ms, budget 15.00 ms for 60 fps)", then back up.

The frame rates are the RTX 5090's and say nothing about the Deck's speed.

A preset writes its settings once, when it is chosen in PC Settings or by `auto`. Typing `Preset = steam_deck` into `graphics.ini`
changes nothing by itself.

## Limits

* Never run on Linux: SDL audio, `memfd` memory, the signal crash handler, present wait and HDR10 there.
* No upscaler, frame generation or NRD on Linux with the pinned SDKs and CMake 3.28.

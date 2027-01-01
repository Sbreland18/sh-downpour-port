# Phase 8: the reference

The build that native code is compared with (CLAUDE.md, 11A.1).

| | |
| :--- | :--- |
| Commit | `2795aba` (end of Phase 7) |
| XenonRecomp / XenosRecomp | `05fcc63` / `0080c3f` |
| Title | base `default.xex`, no Title Update; unpacked SHA-256 `ED1E6ED9...0692BD` ([phase0.md](phase0.md)) |
| Compiler | clang-cl 23.1.5, `RelWithDebInfo`, recompiled code with `/fp:strict /arch:AVX` |
| Hardware | Windows 11, RTX 5090 |
| Configuration | the defaults of a new `graphics.ini`, in scratch folders |

## Repeatable runs so far

* `ctest --test-dir build/main`: boot to the main loop and the front end, picture checks of the title screen and first level on both
  backends. Inputs are the `--press` options in `runtime/downpour_runtime.cmake`.
* `native_parity`: single functions on random inputs with a fixed seed.

Subsystems with state are compared from a saved moment instead of by playing the same stretch twice. `--save-memory FILE` keeps the
memory of the reference build at a chosen time; the game stands still while it is copied. `NativeScriptTest` loads it, gives the native side the same objects, runs the original's
function and the native one from there with the same tick length and the same random numbers, and compares every object that either
side changed. Afterwards both go back to the saved moment. There are three such moments: the front end, the crashed-bus level 64 s in
(29,167 objects), and the monastery. In the level, 4,275 script functions are the same in 29,859 runs, none is different, and 618 cannot be compared yet.

This covers single functions and the tick of single actors, not yet a whole tick of a level or recorded input. There are no saves from
later levels either.

## Known differences between the reference and the console

* **Multiply-add.** The console rounds `a * b + c` once. The recompiled code rounds the product and then the sum, so a result can
  differ in its last binary digit. Native code follows the reference, which makes bit-for-bit comparison possible. Whether anything
  visible depends on it is not known.
* Open defects and limits of the reference: [open-items.md](open-items.md).

## Intended differences (kept)

Frame rate, aspect ratio, mouse and keyboard, effect switches, Photo Mode, PC menus, achievements, upscalers and ray tracing, as in the
notes of phases 3 to 5. The game's own code is patched for them in `patches/downpour/`; each becomes a named call in the native game.

The native game uses Jolt Physics instead of PhysX, so bodies do not fall to the same place to the last digit. A joint whose twist ends
softly in PhysX, as by a spring, ends hard there. Cloth is a soft body of Jolt's with the
original's corners, weight, stiffness and number of turns in a step: it hangs and swings in the same way, not to the same place.

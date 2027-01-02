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

A player can lose the body for good when a chapter changes while that player is dying. This takes events in an order that the game's own
levels do not have. A step that puts something before the player's eyes (SeqAct_TeleportToPlayerView) then reports "Failed"; the original
reads the place of a body that is not there.

Commands for several characters at once can name one who is gone by then (82CF8688), again only if events come in an order that the levels
do not have. The original reads through a null pointer; the native game leaves that character out and notes it in the log.

A film whose figure takes the player's place can end when there is nothing to give back: the player was falling over when it began, or the
person whom the body was taken from is gone. The original reads through a null pointer there (82C73C50). The native game leaves the player
as they are, and only the figure gets its own body back. If the level with the film goes before the film has ended, the native
game ends it first; the original would clear the player's body and light away together with the figure.

Characters of a crowd appear where the player does not see them. If the player has just lost the body, the original reads through a null
pointer there (82CF7C80); in the native game nobody appears until the player has a body again.

Two parts of the world can share the level that lies between two chapters. If it is hidden because it went with the other part, the
original only puts it back into the list of levels, without its bodies; the native game brings it back as it does any level. If it is
about to be cleared away, the original goes on without it; the native game notes that in the log and stops this change of chapters.

Something can still know a part of a level that went away, such as a shake of the camera that knows the script it came from. When the
native game reads that level again, it first takes away what was left of it, so that all of the level is read anew.

The picture for 3D television sets does not exist in the native game. A level script or option that asks for it is noted once in the log,
and the game goes on with the ordinary picture.

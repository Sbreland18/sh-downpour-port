# Phase 3 wrap-up

| Item | State | Where |
| :--- | :--- | :--- |
| Sound | Plays in menus, movies and levels | `patches/downpour/xma_apu.cpp` |
| Keyboard and mouse | Defaults from the owner's control list; main actions checked | [controls.md](controls.md) |
| Mouse camera | Within about half a degree of the intended angle | `patches/downpour/mouse_aim.cpp` |
| Saves | Autosave, rolling backup and Continue | [phase3-playable.md](phase3-playable.md) |
| Mods folder | Works for the disc's files | `runtime/kernel/vfs.cpp` |
| Stub audit | None reached in five chapters; no complete playthrough | [phase3-playable.md](phase3-playable.md) |
| Multiplayer | The title has none | |
| Focus loss | Clocks stop, sound is muted, both come back | |
| Full build | 0 warnings, 22 of 22 tests | `build/main` |
| Windows host-only build | 0 warnings, 15 of 15 tests | `build/host` |
| Linux host-only build (767c1f1, cloud, Ubuntu 24.04.5, clang 18.1.3) | 0 errors, 0 warnings, 14 passed, 1 skipped (no game data) | cloud container |

Not done:

* The opening level past the first showers, quick-time events, the combat tutorial and the flashlight are untested.
* Replacing single files inside the title's packages through the mods folder.

For the owner: please play the opening level when convenient, and note anything that looks, sounds or responds wrong.

# Phase 3: playable

2026-12-24, Windows 11, RTX 5090, clang-cl 23.1.5, Direct3D 12 unless noted.

## Sound

The title imports only `XMACreateContext` and `XMAReleaseContext` and drives the decoder through its registers at
`0x7FEA0000`. `patches/downpour/xma_apu.cpp` lists the functions and quotes their instructions. Stores followed by
`eieio` reach `Kernel::XmaRegisterWrite` one by one (`recomp/indirect_call.h`), because loops over voices write one
register several times. The trailer's picture and sound were within one frame of each other at three places.

**Verified:** ctest `level_audio_plays`. The range presets load; ctest `audio_dynamic_range` covers what they do.

## Mouse

`sub_829D7DB0` is the engine's per-frame controller update. `patches/downpour/mouse_aim.cpp` sends the mouse's turn as a
second `InputAxis` call with the right stick's key names, so zoom still slows it. Measured in the opening corridor from
the camera matrix, with `--mouse DX,DY@S:over`:

| Counts | Expected | Camera turned |
| ---: | ---: | ---: |
| 455 | 30 | 30.1 |
| 227 | 15 | 14.5 to 14.6 |
| -910 | -60 | -60.3 |
| -1820 | -120 | -120.6 |

The engine's own `MouseX` and `MouseY` axes are still there but do not turn the camera. `tools/coalesced.py` lists the
title's packed settings, including its key bindings. Keys checked in the game: [controls.md](controls.md).

## Starting a later chapter

`--chapter NAME` replaces the chapter in New Game's `SHSuper?chapter=` address (`patches/downpour/start_chapter.cpp`,
hook on the address constructor `sub_8275CF48`). Tried: `00_pe_diner`, `00_pe_devils_pit`, `00_pe_monastery`,
`00_pe_prison`, `t00_pe_town`. It is a test aid; without it nothing changes.

## Saves and mods

* Autosave with a rolling backup at the diner; after a restart, Continue loads that checkpoint.
* A mod is `<mods>\<path>` with the path the file has on the disc, e.g. `SHGame\...`. A changed `Coalesced_INT.bin`,
  12 bytes larger than the disc's, took effect. Files inside the title's packages cannot be replaced one by one.

## Fixes

* **Freeze in the opening level.** The title frees a page that the GPU still has a fence write queued for
  (`MEM_WRITE` of `FFFFFEED` to `0x09A7D612`), then waits for that value. The write was dropped because the page was
  unallocated. GPU reads and writes now go to physical memory whether or not it is allocated, as on the console, and blocks
  are zeroed when allocated instead of when freed. It froze in 1 of 2 runs before; 4 runs after it did not.
* **Shadows cut into angular pieces.** The 800-pixel shadow maps are cleared through a 400-pixel 4xMSAA view of the same
  eDRAM (surface `06420190`). `EnsureTargets` chose the target by the pitch in pixels, so that clear went to the scene's
  target and the last light's map stayed. It now uses the row width in samples. Compared in the locker room on D3D12
  and Vulkan.

## Stubs

Five four-minute runs with mixed input (diner, Devil's Pit, town, monastery, prison): no crash and no stub reached.

## Multiplayer

There is none, and no Xbox LIVE entry in the main, pause, Options or Extras menus.

## Limits

* Scripts got as far as turning on the first showers of the opening level.
* Quick-time events, the combat tutorial and the flashlight have not been tried.

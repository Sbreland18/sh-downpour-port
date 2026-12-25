# Phase 4 wrap-up

| Item | State | Where |
| :--- | :--- | :--- |
| Unlocked frame rate, limits, background cap | On by default; speeds match at 30, 60, 120 and unlimited | `patches/downpour/frame_rate.cpp`, `look_rate.cpp` |
| Aspect ratio, HUD and menu shape | 21:9 and 16:10 checked | `widescreen.cpp` |
| HDR10, borderless, tearing, pause on focus loss | Checked | [phase4-modernization.md](phase4-modernization.md) |
| PC Settings, Achievements, Quit | Rows in the title's main and pause menus | `menu_rows.cpp` |
| Effect switches, colour filters | Checked, but for deuteranopia; bloom shows no visible difference | `effects.cpp` |
| Subtitle size, run and aim toggles, button prompts | Checked with scripted input | `menu_rows.cpp`, `runtime/input/` |
| Shader prebuild | 26,149 pixel shaders, 0 failed | `runtime/gpu/shader_prebuild.cpp` |
| Upscalers, frame generation, Reflex, dynamic resolution | Checked at the crashed bus on an RTX 5090 | `scene_camera.cpp` |
| Loads that never ended | Fixed; 64 of 64 loads finished | `save_threads.cpp` |
| Full build, clean | 0 warnings; all 23 tests passed, the level tests after retiming | `build/main` |
| Windows host-only build, clean | 0 warnings, 16 of 16 tests | `build/host` |
| Linux host-only build (3810032, Ubuntu 24.04.5, clang 18.1.3) | 0 errors, 0 warnings, 15 passed, 1 skipped (no game data) | cloud container |

`level_renders` and `level_renders_vulkan` count frames, so with the frame rate unlocked they looked before the level had
loaded. The windowed tests now run at 30 fps, and the level tests look at frame 1900: 77,617 and 77,495 colours, 99.8% lit.

Not done:

* The flaws listed in [open-items.md](open-items.md).
* AMD and Intel hardware paths (Anti-Lag 2, XeLL, FSR's machine-learning modes): no such hardware here.
* Real play with a controller; everything here was checked with scripted input.

For the owner: please play for a while with a controller and with keyboard and mouse, and note anything that feels wrong.

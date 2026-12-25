# Phase 4: PC features and settings

2026-12-25, Windows 11, RTX 5090, clang-cl 23.1.5, Direct3D 12 unless noted. The hook files under
`patches/downpour/` name each guest function and quote its instructions.

## Frame rate

`frame_rate.cpp`. The title holds each picture for two blanks (30 fps) and its engine caps itself at 62. Both are lifted,
and the port's limits go in as the engine's own maximum tick rate. The world moves by the measured frame length.

| Check | Result |
| :--- | :--- |
| Unlimited, VSync on | 115 to 175 fps in menus and levels |
| `FrameRateLimit` 60 and 120 | held exactly |
| Walk, run and turn at 30, 60, 120, unlimited | within about 1% |
| Cutscene cuts | within 0.02 s |
| Trailer | picture and sound within two frames |
| VSync off | town 164 to 198 fps, monastery and Devil's Pit 159 to 304 |

`look_rate.cpp`: the title multiplies the up/down look by the frame length twice, so it slowed as the rate rose. It now has
its 30 fps speed at every rate.

**Limits:** 0.1% lows fall as far as 5 fps where areas load or cutscenes start.

## Widescreen and display

`widescreen.cpp`. Wider than 16:9 shows more at the sides, taller shows more above and below; HUD and menus keep their
shape. Checked at 21:9 and 16:10 in play, cutscenes, title, main menu, brightness page, logos, credits, prompts and pause.

Also checked: HDR10 (240 nits white, 400 peak, read from Windows) with calibration marks, borderless at 3440x1440,
presenting with tearing allowed, 30 fps in the background, and the pause on focus loss.

**Limit:** at 21:9 the edge of the main menu's backdrop shows in the corners.

## Menus

`menu_rows.cpp` edits the title's Scaleform movies in memory, each known by its hash. The main menu gets PC Settings and
Quit; the pause menu gets PC Settings, Achievements and Quit. Both port pages take the mouse, keyboard and gamepad.

**Subtitle size** (`SubtitleSize`): the HUD movie's text field gets a larger font and a wider box, about its centre. Compared
at all three sizes in the opening cutscene of `t00_pe_town`. A change applies at the next start.

**Run and aim, hold or toggle** (`RunMode`, `AimMode`): made in the input layer for player 1, only while the camera is free.
Checked with scripted keys: the log shows run on, off, aim on, off, one change for each press.

**Button prompts** (`ButtonPrompts`): the bound keys, Xbox or PlayStation symbols; automatic follows what was used last.
Prompts that show a stick keep the Xbox picture.

**Languages:** French, German, Italian, Spanish and Portuguese each load their text.

## Effects

`effects.cpp`: motion blur, depth of field, bloom, ambient occlusion, light shafts, lens flares. Bloom sets the glow's scale
to 0 in the last pass; the scenes tried showed no visible difference. Colour filters: protanopia and tritanopia were
checked, deuteranopia was not.

## Shader prebuild

`gpu/shader_prebuild.cpp` reads the shaders out of the title's packages (`kernel/game_archive.cpp`, `kernel/lzx_decoder.cpp`):
26,149 pixel shaders, 0 failed, under a minute. In the first level 187 of 218 pixel shaders came ready made. That count is
from before the exact-position change below, which touches vertex shaders only.

## Scene inputs, upscalers, frame generation

`scene_camera.cpp` gives the camera. Depth, normals, motion and reprojection views are right, still and turning.

| Crashed bus | Result |
| :--- | :--- |
| FSR, XeSS, DLSS native and Performance; DLSS Ultra Performance | match the normal picture while still |
| Performance modes while turning | no fault seen |
| FSR 2x, XeSS 2x, DLSS 4x frame generation, no VSync | about 260, 220 and 672 fps shown |
| Reflex On + Boost with DLSS | logged as active |
| Dynamic resolution, 4320 lines, 150 fps target | 7680x4320 down to 2560x1440 in 13 steps |

**Limits:** the title's FXAA still runs after an upscaler. Dynamic resolution was not seen going back up.

## Graphics checks

`--gpu-validation` over the menus and the start of `00_pe_diner`: the D3D12 debug layer gives IDs 820 and 989
(docs/phase2-render.md) and, new since then, 1477 for a few pipelines: they name the depth format without using depth. It is
advice and changes nothing in the picture. Vulkan only notes vertex inputs that a shader does not read.

## Mouse in the title's own menus

`patches/downpour/menu_mouse.cpp`, `menu_rows.cpp` (`MenuMouse` in bindings.ini, on by default). The cursor is free while a menu is
up. Pointing selects a row, a left click presses it, a right click goes back, and the wheel moves a row up or down.

* **How:** the open movie on top gets mouse events through its own event function, `sub_82EDC420`. The button class's roll-over code
  is replaced in memory with its set-focus code, only where the expected bytes are found once.
* **Main menu:** its picture hangs in a 3D scene, and the camera moves between pages. The renderer projects that surface's corners
  each frame (`CommandProcessor::NoteMenuSurface`), so the cursor meets the right row anywhere.
* **Other menus:** the screen shows the middle 16:9 of a square picture.

**Verified** (scripted, RTX 5090): six of the pause menu's eight rows pointed at in turn, each the right one; Statistics opened by a
click; main menu, Options, Extras and Gallery by clicks and right clicks; main menu at 21:9; play takes the mouse back on resume.

**Limits:** the Options page's value rows are not buttons and do not react to the cursor.

## Fixes

* **Loads that never ended.** Six save threads take themselves out of one list without a lock (`save_threads.cpp`). It
  stopped 1 of 16 loads; with a lock, 64 of 64 finished.
* **White patches on leaves.** Leaves are drawn once for depth and once for colour by different vertex shaders, and
  rounding differed. Translated positions are now `precise` (XenosRecomp fork).
* **Too bright below full render size.** A resolve's exponent bias was applied again when the smaller copy was enlarged.
* **Frame generation stopped the picture.** The HUD-less copy went between a float and an 8-bit target. HUD detection now
  asks for the 8-bit format, and the masks follow a change of format.
* **Light shafts** were not drawn, then came from the top left quarter of the picture. With them on, the picture is a little
  darker around the shafts; it was not compared with a console.
* **Vertex shaders with more than 16 fetches** built from microcode are translated (XenosRecomp fork, up to 32).

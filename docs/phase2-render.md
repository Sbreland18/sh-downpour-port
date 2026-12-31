# Phase 2: first frame

2026-12-24, Windows 11, RTX 5090, clang-cl 23.1.5. Direct3D 12 was debugged first; Vulkan was then checked at the same
places. Scenes seen: company logos, loading screen, title, main menu, difficulty and autosave screens, and the opening
prison scene up to the point where the player takes control.

```
build/main/runtime/DownpourRecomp.exe source/downpour/default_unpacked.xex --game-dir source/downpour/game \
    --save-dir build/run/save --mods-dir build/run/mods --config-dir build/run/cfg --mute --no-pause-unfocused \
    --no-streamline --press START@20 --press A@27 --press A@32 --press A@37 --press A@42 --press A@47 --timeout 97
```

`Backend = vulkan` in the `graphics.ini` of the config folder selects Vulkan. The title is at about 20 s, the main menu at
34 s, the opening scene from about 55 s and the corridor where control starts at about 105 s.

## How the title renders

* 1280x720, no MSAA and no predicated tiling. Lighting is one additive pass per light, with 800x800 shadow maps drawn at eDRAM depth base
  `5A0` and copied to `0x0B480000`.
* Shaders come as bare microcode (`IM_LOAD`); none failed to compile (366 in one run).
* The scene uses reversed, floating-point depth (`D24FS8`).

## What had to be added

* **Boolean constants, `CondExec*` blocks and texture constants 16 to 31** in XenosRecomp. The last are the vertex shaders' textures.
* **One host target per eDRAM base.** The title keeps several colour and depth surfaces alive and returns to them.
  `EnsureTargets` keys them by base address and by 8-bit or half-float format.
* **Colour cleared through depth.** The title clears colour surfaces with depth-only rectangles at the same base
  (`ClearColourThroughDepth`), only where colour had been drawn.
* **Exponent bias.** The bias in `RB_COLOR_INFO` and the one in the resolve add up. Ignoring the first gave banded blurs.
* **Gamma textures** use the Xenos piecewise-linear curve (`xenosGammaToLinear`).
* **Stacked textures:** the 16-slice colour grading table at `0x0B818000` (`BindStack`). Without it the final image was black.
* **Memory export.** The title defragments its texture pool on the GPU with vertex shader `92D419C057DFED55`.
  `MemoryExportCopy` does that copy on the CPU. Without it old logos showed up in later screens.
* **Exact depth for shadows.** Copies of `D24FS8` depth keep the float value. Rounding it to 24-bit steps striped the shadows.
* **Vertex data read by a computed index.** Instanced draws divide the vertex index themselves (`61B6ED352FAA0D80`:
  index / 36). XenosRecomp finds such shaders (`microcodeComputesFetchIndex`), and they read the vertices from
  textures (`PullVertices`).
* **Quad patches** (primitive type 18), for the title's water: 2432 patches with `VGT_HOS_CNTL` 1 and level 3.0, drawn as 4x4
  cells each. `r0.x` is the patch, `r0.yz` the position on it.

* **Depth shift of decals** (`PA_SU_POLY_OFFSET_*`, added during Phase 8): the title moves its decals 6e-05 towards the camera
  when `PA_SU_SC_MODE_CNTL` bits 11 and 12 are set. The port ignored that, so parts of cracks and stains on walls vanished. The
  constant part is added to the clip space offset of the draw; a part by slope is logged once, and the title was not seen using one.

## Verified

| Check | Result |
| :--- | :--- |
| `windowed_presents_swaps` | pass |
| `title_screen_renders` (frame 700) | 29,112 colours, 28.5% lit (needs 5,000 and 10%) |
| `level_renders` (frame 1750, D3D12) | about 32,000 colours, 78 to 79% lit (needs 10,000 and 50%) |
| `level_renders_vulkan` (frame 1750) | the same range |
| D3D12 debug layer, 95 s | only IDs 820 and 989 (below) |
| Vulkan validation layer, title and 95 s | only "vertex attribute not consumed" notes |

## Limits

* D3D12 ID 820: colour targets are cleared to a value other than the one they were created with. It is a speed notice. ID 989 comes
  from a feature check not made through `CheckFeatureSupport1`; its caller has not been traced.
* Occlusion queries still report every object as visible.
* All tessellated patches get the same whole number of segments; adaptive levels and patches with an index buffer are not supported.
* Signed components of ordinary textures are sampled as unsigned.
* Frames were judged by eye; there is no capture from a console to compare with.
* The game writes query results to a page it has already freed (`0x006DF000`). Those writes are ignored and logged once per page.

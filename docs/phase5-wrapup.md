# Phase 5 wrap-up

| Item | State | Where |
| :--- | :--- | :--- |
| Lights, geometry, materials for rays | Working, with test views | `patches/downpour/scene_camera.cpp`, `runtime/gpu/material_shader.cpp` |
| Shadows, ambient occlusion, reflections, global illumination | Working on Direct3D 12 and Vulkan | `runtime/rt/`, `runtime/gpu/xenos_shader_common.h` |
| ReSTIR GI, path tracing | Working; small change where light is baked | `runtime/rt/rt_scene.cpp` |
| NRD, DLSS Ray Reconstruction | Working | [phase5-rt.md](phase5-rt.md) |
| Shader execution reordering, opacity micromaps, radiance cache | Working, no gain measured; off | [phase5-rt.md](phase5-rt.md) |
| Neural textures, texture replacements, material files | Working | `runtime/rt/` |
| SM 6.10 linear algebra | Compiles; this driver does not offer it | PC Settings row |
| DLSS 5 slot | Closed, no files | PC Settings row |
| Photo Mode | Working | `patches/downpour/photo_view.cpp` |
| PC Settings rows, presets, tiers | Checked from both menus; six simulated GPUs | `runtime/kernel/pc_settings.cpp` |
| Full build, clean | 0 warnings; all 24 tests passed | `build/main` |
| Windows host-only build, clean | 0 warnings, 17 of 17 tests | `build/host` |
| Linux host-only build | asked for with this push | cloud container |

Not done:

* FSR Ray Regeneration, and every AMD or Intel path: no such hardware here.
* Running the linear algebra test: needs a driver that offers it, and the owner's approval to change the driver.
* A scene lit only by the flashlight, where path tracing should show most.
* The flaws listed in [open-items.md](open-items.md).

For the owner: a save from a dark indoor area with the flashlight would help to judge the traced light.

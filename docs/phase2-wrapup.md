# Phase 2 wrap-up

| Item | State | Where |
| :--- | :--- | :--- |
| Logos, loading, title, menus | Drawn on D3D12; title and main menu also seen on Vulkan | [phase2-render.md](phase2-render.md) |
| First level | Drawn on D3D12 and Vulkan up to player control | `runtime/gpu/command_processor_draw.cpp` |
| Shader translation | 0 failed | `tools/XenosRecomp`, `runtime/gpu/xenos_shader_common.h` |
| Render tests | 4 added, all pass | `runtime/downpour_runtime.cmake` |
| Full build | 0 warnings, 21 of 21 tests | `build/main` |
| Windows host-only build | 0 warnings, 15 of 15 tests | `build/host` |
| Linux host-only build (8423041, cloud, Ubuntu 24.04, clang 18.1.3) | 0 errors, 0 warnings, 14 passed, 1 skipped (no game data) | cloud container |

Not done:

* On Linux the render tests would still ask for the D3D12 backend; they are registered only with the game code (Phase 6).
* Occlusion query counting: everything is reported visible, which costs speed but hides nothing.
* The D3D12 speed notice (ID 820).

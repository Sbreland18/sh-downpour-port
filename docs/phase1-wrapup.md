# Phase 1 wrap-up

| Item | State | Where |
| :--- | :--- | :--- |
| Headless runner | Works; default game folder is `source/downpour/game` | `runtime/kernel/runner.cpp` |
| Main loop | Reached; `boot_reaches_main_loop` passes | `runtime/downpour_runtime.cmake` |
| Front end | Reached; `boot_reaches_front_end` passes | `runtime/downpour_runtime.cmake` |
| Stubs on this path | 0 | [phase1-boot.md](phase1-boot.md) |
| Full build | 0 warnings, 17 of 17 tests | `build/main` |
| Windows host-only build | 0 warnings, 15 of 15 tests | `build/host` |

Not done: the Linux host-only build of the Phase 1 commit (Phase 0 passed); counting samples for occlusion queries (Phase 2).

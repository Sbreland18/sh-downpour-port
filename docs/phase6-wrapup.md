# Phase 6 wrap-up

Details: [phase6-linux.md](phase6-linux.md).

| Item | State | Where |
| :--- | :--- | :--- |
| Linux host-only build and tests | Passed at 9574888 | [phase6-linux.md](phase6-linux.md) |
| Patches, runners and game main compiled in host-only builds | Working on Windows and Linux | `runtime/CMakeLists.txt` |
| `xex_unpack.py` | Agrees with XenonRecomp's own reader | `tools/xex_unpack.py` |
| Steam Deck preset, 1280x800 | Working on the dev PC with a simulated Deck GPU | `runtime/kernel/port_config.cpp` |
| FSR and dynamic resolution on Vulkan | Working on Windows | `runtime/gpu/vulkan/` |

**Not done**

* The game on Linux or a Steam Deck: no such machine here.
* A comparison with XexTool itself: no copy of it here.
* NRD on Linux: needs CMake 3.30. Upscalers on Linux: the pinned SDKs are Windows only.

**Question for the owner**

* Is a Linux PC or Steam Deck available for a first run of the game?

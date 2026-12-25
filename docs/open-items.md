# Open items

* **Launcher:** not copied yet; it is taken over from NFSMostWanted-port in Phase 7 with a new theme, manifest and icon.
* **Archive reader and shader prebuild:** the package format is known (docs/phase0.md) but not read by the runtime:
  `runtime/kernel/game_archive.cpp` handles loose files only, and the prebuild effect list is empty.
* **Occlusion queries** always report "visible"; no samples are counted (docs/phase1-boot.md).
* **D3D12 debug layer** IDs 820 and 989, signed texture components, adaptive tessellation: docs/phase2-render.md.
* **Comments that name earlier games**, and their guest addresses: in `runtime/gpu/`, `runtime/kernel/` and `runtime/rt/`.
* **XexTool comparison** of `default_unpacked.xex`: not done, no XexTool output for this title.
* **`tools/find_missed_tables.py`** does not know this compiler's jump-table order (docs/recomp-status.md).
* **`-Wall -Wextra` on Linux:** 155 missing `pNext` initializers in `runtime/gpu/vulkan/vulkan_device.cpp`.

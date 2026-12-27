# Open items

* **Not played yet:** the opening level past the first showers, quick-time events, the combat tutorial and the flashlight.
  The scripted runs turned on one shower and stopped there; the owner thinks that several taps must be turned on (not tried yet).
* **Mouse in the title's own menus:** the value rows of the title's Options page are not buttons, so they do not react to the
  cursor; the wheel and the keys select and change them. The Display page, the journal and the puzzles were not tried.
* **Stereo 3D:** the title's own Options page still shows "Frame Packed Stereo 3D" and a depth setting; neither was tried.
* **Widescreen:** the main menu backdrop's edge shows in the corners at 21:9.
* **Ray tracing:** not judged yet in a dark room with the flashlight. Objects with lighting channels of their own are not told
  apart, and the rain water on the bus road takes no ambient occlusion; the
  player's hair takes too much traced light (docs/phase5-rt.md).
* **Unused code from earlier ports** in `command_processor_draw.cpp`: the traced sun, light pass and shadow volume draws.
* **Upscalers:** the title's FXAA still runs after them. Dynamic resolution was not seen going back up.
* **Map and journal:** panning with the stick was not measured at high frame rates.
* **Stick prompts** show the Xbox picture for every prompt set.
* **Mods:** single files inside the title's packages cannot be replaced.
* **Hitches** while areas load.
* **Occlusion queries** always report "visible"; no samples are counted (docs/phase1-boot.md).
* **D3D12 debug layer** ID 1477 (docs/phase4-modernization.md); IDs 820 and 989, signed texture components, adaptive tessellation: docs/phase2-render.md.
* **Comments that name earlier games**, and their guest addresses: in `runtime/gpu/`, `runtime/kernel/` and `runtime/rt/`.
* **XexTool comparison** of `default_unpacked.xex`: not done, no XexTool output for this title.
* **`tools/find_missed_tables.py`** does not know this compiler's jump-table order (docs/recomp-status.md).
* **Launcher:** what was not tried is in docs/phase7-launcher.md, Limits. Its exe is not signed.
* **Linux and Steam Deck:** never run there (docs/phase6-linux.md).
* **Native films:** in the bus level, 7 of 2,421 runs of a film differ in one number: the turn (X) of bone 7 in a stored pose
  (`AnimNodeSequence.CachedBoneAtoms`) is 0 instead of -0.64. Builds from earlier the same day show it too. Perhaps the pose does not need that bone and the
  original keeps what was in memory; not proven.

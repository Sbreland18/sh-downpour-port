# runtime

Hand-written host runtime that the recompiled code links against (see CLAUDE.md §3).

- `kernel/`: xboxkrnl/xam shims, 4 GB guest memory, threading, virtual file system
- `gpu/`: D3D9 → D3D12 (primary) / Vulkan translation, eDRAM, shader/PSO cache, HDR10, upscalers
- `rt/`: ray tracing / path tracing, kept strictly separate from `gpu/`'s baseline rasterizer
- `audio/`: XMA/XMA2 decode, spatial audio
- `input/`: SDL3 input, raw mouse, keybinding, glyphs

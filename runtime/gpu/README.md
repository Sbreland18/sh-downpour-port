# runtime/gpu

Xenos GPU emulation. All backend calls go through a thin RHI defined here.

- **D3D12 is the first and primary backend.**
- Vulkan is an optional later backend behind the same RHI.

- `material_overrides.h/.cpp`: PBR material overrides from `mods\materials` (texture
  replacements by identity, roughness / metallic / emissive), and `--dump-textures`
  (docs/phase5-rt.md "Material overrides"). Replacements are read in the background through
  `Rhi::FileStreamer` (DirectStorage, `d3d12/d3d12_direct_storage.cpp`) when available.

# runtime/rt

Ray tracing / path tracing pipeline: BLAS/TLAS, G-buffer, ReSTIR, NRD / DLSS RR / FSR Ray
Regeneration denoising (the last through `Rhi::RayDenoiser`), PBR material overrides. It must stay decoupled from the baseline rasterizer in `runtime/gpu/`
(CLAUDE.md §2), so the game can always fall back to plain rasterization.

- `rt_scene.{h,cpp}`: the captured scene geometry (`runtime/gpu/scene_capture.h`) as
  acceleration structures, and the `--rt-view` debug views. See `docs/phase5-rt.md`.
- `rt_denoiser.{h,cpp}`: NVIDIA NRD through the RHI's fixed-binding compute pipelines: ReBLUR
  (diffuse, or diffuse and specular with path tracing) and SIGMA (soft shadows).

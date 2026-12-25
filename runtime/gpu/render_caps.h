#pragma once
// What the GPU and its graphics API can do, gathered once at start by the backend
// (Rhi::Device::Capabilities), and the rendering tier chosen from it (CLAUDE.md §5.4,
// "Graceful Hardware Capability Fallback"):
//
//   1. Full: GeForce RTX 50 (NVIDIA, DXR, DLSS available): full path tracing + DLSS 4.5 (and
//      DLSS 5 if its files are ever supplied: the slot is in runtime/gpu/dlss5_slot.h).
//   2. RayTraced: any other GPU with DXR 1.1 (other RTX, Radeon RX 9000, Arc B and older ones
//      that trace rays): path tracing / hybrid RT, SM 6.10 neural rendering where the GPU
//      reports LinAlg, FSR or XeSS.
//   3. Raster: no DXR 1.1 (or RenderTier = raster): the original rasterizer only.
//
// graphics.ini RenderTier caps the choice; a tier the GPU cannot run falls back to the next.
// API-neutral: filled in by runtime/gpu/d3d12 and runtime/gpu/vulkan.

#include <cstdint>
#include <string>

namespace Rhi
{
    enum class GpuVendor : unsigned char { Other, Nvidia, Amd, Intel };

    struct RenderCaps
    {
        std::string api;     // "D3D12" or "Vulkan"
        std::string adapter; // the adapter's name
        GpuVendor vendor = GpuVendor::Other;
        uint32_t vram_mb = 0;           // dedicated video memory (D3D12) / device-local heaps (Vulkan)
        bool ray_tracing = false;       // DXR 1.1 / Vulkan ray query: what the port's RT needs
        uint32_t dxr_tier = 0;          // D3D12_RAYTRACING_TIER: 10 = 1.0, 11 = 1.1, 12 = 1.2
        uint32_t shader_model = 0;      // highest, 0x60 = 6.0 ... 0x6A = 6.10 (0: n/a)
        uint32_t linalg_tier = 0;       // D3D12_LINEAR_ALGEBRA_TIER, 0x10 = 1.0 (SM 6.10 LinAlg)
        bool ser = false;               // Shader Execution Reordering available (DXR 1.2)
        bool ser_reorders = false;      // ... and the hardware actually reorders
        bool omm = false;               // Opacity Micromaps (DXR 1.2)
        bool omm_on = false;            // ... and in use (graphics.ini OpacityMicromaps)
        bool ser_on = false;            // SER in use (graphics.ini RtSer; ray generation pipelines)
        bool dlss = false;              // DLSS Super Resolution through Streamline
        bool dlss_rr = false;           // DLSS Ray Reconstruction
        bool dlss5_files = false;       // user-supplied DLSS 5 files present (never shipped; dlss5_slot.h)
        bool dlss5_feature = false;     // ... and Streamline reported its feature from them
        uint32_t agility_version = 0;   // the Agility SDK runtime in use (621), 0: Windows's own

        bool Rtx50() const;             // GeForce RTX 50 series (from the adapter name)
        bool Neural() const { return linalg_tier >= 0x10 && shader_model >= 0x6A; }
    };

    enum class RenderTier : unsigned char { Raster, RayTraced, Full };
    // graphics.ini RenderTier, as an upper bound (Auto: none).
    enum class TierRequest : unsigned char { Auto, Full, RayTraced, Raster };

    RenderTier ChooseTier(const RenderCaps& caps, TierRequest request);
    const char* TierName(RenderTier tier);

    // The tier in use, set once by the presenter at start (Raster until then).
    void SetActiveTier(RenderTier tier, const RenderCaps& caps);
    RenderTier ActiveTier();
    const RenderCaps& ActiveCaps();

    // A multi-line description of `caps` and the tier, for the log.
    std::string DescribeCaps(const RenderCaps& caps, RenderTier tier, TierRequest request);
} // namespace Rhi

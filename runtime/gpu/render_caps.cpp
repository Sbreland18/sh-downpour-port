#include "render_caps.h"

#include <cstdio>

namespace Rhi
{
    namespace
    {
        RenderTier g_tier = RenderTier::Raster;
        RenderCaps g_caps;

        std::string Lower(std::string s)
        {
            for (char& c : s)
                c = char(tolower(static_cast<unsigned char>(c)));
            return s;
        }
    } // namespace

    bool RenderCaps::Rtx50() const
    {
        // "NVIDIA GeForce RTX 5090", "... RTX 5070 Ti Laptop GPU", "NVIDIA RTX PRO 6000 Blackwell"
        const std::string name = Lower(adapter);
        if (vendor != GpuVendor::Nvidia)
            return false;
        if (name.find("blackwell") != std::string::npos)
            return true;
        const size_t at = name.find("rtx 50");
        return at != std::string::npos && at + 7 < name.size() && isdigit(static_cast<unsigned char>(name[at + 6])) &&
               isdigit(static_cast<unsigned char>(name[at + 7]));
    }

    RenderTier ChooseTier(const RenderCaps& caps, TierRequest request)
    {
        RenderTier tier = RenderTier::Raster;
        if (caps.ray_tracing)
            tier = caps.Rtx50() && caps.dlss ? RenderTier::Full : RenderTier::RayTraced;
        const RenderTier cap = request == TierRequest::Raster      ? RenderTier::Raster
                               : request == TierRequest::RayTraced ? RenderTier::RayTraced
                                                                   : RenderTier::Full;
        return tier < cap ? tier : cap;
    }

    const char* TierName(RenderTier tier)
    {
        switch (tier)
        {
        case RenderTier::Full:
            return "1 (full: RTX 50 path tracing + DLSS)";
        case RenderTier::RayTraced:
            return "2 (ray traced + neural where supported)";
        default:
            return "3 (raster baseline)";
        }
    }

    void SetActiveTier(RenderTier tier, const RenderCaps& caps)
    {
        g_tier = tier;
        g_caps = caps;
    }

    RenderTier ActiveTier() { return g_tier; }
    const RenderCaps& ActiveCaps() { return g_caps; }

    std::string DescribeCaps(const RenderCaps& c, RenderTier tier, TierRequest request)
    {
        char buf[1024];
        const char* vendors[] = {"other", "NVIDIA", "AMD", "Intel"};
        const char* requests[] = {"auto", "full", "ray_traced", "raster"};
        snprintf(buf, sizeof(buf),
                 "Capabilities (%s, %s, %s; Agility SDK %s):\n"
                 "  ray tracing: %s (DXR tier %u.%u); shader model %s\n"
                 "  DXR 1.2: Shader Execution Reordering %s, Opacity Micromaps %s\n"
                 "  SM 6.10 LinAlg (neural rendering): %s\n"
                 "  DLSS: %s, Ray Reconstruction %s, DLSS 5 files %s\n"
                 "  tier %s (RenderTier = %s)",
                 c.api.c_str(), c.adapter.c_str(), vendors[size_t(c.vendor) & 3],
                 c.agility_version != 0 ? std::to_string(c.agility_version).c_str() : "not loaded (Windows's D3D12)",
                 c.ray_tracing ? "yes" : "no", c.dxr_tier / 10, c.dxr_tier % 10,
                 c.shader_model != 0 ? (std::to_string(c.shader_model >> 4) + "." + std::to_string(c.shader_model & 15)).c_str() : "n/a",
                 c.ser ? (std::string(c.ser_reorders ? "yes (reorders)" : "yes (API only, no reordering on this GPU)") + (c.ser_on ? ", in use" : "")).c_str() : "no",
                 c.omm ? (c.omm_on ? "yes, in use" : "yes") : "no",
                 c.Neural() ? "yes" : (c.shader_model >= 0x6A ? "no (driver reports no LinAlg tier; NVIDIA's needs its developer driver)"
                                                               : "no (needs SM 6.10: the Agility SDK runtime and a driver with it)"),
                 c.dlss ? "yes" : "no", c.dlss_rr ? "yes" : "no", c.dlss5_files ? (c.dlss5_feature ? "present, feature reported by Streamline" : "present, not loaded") : "not supplied", TierName(tier),
                 requests[size_t(request) & 3]);
        return buf;
    }
} // namespace Rhi

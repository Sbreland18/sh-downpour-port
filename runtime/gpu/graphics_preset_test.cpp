// graphics_preset.h: the level detected for each simulated GPU and the settings each level
// writes. Portable, no GPU needed. Exit code 0 on success.

#include "graphics_preset.h"

#include <cstdio>
#include <string>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const std::string& what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what.c_str());
        if (!ok)
            g_failures++;
    }

    std::string Value(const std::vector<std::pair<std::string, std::string>>& s, const char* name)
    {
        for (const auto& [n, v] : s)
            if (n == name)
                return v;
        return "(none)";
    }
}

int main()
{
    using GraphicsPreset::Level;
    const struct
    {
        const char* gpu;
        Level level;
    } expected[] = {{"rtx5090", Level::Ultra}, {"rtx3080ti", Level::High},  {"rx9070", Level::High},
                    {"arcb580", Level::High},  {"gtx1060", Level::Medium}, {"steamdeck", Level::SteamDeck}};
    for (const auto& e : expected)
    {
        Rhi::RenderCaps caps;
        Expect(GraphicsPreset::Simulated(e.gpu, caps), std::string("simulated GPU ") + e.gpu);
        const Level got = GraphicsPreset::Detect(caps);
        Expect(got == e.level, std::string(e.gpu) + " -> " + GraphicsPreset::Name(got) + " (expected " + GraphicsPreset::Name(e.level) + ")");
    }
    Rhi::RenderCaps caps;
    Expect(!GraphicsPreset::Simulated("voodoo2", caps), "unknown simulated GPU refused");
    // An old card with little memory and no ray tracing.
    caps = {};
    caps.adapter = "NVIDIA GeForce GTX 750 Ti", caps.vendor = Rhi::GpuVendor::Nvidia, caps.vram_mb = 2048;
    Expect(GraphicsPreset::Detect(caps) == Level::Low, "GTX 750 Ti (2 GB) -> Low");
    // SteamOS's SteamDeck=1 wins over the name.
    Expect(GraphicsPreset::Detect(caps, true) == Level::SteamDeck, "SteamDeck=1 -> Steam Deck");

    GraphicsPreset::Simulated("rtx5090", caps);
    auto s = GraphicsPreset::Settings(Level::Ultra, caps);
    Expect(Value(s, "Upscaler") == "dlss" && Value(s, "UpscalerMode") == "quality" && Value(s, "RtPathTracing") == "on" &&
               Value(s, "RtRayReconstruction") == "on" && Value(s, "DynamicResolution") == "off",
           "RTX 5090 Ultra: DLSS quality, path tracing, Ray Reconstruction, no DRS");
    GraphicsPreset::Simulated("rtx3080ti", caps);
    s = GraphicsPreset::Settings(Level::High, caps);
    Expect(Value(s, "RtPathTracing") == "off" && Value(s, "RtGi") == "on" && Value(s, "RtReflections") == "on" && Value(s, "Upscaler") == "dlss",
           "RTX 3080 Ti High: hybrid RT, no path tracing, DLSS");
    GraphicsPreset::Simulated("rx9070", caps);
    s = GraphicsPreset::Settings(Level::High, caps);
    Expect(Value(s, "Upscaler") == "fsr" && Value(s, "RtRayRegeneration") == "on" && Value(s, "RtRayReconstruction") == "off",
           "RX 9070 High: FSR, FSR Ray Regeneration");
    GraphicsPreset::Simulated("arcb580", caps);
    s = GraphicsPreset::Settings(Level::High, caps);
    Expect(Value(s, "Upscaler") == "xess", "Arc B580: XeSS");
    GraphicsPreset::Simulated("gtx1060", caps);
    s = GraphicsPreset::Settings(Level::Medium, caps);
    Expect(Value(s, "RtShadows") == "off" && Value(s, "RtNrd") == "off" && Value(s, "UpscalerMode") == "balanced" &&
               Value(s, "DynamicResolution") == "60" && Value(s, "Upscaler") == "fsr",
           "GTX 1060 Medium: no ray tracing (none on the GPU), FSR balanced, DRS 60");
    GraphicsPreset::Simulated("rtx3080ti", caps);
    s = GraphicsPreset::Settings(Level::Medium, caps);
    Expect(Value(s, "RtShadows") == "on" && Value(s, "RtAo") == "on" && Value(s, "RtGi") == "off", "Medium with RT: shadows and AO only");
    s = GraphicsPreset::Settings(Level::Low, caps);
    Expect(Value(s, "RtShadows") == "off" && Value(s, "UpscalerMode") == "performance", "Low: no RT, performance mode");
    Expect(GraphicsPreset::Settings(Level::SteamDeck, caps).empty(), "Steam Deck: port_config's own preset");
    Expect(GraphicsPreset::ShortName(caps) == "RTX 3080 Ti", "short name: " + GraphicsPreset::ShortName(caps));
    GraphicsPreset::Simulated("arcb580", caps);
    Expect(GraphicsPreset::ShortName(caps) == "Arc B580", "short name: " + GraphicsPreset::ShortName(caps));

    std::printf("%s\n", g_failures == 0 ? "graphics presets: all passed" : "graphics presets: FAILED");
    return g_failures == 0 ? 0 : 1;
}

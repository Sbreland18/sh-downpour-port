#include "graphics_preset.h"

#include "log.h"
#include "port_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace GraphicsPreset
{
    namespace
    {
        bool Contains(const std::string& text, const char* part)
        {
            std::string a = text, b = part;
            for (char& ch : a)
                ch = char(std::tolower(static_cast<unsigned char>(ch)));
            for (char& ch : b)
                ch = char(std::tolower(static_cast<unsigned char>(ch)));
            return a.find(b) != std::string::npos;
        }

        // A GeForce RTX 40 or 50 series card (from the name): the RT throughput Ultra's path
        // tracing is set for.
        bool NvidiaRecent(const Rhi::RenderCaps& caps)
        {
            return caps.vendor == Rhi::GpuVendor::Nvidia && (caps.Rtx50() || Contains(caps.adapter, "RTX 40"));
        }
    }

    Level Detect(const Rhi::RenderCaps& caps, bool steam_deck_env)
    {
        // The Steam Deck's APU (LCD "Van Gogh" and OLED "Sephiroth"), or SteamOS's SteamDeck=1.
        if (steam_deck_env || Contains(caps.adapter, "Custom GPU 0405") || Contains(caps.adapter, "Custom GPU 0932") ||
            Contains(caps.adapter, "Van Gogh") || Contains(caps.adapter, "Sephiroth"))
            return Level::SteamDeck;
        const uint32_t vram = caps.vram_mb;
        if (caps.ray_tracing && (caps.Rtx50() || (NvidiaRecent(caps) && vram >= 15000)))
            return Level::Ultra;
        if (caps.ray_tracing && vram >= 9500)
            return Level::High;
        if (vram >= 5500)
            return Level::Medium;
        return Level::Low;
    }

    const char* Name(Level level)
    {
        switch (level)
        {
        case Level::Ultra: return "Ultra";
        case Level::High: return "High";
        case Level::Medium: return "Medium";
        case Level::SteamDeck: return "Steam Deck";
        default: return "Low";
        }
    }

    std::vector<std::pair<std::string, std::string>> Settings(Level level, const Rhi::RenderCaps& caps)
    {
        std::vector<std::pair<std::string, std::string>> s;
        if (level == Level::SteamDeck)
            return s;
        const bool rt = caps.ray_tracing;
        const bool high = level == Level::High || level == Level::Ultra;
        auto on = [](bool b) { return std::string(b ? "on" : "off"); };
        // The upscaler of the GPU's vendor: DLSS where Streamline offers it, XeSS on Intel, FSR
        // elsewhere.
        const char* upscaler = caps.vendor == Rhi::GpuVendor::Nvidia && caps.dlss ? "dlss"
                               : caps.vendor == Rhi::GpuVendor::Intel              ? "xess"
                                                                                   : "fsr";
        s.push_back({"Upscaler", upscaler});
        s.push_back({"UpscalerMode", level == Level::Low ? "performance" : level == Level::Medium ? "balanced" : "quality"});
        s.push_back({"DynamicResolution", high ? "off" : "60"});
        // Ray tracing: all hybrid effects from High, shadows and ambient occlusion on Medium,
        // none on Low; path tracing on Ultra.
        s.push_back({"RtShadows", on(rt && level != Level::Low)});
        s.push_back({"RtSoftShadows", on(rt && high)});
        s.push_back({"RtAo", on(rt && level != Level::Low)});
        s.push_back({"RtReflections", on(rt && high)});
        s.push_back({"RtGi", on(rt && high)});
        s.push_back({"RtRestir", on(rt && high)});
        s.push_back({"RtStaticCache", on(rt && high)});
        s.push_back({"RtPathTracing", on(rt && level == Level::Ultra)});
        // Denoising: NRD whenever something is traced; the vendor's reconstruction on top where
        // it exists (DLSS Ray Reconstruction, FSR Ray Regeneration).
        s.push_back({"RtNrd", on(rt && level != Level::Low)});
        s.push_back({"RtRayReconstruction", on(rt && high && caps.dlss_rr)});
        s.push_back({"RtRayRegeneration", on(rt && high && caps.vendor == Rhi::GpuVendor::Amd)});
        return s;
    }

    std::string ShortName(const Rhi::RenderCaps& caps)
    {
        std::string n = caps.adapter;
        for (const char* drop : {"NVIDIA ", "GeForce ", "AMD ", "Radeon ", "Intel(R) ", "Intel ", "(TM)", "Graphics"})
            for (size_t at; (at = n.find(drop)) != std::string::npos;)
                n.erase(at, std::char_traits<char>::length(drop));
        while (!n.empty() && n.back() == ' ')
            n.pop_back();
        while (!n.empty() && n.front() == ' ')
            n.erase(n.begin());
        if (n.size() > 12) // the menu's chooser holds about 12 characters
            n.resize(12);
        return n;
    }

    bool Simulated(const std::string& name, Rhi::RenderCaps& c)
    {
        c = {};
        c.api = "simulated";
        if (name == "rtx5090")
            c.adapter = "NVIDIA GeForce RTX 5090", c.vendor = Rhi::GpuVendor::Nvidia, c.vram_mb = 32607, c.ray_tracing = true,
            c.dxr_tier = 12, c.shader_model = 0x69, c.ser = c.ser_reorders = c.omm = true, c.dlss = c.dlss_rr = true;
        else if (name == "rtx3080ti")
            c.adapter = "NVIDIA GeForce RTX 3080 Ti", c.vendor = Rhi::GpuVendor::Nvidia, c.vram_mb = 12115, c.ray_tracing = true,
            c.dxr_tier = 12, c.shader_model = 0x69, c.ser = c.omm = true, c.dlss = c.dlss_rr = true;
        else if (name == "rx9070")
            c.adapter = "AMD Radeon RX 9070", c.vendor = Rhi::GpuVendor::Amd, c.vram_mb = 16304, c.ray_tracing = true, c.dxr_tier = 11,
            c.shader_model = 0x68;
        else if (name == "arcb580")
            c.adapter = "Intel(R) Arc(TM) B580 Graphics", c.vendor = Rhi::GpuVendor::Intel, c.vram_mb = 12045, c.ray_tracing = true,
            c.dxr_tier = 11, c.shader_model = 0x68;
        else if (name == "gtx1060")
            c.adapter = "NVIDIA GeForce GTX 1060 6GB", c.vendor = Rhi::GpuVendor::Nvidia, c.vram_mb = 6052, c.shader_model = 0x66;
        else if (name == "steamdeck")
            c.adapter = "AMD Custom GPU 0405", c.vendor = Rhi::GpuVendor::Amd, c.vram_mb = 1024, c.ray_tracing = true, c.dxr_tier = 11,
            c.api = "simulated (Vulkan)";
        else
            return false;
        return true;
    }

    namespace
    {
        bool g_simulating = false;
        Rhi::RenderCaps g_simulated;
    }

    bool SetSimulation(const std::string& name)
    {
        g_simulating = Simulated(name, g_simulated);
        return g_simulating;
    }

    const Rhi::RenderCaps& DetectionCaps()
    {
        return g_simulating ? g_simulated : Rhi::ActiveCaps();
    }

    void ApplyPreset(int preset)
    {
        using P = Port::Config::Preset;
        const Rhi::RenderCaps& caps = DetectionCaps();
        const P p = P(preset);
        const char* env = std::getenv("SteamDeck");
        const Level detected = Detect(caps, env != nullptr && std::string(env) == "1");
        Port::SetDetectedGpu(ShortName(caps), Name(detected));
        Level level = p == P::Ultra ? Level::Ultra : p == P::High ? Level::High : p == P::Medium ? Level::Medium : p == P::Low ? Level::Low : detected;
        if (p == P::Auto && level == Level::SteamDeck)
        {
            // The Steam Deck's own preset; Preset stays auto, so it is checked again next start.
            LOG_GPU(INFO, "Graphics preset auto: %s%s -> Steam Deck", caps.adapter.c_str(), g_simulating ? " (simulated)" : "");
            Port::SetConfigValue("Preset", "steam_deck");
            Port::SetConfigValue("Preset", "auto", true);
            return;
        }
        const bool ok = Apply(level, caps);
        LOG_GPU(INFO, "Graphics preset %s: %s (%s, %u MB, ray tracing %s%s) -> %s%s", p == P::Auto ? "auto" : "chosen",
                caps.adapter.c_str(), caps.api.c_str(), caps.vram_mb, caps.ray_tracing ? "yes" : "no", "",
                Name(level), ok ? "" : " (a setting was not accepted, logged)");
        std::string list;
        for (const auto& [name, value] : Settings(level, caps))
            list += (list.empty() ? "" : ", ") + name + " " + value;
        LOG_GPU(INFO, "Graphics preset %s: %s", Name(level), list.c_str());
    }

    bool Apply(Level level, const Rhi::RenderCaps& caps)
    {
        bool all = true;
        for (const auto& [name, value] : Settings(level, caps))
            all = Port::SetConfigValue(name.c_str(), value, true) && all;
        return all;
    }
} // namespace GraphicsPreset

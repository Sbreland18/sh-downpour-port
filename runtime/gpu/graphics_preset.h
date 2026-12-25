#pragma once
// Graphics presets chosen from the GPU (graphics.ini Preset = auto; PC Settings > Graphics >
// Preset; docs/phase5-notes.md "Graphics presets" has the table).
//
// Detect reads what the backend reported (render_caps.h: vendor, adapter name, video memory,
// ray tracing) and picks a level; Settings gives the graphics.ini values a level writes:
// the ray-traced effects and path tracing, the denoisers, the upscaler and its mode, and the
// dynamic-resolution target. Ultra, High, Medium and Low can also be chosen by hand. The Steam
// Deck has its own preset (port_config.cpp kSteamDeckPreset), which Auto picks on one.
//
// Pure logic (graphics_preset_test.cpp); Apply writes the settings through Port::SetConfigValue.

#include "render_caps.h"

#include <string>
#include <utility>
#include <vector>

namespace GraphicsPreset
{
    enum class Level : unsigned char { Low, Medium, High, Ultra, SteamDeck };

    Level Detect(const Rhi::RenderCaps& caps, bool steam_deck_env = false);
    const char* Name(Level level);
    // graphics.ini name = value pairs for `level` on this GPU (not for SteamDeck: that preset is
    // port_config's).
    std::vector<std::pair<std::string, std::string>> Settings(Level level, const Rhi::RenderCaps& caps);
    // "RTX 3080 Ti" (vendor and brand words dropped, at most 12 characters), for the menu.
    std::string ShortName(const Rhi::RenderCaps& caps);

    // --simulate-gpu NAME (testing the detection without the hardware): rtx5090, rtx3080ti,
    // rx9070, arcb580, gtx1060, steamdeck. False for an unknown name.
    bool Simulated(const std::string& name, Rhi::RenderCaps& out);
    // The runner's --simulate-gpu: detection then uses that GPU's capabilities instead of the
    // real one's (the rendering tier and every effect still follow the real GPU). False for an
    // unknown name.
    bool SetSimulation(const std::string& name);
    // The capabilities detection uses: the simulated GPU's, else Rhi::ActiveCaps().
    const Rhi::RenderCaps& DetectionCaps();
    // The presenter's applier (Port::SetPresetApplier): Auto detects, then writes the level's
    // settings; Ultra .. Low write theirs. Logs the choice.
    void ApplyPreset(int preset /* Port::Config::Preset */);

    // Writes `level`'s settings (Port::SetConfigValue). False if one was not accepted (logged).
    bool Apply(Level level, const Rhi::RenderCaps& caps);
} // namespace GraphicsPreset

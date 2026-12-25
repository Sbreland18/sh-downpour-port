#pragma once
// Performance overlay (CLAUDE.md §5.5 "Built-in Benchmark & Telemetry Overlay"), drawn with
// Dear ImGui (runtime/thirdparty/imgui) over the presented picture, in the top-left corner:
//   frame rate and frame time      averaged over the last second
//   1% and 0.1% lows               1000 / the 99th and 99.9th percentile frame time (ms) of the
//                                  last 10 seconds (the frame rate the slowest 1% / 0.1% of
//                                  frames ran at, or slower)
//   frame-time graph               the last 240 frames, in ms
//   video memory                   used by the game / the budget Windows gives it
// A frame time is the time between two presents, measured where the frame is handed to the
// device (Presenter::OnSwap), so it includes waiting for VSync or the frame-rate limit.
//
// Shown when graphics.ini PerformanceOverlay = on (also on the PC Settings page); F3 flips it
// for the session. Everything here runs on the GPU thread except Toggle.

#include "rhi.h"

#include <atomic>
#include <cstdint>
#include <vector>

// Something else drawn with the overlay's Dear ImGui context (achievement_popup.h). The
// context exists while any panel is wanted or the performance overlay is shown; panels are
// called on the GPU thread.
class OverlayPanel
{
public:
    virtual ~OverlayPanel() = default;
    // Once, right after the context is made (fonts, textures).
    virtual void OnContextCreated() {}
    // Each frame: whether the panel has anything to draw now.
    virtual bool Wanted(uint64_t now_ns) = 0;
    // Between NewFrame and Render, when Wanted said so.
    virtual void Build(uint64_t now_ns) = 0;
};

class PerfOverlay
{
public:
    explicit PerfOverlay(Rhi::Device& device) : m_device(device) {}
    ~PerfOverlay();
    PerfOverlay(const PerfOverlay&) = delete;
    PerfOverlay& operator=(const PerfOverlay&) = delete;

    // Each presented frame, before Device::EndFrame: records the frame time and, when shown,
    // builds the overlay and hands it to the device.
    void OnFrame(uint64_t now_ns);

    // F3 (main thread): flip whether it is shown, against the setting.
    void Toggle() { m_toggled = !m_toggled; }

    // Draw `panel` with the overlay too (not owned; it must outlive this or be removed first
    // by destroying this). Before the first OnFrame.
    void AddPanel(OverlayPanel* panel) { m_panels.push_back(panel); }

private:
    void UpdateStats(uint64_t now_ns);
    void Build();

    Rhi::Device& m_device;
    std::atomic<bool> m_toggled{false};
    bool m_context = false, m_failed = false;
    bool m_setting = false; // PerformanceOverlay as last seen
    uint64_t m_last_ns = 0;
    // Frame times (ms) and when each frame ended, oldest first, the last 10 s.
    struct Sample
    {
        uint64_t end_ns;
        float ms;
    };
    std::vector<Sample> m_samples;
    std::vector<float> m_graph; // the last kGraphFrames frame times, for the plot
    // Shown values, refreshed twice a second so they can be read.
    uint64_t m_stats_ns = 0;
    float m_fps = 0, m_ms = 0, m_low1 = 0, m_low01 = 0;
    uint64_t m_vram_used = 0, m_vram_budget = 0;
    bool m_vram = false;
    std::vector<OverlayPanel*> m_panels;
};

#pragma once
// Window and presentation for the windowed runner: an SDL3 window and the RHI device that
// presents into it. Each guest VdSwap, reached in GPU order by the command processor, submits
// the frame's rendering and presents the texture the title resolved its frame to.

#include "kernel_video.h"
#include "port_config.h"
#include "achievement_popup.h"
#include "perf_overlay.h"
#include "rhi.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <cstdio>
#include <string>
#include <vector>

struct SDL_Window;
union SDL_Event;

class Presenter
{
public:
    ~Presenter();

    // Create the window and the device. Call on the host main thread. False on failure (logged).
    // gpu_validation: the backend's debug/validation layer (0 off, 1 on, 2 with GPU-based
    // validation). streamline: load NVIDIA Streamline (DLSS) on NVIDIA GPUs (off: --no-streamline).
    bool Init(uint32_t width, uint32_t height, int gpu_validation, bool streamline = true);

    // Process window events; call regularly on the host main thread. Returns false once the
    // user has closed the window. Every event is also passed to on_event (input), if set.
    bool PumpEvents(const std::function<void(const SDL_Event&)>& on_event = {});

    SDL_Window* Window() const { return m_window; }

    // Borderless fullscreen on the window's display, or back to the window (graphics.ini
    // Borderless at start; Alt+Enter / F11 while running). Main thread.
    void SetBorderless(bool on);

    // Present the frame for one swap: rame scaled into the window (black if null). Called on
    // the GPU command-processor thread.
    void OnSwap(const Video::SwapInfo& swap, Rhi::Texture* frame);
    // Present `frame` again, for the port's panels while the title swaps no more (the game
    // clocks stopped: Video::SetIdleHandler). GPU command-processor thread, between swaps.
    void Represent(Rhi::Texture* frame);
    // The title's thread, inside VdSwap #index (Video::SetSwapIssuedHandler): low-latency
    // markers, the low-latency setting, and its wait before the next frame.
    void OnSwapIssued(uint64_t index);

    // The device (valid after a successful Init).
    Rhi::Device& GetDevice() { return *m_device; }

    // --capture-output PREFIX@S1,S2,...: write the presented back buffer (Rhi::Device::
    // CaptureNextPresent) to PREFIX-S.bbuf at each S seconds after Init.
    void SetCaptures(const std::string& prefix, std::vector<double> seconds);
    // --frame-log FILE: one line per presented frame: seconds since the window opened, the frame
    // time (ms, present to present) and the GPU's time for it (ms; 0 when not measured).
    void SetFrameLog(const std::string& path);

private:
    SDL_Window* m_window = nullptr;
    std::unique_ptr<PerfOverlay> m_overlay; // F3 / PerformanceOverlay
    std::unique_ptr<AchievementPopup> m_achievement_popup; // drawn by m_overlay; destroyed before it
    std::unique_ptr<AchievementList> m_achievement_list;   // F4; uses the pop-up's icons
    std::unique_ptr<PcSettingsPanel> m_pc_settings;        // Options > PC Settings
    std::unique_ptr<Rhi::Device> m_device;
    std::atomic<uint32_t> m_pending_width{0}, m_pending_height{0}; // resize requested by the main thread
    std::atomic<uint64_t> m_presented{0};
    // graphics.ini ColorFilter, as last given to the device (render thread, OnSwap).
    void ApplyColorFilter(Port::Config::ColorFilter filter);
    bool m_color_filter_set = false;
    // HDR calibration (graphics.ini PaperWhite / PeakBrightness / BlackLevel), applied live.
    void ApplyHdrLevels();
    void ApplyGammaRamp();
    float m_hdr_paper_white = -1.0f, m_hdr_peak = -1.0f;
    uint32_t m_ramp_version = 0; // Video::GetGammaRamp
    int m_hdr_black = 0;
    bool m_hdr_test_pattern = false;
    Port::Config::ColorFilter m_color_filter = Port::Config::ColorFilter::Off;
    bool m_low_latency_set = false;            // title's thread only (OnSwapIssued)
    Port::Config::LowLatency m_low_latency = Port::Config::LowLatency::Off;
    // graphics.ini FrameGeneration, as last given to the device (render thread, OnSwap).
    void ApplyFrameGeneration();
    bool m_frame_gen_set = false;
    Port::Config::FrameGen m_frame_gen = Port::Config::FrameGen::Off;
    uint32_t m_frame_gen_factor = 0;
    uint64_t m_frame_gen_stats_ns = 0;
    double m_gpu_ms_sum = 0.0; // GPU frame times (Rhi::Device::GpuFrameMs) since the statistics line
    uint32_t m_gpu_ms_n = 0;
    uint32_t m_stats_frames = 0; // frames since the statistics line (backends without FrameGenStats)
    Rhi::FrameGenStats m_frame_gen_stats_scratch;
    uint64_t m_title_presented = 0;     // main thread: frames at the last title update
    uint64_t m_title_time_ns = 0;
    std::string m_capture_prefix;       // GPU thread
    std::FILE* m_frame_log = nullptr;   // GPU thread (--frame-log)
    uint64_t m_frame_log_last_ns = 0;
    std::vector<double> m_capture_seconds;
    uint64_t m_init_time_ns = 0;
};

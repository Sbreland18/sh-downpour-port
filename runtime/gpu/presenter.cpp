#include "presenter.h"

#include "achievement_list.h"
#include "game_pause.h"
#include "graphics_preset.h"
#include "kernel_video.h"
#include "log.h"
#include "pc_settings.h"
#include "photo_mode.h"
#include "port_config.h"

#include <SDL3/SDL.h>
#ifndef _WIN32
#include <SDL3/SDL_vulkan.h>
#endif

#include <algorithm>
#include <cstdio>
#include <functional>

// Colour vision deficiency filter ("daltonization"): the picture's linear colour c becomes
// c + E (c - S c). S simulates the deficiency in linear RGB: the severity-1.0 matrices of
// Machado, Oliveira and Fernandes, "A Physiologically-based Model for Simulation of Color
// Vision Deficiency" (IEEE TVCG 15(6), 2009). E moves the colour lost to the deficiency into
// channels the viewer still separates, as daltonize.js (Fidaner, Lin and Ozguven) does:
// green and blue gain 0.7 of the red error, and each keeps its own. One 3x3 matrix,
// The HDR levels from graphics.ini when they changed (PC Settings > HDR calibration writes them
// on the game thread), the test marks while that page has the focus, and what is in use for
// the page to show. Render thread, between frames; SDR output is not affected.
void Presenter::ApplyHdrLevels()
{
    const Port::Config& c = Port::Config::Get();
    if (c.paper_white != m_hdr_paper_white || c.peak_brightness != m_hdr_peak || c.black_level != m_hdr_black)
    {
        m_hdr_paper_white = c.paper_white;
        m_hdr_peak = c.peak_brightness;
        m_hdr_black = c.black_level;
        m_device->SetHdrLevels(c.paper_white, c.peak_brightness, float(c.black_level) * 0.005f);
        const Rhi::Device::HdrState hdr = m_device->Hdr();
        Port::SetHdrDisplay({hdr.active, hdr.paper_white, hdr.peak, hdr.display_peak, hdr.auto_paper_white});
    }
    if (const bool marks = Port::HdrCalibrating(); marks != m_hdr_test_pattern)
    {
        m_hdr_test_pattern = marks;
        m_device->SetHdrTestPattern(marks);
        LOG_GPU(INFO, "HDR calibration marks %s%s", marks ? "shown" : "hidden",
                marks && !m_device->Hdr().active ? " (SDR output: not drawn)" : "");
    }
}

// The title's own gamma ramp, looked up as the picture is presented, as the console does.
void Presenter::ApplyGammaRamp()
{
    uint32_t entries[256];
    if (!Video::GetGammaRamp(m_ramp_version, entries))
        return;
    m_device->SetGammaRamp(entries);
    LOG_GPU(INFO, "Gamma ramp from the title: 32 -> %u, 64 -> %u, 128 -> %u, 192 -> %u of 1023 (green)", (entries[32] >> 10) & 1023,
            (entries[64] >> 10) & 1023, (entries[128] >> 10) & 1023, (entries[192] >> 10) & 1023);
}

// I + E (I - S), applied when the frame is presented (d3d12_device.cpp, ColorMatrix).
void Presenter::ApplyColorFilter(Port::Config::ColorFilter filter)
{
    using F = Port::Config::ColorFilter;
    static constexpr float kProtanopia[9] = {0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f,
                                             -0.003882f, -0.048116f, 1.051998f};
    static constexpr float kDeuteranopia[9] = {0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f,
                                               -0.011820f, 0.042940f, 0.968881f};
    static constexpr float kTritanopia[9] = {1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f,
                                             0.004733f, 0.691367f, 0.303900f};
    static constexpr float kShift[9] = {0.0f, 0.0f, 0.0f, 0.7f, 1.0f, 0.0f, 0.7f, 0.0f, 1.0f};
    const float* sim = filter == F::Protanopia ? kProtanopia : filter == F::Deuteranopia ? kDeuteranopia : kTritanopia;
    if (filter == F::Off)
    {
        m_device->SetColorMatrix(nullptr);
        LOG_GPU(INFO, "Colour filter off");
        return;
    }
    float m[9];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
        {
            float v = r == c ? 1.0f : 0.0f; // I + E (I - S)
            for (int k = 0; k < 3; k++)
                v += kShift[r * 3 + k] * ((k == c ? 1.0f : 0.0f) - sim[k * 3 + c]);
            m[r * 3 + c] = v;
        }
    m_device->SetColorMatrix(m);
    LOG_GPU(INFO, "Colour filter %s: (%.3f %.3f %.3f) (%.3f %.3f %.3f) (%.3f %.3f %.3f)",
            filter == F::Protanopia ? "protanopia" : filter == F::Deuteranopia ? "deuteranopia" : "tritanopia", double(m[0]),
            double(m[1]), double(m[2]), double(m[3]), double(m[4]), double(m[5]), double(m[6]), double(m[7]), double(m[8]));
}

void Presenter::SetFrameLog(const std::string& path)
{
    if (m_frame_log != nullptr)
        std::fclose(m_frame_log);
    m_frame_log = std::fopen(path.c_str(), "w");
    if (m_frame_log == nullptr)
        LOG_GPU(WARN, "--frame-log: %s could not be written", path.c_str());
    else
        std::fputs("seconds,frame_ms,gpu_ms\n", m_frame_log);
}

Presenter::~Presenter()
{
    if (m_frame_log != nullptr)
        std::fclose(m_frame_log);
    m_device.reset();
    m_pc_settings.reset();
    m_achievement_list.reset();
    m_achievement_popup.reset(); // its texture is unregistered from the context
    m_overlay.reset(); // after the device: its Dear ImGui backend needs the context
    if (m_window != nullptr)
        SDL_DestroyWindow(m_window);
}

bool Presenter::Init(uint32_t width, uint32_t height, int gpu_validation, bool streamline)
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        LOG_GPU(ERROR, "SDL_Init(VIDEO) failed: %s", SDL_GetError());
        return false;
    }
#ifdef _WIN32
    constexpr SDL_WindowFlags kWindowFlags = SDL_WINDOW_RESIZABLE;
#else
    // Vulkan is the only backend here: SDL loads the Vulkan loader and makes the surface.
    constexpr SDL_WindowFlags kWindowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN;
#endif
    m_window = SDL_CreateWindow(DOWNPOUR_GAME_TITLE, int(width), int(height), kWindowFlags);
    if (m_window == nullptr)
    {
        LOG_GPU(ERROR, "SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }
#ifndef _WIN32
    // The window icon (on Windows the exe's icon resource does this, at every size).
    {
#include DOWNPOUR_WINDOW_ICON_INC // window_icon_<game>.inc (tools/icon/make_icon.py), set per title in downpour_runtime.cmake
        SDL_Surface* icon = SDL_CreateSurfaceFrom(kWindowIconSize, kWindowIconSize, SDL_PIXELFORMAT_RGBA32,
                                                  const_cast<unsigned char*>(kWindowIconPixels), kWindowIconSize * 4);
        if (icon == nullptr || !SDL_SetWindowIcon(m_window, icon))
            LOG_GPU(WARN, "Window icon not set: %s", SDL_GetError());
        SDL_DestroySurface(icon);
    }
#endif
    Rhi::NativeWindow native;
#ifdef _WIN32
    native.hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(m_window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (native.hwnd == nullptr)
    {
        LOG_GPU(ERROR, "SDL window has no Win32 HWND");
        return false;
    }
#else
    native.handle = m_window;
    native.vulkan_instance_extensions = [](uint32_t* count) -> const char* const* {
        Uint32 n = 0;
        const char* const* names = SDL_Vulkan_GetInstanceExtensions(&n);
        *count = names != nullptr ? n : 0;
        if (names == nullptr)
            LOG_GPU(ERROR, "SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError());
        return names;
    };
    native.create_vulkan_surface = [](void* window, void* instance, uint64_t* surface) -> bool {
        VkSurfaceKHR made{};
        if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window), static_cast<VkInstance>(instance), nullptr, &made))
        {
            LOG_GPU(ERROR, "SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
            return false;
        }
        *surface = reinterpret_cast<uint64_t>(made);
        return true;
    };
#endif
    int pixel_w = 0, pixel_h = 0;
    SDL_GetWindowSizeInPixels(m_window, &pixel_w, &pixel_h);
    Rhi::DeviceDesc desc;
    desc.window = native;
    desc.width = uint32_t(pixel_w);
    desc.height = uint32_t(pixel_h);
    desc.validation = gpu_validation >= 1;
    desc.gpu_based_validation = gpu_validation >= 2;
    desc.streamline = streamline;
    desc.hdr = Port::Config::Get().hdr; // graphics.ini; SDR unless the display is in HDR mode
    desc.peak_nits = Port::Config::Get().peak_brightness;
    desc.paper_white_nits = Port::Config::Get().paper_white;
    if (const char* base = SDL_GetBasePath(); base != nullptr)
        desc.cache_dir = std::string(base) + "shader_cache"; // next to the executable (build output, never committed)
#ifdef _WIN32
    // graphics.ini Backend: Vulkan where it starts, else D3D12 (the default).
    if (Port::Config::Get().backend == Port::Config::GraphicsBackend::Vulkan)
    {
        m_device = Rhi::CreateDevice(Rhi::Backend::Vulkan, desc);
        if (m_device == nullptr)
            LOG_GPU(WARN, "Presenter: the Vulkan backend did not start (graphics.ini Backend = vulkan); using D3D12");
    }
    if (m_device == nullptr)
        m_device = Rhi::CreateDevice(Rhi::Backend::D3D12, desc);
#else
    // Vulkan is the only backend outside Windows, whatever graphics.ini's Backend says.
    if (Port::Config::Get().backend == Port::Config::GraphicsBackend::D3D12)
        LOG_GPU(INFO, "Presenter: Backend = d3d12 is Windows-only; using Vulkan");
    m_device = Rhi::CreateDevice(Rhi::Backend::Vulkan, desc);
#endif
    if (m_device == nullptr)
        return false;
    {
        // The rendering tier (render_caps.h), from what the device reports and RenderTier.
        const Rhi::RenderCaps caps = m_device->Capabilities();
        using C = Port::Config::RenderTier;
        const C setting = Port::Config::Get().render_tier;
        const Rhi::TierRequest request = setting == C::Full        ? Rhi::TierRequest::Full
                                         : setting == C::RayTraced ? Rhi::TierRequest::RayTraced
                                         : setting == C::Raster    ? Rhi::TierRequest::Raster
                                                                   : Rhi::TierRequest::Auto;
        const Rhi::RenderTier tier = Rhi::ChooseTier(caps, request);
        Rhi::SetActiveTier(tier, caps);
        // Graphics presets (graphics_preset.h): Auto is detected at every start while it is
        // selected; picking a preset in the menu goes through the same applier.
        Port::SetLinAlgAvailable(caps.Neural());
        Port::SetDlss5Status(caps.dlss5_feature ? "loaded" : caps.dlss5_files ? "files" : "no files");
        // PC Settings' Ray Tracing page: rows this GPU or backend cannot use are greyed out
        // with the reason (pc_settings.h SetCapsReason).
        Port::PcSettings::SetCapsReason([caps](const char* key) -> std::string {
            const std::string k = key;
            const bool vulkan = caps.api == "Vulkan";
            const bool rt_key = k.rfind("Rt", 0) == 0 || k == "OpacityMicromaps";
            if (rt_key && !caps.ray_tracing)
                return vulkan ? "This GPU or driver has no Vulkan ray queries." : "This GPU or driver has no ray tracing (DXR 1.1).";
            if ((k == "RtSer" || k == "OpacityMicromaps") && vulkan)
                return "DirectX 12 only (DXR 1.2).";
            if (k == "RtSer" && !caps.ser)
                return "Needs DXR 1.2 Shader Execution Reordering (GPU or driver).";
            if (k == "OpacityMicromaps" && !caps.omm)
                return "Needs DXR 1.2 opacity micromaps (GPU or driver).";
            if (k == "RtNrc" && (vulkan || caps.vendor != Rhi::GpuVendor::Nvidia))
                return "Needs an NVIDIA GPU on DirectX 12.";
            if ((k == "NeuralTextures" || k == "NeuralTexturesBc7") && vulkan)
                return "DirectX 12 only.";
            if (k == "RtRayReconstruction" && !caps.dlss_rr)
                return "Needs DLSS Ray Reconstruction (a GeForce RTX GPU with the DLSS module).";
            if (k == "RtRayRegeneration" && (vulkan || caps.vendor != Rhi::GpuVendor::Amd))
                return "Needs an AMD Radeon RX 9000 or later on DirectX 12.";
            if (k == "Dlss5" && (vulkan || !caps.Rtx50()))
                return "Needs a GeForce RTX 50 GPU on DirectX 12.";
            if (k == "DirectStorage" && vulkan)
                return "DirectX 12 only.";
            return "";
        });
        Port::SetPresetApplier([](Port::Config::Preset p) { GraphicsPreset::ApplyPreset(int(p)); });
        if (Port::Config::Get().preset == Port::Config::Preset::Auto)
            GraphicsPreset::ApplyPreset(int(Port::Config::Preset::Auto));
        else
        {
            const Rhi::RenderCaps& detect = GraphicsPreset::DetectionCaps();
            Port::SetDetectedGpu(GraphicsPreset::ShortName(detect), GraphicsPreset::Name(GraphicsPreset::Detect(detect)));
        }
        std::string text = Rhi::DescribeCaps(caps, tier, request);
        for (size_t start = 0; start < text.size();)
        {
            const size_t end = std::min(text.find('\n', start), text.size());
            LOG_GPU(INFO, "%s", text.substr(start, end - start).c_str());
            start = end + 1;
        }
        if (tier == Rhi::RenderTier::Raster && caps.ray_tracing)
            LOG_GPU(INFO, "Ray tracing is available but RenderTier = raster: every ray-traced effect stays off");
    }
    ApplyHdrLevels();
    ApplyGammaRamp();
    {
        // Frame generation on this GPU, for the PC Settings row (most frames shown per
        // rendered one, per SDK; 0: unavailable, the reason logged by the device).
        Port::FrameGenSupport support;
        support.known = true;
        support.max_factor[0] = uint8_t(std::min(m_device->FrameGenerationMax(Rhi::FrameGenKind::Fsr), 255u));
        support.max_factor[1] = uint8_t(std::min(m_device->FrameGenerationMax(Rhi::FrameGenKind::Xess), 255u));
        support.max_factor[2] = uint8_t(std::min(m_device->FrameGenerationMax(Rhi::FrameGenKind::Dlss), 255u));
        Port::SetFrameGenSupport(support);
    }
    m_overlay = std::make_unique<PerfOverlay>(*m_device);
    m_achievement_popup = std::make_unique<AchievementPopup>();
    Port::AchievementList::SetWorld(&Port::Photo::Active, &Kernel::SetClocksStopped);
    Port::PcSettings::SetWorld(&Port::Photo::Active, &Kernel::SetClocksStopped);
    m_achievement_list = std::make_unique<AchievementList>(*m_achievement_popup);
    m_overlay->AddPanel(m_achievement_list.get()); // under the pop-up
    m_pc_settings = std::make_unique<PcSettingsPanel>(*m_achievement_popup);
    m_overlay->AddPanel(m_pc_settings.get());
    m_overlay->AddPanel(m_achievement_popup.get());
    m_title_time_ns = SDL_GetTicksNS();
    m_init_time_ns = SDL_GetTicksNS();
    if (Port::Config::Get().borderless)
        SetBorderless(true);
    return true;
}

// Borderless fullscreen: SDL's fullscreen with no exclusive mode set is a borderless window
// covering the display at the desktop's mode. The swap chain follows through the usual resize
// (SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED); presentation stays flip-model, so VSync off still
// tears (or lets G-Sync / FreeSync follow the frame rate) and Alt-Tab is instant.
void Presenter::SetBorderless(bool on)
{
    if (!SDL_SetWindowFullscreen(m_window, on))
        LOG_GPU(WARN, "Borderless fullscreen %s failed: %s", on ? "on" : "off", SDL_GetError());
    else
        LOG_GPU(INFO, "Borderless fullscreen %s", on ? "on" : "off");
}

bool Presenter::PumpEvents(const std::function<void(const SDL_Event&)>& on_event)
{
    // Borderless switched on the in-game PC Settings page (port_config.h).
    if (bool on = false; Port::TakeBorderlessRequest(on) && ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0) != on)
        SetBorderless(on);
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
        // Alt+Enter / F11: borderless fullscreen on or off.
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
            (e.key.scancode == SDL_SCANCODE_F11 ||
             ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) && (e.key.mod & SDL_KMOD_ALT) != 0)))
        {
            SetBorderless((SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) == 0);
            continue;
        }
        // F3: performance overlay on or off for this session (graphics.ini PerformanceOverlay).
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F3 && m_overlay != nullptr)
        {
            m_overlay->Toggle();
            continue;
        }
        if (on_event)
            on_event(e);
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            return false;
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
        {
            m_pending_width = uint32_t(e.window.data1);
            m_pending_height = uint32_t(e.window.data2); // applied on the GPU thread before its next frame
        }
    }
    // Title: swaps presented per second, once a second.
    const uint64_t now = SDL_GetTicksNS();
    if (now - m_title_time_ns >= SDL_NS_PER_SECOND)
    {
        const uint64_t presented = m_presented.load();
        char title[128];
        snprintf(title, sizeof(title), DOWNPOUR_GAME_TITLE " - %llu frames, %.1f fps (%s)", static_cast<unsigned long long>(presented),
                 double(presented - m_title_presented) * double(SDL_NS_PER_SECOND) / double(now - m_title_time_ns),
                 m_device->AdapterName().c_str());
        SDL_SetWindowTitle(m_window, title);
        m_title_presented = presented;
        m_title_time_ns = now;
    }
    return true;
}

void Presenter::SetCaptures(const std::string& prefix, std::vector<double> seconds)
{
    std::sort(seconds.begin(), seconds.end(), std::greater<double>()); // next one at the back
    m_capture_prefix = prefix;
    m_capture_seconds = std::move(seconds);
}

// Game thread, inside VdSwap: frame `index`'s simulation ends; the low-latency setting is
// applied (here, the thread that also waits); Reflex or Anti-Lag 2 may wait; the next frame's
// simulation starts.
void Presenter::OnSwapIssued(uint64_t index)
{
    auto mode = Port::Config::Get().low_latency;
    // DLSS Frame Generation runs with Reflex on (Streamline's DLSS-G guide, 8.0).
    if (m_device->FrameGeneration() == Rhi::FrameGenKind::Dlss && mode == Port::Config::LowLatency::Off)
        mode = Port::Config::LowLatency::On;
    m_device->MarkLatency(Rhi::LatencyMarker::SimulationEnd, index);
    if (!m_low_latency_set || mode != m_low_latency)
    {
        m_low_latency_set = true;
        m_low_latency = mode;
        m_device->SetLowLatency(mode == Port::Config::LowLatency::On      ? Rhi::LowLatencyMode::On
                                : mode == Port::Config::LowLatency::Boost ? Rhi::LowLatencyMode::Boost
                                                                        : Rhi::LowLatencyMode::Off);
    }
    m_device->LatencySleep(index + 1);
    m_device->MarkLatency(Rhi::LatencyMarker::SimulationStart, index + 1);
}

void Presenter::OnSwap(const Video::SwapInfo& swap, Rhi::Texture* frame)
{
    if (!m_capture_seconds.empty() &&
        double(SDL_GetTicksNS() - m_init_time_ns) / double(SDL_NS_PER_SECOND) >= m_capture_seconds.back())
    {
        char path[512];
        snprintf(path, sizeof(path), "%s-%g.bbuf", m_capture_prefix.c_str(), m_capture_seconds.back());
        m_device->CaptureNextPresent(path);
        // the label is the time asked for; the log time is when the frame was really presented
        LOG_GPU(INFO, "Capture %s: taken at window time %.3f s", path,
                double(SDL_GetTicksNS() - m_init_time_ns) / double(SDL_NS_PER_SECOND));
        m_capture_seconds.pop_back();
    }
    m_overlay->OnFrame(SDL_GetTicksNS());
    if (m_frame_log != nullptr)
    {
        const uint64_t now = SDL_GetTicksNS();
        if (m_frame_log_last_ns != 0)
            std::fprintf(m_frame_log, "%.4f,%.3f,%.3f\n", double(now - m_init_time_ns) / double(SDL_NS_PER_SECOND),
                         double(now - m_frame_log_last_ns) / 1e6, double(m_device->GpuFrameMs()));
        m_frame_log_last_ns = now;
    }
    ApplyHdrLevels();
    ApplyGammaRamp();
    if (const auto filter = Port::Config::Get().color_filter; !m_color_filter_set || filter != m_color_filter)
    {
        m_color_filter_set = true;
        m_color_filter = filter;
        ApplyColorFilter(filter);
    }
    // VSync on (graphics.ini): present on the host's vertical blank, like the console's swap.
    // Off: at once (tearing where supported).
    m_device->MarkLatency(Rhi::LatencyMarker::RenderSubmitEnd, swap.index);
    if (m_device->EndFrame(frame, Port::Config::Get().vsync ? 1 : 0))
    {
        const uint64_t n = m_presented.fetch_add(1) + 1;
        if (n == 1 || n % 600 == 0)
            LOG_GPU(INFO, "Presented frame %llu (VdSwap #%llu)%s", static_cast<unsigned long long>(n),
                    static_cast<unsigned long long>(swap.index), frame == nullptr ? ", nothing resolved yet" : "");
    }
    // Between frames: apply a resize the main thread saw.
    if (const uint32_t w = m_pending_width.exchange(0), h = m_pending_height.exchange(0); w != 0 && h != 0)
        m_device->Resize(w, h);
    // The window may have moved to a display in the other mode (HDR10 or SDR): the output
    // follows, and the HDR calibration page is told what is in use now.
    if (m_device->CheckOutput())
    {
        const Rhi::Device::HdrState hdr = m_device->Hdr();
        Port::SetHdrDisplay({hdr.active, hdr.paper_white, hdr.peak, hdr.display_peak, hdr.auto_paper_white});
    }
    ApplyFrameGeneration();
}

void Presenter::Represent(Rhi::Texture* frame)
{
    m_overlay->OnFrame(SDL_GetTicksNS());
    ApplyHdrLevels();
    ApplyGammaRamp();
    m_device->EndFrame(frame, Port::Config::Get().vsync ? 1 : 0);
    if (const uint32_t w = m_pending_width.exchange(0), h = m_pending_height.exchange(0); w != 0 && h != 0)
        m_device->Resize(w, h);
}

// graphics.ini FrameGeneration, applied between frames when it changed (the device remakes
// the swap chain), and its statistics logged every 10 seconds: rendered and
// displayed frames per second, the time from a frame's simulation start to its present, and
// the Present call's own time (with it off too, to compare). A setting the GPU does not allow is logged once and left off.
void Presenter::ApplyFrameGeneration()
{
    const Port::Config& c = Port::Config::Get();
    const uint32_t factor = c.frame_gen == Port::Config::FrameGen::Off ? 0 : c.frame_gen_factor;
    if (!m_frame_gen_set || c.frame_gen != m_frame_gen || factor != m_frame_gen_factor)
    {
        m_frame_gen_set = true;
        m_frame_gen = c.frame_gen;
        m_frame_gen_factor = factor;
        const Rhi::FrameGenKind kind = c.frame_gen == Port::Config::FrameGen::Fsr    ? Rhi::FrameGenKind::Fsr
                                       : c.frame_gen == Port::Config::FrameGen::Xess ? Rhi::FrameGenKind::Xess
                                       : c.frame_gen == Port::Config::FrameGen::Dlss ? Rhi::FrameGenKind::Dlss
                                                                                     : Rhi::FrameGenKind::Off;
        if (!m_device->SetFrameGeneration(kind, factor))
            LOG_GPU(WARN, "Frame generation: graphics.ini FrameGeneration could not be applied; it stays %s",
                    m_device->FrameGeneration() == Rhi::FrameGenKind::Off ? "off" : "as it was");
        m_device->TakeFrameGenerationStats(m_frame_gen_stats_scratch); // the counters start afresh
        m_frame_gen_stats_ns = SDL_GetTicksNS();
    }
    const uint64_t now = SDL_GetTicksNS();
    m_stats_frames++;
    // The GPU's time for each frame (its command list's timestamps), averaged for the line below:
    // apart from the frame rate, which the game's own work can hold down, it shows what the GPU
    // features cost (ray tracing, SER, frame generation).
    if (const float gpu_ms = m_device->GpuFrameMs(); gpu_ms > 0.0f)
    {
        m_gpu_ms_sum += gpu_ms;
        m_gpu_ms_n++;
    }
    if (now - m_frame_gen_stats_ns >= 10 * SDL_NS_PER_SECOND)
    {
        Rhi::FrameGenStats stats;
        const double seconds = double(now - m_frame_gen_stats_ns) / double(SDL_NS_PER_SECOND);
        m_frame_gen_stats_ns = now;
        const double gpu_ms = m_gpu_ms_n != 0 ? m_gpu_ms_sum / m_gpu_ms_n : 0.0;
        m_gpu_ms_sum = 0.0;
        m_gpu_ms_n = 0;
        const uint32_t frames = m_stats_frames;
        m_stats_frames = 0;
        if (m_device->TakeFrameGenerationStats(stats))
            LOG_GPU(INFO, "Frame generation %s: %.1f rendered fps, %.1f displayed fps, %.1f ms simulation start to present, Present %.2f ms, GPU %.2f ms a frame",
                    m_device->FrameGeneration() == Rhi::FrameGenKind::Off ? "off" : "on", double(stats.rendered) / seconds,
                    double(stats.displayed) / seconds, stats.latency_ms, stats.present_ms, gpu_ms);
        else
            LOG_GPU(INFO, "Frame rate: %.1f rendered fps", double(frames) / seconds);
    }
}
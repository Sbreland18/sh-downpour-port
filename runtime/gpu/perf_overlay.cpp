// Performance overlay (see perf_overlay.h).
#include "perf_overlay.h"

#include "log.h"
#include "port_config.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace
{
    constexpr uint64_t kSecond = 1'000'000'000ull;
    constexpr uint64_t kWindowNs = 10 * kSecond; // lows over the last 10 s
    constexpr size_t kGraphFrames = 240;

    // Frame rate at the given percentile of the frame times (e.g. 0.99: the 1% low).
    float Low(std::vector<float> ms, double percentile)
    {
        if (ms.empty())
            return 0;
        const size_t k = std::min(ms.size() - 1, size_t(std::floor(percentile * double(ms.size()))));
        std::nth_element(ms.begin(), ms.begin() + ptrdiff_t(k), ms.end());
        return ms[k] > 0 ? 1000.0f / ms[k] : 0.0f;
    }
}

PerfOverlay::~PerfOverlay()
{
    // The device (and its Dear ImGui backend) is destroyed before this (Presenter's members).
    if (m_context)
        ImGui::DestroyContext();
}

void PerfOverlay::OnFrame(uint64_t now_ns)
{
    if (m_last_ns != 0 && now_ns > m_last_ns)
    {
        const float ms = float(double(now_ns - m_last_ns) / 1e6);
        m_samples.push_back({now_ns, ms});
        m_graph.push_back(ms);
        if (m_graph.size() > kGraphFrames)
            m_graph.erase(m_graph.begin(), m_graph.end() - kGraphFrames);
        size_t old = 0;
        while (old < m_samples.size() && now_ns - m_samples[old].end_ns > kWindowNs)
            old++;
        if (old > 0)
            m_samples.erase(m_samples.begin(), m_samples.begin() + ptrdiff_t(old));
    }
    m_last_ns = now_ns;

    // A change of the setting (PC Settings page) wins over an earlier F3.
    const bool setting = Port::Config::Get().performance_overlay;
    if (setting != m_setting)
        m_setting = setting, m_toggled = false;
    const bool shown = setting != m_toggled.load();
    std::vector<OverlayPanel*> wanted;
    for (OverlayPanel* panel : m_panels)
        if (panel->Wanted(now_ns))
            wanted.push_back(panel);
    if ((!shown && wanted.empty()) || m_failed)
    {
        m_device.SetOverlay(nullptr);
        return;
    }
    if (!m_context)
    {
        ImGui::CreateContext();
        m_context = true;
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; // nothing saved
        io.LogFilename = nullptr;
        ImGui::StyleColorsDark();
        if (!m_device.InitOverlay())
        {
            m_failed = true;
            LOG_GPU(WARN, "Overlay (performance, achievements): not available with this device");
            return;
        }
        LOG_GPU(INFO, "Overlay ready (Dear ImGui %s)", IMGUI_VERSION);
        for (OverlayPanel* panel : m_panels)
            panel->OnContextCreated();
    }
    if (now_ns - m_stats_ns >= kSecond / 2)
        UpdateStats(now_ns);
    m_device.BeginOverlayFrame();
    ImGui::GetIO().DeltaTime = m_graph.empty() ? 1.0f / 60.0f : std::max(m_graph.back() / 1000.0f, 1e-4f);
    // Text about 1/60 of the window's height (13 px base font: 1.0 at 780 px and below).
    ImGui::GetStyle().FontScaleMain = std::max(1.0f, ImGui::GetIO().DisplaySize.y / 780.0f);
    ImGui::NewFrame();
    if (shown)
        Build();
    for (OverlayPanel* panel : wanted)
        panel->Build(now_ns);
    ImGui::Render();
    m_device.SetOverlay(ImGui::GetDrawData());
}

void PerfOverlay::UpdateStats(uint64_t now_ns)
{
    m_stats_ns = now_ns;
    uint32_t frames = 0;
    double ms_sum = 0;
    std::vector<float> window;
    window.reserve(m_samples.size());
    for (const Sample& s : m_samples)
    {
        window.push_back(s.ms);
        if (now_ns - s.end_ns <= kSecond)
            frames++, ms_sum += s.ms;
    }
    m_fps = frames > 0 && ms_sum > 0 ? float(1000.0 * frames / ms_sum) : 0.0f;
    m_ms = frames > 0 ? float(ms_sum / frames) : 0.0f;
    m_low1 = Low(window, 0.99);
    m_low01 = Low(window, 0.999);
    m_vram = m_device.QueryVideoMemory(m_vram_used, m_vram_budget);
}

void PerfOverlay::Build()
{
    const float pad = 10.0f * ImGui::GetStyle().FontScaleMain;
    ImGui::SetNextWindowPos(ImVec2(pad, pad));
    ImGui::SetNextWindowBgAlpha(0.6f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Performance", nullptr, kFlags))
    {
        ImGui::Text("%.0f fps  %.2f ms", double(m_fps), double(m_ms));
        ImGui::Text("1%% low %.0f  0.1%% low %.0f", double(m_low1), double(m_low01));
        float top = 33.4f;
        for (float ms : m_graph)
            top = std::max(top, ms);
        char label[32];
        snprintf(label, sizeof(label), "max %.1f ms", double(top));
        ImGui::PlotLines("##frametimes", m_graph.data(), int(m_graph.size()), 0, label, 0.0f, top * 1.1f,
                         ImVec2(240.0f * ImGui::GetStyle().FontScaleMain, 60.0f * ImGui::GetStyle().FontScaleMain));
        if (m_vram)
            ImGui::Text("VRAM %.0f / %.0f MB", double(m_vram_used) / 1048576.0, double(m_vram_budget) / 1048576.0);
        ImGui::TextUnformatted(m_device.AdapterName().c_str());
    }
    ImGui::End();
}

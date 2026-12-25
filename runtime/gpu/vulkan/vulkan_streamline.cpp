// NVIDIA Streamline in the Vulkan backend: loading, manual hooking, DLSS Super Resolution and
// Ray Reconstruction, Reflex (vulkan_streamline.h). As d3d12_streamline.cpp, with Vulkan's
// resources and the interposer's vkGetInstanceProcAddr in place of slUpgradeInterface.

#include "vulkan_streamline.h"
#include "log.h"
#include "streamline_signature.h"

#if DOWNPOUR_HAS_STREAMLINE_VK

#ifdef ERROR
#undef ERROR // wingdi.h's, collides with LogSeverity::ERROR
#endif

#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_pcl.h>
#include <sl_reflex.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace
{
    // Streamline's messages (from any thread), into the GPU log. Its info messages are left
    // out: they are many, and the summary below is logged instead. At most 64 are logged, as a
    // problem repeats every frame.
    std::atomic<uint32_t> g_messages{0};

    void Message(sl::LogType type, const char* message)
    {
        if (type == sl::LogType::eInfo || g_messages.fetch_add(1) >= 64)
            return;
        std::string text = message != nullptr ? message : "";
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        if (type == sl::LogType::eError)
            LOG_GPU(ERROR, "Streamline: %s", text.c_str());
        else if (type == sl::LogType::eWarn)
            LOG_GPU(WARN, "Streamline: %s", text.c_str());
    }

    std::wstring ExecutableFolder()
    {
        wchar_t path[MAX_PATH];
        const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (n == 0 || n == MAX_PATH)
            return {};
        std::wstring folder(path, n);
        return folder.substr(0, folder.find_last_of(L"\\/") + 1);
    }

    const char* ResultName(sl::Result r)
    {
        switch (r)
        {
        case sl::Result::eOk: return "ok";
        case sl::Result::eErrorIO: return "eErrorIO";
        case sl::Result::eErrorDriverOutOfDate: return "eErrorDriverOutOfDate";
        case sl::Result::eErrorOSOutOfDate: return "eErrorOSOutOfDate";
        case sl::Result::eErrorOSDisabledHWS: return "eErrorOSDisabledHWS (hardware-accelerated GPU scheduling is off)";
        case sl::Result::eErrorDeviceNotCreated: return "eErrorDeviceNotCreated";
        case sl::Result::eErrorNoSupportedAdapterFound: return "eErrorNoSupportedAdapterFound";
        case sl::Result::eErrorAdapterNotSupported: return "eErrorAdapterNotSupported";
        case sl::Result::eErrorNoPlugins: return "eErrorNoPlugins";
        case sl::Result::eErrorFeatureMissing: return "eErrorFeatureMissing";
        case sl::Result::eErrorFeatureNotSupported: return "eErrorFeatureNotSupported";
        case sl::Result::eErrorMissingInputParameter: return "eErrorMissingInputParameter";
        case sl::Result::eErrorNotInitialized: return "eErrorNotInitialized";
        case sl::Result::eErrorInvalidParameter: return "eErrorInvalidParameter";
        default: return "error";
        }
    }

    // Our matrices are for column vectors (clip = M * v); Streamline's for row vectors.
    void Transpose(const float (&in)[16], sl::float4x4& out)
    {
        for (int r = 0; r < 4; ++r)
            out[r] = sl::float4(in[0 * 4 + r], in[1 * 4 + r], in[2 * 4 + r], in[3 * 4 + r]);
    }
}

struct Rhi::Vulkan::Streamline::State
{
    HMODULE module = nullptr;
    bool initialised = false;
    std::wstring folder;
    PFun_slInit* init = nullptr;
    PFun_slShutdown* shutdown = nullptr;
    PFun_slIsFeatureSupported* is_supported = nullptr;
    PFN_vkGetInstanceProcAddr get_instance_proc = nullptr;
    PFun_slGetFeatureFunction* feature_function = nullptr;
    PFun_slGetFeatureVersion* feature_version = nullptr;
    PFun_slGetNewFrameToken* frame_token = nullptr;
    PFun_slSetTagForFrame* set_tags = nullptr;
    PFun_slSetConstants* set_constants = nullptr;
    PFun_slEvaluateFeature* evaluate = nullptr;
    PFun_slFreeResources* free_resources = nullptr;
    PFun_slReflexSleep* reflex_sleep = nullptr;
    PFun_slReflexSetOptions* reflex_set_options = nullptr;
    PFun_slReflexGetState* reflex_get_state = nullptr;
    PFun_slPCLSetMarker* pcl_marker = nullptr;
    uint32_t failures = 0;

    sl::FrameToken* Token(uint64_t frame)
    {
        sl::FrameToken* token = nullptr;
        const uint32_t index = uint32_t(frame);
        return frame_token(token, &index) == sl::Result::eOk ? token : nullptr;
    }

    template <typename F> bool Get(F*& out, const char* name)
    {
        out = reinterpret_cast<F*>(reinterpret_cast<void*>(GetProcAddress(module, name)));
        return out != nullptr;
    }
};

std::unique_ptr<Rhi::Vulkan::Streamline> Rhi::Vulkan::Streamline::Create()
{
    auto sl = std::unique_ptr<Streamline>(new Streamline());
    sl->m_state = std::make_unique<State>();
    State& s = *sl->m_state;
    s.folder = ExecutableFolder();
    const std::wstring interposer = s.folder + L"sl.interposer.dll";
    if (GetFileAttributesW(interposer.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        LOG_GPU(WARN, "Streamline: sl.interposer.dll not found next to the executable; run tools/fetch_sdks.py and rebuild");
        return nullptr;
    }
    // Streamline's guide: verify the interposer's signatures (Windows' and NVIDIA's) by full
    // path before loading it; it verifies its plugins the same way.
    if (!Rhi::StreamlineSigned(interposer.c_str()))
    {
        LOG_GPU(ERROR, "Streamline: sl.interposer.dll is not signed by NVIDIA; not loaded");
        return nullptr;
    }
    s.module = LoadLibraryExW(interposer.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (s.module == nullptr)
    {
        LOG_GPU(ERROR, "Streamline: loading sl.interposer.dll failed (error %lu)", GetLastError());
        return nullptr;
    }
    if (!s.Get(s.init, "slInit") || !s.Get(s.shutdown, "slShutdown") || !s.Get(s.is_supported, "slIsFeatureSupported") ||
        !s.Get(s.get_instance_proc, "vkGetInstanceProcAddr") ||
        !s.Get(s.feature_function, "slGetFeatureFunction") || !s.Get(s.feature_version, "slGetFeatureVersion") ||
        !s.Get(s.frame_token, "slGetNewFrameToken") || !s.Get(s.set_tags, "slSetTagForFrame") ||
        !s.Get(s.set_constants, "slSetConstants") || !s.Get(s.evaluate, "slEvaluateFeature") ||
        !s.Get(s.free_resources, "slFreeResources"))
    {
        LOG_GPU(ERROR, "Streamline: sl.interposer.dll lacks its exports");
        return nullptr;
    }

    static const sl::Feature features[] = {sl::kFeatureDLSS, sl::kFeatureDLSS_RR, sl::kFeatureReflex, sl::kFeaturePCL};
    const wchar_t* plugin_paths[] = {s.folder.c_str()};
    sl::Preferences pref{};
    pref.showConsole = false;
    pref.logLevel = sl::LogLevel::eDefault;
    pref.pathsToPlugins = plugin_paths;
    pref.numPathsToPlugins = 1;
    pref.logMessageCallback = Message;
    // Manual hooking (the interposer's vkGetInstanceProcAddr); no over-the-air updates (only the pinned DLLs run). Command list state
    // is restored by the backend after each evaluation (BindRootState).
    // Tags are given per frame token (slSetTagForFrame).
    pref.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking |
                 sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    pref.featuresToLoad = features;
    pref.numFeaturesToLoad = uint32_t(std::size(features));
    pref.engine = sl::EngineType::eCustom;
    pref.engineVersion = "1.0";
    pref.projectId = "5f0f2a6e-8d3c-4b8e-9b1e-2c7d4a1e6f30"; // this port's own id (any GUID)
    pref.renderAPI = sl::RenderAPI::eVulkan;
    if (const sl::Result r = s.init(pref, sl::kSDKVersion); r != sl::Result::eOk)
    {
        LOG_GPU(ERROR, "Streamline: slInit failed (%s)", ResultName(r));
        return nullptr;
    }
    s.initialised = true;
    LOG_GPU(INFO, "Streamline: initialised for Vulkan (the instance and device are made through sl.interposer.dll)");
    return sl;
}

PFN_vkGetInstanceProcAddr Rhi::Vulkan::Streamline::GetInstanceProcAddr() const { return m_state->get_instance_proc; }

void Rhi::Vulkan::Streamline::DeviceReady(VkPhysicalDevice adapter)
{
    State& s = *m_state;
    Streamline* sl = this;
    sl::AdapterInfo info{};
    info.vkPhysicalDevice = adapter;
    const sl::Result dlss = s.is_supported(sl::kFeatureDLSS, info);
    sl->m_dlss = dlss == sl::Result::eOk;
    const sl::Result dlss_rr = s.is_supported(sl::kFeatureDLSS_RR, info);
    sl->m_dlss_rr = dlss_rr == sl::Result::eOk;
    // Reflex and PC Latency: their functions once the device is set; slReflexSetOptions must
    // be called once even with Reflex off.
    void* fn = nullptr;
    if (s.is_supported(sl::kFeaturePCL, info) == sl::Result::eOk &&
        s.feature_function(sl::kFeaturePCL, "slPCLSetMarker", fn) == sl::Result::eOk && fn != nullptr)
        s.pcl_marker = reinterpret_cast<PFun_slPCLSetMarker*>(fn), sl->m_pcl = true;
    const sl::Result reflex = s.is_supported(sl::kFeatureReflex, info);
    if (reflex == sl::Result::eOk && s.feature_function(sl::kFeatureReflex, "slReflexSleep", fn) == sl::Result::eOk && fn != nullptr)
    {
        s.reflex_sleep = reinterpret_cast<PFun_slReflexSleep*>(fn);
        void* set = nullptr;
        void* get = nullptr;
        if (s.feature_function(sl::kFeatureReflex, "slReflexSetOptions", set) == sl::Result::eOk && set != nullptr &&
            s.feature_function(sl::kFeatureReflex, "slReflexGetState", get) == sl::Result::eOk && get != nullptr)
        {
            s.reflex_set_options = reinterpret_cast<PFun_slReflexSetOptions*>(set);
            s.reflex_get_state = reinterpret_cast<PFun_slReflexGetState*>(get);
            sl->m_reflex = s.reflex_set_options(sl::ReflexOptions{}) == sl::Result::eOk; // mode off until SetReflexMode
            sl::ReflexState state{};
            if (reinterpret_cast<PFun_slReflexGetState*>(get)(state) == sl::Result::eOk)
                sl->m_reflex_low_latency = state.lowLatencyAvailable;
        }
    }
    LOG_GPU(INFO, "Streamline: Reflex %s (Low Latency %s), PC Latency markers %s", sl->m_reflex ? "loaded" : "unavailable",
            sl->m_reflex_low_latency ? "available" : "unavailable", sl->m_pcl ? "on" : "off");
    if (reflex != sl::Result::eOk)
        LOG_GPU(INFO, "Streamline: Reflex not supported (%s)", ResultName(reflex));
    sl::FeatureVersion version{};
    if (sl->m_dlss && s.feature_version(sl::kFeatureDLSS, version) == sl::Result::eOk)
        LOG_GPU(INFO, "Streamline %u.%u.%u: DLSS Super Resolution %u.%u.%u available", version.versionSL.major,
                version.versionSL.minor, version.versionSL.build, version.versionNGX.major, version.versionNGX.minor,
                version.versionNGX.build);
    else
        LOG_GPU(INFO, "Streamline: DLSS Super Resolution unavailable on this GPU (%s)", ResultName(dlss));
    if (sl->m_dlss_rr && s.feature_version(sl::kFeatureDLSS_RR, version) == sl::Result::eOk)
        LOG_GPU(INFO, "Streamline: DLSS Ray Reconstruction %u.%u.%u available", version.versionNGX.major, version.versionNGX.minor,
                version.versionNGX.build);
    else
        LOG_GPU(INFO, "Streamline: DLSS Ray Reconstruction unavailable (%s)", ResultName(dlss_rr));
}

Rhi::Vulkan::Streamline::~Streamline()
{
    if (m_state != nullptr && m_state->initialised)
    {
        if (const sl::Result r = m_state->shutdown(); r != sl::Result::eOk)
            LOG_GPU(WARN, "Streamline: slShutdown failed (%s)", ResultName(r));
    }
    // VERIFIED_NOOP: sl.interposer.dll stays loaded until the process exits; Streamline's own
    // threads and plugin DLLs may outlive slShutdown's return.
}

void Rhi::Vulkan::Streamline::SetReflexMode(LowLatencyMode mode)
{
    if (!m_reflex)
        return; // VERIFIED_NOOP: the Reflex plugin did not load (logged at start)
    sl::ReflexOptions options{};
    options.mode = mode == LowLatencyMode::On      ? sl::ReflexMode::eLowLatency
                   : mode == LowLatencyMode::Boost ? sl::ReflexMode::eLowLatencyWithBoost
                                                   : sl::ReflexMode::eOff;
    const sl::Result r = m_state->reflex_set_options(options);
    if (r != sl::Result::eOk)
        LOG_GPU(WARN, "Reflex: slReflexSetOptions failed (%s)", ResultName(r));
    else
        LOG_GPU(INFO, "Reflex: %s", mode == LowLatencyMode::On ? "On" : mode == LowLatencyMode::Boost ? "On + Boost" : "Off");
}

void Rhi::Vulkan::Streamline::Sleep(uint64_t frame)
{
    if (!m_reflex)
        return; // VERIFIED_NOOP: the Reflex plugin did not load (logged at start)
    sl::FrameToken* token = m_state->Token(frame);
    const sl::Result r = token != nullptr ? m_state->reflex_sleep(*token) : sl::Result::eErrorInvalidParameter;
    if (r != sl::Result::eOk && m_state->failures++ < 8)
        LOG_GPU(WARN, "Reflex: slReflexSleep failed (%s)", ResultName(r));
    // Every 3000 frames, the driver's latency report (NVAPI's timestamps, in microseconds):
    // simulation start to the end of the GPU's rendering, averaged over the reported frames.
    if (frame % 3000 == 0 && m_state->reflex_get_state != nullptr)
    {
        static sl::ReflexState state; // large; this thread only
        state = sl::ReflexState{};
        if (m_state->reflex_get_state(state) == sl::Result::eOk && state.latencyReportAvailable)
        {
            double sum = 0, gpu = 0;
            uint32_t n = 0;
            for (const sl::ReflexReport& f : state.frameReport)
                if (f.simStartTime != 0 && f.gpuRenderEndTime > f.simStartTime)
                    sum += double(f.gpuRenderEndTime - f.simStartTime), gpu += f.gpuFrameTimeUs, n++;
            if (n != 0)
                LOG_GPU(INFO, "Reflex: frame %llu, simulation start to GPU end %.1f ms, GPU frame %.1f ms (mean of %u frames)",
                        static_cast<unsigned long long>(frame), sum / n / 1000.0, gpu / n / 1000.0, n);
        }
    }
}

void Rhi::Vulkan::Streamline::Mark(LatencyMarker marker, uint64_t frame)
{
    if (!m_pcl)
        return; // VERIFIED_NOOP: the PC Latency plugin did not load (logged at start)
    static constexpr sl::PCLMarker kMarkers[] = {sl::PCLMarker::eSimulationStart,   sl::PCLMarker::eSimulationEnd,
                                                 sl::PCLMarker::eRenderSubmitStart, sl::PCLMarker::eRenderSubmitEnd,
                                                 sl::PCLMarker::ePresentStart,      sl::PCLMarker::ePresentEnd};
    sl::FrameToken* token = m_state->Token(frame);
    const sl::Result r = token != nullptr ? m_state->pcl_marker(kMarkers[size_t(marker)], *token) : sl::Result::eErrorInvalidParameter;
    if (r != sl::Result::eOk && m_state->failures++ < 8)
        LOG_GPU(WARN, "Reflex: slPCLSetMarker %u failed (%s)", unsigned(marker), ResultName(r));
}

namespace
{
    // DLSS Super Resolution, or with rr DLSS Ray Reconstruction (sl.dlss_d, nvngx_dlssd.dll):
    // the same modes and inputs, plus the guides and the camera's view matrices.
    // A tagged image: VkImage, its memory and view, the layout it is in when DLSS runs.
    sl::Resource Image(const Rhi::Vulkan::UpscaleImage& i, VkImageLayout layout)
    {
        sl::Resource r(sl::ResourceType::eTex2d, reinterpret_cast<void*>(i.image), reinterpret_cast<void*>(i.memory),
                       reinterpret_cast<void*>(i.view), uint32_t(layout));
        r.width = i.width;
        r.height = i.height;
        r.nativeFormat = uint32_t(i.format);
        r.mipLevels = 1;
        r.arrayLayers = 1;
        r.flags = 0;
        r.usage = uint32_t(i.usage);
        return r;
    }

    class DlssUpscaler final : public Rhi::Vulkan::UpscalerBackend
    {
    public:
        DlssUpscaler(Rhi::Vulkan::Streamline::State& s, bool rr) : m_s(s), m_feature(rr ? sl::kFeatureDLSS_RR : sl::kFeatureDLSS)
        {
            ray_reconstruction = rr;
        }

        ~DlssUpscaler() override
        {
            // The owner waited for the GPU before destroying this.
            if (m_allocated)
                m_s.free_resources(m_feature, m_viewport);
        }

        bool Init(const Rhi::UpscalerDesc& desc)
        {
            if (ray_reconstruction)
                return InitRayReconstruction(desc);
            void* fn = nullptr;
            if (m_s.feature_function(sl::kFeatureDLSS, "slDLSSSetOptions", fn) != sl::Result::eOk || fn == nullptr)
            {
                LOG_GPU(ERROR, "DLSS: slDLSSSetOptions unavailable");
                return false;
            }
            auto set_options = reinterpret_cast<PFun_slDLSSSetOptions*>(fn);
            fn = nullptr;
            if (m_s.feature_function(sl::kFeatureDLSS, "slDLSSGetOptimalSettings", fn) != sl::Result::eOk || fn == nullptr)
            {
                LOG_GPU(ERROR, "DLSS: slDLSSGetOptimalSettings unavailable");
                return false;
            }
            auto get_optimal = reinterpret_cast<PFun_slDLSSGetOptimalSettings*>(fn);
            sl::DLSSOptions options{};
            // DLSS's modes of the same names; Native is DLAA.
            const char* mode_name = "DLAA";
            switch (desc.quality)
            {
            case Rhi::UpscalerQuality::Quality:
                options.mode = sl::DLSSMode::eMaxQuality, mode_name = "Quality";
                break;
            case Rhi::UpscalerQuality::Balanced:
                options.mode = sl::DLSSMode::eBalanced, mode_name = "Balanced";
                break;
            case Rhi::UpscalerQuality::Performance:
                options.mode = sl::DLSSMode::eMaxPerformance, mode_name = "Performance";
                break;
            case Rhi::UpscalerQuality::UltraPerformance:
                options.mode = sl::DLSSMode::eUltraPerformance, mode_name = "Ultra Performance";
                break;
            default:
                options.mode = sl::DLSSMode::eDLAA;
                break;
            }
            options.outputWidth = desc.display_width;
            options.outputHeight = desc.display_height;
            options.colorBuffersHDR = sl::Boolean::eFalse; // the title's 8-bit picture
            options.useAutoExposure = sl::Boolean::eFalse;
            // The render size DLSS asks for in this mode.
            sl::DLSSOptimalSettings optimal{};
            if (const sl::Result r = get_optimal(options, optimal); r != sl::Result::eOk || optimal.optimalRenderWidth == 0 ||
                                                                    optimal.optimalRenderHeight == 0)
            {
                LOG_GPU(ERROR, "DLSS: no render size for the %s mode (%s)", mode_name, ResultName(r));
                return false;
            }
            render_size[0] = optimal.optimalRenderWidth;
            render_size[1] = optimal.optimalRenderHeight;
            min_render_size[0] = optimal.renderWidthMin; // DLSS's dynamic resolution range for the mode
            min_render_size[1] = optimal.renderHeightMin;
            if (const sl::Result r = set_options(m_viewport, options); r != sl::Result::eOk)
            {
                LOG_GPU(ERROR, "DLSS: slDLSSSetOptions failed (%s)", ResultName(r));
                return false;
            }
            sl::FeatureVersion version{};
            char name[48];
            if (m_s.feature_version(sl::kFeatureDLSS, version) == sl::Result::eOk)
                snprintf(name, sizeof(name), "NVIDIA DLSS %u.%u.%u", version.versionNGX.major, version.versionNGX.minor,
                         version.versionNGX.build);
            else
                snprintf(name, sizeof(name), "NVIDIA DLSS");
            m_name = name;
            LOG_GPU(INFO, "DLSS: %s (%s), render %ux%u, output %ux%u", m_name.c_str(),
                    mode_name, render_size[0], render_size[1],
                    desc.display_width, desc.display_height);
            return true;
        }

        bool InitRayReconstruction(const Rhi::UpscalerDesc& desc)
        {
            void* set = nullptr;
            void* get = nullptr;
            if (m_s.feature_function(sl::kFeatureDLSS_RR, "slDLSSDSetOptions", set) != sl::Result::eOk || set == nullptr ||
                m_s.feature_function(sl::kFeatureDLSS_RR, "slDLSSDGetOptimalSettings", get) != sl::Result::eOk || get == nullptr)
            {
                LOG_GPU(ERROR, "DLSS Ray Reconstruction: its functions are unavailable");
                return false;
            }
            m_rr_set_options = reinterpret_cast<PFun_slDLSSDSetOptions*>(set);
            const char* mode_name = "DLAA";
            switch (desc.quality)
            {
            case Rhi::UpscalerQuality::Quality:
                m_rr_options.mode = sl::DLSSMode::eMaxQuality, mode_name = "Quality";
                break;
            case Rhi::UpscalerQuality::Balanced:
                m_rr_options.mode = sl::DLSSMode::eBalanced, mode_name = "Balanced";
                break;
            case Rhi::UpscalerQuality::Performance:
                m_rr_options.mode = sl::DLSSMode::eMaxPerformance, mode_name = "Performance";
                break;
            case Rhi::UpscalerQuality::UltraPerformance:
                m_rr_options.mode = sl::DLSSMode::eUltraPerformance, mode_name = "Ultra Performance";
                break;
            default:
                m_rr_options.mode = sl::DLSSMode::eDLAA;
                break;
            }
            m_rr_options.outputWidth = desc.display_width;
            m_rr_options.outputHeight = desc.display_height;
            m_rr_options.colorBuffersHDR = sl::Boolean::eFalse; // the title's 8-bit picture
            m_rr_options.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;
            sl::DLSSDOptimalSettings optimal{};
            if (const sl::Result r = reinterpret_cast<PFun_slDLSSDGetOptimalSettings*>(get)(m_rr_options, optimal);
                r != sl::Result::eOk || optimal.optimalRenderWidth == 0 || optimal.optimalRenderHeight == 0)
            {
                LOG_GPU(ERROR, "DLSS Ray Reconstruction: no render size for the %s mode (%s)", mode_name, ResultName(r));
                return false;
            }
            render_size[0] = optimal.optimalRenderWidth;
            render_size[1] = optimal.optimalRenderHeight;
            min_render_size[0] = optimal.renderWidthMin;
            min_render_size[1] = optimal.renderHeightMin;
            sl::FeatureVersion version{};
            char name[64];
            if (m_s.feature_version(sl::kFeatureDLSS_RR, version) == sl::Result::eOk)
                snprintf(name, sizeof(name), "NVIDIA DLSS Ray Reconstruction %u.%u.%u", version.versionNGX.major, version.versionNGX.minor,
                         version.versionNGX.build);
            else
                snprintf(name, sizeof(name), "NVIDIA DLSS Ray Reconstruction");
            m_name = name;
            LOG_GPU(INFO, "DLSS: %s (%s), render %ux%u, output %ux%u", m_name.c_str(), mode_name, render_size[0], render_size[1],
                    desc.display_width, desc.display_height);
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(VkCommandBuffer cb, const Rhi::Vulkan::UpscaleResources& r, const Rhi::UpscaleParams& p) override
        {
            sl::FrameToken* token = m_s.Token(p.frame);
            if (token == nullptr)
                return Fail("slGetNewFrameToken failed");

            static const Rhi::UpscaleCamera kNoCamera = []
            {
                Rhi::UpscaleCamera c;
                for (int i = 0; i < 4; ++i)
                    c.view_to_clip[i * 5] = c.clip_to_view[i * 5] = c.clip_to_prev_clip[i * 5] = c.prev_clip_to_clip[i * 5] = 1.0f;
                c.right[0] = c.up[1] = c.forward[2] = 1.0f;
                return c;
            }();
            const Rhi::UpscaleCamera& cam = p.camera != nullptr ? *p.camera : kNoCamera;
            sl::Constants c{};
            Transpose(cam.view_to_clip, c.cameraViewToClip);
            Transpose(cam.clip_to_view, c.clipToCameraView);
            Transpose(kNoCamera.view_to_clip, c.clipToLensClip); // no lens distortion: identity
            Transpose(cam.clip_to_prev_clip, c.clipToPrevClip);
            Transpose(cam.prev_clip_to_clip, c.prevClipToClip);
            // The offset the projection moves the picture by, in pixels (+x right, +y down),
            // as for FSR and XeSS.
            c.jitterOffset = sl::float2(p.jitter[0], p.jitter[1]);
            // Pixel motion vectors, previous - current: normalised by the render size.
            c.mvecScale = sl::float2(1.0f / float(p.render_width), 1.0f / float(p.render_height));
            c.cameraPinholeOffset = sl::float2(0.0f, 0.0f);
            c.cameraPos = sl::float3(cam.position[0], cam.position[1], cam.position[2]);
            c.cameraUp = sl::float3(cam.up[0], cam.up[1], cam.up[2]);
            c.cameraRight = sl::float3(cam.right[0], cam.right[1], cam.right[2]);
            c.cameraFwd = sl::float3(cam.forward[0], cam.forward[1], cam.forward[2]);
            c.cameraNear = p.near_plane;
            c.cameraFar = 100000.0f; // the projection's far plane is at infinity
            c.cameraFOV = p.fov_y;
            c.cameraAspectRatio = float(p.render_width) / float(p.render_height);
            c.depthInverted = sl::Boolean::eFalse;
            c.cameraMotionIncluded = sl::Boolean::eTrue;
            c.motionVectors3D = sl::Boolean::eFalse;
            c.reset = p.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
            c.orthographicProjection = sl::Boolean::eFalse;
            c.motionVectorsDilated = sl::Boolean::eFalse;
            c.motionVectorsJittered = sl::Boolean::eFalse;
            if (const sl::Result rc = m_s.set_constants(c, *token, m_viewport); rc != sl::Result::eOk)
                return Fail("slSetConstants failed", rc);
            if (ray_reconstruction)
            {
                // The camera's view each frame (Streamline's matrices take row vectors): world to
                // view has the view axes as columns and the eye's offsets in its last row.
                const float* axes[3] = {cam.right, cam.up, cam.forward};
                float to_view[4][4] = {}, to_world[4][4] = {};
                for (int i = 0; i < 3; i++)
                {
                    float eye = 0.0f;
                    for (int k = 0; k < 3; k++)
                    {
                        to_view[k][i] = axes[i][k];
                        to_world[i][k] = axes[i][k];
                        eye += cam.position[k] * axes[i][k];
                    }
                    to_view[3][i] = -eye;
                    to_world[3][i] = cam.position[i];
                }
                to_view[3][3] = to_world[3][3] = 1.0f;
                for (uint32_t row = 0; row < 4; row++)
                {
                    m_rr_options.worldToCameraView.setRow(row, sl::float4(to_view[row][0], to_view[row][1], to_view[row][2], to_view[row][3]));
                    m_rr_options.cameraViewToWorld.setRow(row, sl::float4(to_world[row][0], to_world[row][1], to_world[row][2], to_world[row][3]));
                }
                if (const sl::Result rc = m_rr_set_options(m_viewport, m_rr_options); rc != sl::Result::eOk)
                    return Fail("slDLSSDSetOptions failed", rc);
            }

            // The layouts of vulkan_upscalers.h.
            constexpr VkImageLayout read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            sl::Resource colour = Image(r.colour, read);
            sl::Resource depth = Image(r.depth, read);
            sl::Resource motion = Image(r.motion, read);
            sl::Resource output = Image(r.output, VK_IMAGE_LAYOUT_GENERAL);
            sl::Resource albedo = Image(r.diffuse_albedo, read);
            sl::Resource specular = Image(r.specular_albedo, read);
            sl::Resource normal = Image(r.normal_roughness, read);
            sl::Resource hit_distance = Image(r.specular_hit_distance, read);
            // Evaluated right after tagging, on the same command list: no copies needed.
            constexpr auto valid = sl::ResourceLifecycle::eValidUntilEvaluate;
            const sl::ResourceTag tags[] = {
                sl::ResourceTag(&colour, sl::kBufferTypeScalingInputColor, valid),
                sl::ResourceTag(&depth, sl::kBufferTypeDepth, valid),
                sl::ResourceTag(&motion, sl::kBufferTypeMotionVectors, valid),
                sl::ResourceTag(&output, sl::kBufferTypeScalingOutputColor, valid),
                sl::ResourceTag(&albedo, sl::kBufferTypeAlbedo, valid),
                sl::ResourceTag(&specular, sl::kBufferTypeSpecularAlbedo, valid),
                sl::ResourceTag(&normal, sl::kBufferTypeNormalRoughness, valid),
                // Optional, last: path tracing's specular hit distance.
                sl::ResourceTag(&hit_distance, sl::kBufferTypeSpecularHitDistance, valid),
            };
            const uint32_t tag_count = !ray_reconstruction                ? 4u
                                       : r.specular_hit_distance.image != VK_NULL_HANDLE ? uint32_t(std::size(tags))
                                                                            : uint32_t(std::size(tags)) - 1;
            auto* command_buffer = reinterpret_cast<sl::CommandBuffer*>(cb);
            if (const sl::Result rc = m_s.set_tags(*token, m_viewport, tags, tag_count, command_buffer); rc != sl::Result::eOk)
                return Fail("slSetTagForFrame failed", rc);
            const sl::BaseStructure* inputs[] = {&m_viewport};
            if (const sl::Result rc = m_s.evaluate(m_feature, *token, inputs, uint32_t(std::size(inputs)), command_buffer);
                rc != sl::Result::eOk)
                return Fail("slEvaluateFeature failed", rc);
            m_allocated = true;
            return true;
        }

    private:
        bool Fail(const char* what, sl::Result r = sl::Result::eErrorInvalidParameter)
        {
            if (m_failures++ < 8)
                LOG_GPU(ERROR, "DLSS: %s (%s)", what, ResultName(r));
            return false;
        }

        Rhi::Vulkan::Streamline::State& m_s;
        const sl::Feature m_feature;
        sl::DLSSDOptions m_rr_options{};
        PFun_slDLSSDSetOptions* m_rr_set_options = nullptr;
        sl::ViewportHandle m_viewport{uint32_t(0)};
        std::string m_name;
        bool m_allocated = false;
        uint32_t m_failures = 0;
    };
}

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc)
{
    if (streamline == nullptr || !streamline->DlssSupported())
    {
        LOG_GPU(WARN, "DLSS: unavailable (needs a GeForce RTX GPU and Streamline; see the Streamline lines above)");
        return nullptr;
    }
    const bool rr = desc.ray_reconstruction && streamline->RayReconstructionSupported();
    if (desc.ray_reconstruction && !rr)
        LOG_GPU(INFO, "DLSS: Ray Reconstruction unavailable on this GPU or driver; Super Resolution instead");
    auto upscaler = std::make_unique<DlssUpscaler>(*streamline->m_state, rr);
    if (!upscaler->Init(desc))
    {
        if (!rr)
            return nullptr;
        LOG_GPU(WARN, "DLSS: Ray Reconstruction did not start; Super Resolution instead");
        upscaler = std::make_unique<DlssUpscaler>(*streamline->m_state, false);
        if (!upscaler->Init(desc))
            return nullptr;
    }
    return upscaler;
}

#else

struct Rhi::Vulkan::Streamline::State
{
};

std::unique_ptr<Rhi::Vulkan::Streamline> Rhi::Vulkan::Streamline::Create()
{
    LOG_GPU(INFO, "Streamline: this build has no Streamline SDK for Vulkan (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

Rhi::Vulkan::Streamline::~Streamline() = default;

PFN_vkGetInstanceProcAddr Rhi::Vulkan::Streamline::GetInstanceProcAddr() const { return nullptr; }

void Rhi::Vulkan::Streamline::DeviceReady(VkPhysicalDevice adapter)
{
    (void)adapter; // VERIFIED_NOOP: never created without the SDK
}

void Rhi::Vulkan::Streamline::SetReflexMode(LowLatencyMode mode)
{
    (void)mode; // VERIFIED_NOOP: never created without the SDK
}

void Rhi::Vulkan::Streamline::Sleep(uint64_t frame)
{
    (void)frame; // VERIFIED_NOOP: never created without the SDK
}

void Rhi::Vulkan::Streamline::Mark(LatencyMarker marker, uint64_t frame)
{
    (void)marker, (void)frame; // VERIFIED_NOOP: never created without the SDK
}

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc)
{
    (void)streamline, (void)desc;
    LOG_GPU(WARN, "DLSS: this build has no Streamline SDK for Vulkan (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

#endif

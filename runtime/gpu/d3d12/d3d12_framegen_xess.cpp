// Intel XeSS Frame Generation (XeSS-FG) with Intel Xe Low Latency (XeLL), from the Intel XeSS
// SDK v3.0.2, pinned and fetched by tools/fetch_sdks.py into runtime/thirdparty/xess/ (Intel
// Simplified Software License; docs/third-party-licenses.md).
//
// libxess_fg.dll and libxell.dll are loaded at run time from the executable's folder. XeSS-FG
// runs on Intel Arc and on any other DirectX 12 GPU with Shader Model 6.4 (one generated frame
// per rendered one there; on Intel GPUs up to the number the SDK reports). It needs XeLL: XeLL
// replaces Reflex / Anti-Lag 2 while XeSS-FG runs (its sleep at the start of each frame's
// simulation, its markers with the same frame IDs as the presents). Its proxy swap chain makes
// the native one for the window, presents the generated frames from a thread of its own and
// paces them. Built only when CMake finds the files (DOWNPOUR_HAS_XESS_FG).
//
// The UI: composition on, in the "back buffer + HUD-less" mode: the HUD-less colour is
// interpolated and the UI is taken from the back buffer where it differs, so the HUD is not
// warped. Every input is tagged "valid only now" (XeSS-FG copies it on the frame's list): the
// scene buffers and the HUD-less texture are rewritten by the next frame before its present.

#include "d3d12_frame_generation.h"
#include "log.h"
#include "port_config.h"

#if DOWNPOUR_HAS_XESS_FG

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <xess_fg/xefg_swapchain.h>
#include <xess_fg/xefg_swapchain_d3d12.h>
#include <xess_fg/xefg_swapchain_debug.h>
#include <xell/xell.h>
#include <xell/xell_d3d12.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <type_traits>

namespace
{
    void FgLog(const char* message, xefg_swapchain_logging_level_t level, void*)
    {
        if (level == XEFG_SWAPCHAIN_LOGGING_LEVEL_ERROR)
            LOG_GPU(ERROR, "XeSS Frame Generation: %s", message != nullptr ? message : "");
        else if (level == XEFG_SWAPCHAIN_LOGGING_LEVEL_WARNING)
            LOG_GPU(WARN, "XeSS Frame Generation: %s", message != nullptr ? message : "");
    }
    void XellLog(const char* message, xell_logging_level_t level)
    {
        if (level == XELL_LOGGING_LEVEL_ERROR)
            LOG_GPU(ERROR, "XeLL: %s", message != nullptr ? message : "");
        else if (level == XELL_LOGGING_LEVEL_WARNING)
            LOG_GPU(WARN, "XeLL: %s", message != nullptr ? message : "");
    }

    // The two DLLs' entry points.
    struct Api
    {
        HMODULE fg = nullptr, xell = nullptr;
        decltype(&xefgSwapChainGetVersion) get_version = nullptr;
        decltype(&xefgSwapChainD3D12CreateContext) create = nullptr;
        decltype(&xefgSwapChainD3D12GetProperties) get_properties = nullptr;
        decltype(&xefgSwapChainD3D12InitFromSwapChainDesc) init = nullptr;
        decltype(&xefgSwapChainD3D12GetSwapChainPtr) get_swap_chain = nullptr;
        decltype(&xefgSwapChainD3D12TagFrameResource) tag = nullptr;
        decltype(&xefgSwapChainTagFrameConstants) tag_constants = nullptr;
        decltype(&xefgSwapChainSetEnabled) set_enabled = nullptr;
        decltype(&xefgSwapChainSetPresentId) set_present_id = nullptr;
        decltype(&xefgSwapChainGetLastPresentStatus) present_status = nullptr;
        decltype(&xefgSwapChainSetLoggingCallback) set_log = nullptr;
        decltype(&xefgSwapChainDestroy) destroy = nullptr;
        decltype(&xefgSwapChainSetLatencyReduction) set_latency = nullptr;
        decltype(&xefgSwapChainSetUiCompositionState) set_ui = nullptr;
        decltype(&xefgSwapChainD3D12BuildPipelines) build = nullptr;
        decltype(&xefgSwapChainEnableDebugFeature) debug_feature = nullptr;
        decltype(&xellD3D12CreateContext) xell_create = nullptr;
        decltype(&xellDestroyContext) xell_destroy = nullptr;
        decltype(&xellSetSleepMode) xell_sleep_mode = nullptr;
        decltype(&xellSleep) xell_sleep = nullptr;
        decltype(&xellAddMarkerData) xell_marker = nullptr;
        decltype(&xellSetLoggingCallback) xell_set_log = nullptr;
        decltype(&xellGetFramesReports) xell_reports = nullptr;

        ~Api()
        {
            if (fg != nullptr)
                FreeLibrary(fg);
            if (xell != nullptr)
                FreeLibrary(xell);
        }

        bool Load(std::string& error)
        {
            constexpr DWORD kFlags = LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
            fg = LoadLibraryExW(L"libxess_fg.dll", nullptr, kFlags);
            xell = LoadLibraryExW(L"libxell.dll", nullptr, kFlags);
            if (fg == nullptr || xell == nullptr)
            {
                error = std::string(fg == nullptr ? "libxess_fg.dll" : "libxell.dll") +
                        " not found next to the executable (run tools/fetch_sdks.py and rebuild)";
                return false;
            }
            bool ok = true;
            auto get = [&](HMODULE m, auto& fn, const char* name) {
                fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(reinterpret_cast<void*>(GetProcAddress(m, name)));
                if (fn == nullptr)
                {
                    ok = false;
                    error = std::string("missing export ") + name;
                }
            };
            get(fg, get_version, "xefgSwapChainGetVersion");
            get(fg, create, "xefgSwapChainD3D12CreateContext");
            get(fg, get_properties, "xefgSwapChainD3D12GetProperties");
            get(fg, init, "xefgSwapChainD3D12InitFromSwapChainDesc");
            get(fg, get_swap_chain, "xefgSwapChainD3D12GetSwapChainPtr");
            get(fg, tag, "xefgSwapChainD3D12TagFrameResource");
            get(fg, tag_constants, "xefgSwapChainTagFrameConstants");
            get(fg, set_enabled, "xefgSwapChainSetEnabled");
            get(fg, set_present_id, "xefgSwapChainSetPresentId");
            get(fg, present_status, "xefgSwapChainGetLastPresentStatus");
            // Optional (--fg-generated-only only).
            debug_feature = reinterpret_cast<decltype(debug_feature)>(reinterpret_cast<void*>(GetProcAddress(fg, "xefgSwapChainEnableDebugFeature")));
            get(fg, set_log, "xefgSwapChainSetLoggingCallback");
            get(fg, destroy, "xefgSwapChainDestroy");
            get(fg, set_latency, "xefgSwapChainSetLatencyReduction");
            get(fg, set_ui, "xefgSwapChainSetUiCompositionState");
            get(fg, build, "xefgSwapChainD3D12BuildPipelines");
            get(xell, xell_create, "xellD3D12CreateContext");
            get(xell, xell_destroy, "xellDestroyContext");
            get(xell, xell_sleep_mode, "xellSetSleepMode");
            get(xell, xell_sleep, "xellSleep");
            get(xell, xell_marker, "xellAddMarkerData");
            get(xell, xell_set_log, "xellSetLoggingCallback");
            get(xell, xell_reports, "xellGetFramesReports");
            return ok;
        }
    };

    // The view and projection as XeSS-FG takes them: row-major for row vectors (DirectXMath's
    // convention). Ours are for column vectors (Rhi::UpscaleCamera): transposed, and the view
    // made from the camera's axes and position as for DLSS Ray Reconstruction.
    void Matrices(const Rhi::UpscaleCamera& cam, float (&view)[16], float (&projection)[16])
    {
        const float* axes[3] = {cam.right, cam.up, cam.forward};
        std::memset(view, 0, sizeof(view));
        for (int i = 0; i < 3; i++)
        {
            float eye = 0.0f;
            for (int k = 0; k < 3; k++)
            {
                view[k * 4 + i] = axes[i][k];
                eye += cam.position[k] * axes[i][k];
            }
            view[12 + i] = -eye;
        }
        view[15] = 1.0f;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                projection[r * 4 + c] = cam.view_to_clip[c * 4 + r];
    }

    class XessFrameGen final : public Rhi::D3D12::FrameGenBackend
    {
    public:
        // After the swap chain was released (Shutdown, then the device's last reference):
        // XeSS-FG's context, then XeLL's.
        ~XessFrameGen() override
        {
            if (m_context != nullptr)
            {
                if (const xefg_swapchain_result_t r = m_api.destroy(m_context); r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
                    LOG_GPU(ERROR, "XeSS Frame Generation: destroying the context failed (%d)", int(r));
            }
            if (m_xell != nullptr)
                m_api.xell_destroy(m_xell);
        }

        bool Init(ID3D12Device* device, ID3D12CommandQueue* queue, uint32_t factor, std::string& error)
        {
            if (!m_api.Load(error))
                return false;
            m_queue = queue;
            if (const xell_result_t r = m_api.xell_create(device, &m_xell); r != XELL_RESULT_SUCCESS)
            {
                error = "XeLL refused the device (" + std::to_string(int(r)) + ")";
                m_xell = nullptr;
                return false;
            }
            m_api.xell_set_log(m_xell, XELL_LOGGING_LEVEL_WARNING, XellLog);
            xell_sleep_params_t sleep{};
            sleep.bLowLatencyMode = 1;
            if (const xell_result_t r = m_api.xell_sleep_mode(m_xell, &sleep); r != XELL_RESULT_SUCCESS)
            {
                error = "XeLL low latency mode refused (" + std::to_string(int(r)) + ")";
                return false;
            }
            if (const xefg_swapchain_result_t r = m_api.create(device, &m_context); r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
            {
                error = "XeSS Frame Generation refused the device (" + std::to_string(int(r)) + ")";
                m_context = nullptr;
                return false;
            }
            m_api.set_log(m_context, XEFG_SWAPCHAIN_LOGGING_LEVEL_WARNING, FgLog, nullptr);
            if (const xefg_swapchain_result_t r = m_api.set_latency(m_context, m_xell); r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
            {
                error = "XeSS Frame Generation did not take the XeLL context (" + std::to_string(int(r)) + ")";
                return false;
            }
            // Its pipelines, built in the background now rather than at the first frame
            // (the PSO pre-build for this SDK: docs/phase4-modern.md).
            m_api.build(m_context, nullptr, 0, XEFG_SWAPCHAIN_INIT_FLAG_NONE);
            m_factor = std::max(2u, factor);
            xefg_swapchain_version_t v{};
            m_api.get_version(&v);
            char name[64];
            snprintf(name, sizeof(name), "Intel XeSS Frame Generation %u.%u.%u", v.major, v.minor, v.patch);
            m_name = name;
            return true;
        }

        const std::string& Name() const override { return m_name; }
        uint32_t Factor() const override { return m_factor; }

        bool CreateSwapChain(const Rhi::D3D12::FrameGenSwapChainDesc& desc, IDXGISwapChain4** out) override
        {
            xefg_swapchain_d3d12_init_params_t params{};
            params.initFlags = XEFG_SWAPCHAIN_INIT_FLAG_NONE; // depth 0 near .. 1 far; pixel motion vectors without jitter
            params.maxInterpolatedFrames = m_factor - 1;
            params.uiMode = XEFG_SWAPCHAIN_UI_MODE_BACKBUFFER_HUDLESS;
            xefg_swapchain_properties_t props{};
            if (m_api.get_properties(m_context, &params, desc.desc->Width, desc.desc->Height, desc.desc->Format, &props) ==
                    XEFG_SWAPCHAIN_RESULT_SUCCESS &&
                props.maxSupportedInterpolations + 1 < m_factor)
            {
                LOG_GPU(WARN, "XeSS Frame Generation: %ux asked for, this GPU allows %ux", m_factor, props.maxSupportedInterpolations + 1);
                m_factor = props.maxSupportedInterpolations + 1;
                params.maxInterpolatedFrames = m_factor - 1;
            }
            if (const xefg_swapchain_result_t r =
                    m_api.init(m_context, reinterpret_cast<HWND>(desc.hwnd), desc.desc, nullptr, desc.queue, desc.factory, &params);
                r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
            {
                LOG_GPU(ERROR, "XeSS Frame Generation: creating the proxy swap chain failed (%d)", int(r));
                return false;
            }
            IDXGISwapChain4* swap_chain = nullptr;
            if (const xefg_swapchain_result_t r = m_api.get_swap_chain(m_context, __uuidof(IDXGISwapChain4), reinterpret_cast<void**>(&swap_chain));
                r != XEFG_SWAPCHAIN_RESULT_SUCCESS || swap_chain == nullptr)
            {
                LOG_GPU(ERROR, "XeSS Frame Generation: no proxy swap chain (%d)", int(r));
                return false;
            }
            m_api.set_ui(m_context, XEFG_SWAPCHAIN_UI_COMPOSITION_STATE_ENABLED);
            if (Port::FrameGenGeneratedOnly() && m_api.debug_feature != nullptr) // --fg-generated-only (testing)
                m_api.debug_feature(m_context, XEFG_SWAPCHAIN_DEBUG_FEATURE_SHOW_ONLY_INTERPOLATION, 1, nullptr);
            LOG_GPU(INFO, "XeSS Frame Generation: %s, %ux (%u generated per rendered frame), UI composition from the HUD-less colour, with XeLL",
                    m_name.c_str(), m_factor, m_factor - 1);
            *out = swap_chain;
            return true;
        }

        bool Frame(ID3D12GraphicsCommandList* list, const Rhi::D3D12::FrameGenFrame* frame, uint64_t present_id) override
        {
            const bool enabled = frame != nullptr;
            if (enabled != m_enabled)
            {
                if (const xefg_swapchain_result_t r = m_api.set_enabled(m_context, enabled ? 1u : 0u); r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
                    return Fail(enabled ? "enabling" : "pausing", r);
                m_enabled = enabled;
            }
            if (!enabled)
                return true;
            const uint32_t id = uint32_t(present_id);
            const Rhi::FrameGenInputs& in = *frame->inputs;
            constexpr D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            auto tag = [&](xefg_swapchain_resource_type_t type, ID3D12Resource* resource, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
                xefg_swapchain_d3d12_resource_data_t d{};
                d.type = type;
                d.validity = XEFG_SWAPCHAIN_RV_ONLY_NOW;
                d.resourceBase = {x, y};
                d.resourceSize = {w, h};
                d.pResource = resource;
                d.incomingState = read;
                return m_api.tag(m_context, list, id, &d);
            };
            xefg_swapchain_result_t r = tag(XEFG_SWAPCHAIN_RES_DEPTH, frame->depth, 0, 0, in.render_width, in.render_height);
            if (r == XEFG_SWAPCHAIN_RESULT_SUCCESS)
                r = tag(XEFG_SWAPCHAIN_RES_MOTION_VECTOR, frame->motion, 0, 0, in.render_width, in.render_height);
            if (r == XEFG_SWAPCHAIN_RESULT_SUCCESS)
                r = tag(XEFG_SWAPCHAIN_RES_HUDLESS_COLOR, frame->hudless, frame->rect[0], frame->rect[1], frame->rect[2], frame->rect[3]);
            // The interpolation area within the back buffer (the black bars are copied).
            if (r == XEFG_SWAPCHAIN_RESULT_SUCCESS)
                r = tag(XEFG_SWAPCHAIN_RES_BACKBUFFER, nullptr, frame->rect[0], frame->rect[1], frame->rect[2], frame->rect[3]);
            if (r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
                return Fail("tagging the inputs", r);
            xefg_swapchain_frame_constant_data_t c{};
            if (in.camera != nullptr)
                Matrices(*in.camera, c.viewMatrix, c.projectionMatrix);
            c.jitterOffsetX = in.jitter[0];
            c.jitterOffsetY = in.jitter[1];
            c.motionVectorScaleX = 1.0f; // pixels, current to previous position
            c.motionVectorScaleY = 1.0f;
            c.resetHistory = in.reset ? 1u : 0u;
            c.frameRenderTime = in.frame_ms;
            if (const xefg_swapchain_result_t rc = m_api.tag_constants(m_context, id, &c); rc != XEFG_SWAPCHAIN_RESULT_SUCCESS)
                return Fail("tagging the constants", rc);
            if (m_frames++ == 0)
                LOG_GPU(INFO, "XeSS Frame Generation: first frame with inputs (VdSwap #%llu, render %ux%u, area %u,%u %ux%u)",
                        static_cast<unsigned long long>(in.frame), in.render_width, in.render_height, frame->rect[0], frame->rect[1],
                        frame->rect[2], frame->rect[3]);
            return true;
        }

        void BeforePresent(uint64_t present_id) override { m_api.set_present_id(m_context, uint32_t(present_id)); }

        bool TakeDisplayed(uint64_t& displayed) override
        {
            displayed = m_displayed;
            m_displayed = 0;
            return true;
        }

        // After each Present: how many frames it sent (the status of the last present).
        void AfterPresent()
        {
            xefg_swapchain_present_status_t status{};
            if (m_api.present_status(m_context, &status) == XEFG_SWAPCHAIN_RESULT_SUCCESS)
            {
                m_displayed += status.framesPresented;
                if (status.frameGenResult < 0 && m_status_failures++ < 8)
                    LOG_GPU(WARN, "XeSS Frame Generation: frame not generated (%d)", int(status.frameGenResult));
            }
        }

        void Shutdown() override
        {
            if (m_context != nullptr && m_enabled)
                m_api.set_enabled(m_context, 0);
            m_enabled = false;
        }

        bool OwnsLatency() const override { return true; }
        void LatencySleep(uint64_t frame) override { m_api.xell_sleep(m_xell, uint32_t(frame)); }
        void MarkLatency(Rhi::LatencyMarker marker, uint64_t frame) override
        {
            static constexpr xell_latency_marker_type_t kMarkers[] = {XELL_SIMULATION_START,   XELL_SIMULATION_END, XELL_RENDERSUBMIT_START,
                                                                      XELL_RENDERSUBMIT_END,   XELL_PRESENT_START,  XELL_PRESENT_END};
            m_api.xell_marker(m_xell, uint32_t(frame), kMarkers[size_t(marker)]);
            if (marker == Rhi::LatencyMarker::PresentEnd)
                AfterPresent();
        }

    private:
        bool Fail(const char* what, xefg_swapchain_result_t r)
        {
            if (m_failures++ < 8)
                LOG_GPU(ERROR, "XeSS Frame Generation: %s failed (%d)", what, int(r));
            return false;
        }

        Api m_api;
        xefg_swapchain_handle_t m_context = nullptr;
        xell_context_handle_t m_xell = nullptr;
        ID3D12CommandQueue* m_queue = nullptr;
        uint32_t m_factor = 2;
        bool m_enabled = false;
        std::string m_name = "Intel XeSS Frame Generation";
        uint64_t m_frames = 0, m_displayed = 0;
        uint32_t m_failures = 0, m_status_failures = 0;
    };
}

uint32_t Rhi::D3D12::XessFrameGenMax(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error)
{
    (void)queue;
    Api api;
    if (!api.Load(error))
        return 0;
    xefg_swapchain_handle_t context = nullptr;
    if (const xefg_swapchain_result_t r = api.create(device, &context); r != XEFG_SWAPCHAIN_RESULT_SUCCESS)
    {
        error = "XeSS Frame Generation is not supported on this GPU (" + std::to_string(int(r)) + ")";
        return 0;
    }
    xefg_swapchain_d3d12_init_params_t params{};
    params.maxInterpolatedFrames = XEFG_SWAPCHAIN_USE_MAX_SUPPORTED_INTERPOLATED_FRAMES;
    xefg_swapchain_properties_t props{};
    const xefg_swapchain_result_t r = api.get_properties(context, &params, 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM, &props);
    api.destroy(context);
    if (r != XEFG_SWAPCHAIN_RESULT_SUCCESS || props.maxSupportedInterpolations == 0)
    {
        error = "XeSS Frame Generation reports no generated frames on this GPU (" + std::to_string(int(r)) + ")";
        return 0;
    }
    return props.maxSupportedInterpolations + 1;
}

std::unique_ptr<Rhi::D3D12::FrameGenBackend> Rhi::D3D12::CreateXessFrameGen(ID3D12Device* device, ID3D12CommandQueue* queue,
                                                                            uint32_t factor, std::string& error)
{
    auto fg = std::make_unique<XessFrameGen>();
    if (!fg->Init(device, queue, factor, error))
        return nullptr;
    return fg;
}

#else

uint32_t Rhi::D3D12::XessFrameGenMax(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error)
{
    (void)device, (void)queue;
    error = "this build has no XeSS frame generation files (run tools/fetch_sdks.py, then reconfigure and rebuild)";
    return 0;
}

std::unique_ptr<Rhi::D3D12::FrameGenBackend> Rhi::D3D12::CreateXessFrameGen(ID3D12Device* device, ID3D12CommandQueue* queue,
                                                                            uint32_t factor, std::string& error)
{
    (void)device, (void)queue, (void)factor;
    error = "this build has no XeSS frame generation files";
    return nullptr;
}

#endif

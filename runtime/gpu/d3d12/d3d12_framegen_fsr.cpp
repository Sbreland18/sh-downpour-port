// AMD FSR Frame Generation through the AMD FSR SDK (FidelityFX API) v2.4.0, pinned and fetched
// by tools/fetch_sdks.py into runtime/thirdparty/fidelityfx/ (MIT; docs/third-party-licenses.md).
//
// The API loader (amd_fidelityfx_loader_dx12.dll) picks the frame generation in
// amd_fidelityfx_framegeneration_dx12.dll that the GPU runs: FSR Frame Generation 4.0 on AMD
// Radeon RX 9000 and later, FSR 3.1 Frame Generation elsewhere; one generated frame per
// rendered one. Its swap chain (the "frame interpolation swap chain", an IDXGISwapChain4 made
// for the window) calls back into the frame generation context during Present and paces the
// generated and rendered frames on two threads of its own. Built only when CMake finds the SDK
// files (DOWNPOUR_HAS_FSR_FG).

#include "d3d12_frame_generation.h"
#include "log.h"
#include "port_config.h"

#if DOWNPOUR_HAS_FSR_FG

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <dx12/ffx_api_dx12.h>
#include <ffx_framegeneration.h>
#include <dx12/ffx_api_framegeneration_dx12.h>

#include <algorithm>
#include <cfloat>
#include <string>

namespace
{
    void Message(uint32_t type, const wchar_t* message)
    {
        std::string text;
        for (const wchar_t* p = message; p != nullptr && *p != L'\0'; p++)
            text += *p < 128 ? char(*p) : '?';
        if (type == FFX_API_MESSAGE_TYPE_ERROR)
            LOG_GPU(ERROR, "FSR Frame Generation: %s", text.c_str());
        else
            LOG_GPU(WARN, "FSR Frame Generation: %s", text.c_str());
    }

    // The loader, from the executable's folder only (and System32 for its own imports).
    HMODULE LoadLoader(ffxFunctions& ffx, std::string& error)
    {
        HMODULE module = LoadLibraryExW(L"amd_fidelityfx_loader_dx12.dll", nullptr,
                                        LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr)
        {
            error = "amd_fidelityfx_loader_dx12.dll not found next to the executable (run tools/fetch_sdks.py and rebuild)";
            return nullptr;
        }
        ffxLoadFunctions(&ffx, module);
        if (ffx.CreateContext == nullptr || ffx.DestroyContext == nullptr || ffx.Configure == nullptr || ffx.Query == nullptr ||
            ffx.Dispatch == nullptr)
        {
            error = "the FSR API loader lacks its exports";
            FreeLibrary(module);
            return nullptr;
        }
        return module;
    }

    class FsrFrameGen final : public Rhi::D3D12::FrameGenBackend
    {
    public:
        ~FsrFrameGen() override
        {
            Shutdown();
            if (m_module != nullptr)
                FreeLibrary(m_module);
        }

        bool Init(ID3D12Device* device, uint32_t width, uint32_t height, uint32_t render_width, uint32_t render_height,
                  uint32_t back_format, bool hdr, std::string& error)
        {
            m_module = LoadLoader(m_ffx, error);
            if (m_module == nullptr)
                return false;
            m_device = device;
            m_width = width;
            m_height = height;
            m_back_format = back_format;
            m_hdr = hdr;
            m_max_render[0] = std::max(render_width, width);
            m_max_render[1] = std::max(render_height, height);
            return true;
        }

        const std::string& Name() const override { return m_name; }
        uint32_t Factor() const override { return 2; }

        bool CreateSwapChain(const Rhi::D3D12::FrameGenSwapChainDesc& desc, IDXGISwapChain4** out) override
        {
            ffxCreateContextDescFrameGenerationSwapChainVersionDX12 version{};
            version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
            version.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
            ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 create{};
            create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
            create.header.pNext = &version.header;
            IDXGISwapChain4* swap_chain = nullptr;
            create.swapchain = &swap_chain;
            create.hwnd = reinterpret_cast<HWND>(desc.hwnd);
            DXGI_SWAP_CHAIN_DESC1 sc = *desc.desc;
            create.desc = &sc;
            create.fullscreenDesc = nullptr; // windowed / borderless (SDL handles fullscreen)
            create.dxgiFactory = desc.factory;
            create.gameQueue = desc.queue;
            if (const ffxReturnCode_t rc = m_ffx.CreateContext(&m_swap_context, &create.header, nullptr);
                rc != FFX_API_RETURN_OK || swap_chain == nullptr)
            {
                LOG_GPU(ERROR, "FSR Frame Generation: creating the frame interpolation swap chain failed (%u)", rc);
                m_swap_context = nullptr;
                return false;
            }
            m_swap_chain = swap_chain; // the device holds the reference; this is for Configure
            if (!CreateContext())
            {
                DestroySwapContext();
                swap_chain->Release();
                m_swap_chain = nullptr;
                return false;
            }
            *out = swap_chain;
            return true;
        }

        bool Frame(ID3D12GraphicsCommandList* list, const Rhi::D3D12::FrameGenFrame* frame, uint64_t present_id) override
        {
            if (m_context == nullptr)
                return false;
            if (frame != nullptr && (frame->inputs->render_width > m_max_render[0] || frame->inputs->render_height > m_max_render[1]))
            {
                // A render size above the one the context was made for (an upscaler mode that
                // draws larger): a new context; generation starts afresh.
                m_max_render[0] = std::max(m_max_render[0], frame->inputs->render_width);
                m_max_render[1] = std::max(m_max_render[1], frame->inputs->render_height);
                DestroyContext();
                if (!CreateContext())
                    return false;
            }
            // Generation pauses on frames without the 3D scene; the frame after one starts afresh.
            const bool enabled = frame != nullptr;
            const bool reset = enabled && (!m_was_enabled || frame->inputs->reset);
            m_was_enabled = enabled;
            ffxConfigureDescFrameGeneration config{};
            config.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            config.swapChain = m_swap_chain;
            config.presentCallback = nullptr; // the swap chain composes the UI (from the HUD-less colour)
            config.frameGenerationCallback = &FsrFrameGen::Generate;
            config.frameGenerationCallbackUserContext = this;
            config.frameGenerationEnabled = enabled;
            config.allowAsyncWorkloads = false; // the game's queue; the swap chain presents on its own
            config.HUDLessColor = enabled ? ffxApiGetResourceDX12(frame->hudless, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ)
                                          : ffxApiGetResourceDX12(nullptr, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            config.flags = 0;
            config.onlyPresentGenerated = Port::FrameGenGeneratedOnly(); // --fg-generated-only (testing)
            if (enabled)
                config.generationRect = {int32_t(frame->rect[0]), int32_t(frame->rect[1]), int32_t(frame->rect[2]), int32_t(frame->rect[3])};
            else
                config.generationRect = {0, 0, int32_t(m_width), int32_t(m_height)};
            config.frameID = present_id;
            if (const ffxReturnCode_t rc = m_ffx.Configure(&m_context, &config.header); rc != FFX_API_RETURN_OK)
                return Fail("configure", rc);
            m_generation_rect = config.generationRect;
            if (!enabled)
                return true;

            const Rhi::FrameGenInputs& in = *frame->inputs;
            ffxDispatchDescFrameGenerationPrepareV2 prepare{};
            prepare.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
            prepare.frameID = present_id;
            prepare.flags = 0;
            prepare.commandList = list;
            prepare.renderSize = {in.render_width, in.render_height};
            // As for FSR upscaling (d3d12_upscaler_fsr.cpp): the offset the picture was drawn
            // with, in pixels; the motion vectors are in pixels already.
            prepare.jitterOffset = {in.jitter[0], in.jitter[1]};
            prepare.motionVectorScale = {1.0f, 1.0f};
            prepare.frameTimeDelta = in.frame_ms;
            prepare.reset = reset;
            prepare.cameraNear = in.near_plane;
            prepare.cameraFar = FLT_MAX;
            prepare.cameraFovAngleVertical = in.fov_y;
            prepare.viewSpaceToMetersFactor = 0.0f; // unknown: FSR's default
            prepare.depth = ffxApiGetResourceDX12(frame->depth, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            prepare.motionVectors = ffxApiGetResourceDX12(frame->motion, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            if (in.camera != nullptr)
                for (int k = 0; k < 3; k++)
                {
                    prepare.cameraPosition[k] = in.camera->position[k];
                    prepare.cameraUp[k] = in.camera->up[k];
                    prepare.cameraRight[k] = in.camera->right[k];
                    prepare.cameraForward[k] = in.camera->forward[k];
                }
            if (const ffxReturnCode_t rc = m_ffx.Dispatch(&m_context, &prepare.header); rc != FFX_API_RETURN_OK)
                return Fail("prepare", rc);
            if (m_frames++ == 0)
                LOG_GPU(INFO, "FSR Frame Generation: first frame with inputs (VdSwap #%llu, render %ux%u, generation area %u,%u %ux%u)",
                        static_cast<unsigned long long>(in.frame), in.render_width, in.render_height, frame->rect[0], frame->rect[1],
                        frame->rect[2], frame->rect[3]);
            return true;
        }

        void Shutdown() override
        {
            DestroyContext();
            DestroySwapContext();
            m_swap_chain = nullptr;
        }

    private:
        // The swap chain, during Present: the frame's generation work, recorded into its list.
        static ffxReturnCode_t Generate(ffxDispatchDescFrameGeneration* params, void* user)
        {
            auto* self = static_cast<FsrFrameGen*>(user);
            params->backbufferTransferFunction = self->m_hdr ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ : FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
            if (self->m_hdr)
                params->minMaxLuminance[0] = 0.0f, params->minMaxLuminance[1] = 10000.0f;
            const ffxReturnCode_t rc = self->m_ffx.Dispatch(&self->m_context, &params->header);
            if (rc != FFX_API_RETURN_OK && self->m_failures++ < 8)
                LOG_GPU(ERROR, "FSR Frame Generation: generating a frame failed (%u)", rc);
            else if (rc == FFX_API_RETURN_OK && self->m_generated++ == 0)
                LOG_GPU(INFO, "FSR Frame Generation: first generated frame (frame ID %llu)",
                        static_cast<unsigned long long>(params->frameID));
            return rc;
        }

        bool CreateContext()
        {
            ffxCreateBackendDX12Desc backend{};
            backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
            backend.device = m_device;
            ffxCreateContextDescFrameGenerationVersion version{};
            version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
            version.header.pNext = &backend.header;
            version.version = FFX_FRAMEGENERATION_VERSION;
            ffxCreateContextDescFrameGeneration create{};
            create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
            create.header.pNext = &version.header;
            // The title's projection: depth = 1 - near / z, 0 at the near plane, 1 at infinity.
            create.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE | (m_hdr ? FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE : 0u);
            create.displaySize = {m_width, m_height};
            create.maxRenderSize = {m_max_render[0], m_max_render[1]};
            create.backBufferFormat = ffxApiGetSurfaceFormatDX12(static_cast<DXGI_FORMAT>(m_back_format));
            if (const ffxReturnCode_t rc = m_ffx.CreateContext(&m_context, &create.header, nullptr); rc != FFX_API_RETURN_OK)
            {
                LOG_GPU(ERROR, "FSR Frame Generation: creating the frame generation context failed (%u)", rc);
                m_context = nullptr;
                return false;
            }
            ffxConfigureDescGlobalDebug debug{};
            debug.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG;
            debug.debugLevel = FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_WARNINGS;
            debug.fpMessage = Message;
            m_ffx.Configure(&m_context, &debug.header);
            ffxQueryGetProviderVersion provider{};
            provider.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
            if (m_ffx.Query(&m_context, &provider.header) == FFX_API_RETURN_OK && provider.versionName != nullptr)
                m_name = std::string("AMD FSR Frame Generation ") + provider.versionName;
            else
                m_name = "AMD FSR Frame Generation";
            m_was_enabled = false;
            LOG_GPU(INFO, "FSR Frame Generation: %s, display %ux%u, render up to %ux%u%s", m_name.c_str(), m_width, m_height,
                    m_max_render[0], m_max_render[1], m_hdr ? ", HDR10" : "");
            return true;
        }

        // Frame generation off on the swap chain (which waits for its presents in flight that
        // use the context), then the context.
        void DestroyContext()
        {
            if (m_context == nullptr)
                return;
            ffxConfigureDescFrameGeneration config{};
            config.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            config.swapChain = m_swap_chain;
            config.frameGenerationEnabled = false;
            config.presentCallback = nullptr;
            config.HUDLessColor = ffxApiGetResourceDX12(nullptr, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            config.generationRect = m_generation_rect;
            m_ffx.Configure(&m_context, &config.header);
            m_ffx.DestroyContext(&m_context, nullptr);
            m_context = nullptr;
        }

        void DestroySwapContext()
        {
            if (m_swap_context == nullptr)
                return;
            m_ffx.DestroyContext(&m_swap_context, nullptr);
            m_swap_context = nullptr;
        }

        bool Fail(const char* what, ffxReturnCode_t rc)
        {
            if (m_failures++ < 8)
                LOG_GPU(ERROR, "FSR Frame Generation: %s failed (%u)", what, rc);
            return false;
        }

        HMODULE m_module = nullptr;
        ffxFunctions m_ffx{};
        ffxContext m_swap_context = nullptr, m_context = nullptr;
        IDXGISwapChain4* m_swap_chain = nullptr; // not owned
        ID3D12Device* m_device = nullptr;
        uint32_t m_width = 0, m_height = 0, m_max_render[2] = {}, m_back_format = 0;
        bool m_hdr = false, m_was_enabled = false;
        FfxApiRect2D m_generation_rect{};
        std::string m_name = "AMD FSR Frame Generation";
        uint64_t m_frames = 0, m_generated = 0;
        uint32_t m_failures = 0;
    };
}

uint32_t Rhi::D3D12::FsrFrameGenMax(ID3D12Device* device, std::string& error)
{
    ffxFunctions ffx{};
    HMODULE module = LoadLoader(ffx, error);
    if (module == nullptr)
        return 0;
    // The frame generation versions the loader finds for this device (none: no
    // amd_fidelityfx_framegeneration_dx12.dll, or it refuses the GPU).
    uint64_t count = 0;
    ffxQueryDescGetVersions versions{};
    versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    versions.device = device;
    versions.outputCount = &count;
    const ffxReturnCode_t rc = ffx.Query(nullptr, &versions.header);
    uint64_t swap_count = 0;
    ffxQueryDescGetVersions swap_versions{};
    swap_versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    swap_versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
    swap_versions.device = device;
    swap_versions.outputCount = &swap_count;
    const ffxReturnCode_t swap_rc = ffx.Query(nullptr, &swap_versions.header);
    FreeLibrary(module);
    if (rc != FFX_API_RETURN_OK || count == 0 || swap_rc != FFX_API_RETURN_OK || swap_count == 0)
    {
        error = "no FSR frame generation for this GPU (amd_fidelityfx_framegeneration_dx12.dll missing or refused; query " +
                std::to_string(rc) + "/" + std::to_string(swap_rc) + ")";
        return 0;
    }
    return 2;
}

std::unique_ptr<Rhi::D3D12::FrameGenBackend> Rhi::D3D12::CreateFsrFrameGen(ID3D12Device* device, uint32_t factor, uint32_t width,
                                                                           uint32_t height, uint32_t render_width, uint32_t render_height,
                                                                           uint32_t back_format, bool hdr, std::string& error)
{
    if (factor > 2)
        LOG_GPU(WARN, "FSR Frame Generation: %ux asked for; FSR generates one frame per rendered one (2x)", factor);
    auto fg = std::make_unique<FsrFrameGen>();
    if (!fg->Init(device, width, height, render_width, render_height, back_format, hdr, error))
        return nullptr;
    return fg;
}

#else

uint32_t Rhi::D3D12::FsrFrameGenMax(ID3D12Device* device, std::string& error)
{
    (void)device;
    error = "this build has no FSR frame generation files (run tools/fetch_sdks.py, then reconfigure and rebuild)";
    return 0;
}

std::unique_ptr<Rhi::D3D12::FrameGenBackend> Rhi::D3D12::CreateFsrFrameGen(ID3D12Device* device, uint32_t factor, uint32_t width,
                                                                           uint32_t height, uint32_t render_width, uint32_t render_height,
                                                                           uint32_t back_format, bool hdr, std::string& error)
{
    (void)device, (void)factor, (void)width, (void)height, (void)render_width, (void)render_height, (void)back_format, (void)hdr;
    error = "this build has no FSR frame generation files";
    return nullptr;
}

#endif

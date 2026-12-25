// AMD FSR upscaling through the AMD FSR SDK (FidelityFX API) v2.4.0, pinned and fetched by
// tools/fetch_sdks.py into runtime/thirdparty/fidelityfx/ (MIT; docs/third-party-licenses.md).
//
// The API loader (amd_fidelityfx_loader_dx12.dll) is loaded at run time from the executable's
// folder, so the game starts without it; it picks the newest upscaler in
// amd_fidelityfx_upscaler_dx12.dll that the GPU runs (FSR 4 on the AMD GPUs that have it,
// FSR 3.1 elsewhere). Built only when CMake finds the SDK files (DOWNPOUR_HAS_FSR).

#include "d3d12_upscalers.h"
#include "log.h"

#if DOWNPOUR_HAS_FSR

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>

#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <dx12/ffx_api_dx12.h>
#include <ffx_upscale.h>

#include <algorithm>
#include <cfloat>
#include <string>

namespace
{
    // FSR's messages (errors and, with debug checking, warnings), into the GPU log.
    void Message(uint32_t type, const wchar_t* message)
    {
        std::string text;
        for (const wchar_t* p = message; p != nullptr && *p != L'\0'; p++)
            text += *p < 128 ? char(*p) : '?';
        if (type == FFX_API_MESSAGE_TYPE_ERROR)
            LOG_GPU(ERROR, "FSR: %s", text.c_str());
        else
            LOG_GPU(WARN, "FSR: %s", text.c_str());
    }

    class FsrUpscaler final : public Rhi::D3D12::UpscalerBackend
    {
    public:
        ~FsrUpscaler() override
        {
            if (m_context != nullptr)
                m_ffx.DestroyContext(&m_context, nullptr);
            if (m_module != nullptr)
                FreeLibrary(m_module);
        }

        bool Init(ID3D12Device* device, const Rhi::UpscalerDesc& desc)
        {
            // Only from the executable's folder (and System32 for its own imports), never the
            // current directory.
            m_module = LoadLibraryExW(L"amd_fidelityfx_loader_dx12.dll", nullptr,
                                      LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (m_module == nullptr)
            {
                LOG_GPU(WARN, "FSR: amd_fidelityfx_loader_dx12.dll not found next to the executable (error %lu); run tools/fetch_sdks.py and rebuild",
                        GetLastError());
                return false;
            }
            ffxLoadFunctions(&m_ffx, m_module);
            if (m_ffx.CreateContext == nullptr || m_ffx.DestroyContext == nullptr || m_ffx.Query == nullptr || m_ffx.Dispatch == nullptr)
            {
                LOG_GPU(ERROR, "FSR: the API loader lacks its exports");
                return false;
            }
            ffxCreateBackendDX12Desc backend{};
            backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
            backend.device = device;
            ffxCreateContextDescUpscale create{};
            create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
            create.header.pNext = &backend.header;
            // The title's projection: depth = 1 - near / z, 0 at the near plane, 1 at infinity.
            create.flags = FFX_UPSCALE_ENABLE_DEPTH_INFINITE;
            render_size[0] = desc.render_width;
            render_size[1] = desc.render_height;
            create.maxRenderSize = {desc.render_width, desc.render_height};
            // FSR takes any render size up to maxRenderSize; the lowest used is its Ultra
            // Performance ratio (3x per axis).
            min_render_size[0] = std::max(1u, (desc.display_width + 2) / 3);
            min_render_size[1] = std::max(1u, (desc.display_height + 2) / 3);
            create.maxUpscaleSize = {desc.display_width, desc.display_height};
            create.fpMessage = Message;
            if (const ffxReturnCode_t rc = m_ffx.CreateContext(&m_context, &create.header, nullptr); rc != FFX_API_RETURN_OK)
            {
                LOG_GPU(ERROR, "FSR: creating the upscaling context failed (%u)", rc);
                m_context = nullptr;
                return false;
            }
            ffxQueryGetProviderVersion version{};
            version.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
            if (m_ffx.Query(&m_context, &version.header) == FFX_API_RETURN_OK && version.versionName != nullptr)
                m_name = std::string("AMD FSR ") + version.versionName;
            else
                m_name = "AMD FSR";
            LOG_GPU(INFO, "FSR: %s, render %ux%u, output %ux%u", m_name.c_str(), desc.render_width, desc.render_height,
                    desc.display_width, desc.display_height);
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(ID3D12GraphicsCommandList* list, const Rhi::D3D12::UpscaleResources& r, const Rhi::UpscaleParams& p) override
        {
            ffxDispatchDescUpscale d{};
            d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
            d.commandList = list;
            d.color = ffxApiGetResourceDX12(r.colour, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.depth = ffxApiGetResourceDX12(r.depth, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.motionVectors = ffxApiGetResourceDX12(r.motion, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.exposure = ffxApiGetResourceDX12(nullptr, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.reactive = ffxApiGetResourceDX12(nullptr, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.transparencyAndComposition = ffxApiGetResourceDX12(nullptr, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.output = ffxApiGetResourceDX12(r.output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
            // FSR takes the offset the picture was drawn with, in pixels (+x right, +y down): the
            // FSR sample shifts its projection by (-2 jx / w, +2 jy / h) and passes (-jx, -jy).
            d.jitterOffset = {p.jitter[0], p.jitter[1]};
            d.motionVectorScale = {1.0f, 1.0f}; // already in pixels
            d.renderSize = {p.render_width, p.render_height};
            d.upscaleSize = {static_cast<uint32_t>(r.output->GetDesc().Width), r.output->GetDesc().Height};
            d.enableSharpening = p.sharpness > 0.0f;
            d.sharpness = p.sharpness;
            d.frameTimeDelta = p.frame_ms;
            d.preExposure = 1.0f;
            d.reset = p.reset;
            d.cameraNear = p.near_plane;
            d.cameraFar = FLT_MAX;
            d.cameraFovAngleVertical = p.fov_y;
            d.viewSpaceToMetersFactor = 0.0f; // unknown: FSR's default
            // The scene colour is the title's gamma-encoded 8-bit picture.
            d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
            if (const ffxReturnCode_t rc = m_ffx.Dispatch(&m_context, &d.header); rc != FFX_API_RETURN_OK)
            {
                if (m_failures++ < 8)
                    LOG_GPU(ERROR, "FSR: dispatch failed (%u)", rc);
                return false;
            }
            return true;
        }

    private:
        HMODULE m_module = nullptr;
        ffxFunctions m_ffx{};
        ffxContext m_context = nullptr;
        std::string m_name;
        uint32_t m_failures = 0;
    };
}

std::unique_ptr<Rhi::D3D12::UpscalerBackend> Rhi::D3D12::CreateFsrUpscaler(ID3D12Device* device, const UpscalerDesc& desc)
{
    auto upscaler = std::make_unique<FsrUpscaler>();
    if (!upscaler->Init(device, desc))
        return nullptr;
    return upscaler;
}

#else

std::unique_ptr<Rhi::D3D12::UpscalerBackend> Rhi::D3D12::CreateFsrUpscaler(ID3D12Device* device, const UpscalerDesc& desc)
{
    (void)device, (void)desc;
    LOG_GPU(WARN, "FSR: this build has no FSR SDK (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

#endif

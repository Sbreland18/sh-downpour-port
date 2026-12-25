// AMD FSR Ray Regeneration (the FSR SDK's denoiser, FidelityFX API) v2.4.0, pinned and fetched
// by tools/fetch_sdks.py into runtime/thirdparty/fidelityfx/ (MIT; docs/third-party-licenses.md).
//
// Through the same API loader as FSR upscaling (amd_fidelityfx_loader_dx12.dll, loaded at run
// time from the executable's folder), which finds the denoiser in
// amd_fidelityfx_denoiser_dx12.dll. AMD's guide (Kits/FidelityFX/docs/techniques/denoising.md,
// "Requirements") lists an AMD Radeon RX 9000 series GPU or later and Shader Model 6.6;
// elsewhere creating the context fails and the caller keeps NRD. Built only when CMake finds
// the SDK files (DOWNPOUR_HAS_FSR_DENOISER).

#include "d3d12_upscalers.h"
#include "log.h"

#if DOWNPOUR_HAS_FSR_DENOISER

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>

#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <dx12/ffx_api_dx12.h>
#include <ffx_denoiser.h>

#include <cstring>
#include <string>

namespace
{
    void Message(uint32_t type, const wchar_t* message)
    {
        std::string text;
        for (const wchar_t* p = message; p != nullptr && *p != L'\0'; p++)
            text += *p < 128 ? char(*p) : '?';
        if (type == FFX_API_MESSAGE_TYPE_ERROR)
            LOG_GPU(ERROR, "FSR Ray Regeneration: %s", text.c_str());
        else
            LOG_GPU(WARN, "FSR Ray Regeneration: %s", text.c_str());
    }

    void Matrix(FfxApiMatrix4x4& out, const float (&m)[16])
    {
        // The header's convention: column vectors stored column by column is a direct copy.
        static_assert(sizeof(FfxApiMatrix4x4) == sizeof(float) * 16);
        std::memcpy(&out, m, sizeof(out));
    }

    class FsrRayDenoiser final : public Rhi::D3D12::RayDenoiserBackend
    {
    public:
        ~FsrRayDenoiser() override
        {
            if (m_context != nullptr)
                m_ffx.DestroyContext(&m_context, nullptr);
            if (m_module != nullptr)
                FreeLibrary(m_module);
        }

        bool Init(ID3D12Device* device, const Rhi::RayDenoiserDesc& desc, std::string& error)
        {
            m_module = LoadLibraryExW(L"amd_fidelityfx_loader_dx12.dll", nullptr,
                                      LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (m_module == nullptr)
            {
                error = "amd_fidelityfx_loader_dx12.dll not found next to the executable (run tools/fetch_sdks.py and rebuild)";
                return false;
            }
            ffxLoadFunctions(&m_ffx, m_module);
            if (m_ffx.CreateContext == nullptr || m_ffx.DestroyContext == nullptr || m_ffx.Query == nullptr || m_ffx.Dispatch == nullptr)
            {
                error = "the API loader lacks its exports";
                return false;
            }
            ffxCreateBackendDX12Desc backend{};
            backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
            backend.device = device;
            ffxCreateContextDescDenoiser create{};
            create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER;
            create.header.pNext = &backend.header;
            create.version = FFX_DENOISER_VERSION;
            create.maxRenderSize = {desc.width, desc.height};
            m_specular = desc.specular;
            create.signalFlags = FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE | (m_specular ? FFX_DENOISER_SIGNAL_INDIRECT_SPECULAR : 0u);
            create.checkerboardSignalFlags = FFX_DENOISER_SIGNAL_NONE;
            create.flags = 0;
            if (const ffxReturnCode_t rc = m_ffx.CreateContext(&m_context, &create.header, nullptr); rc != FFX_API_RETURN_OK)
            {
                // The guide: where the hardware does not support it, creation returns an error.
                error = "creating the context failed (" + std::to_string(rc) +
                        "): it needs an AMD Radeon RX 9000 series GPU or later and a driver that has it";
                m_context = nullptr;
                return false;
            }
            ffxQueryGetProviderVersion version{};
            version.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
            if (m_ffx.Query(&m_context, &version.header) == FFX_API_RETURN_OK && version.versionName != nullptr)
                m_name = std::string("AMD FSR Ray Regeneration ") + version.versionName;
            else
                m_name = "AMD FSR Ray Regeneration";
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(ID3D12GraphicsCommandList* list, const Resources& r, const Rhi::RayDenoiseParams& p) override
        {
            constexpr uint32_t read = FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ, write = FFX_API_RESOURCE_STATE_UNORDERED_ACCESS;
            ffxDispatchDescDenoiser d{};
            d.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER;
            d.commandList = list;
            d.linearDepth = ffxApiGetResourceDX12(r.linear_depth, read);
            d.motionVectors = ffxApiGetResourceDX12(r.motion, read);
            d.normals = ffxApiGetResourceDX12(r.normals, read);
            d.diffuseAlbedo = ffxApiGetResourceDX12(r.diffuse_albedo, read);
            d.specularAlbedo = ffxApiGetResourceDX12(m_specular ? r.specular_albedo : nullptr, read);
            d.motionVectorScale = {1.0f, 1.0f, 1.0f}; // uv and depth deltas as the header defines them
            d.jitterOffsets = {p.jitter[0], p.jitter[1]};
            d.cameraPositionDelta = {p.camera_delta[0], p.camera_delta[1], p.camera_delta[2]};
            Matrix(d.view, p.world_to_view);
            Matrix(d.projection, p.view_to_clip);
            d.linearDepthBounds = {p.depth_min, p.depth_max};
            d.renderSize = {static_cast<uint32_t>(r.diffuse->GetDesc().Width), r.diffuse->GetDesc().Height};
            d.frameIndex = p.frame;
            // Default albedo encoding: sqrt (RayDenoiseParams).
            d.flags = p.reset ? FFX_DENOISER_DISPATCH_RESET : 0u;
            ffxDispatchDescDenoiserIndirectDiffuse diffuse{};
            diffuse.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER_INDIRECT_DIFFUSE;
            diffuse.signal.input = ffxApiGetResourceDX12(r.diffuse, read);
            diffuse.signal.output = ffxApiGetResourceDX12(r.diffuse_out, write);
            d.header.pNext = &diffuse.header;
            ffxDispatchDescDenoiserIndirectSpecular specular{};
            if (m_specular)
            {
                specular.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER_INDIRECT_SPECULAR;
                specular.signal.input = ffxApiGetResourceDX12(r.specular, read);
                specular.signal.output = ffxApiGetResourceDX12(r.specular_out, write);
                diffuse.header.pNext = &specular.header;
            }
            if (const ffxReturnCode_t rc = m_ffx.Dispatch(&m_context, &d.header); rc != FFX_API_RETURN_OK)
            {
                if (m_failures++ < 8)
                    LOG_GPU(ERROR, "FSR Ray Regeneration: dispatch failed (%u)", rc);
                return false;
            }
            return true;
        }

    private:
        HMODULE m_module = nullptr;
        ffxFunctions m_ffx{};
        ffxContext m_context = nullptr;
        std::string m_name;
        bool m_specular = false;
        uint32_t m_failures = 0;
    };
}

std::unique_ptr<Rhi::D3D12::RayDenoiserBackend> Rhi::D3D12::CreateFsrRayDenoiser(ID3D12Device* device, const RayDenoiserDesc& desc,
                                                                                  std::string& error)
{
    auto denoiser = std::make_unique<FsrRayDenoiser>();
    if (!denoiser->Init(device, desc, error))
        return nullptr;
    return denoiser;
}

#else

std::unique_ptr<Rhi::D3D12::RayDenoiserBackend> Rhi::D3D12::CreateFsrRayDenoiser(ID3D12Device* device, const RayDenoiserDesc& desc,
                                                                                  std::string& error)
{
    (void)device, (void)desc;
    error = "this build has no FSR SDK denoiser files (run tools/fetch_sdks.py, then reconfigure and rebuild)";
    return nullptr;
}

#endif

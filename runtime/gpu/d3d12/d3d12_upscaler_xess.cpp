// Intel XeSS Super Resolution through the XeSS SDK v3.0.2, pinned and fetched by
// tools/fetch_sdks.py into runtime/thirdparty/xess/ (Intel Simplified Software License;
// docs/third-party-licenses.md).
//
// libxess.dll is loaded at run time from the executable's folder, so the game starts without
// it. It runs on any Shader Model 6.4 GPU: XMX on Intel Arc, DP4a elsewhere. Built only when
// CMake finds the SDK files (DOWNPOUR_HAS_XESS).

#include "d3d12_upscalers.h"
#include "log.h"

#if DOWNPOUR_HAS_XESS

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>

#include <xess/xess.h>
#include <xess/xess_d3d12.h>

#include <cstdio>
#include <string>

namespace
{
    // XeSS's messages (may come from its own threads), into the GPU log.
    void Message(const char* message, xess_logging_level_t level)
    {
        if (level >= XESS_LOGGING_LEVEL_ERROR)
            LOG_GPU(ERROR, "XeSS: %s", message);
        else if (level == XESS_LOGGING_LEVEL_WARNING)
            LOG_GPU(WARN, "XeSS: %s", message);
    }

    class XessUpscaler final : public Rhi::D3D12::UpscalerBackend
    {
    public:
        ~XessUpscaler() override
        {
            if (m_context != nullptr && m_destroy != nullptr)
                m_destroy(m_context);
            if (m_module != nullptr)
                FreeLibrary(m_module);
        }

        bool Init(ID3D12Device* device, const Rhi::UpscalerDesc& desc)
        {
            m_module = LoadLibraryExW(L"libxess.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (m_module == nullptr)
            {
                LOG_GPU(WARN, "XeSS: libxess.dll not found next to the executable (error %lu); run tools/fetch_sdks.py and rebuild",
                        GetLastError());
                return false;
            }
            auto get_version = Load<decltype(&xessGetVersion)>("xessGetVersion");
            auto create = Load<decltype(&xessD3D12CreateContext)>("xessD3D12CreateContext");
            auto build = Load<decltype(&xessD3D12BuildPipelines)>("xessD3D12BuildPipelines");
            auto init = Load<decltype(&xessD3D12Init)>("xessD3D12Init");
            auto set_log = Load<decltype(&xessSetLoggingCallback)>("xessSetLoggingCallback");
            auto optimal = Load<decltype(&xessGetOptimalInputResolution)>("xessGetOptimalInputResolution");
            m_execute = Load<decltype(&xessD3D12Execute)>("xessD3D12Execute");
            m_destroy = Load<decltype(&xessDestroyContext)>("xessDestroyContext");
            if (get_version == nullptr || create == nullptr || build == nullptr || init == nullptr || set_log == nullptr ||
                optimal == nullptr || m_execute == nullptr || m_destroy == nullptr)
            {
                LOG_GPU(ERROR, "XeSS: libxess.dll lacks its exports");
                return false;
            }
            xess_version_t version{};
            get_version(&version);
            char name[48];
            snprintf(name, sizeof(name), "Intel XeSS %u.%u.%u", version.major, version.minor, version.patch);
            m_name = name;
            if (const xess_result_t rc = create(device, &m_context); rc != XESS_RESULT_SUCCESS)
            {
                LOG_GPU(ERROR, "XeSS: creating the context failed (%d)", int(rc));
                m_context = nullptr;
                return false;
            }
            set_log(m_context, XESS_LOGGING_LEVEL_WARNING, Message);
            // The scene colour is linear and above 1 in places, without an exposure value; depth is not inverted; motion
            // vectors are at render resolution, in pixels, without jitter (the defaults).
            const uint32_t flags = XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE;
            build(m_context, nullptr, false, flags); // starts compiling; Init waits for it
            xess_d3d12_init_params_t params{};
            params.outputResolution = {desc.display_width, desc.display_height};
            // XeSS's modes of the same names; since XeSS 1.3 their ratios are its own (Quality
            // 1.7, Balanced 2, Performance 2.3, Ultra Performance 3; xess.h), so the render size
            // is the one XeSS asks for.
            switch (desc.quality)
            {
            case Rhi::UpscalerQuality::Quality:
                params.qualitySetting = XESS_QUALITY_SETTING_QUALITY;
                break;
            case Rhi::UpscalerQuality::Balanced:
                params.qualitySetting = XESS_QUALITY_SETTING_BALANCED;
                break;
            case Rhi::UpscalerQuality::Performance:
                params.qualitySetting = XESS_QUALITY_SETTING_PERFORMANCE;
                break;
            case Rhi::UpscalerQuality::UltraPerformance:
                params.qualitySetting = XESS_QUALITY_SETTING_ULTRA_PERFORMANCE;
                break;
            default:
                params.qualitySetting = XESS_QUALITY_SETTING_AA;
                break;
            }
            xess_2d_t best{}, smallest{}, largest{};
            if (const xess_result_t rc = optimal(m_context, &params.outputResolution, params.qualitySetting, &best, &smallest, &largest);
                rc != XESS_RESULT_SUCCESS || best.x == 0 || best.y == 0)
            {
                LOG_GPU(ERROR, "XeSS: no input resolution for quality setting %d (%d)", int(params.qualitySetting), int(rc));
                return false;
            }
            render_size[0] = best.x;
            render_size[1] = best.y;
            min_render_size[0] = smallest.x; // XeSS's dynamic resolution range for the mode
            min_render_size[1] = smallest.y;
            params.initFlags = flags;
            if (const xess_result_t rc = init(m_context, &params); rc < XESS_RESULT_SUCCESS)
            {
                LOG_GPU(ERROR, "XeSS: initialisation failed (%d)", int(rc));
                return false;
            }
            else if (rc != XESS_RESULT_SUCCESS)
                LOG_GPU(WARN, "XeSS: initialisation warning %d (1: missing folder, 2: old driver)", int(rc));
            LOG_GPU(INFO, "XeSS: %s, render %ux%u, output %ux%u", m_name.c_str(), render_size[0], render_size[1],
                    desc.display_width, desc.display_height);
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(ID3D12GraphicsCommandList* list, const Rhi::D3D12::UpscaleResources& r, const Rhi::UpscaleParams& p) override
        {
            xess_d3d12_execute_params_t e{};
            e.pColorTexture = r.colour;
            e.pVelocityTexture = r.motion;
            e.pDepthTexture = r.depth;
            e.pOutputTexture = r.output;
            // XeSS takes the offset its projection shear moves the picture by, in pixels (+x
            // right, +y down; xess_sr_developer_guide "Jitter"): the offset as drawn.
            e.jitterOffsetX = p.jitter[0];
            e.jitterOffsetY = p.jitter[1];
            e.exposureScale = 1.0f;
            e.resetHistory = p.reset ? 1u : 0u;
            e.inputWidth = p.render_width;
            e.inputHeight = p.render_height;
            if (const xess_result_t rc = m_execute(m_context, list, &e); rc < XESS_RESULT_SUCCESS)
            {
                if (m_failures++ < 8)
                    LOG_GPU(ERROR, "XeSS: execute failed (%d)", int(rc));
                return false;
            }
            return true;
        }

    private:
        template <typename F> F Load(const char* name) { return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m_module, name))); }

        HMODULE m_module = nullptr;
        xess_context_handle_t m_context = nullptr;
        decltype(&xessD3D12Execute) m_execute = nullptr;
        decltype(&xessDestroyContext) m_destroy = nullptr;
        std::string m_name;
        uint32_t m_failures = 0;
    };
}

std::unique_ptr<Rhi::D3D12::UpscalerBackend> Rhi::D3D12::CreateXessUpscaler(ID3D12Device* device, const UpscalerDesc& desc)
{
    auto upscaler = std::make_unique<XessUpscaler>();
    if (!upscaler->Init(device, desc))
        return nullptr;
    return upscaler;
}

#else

std::unique_ptr<Rhi::D3D12::UpscalerBackend> Rhi::D3D12::CreateXessUpscaler(ID3D12Device* device, const UpscalerDesc& desc)
{
    (void)device, (void)desc;
    LOG_GPU(WARN, "XeSS: this build has no XeSS SDK (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

#endif

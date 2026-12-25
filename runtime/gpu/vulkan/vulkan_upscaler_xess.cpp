// Intel XeSS Super Resolution on the Vulkan backend, through the XeSS SDK v3.0.2's Vulkan entry
// points in libxess.dll (pinned and fetched by tools/fetch_sdks.py into runtime/thirdparty/xess/;
// Intel Simplified Software License; docs/third-party-licenses.md). As d3d12_upscaler_xess.cpp,
// with the Vulkan backend.
//
// libxess.dll is loaded at run time from the executable's folder, once per process: XeSS names
// instance and device extensions and device features that must be enabled when those are made
// (XessInstanceExtensions, XessDeviceExtensions, XessDeviceFeatures), before any context.
// Built only when CMake finds the SDK's Vulkan header (DOWNPOUR_HAS_XESS_VK).

#include "vulkan_upscalers.h"
#include "vulkan_xess.h"
#include "log.h"

#if DOWNPOUR_HAS_XESS_VK

#include <xess/xess.h>
#include <xess/xess_vk.h>

#include <cstdio>
#include <string>

namespace
{
    // libxess.dll, loaded on first use and kept for the process; nullptr without it (logged once).
    HMODULE Module()
    {
        static HMODULE module = [] {
            HMODULE m = LoadLibraryExW(L"libxess.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (m == nullptr)
                LOG_GPU(WARN, "XeSS: libxess.dll not found next to the executable (error %lu); run tools/fetch_sdks.py and rebuild",
                        GetLastError());
            return m;
        }();
        return module;
    }

    template <typename F> F Load(const char* name)
    {
        HMODULE m = Module();
        return m != nullptr ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
    }

    // XeSS's messages (may come from its own threads), into the GPU log.
    void Message(const char* message, xess_logging_level_t level)
    {
        if (level >= XESS_LOGGING_LEVEL_ERROR)
            LOG_GPU(ERROR, "XeSS: %s", message);
        else if (level == XESS_LOGGING_LEVEL_WARNING)
            LOG_GPU(WARN, "XeSS: %s", message);
    }

    xess_vk_image_view_info View(const Rhi::Vulkan::UpscaleImage& image)
    {
        xess_vk_image_view_info v{};
        v.imageView = image.view;
        v.image = image.image;
        v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        v.format = image.format;
        v.width = image.width;
        v.height = image.height;
        return v;
    }

    class XessUpscaler final : public Rhi::Vulkan::UpscalerBackend
    {
    public:
        ~XessUpscaler() override
        {
            if (m_context != nullptr && m_destroy != nullptr)
                m_destroy(m_context);
        }

        bool Init(const Rhi::Vulkan::DeviceInfo& device, const Rhi::UpscalerDesc& desc)
        {
            if (!Rhi::Vulkan::XessEnabled())
            {
                LOG_GPU(WARN, "XeSS: not available on this Vulkan device (its extensions or features were not enabled; see above)");
                return false;
            }
            auto get_version = Load<decltype(&xessGetVersion)>("xessGetVersion");
            auto create = Load<decltype(&xessVKCreateContext)>("xessVKCreateContext");
            auto build = Load<decltype(&xessVKBuildPipelines)>("xessVKBuildPipelines");
            auto init = Load<decltype(&xessVKInit)>("xessVKInit");
            auto set_log = Load<decltype(&xessSetLoggingCallback)>("xessSetLoggingCallback");
            auto optimal = Load<decltype(&xessGetOptimalInputResolution)>("xessGetOptimalInputResolution");
            m_execute = Load<decltype(&xessVKExecute)>("xessVKExecute");
            m_destroy = Load<decltype(&xessDestroyContext)>("xessDestroyContext");
            if (get_version == nullptr || create == nullptr || build == nullptr || init == nullptr || set_log == nullptr ||
                optimal == nullptr || m_execute == nullptr || m_destroy == nullptr)
            {
                LOG_GPU(ERROR, "XeSS: libxess.dll lacks its Vulkan exports");
                return false;
            }
            xess_version_t version{};
            get_version(&version);
            char name[48];
            snprintf(name, sizeof(name), "Intel XeSS %u.%u.%u", version.major, version.minor, version.patch);
            m_name = name;
            if (const xess_result_t rc = create(device.instance, device.adapter, device.device, &m_context); rc != XESS_RESULT_SUCCESS)
            {
                LOG_GPU(ERROR, "XeSS: creating the Vulkan context failed (%d)", int(rc));
                m_context = nullptr;
                return false;
            }
            set_log(m_context, XESS_LOGGING_LEVEL_WARNING, Message);
            // As on D3D12: linear scene colour without an exposure value, depth not inverted, motion at render resolution in
            // pixels without jitter (the defaults).
            const uint32_t flags = XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE;
            build(m_context, VK_NULL_HANDLE, false, flags); // starts compiling; Init waits for it
            xess_vk_init_params_t params{};
            params.outputResolution = {desc.display_width, desc.display_height};
            switch (desc.quality) // XeSS's modes of the same names (its own ratios; see the D3D12 backend's)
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
            min_render_size[0] = smallest.x;
            min_render_size[1] = smallest.y;
            params.initFlags = flags;
            if (const xess_result_t rc = init(m_context, &params); rc < XESS_RESULT_SUCCESS)
            {
                LOG_GPU(ERROR, "XeSS: Vulkan initialisation failed (%d)", int(rc));
                return false;
            }
            else if (rc != XESS_RESULT_SUCCESS)
                LOG_GPU(WARN, "XeSS: initialisation warning %d (1: missing folder, 2: old driver)", int(rc));
            LOG_GPU(INFO, "XeSS: %s (Vulkan), render %ux%u, output %ux%u", m_name.c_str(), render_size[0], render_size[1],
                    desc.display_width, desc.display_height);
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(VkCommandBuffer cb, const Rhi::Vulkan::UpscaleResources& r, const Rhi::UpscaleParams& p) override
        {
            xess_vk_execute_params_t e{};
            e.colorTexture = View(r.colour);
            e.velocityTexture = View(r.motion);
            e.depthTexture = View(r.depth);
            e.outputTexture = View(r.output);
            // As on D3D12: the offset as drawn, in pixels (+x right, +y down).
            e.jitterOffsetX = p.jitter[0];
            e.jitterOffsetY = p.jitter[1];
            e.exposureScale = 1.0f;
            e.resetHistory = p.reset ? 1u : 0u;
            e.inputWidth = p.render_width;
            e.inputHeight = p.render_height;
            if (const xess_result_t rc = m_execute(m_context, cb, &e); rc < XESS_RESULT_SUCCESS)
            {
                if (m_failures++ < 8)
                    LOG_GPU(ERROR, "XeSS: execute failed (%d)", int(rc));
                return false;
            }
            return true;
        }

    private:
        xess_context_handle_t m_context = nullptr;
        decltype(&xessVKExecute) m_execute = nullptr;
        decltype(&xessDestroyContext) m_destroy = nullptr;
        std::string m_name;
        uint32_t m_failures = 0;
    };

    bool g_enabled = false; // the device was made with everything XeSS asked for (XessSetEnabled)
}

bool Rhi::Vulkan::XessInstanceExtensions(std::vector<const char*>& extensions, uint32_t& min_api)
{
    auto get = Load<decltype(&xessVKGetRequiredInstanceExtensions)>("xessVKGetRequiredInstanceExtensions");
    if (get == nullptr)
        return false;
    uint32_t count = 0;
    const char* const* names = nullptr;
    if (get(&count, &names, &min_api) != XESS_RESULT_SUCCESS)
        return false;
    extensions.assign(names, names + count);
    return true;
}

bool Rhi::Vulkan::XessDeviceExtensions(VkInstance instance, VkPhysicalDevice adapter, std::vector<const char*>& extensions)
{
    auto get = Load<decltype(&xessVKGetRequiredDeviceExtensions)>("xessVKGetRequiredDeviceExtensions");
    if (get == nullptr)
        return false;
    uint32_t count = 0;
    const char* const* names = nullptr;
    if (get(instance, adapter, &count, &names) != XESS_RESULT_SUCCESS)
        return false;
    extensions.assign(names, names + count);
    return true;
}

bool Rhi::Vulkan::XessDeviceFeatures(VkInstance instance, VkPhysicalDevice adapter, void** chain)
{
    auto get = Load<decltype(&xessVKGetRequiredDeviceFeatures)>("xessVKGetRequiredDeviceFeatures");
    return get != nullptr && get(instance, adapter, chain) == XESS_RESULT_SUCCESS;
}

void Rhi::Vulkan::XessSetEnabled(bool enabled) { g_enabled = enabled; }
bool Rhi::Vulkan::XessEnabled() { return g_enabled; }

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateXessUpscaler(const DeviceInfo& device, const UpscalerDesc& desc)
{
    auto upscaler = std::make_unique<XessUpscaler>();
    if (!upscaler->Init(device, desc))
        return nullptr;
    return upscaler;
}

#else

bool Rhi::Vulkan::XessInstanceExtensions(std::vector<const char*>& extensions, uint32_t& min_api)
{
    (void)extensions, (void)min_api;
    return false; // VERIFIED_NOOP: no XeSS SDK in this build (CreateXessUpscaler logs that)
}
bool Rhi::Vulkan::XessDeviceExtensions(VkInstance instance, VkPhysicalDevice adapter, std::vector<const char*>& extensions)
{
    (void)instance, (void)adapter, (void)extensions;
    return false; // VERIFIED_NOOP: as above
}
bool Rhi::Vulkan::XessDeviceFeatures(VkInstance instance, VkPhysicalDevice adapter, void** chain)
{
    (void)instance, (void)adapter, (void)chain;
    return false; // VERIFIED_NOOP: as above
}
void Rhi::Vulkan::XessSetEnabled(bool enabled) { (void)enabled; } // VERIFIED_NOOP: as above
bool Rhi::Vulkan::XessEnabled() { return false; }

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateXessUpscaler(const DeviceInfo& device, const UpscalerDesc& desc)
{
    (void)device, (void)desc;
    LOG_GPU(WARN, "XeSS: this build has no XeSS SDK for Vulkan (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

#endif

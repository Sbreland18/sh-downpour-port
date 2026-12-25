// AMD FSR upscaling on the Vulkan backend, through the AMD FSR SDK (FidelityFX API) v2.4.0's
// Vulkan loader, pinned and fetched by tools/fetch_sdks.py into runtime/thirdparty/fidelityfx/
// (MIT; docs/third-party-licenses.md). As d3d12_upscaler_fsr.cpp, with the Vulkan backend.
//
// amd_fidelityfx_loader_vk.dll is loaded at run time from the executable's folder, so the game
// starts without it; it picks the newest upscaler in amd_fidelityfx_upscaler_vk.dll that the GPU
// runs. Built only when CMake finds the SDK's Vulkan files (DOWNPOUR_HAS_FSR_VK).

#include "vulkan_upscalers.h"
#include "log.h"

#if DOWNPOUR_HAS_FSR_VK

#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <vk/ffx_api_vk.h>
#include <ffx_upscale.h>

#include <algorithm>
#include <cfloat>
#include <string>

namespace
{
    using Rhi::Vulkan::VkStruct;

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

    // An image as FFX describes it; state: FFX's for the layout the image is in on entry.
    FfxApiResource Resource(const Rhi::Vulkan::UpscaleImage& image, uint32_t state)
    {
        if (image.image == VK_NULL_HANDLE)
            return ffxApiGetResourceVK(nullptr, FfxApiResourceDescription{}, state);
        VkImageCreateInfo ci = VkStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = image.format;
        ci.extent = {image.width, image.height, 1};
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = image.usage;
        return ffxApiGetResourceVK(reinterpret_cast<void*>(image.image), ffxApiGetImageResourceDescriptionVK(image.image, ci, 0), state);
    }

    class FsrUpscaler final : public Rhi::Vulkan::UpscalerBackend
    {
    public:
        ~FsrUpscaler() override
        {
            if (m_context != nullptr)
                m_ffx.DestroyContext(&m_context, nullptr);
            if (m_module != nullptr)
                FreeLibrary(m_module);
        }

        bool Init(const Rhi::Vulkan::DeviceInfo& device, const Rhi::UpscalerDesc& desc)
        {
            // Only from the executable's folder (and System32 for its own imports), never the
            // current directory.
            m_module = LoadLibraryExW(L"amd_fidelityfx_loader_vk.dll", nullptr,
                                      LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (m_module == nullptr)
            {
                LOG_GPU(WARN, "FSR: amd_fidelityfx_loader_vk.dll not found next to the executable (error %lu); run tools/fetch_sdks.py and rebuild",
                        GetLastError());
                return false;
            }
            ffxLoadFunctions(&m_ffx, m_module);
            if (m_ffx.CreateContext == nullptr || m_ffx.DestroyContext == nullptr || m_ffx.Query == nullptr || m_ffx.Dispatch == nullptr)
            {
                LOG_GPU(ERROR, "FSR: the Vulkan API loader lacks its exports");
                return false;
            }
            ffxCreateBackendVKDesc backend{};
            backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
            backend.deviceContext.vkDevice = device.device;
            backend.deviceContext.vkPhysicalDevice = device.adapter;
            backend.deviceContext.vkDeviceProcAddr = vkGetDeviceProcAddr; // volk's, from the loader
            ffxCreateContextDescUpscale create{};
            create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
            create.header.pNext = &backend.header;
            // The title's projection: depth = 1 - near / z, 0 at the near plane, 1 at infinity.
            create.flags = FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
            render_size[0] = desc.render_width;
            render_size[1] = desc.render_height;
            create.maxRenderSize = {desc.render_width, desc.render_height};
            // As on D3D12: any render size up to maxRenderSize, down to Ultra Performance (3x).
            min_render_size[0] = std::max(1u, (desc.display_width + 2) / 3);
            min_render_size[1] = std::max(1u, (desc.display_height + 2) / 3);
            create.maxUpscaleSize = {desc.display_width, desc.display_height};
            create.fpMessage = Message;
            if (const ffxReturnCode_t rc = m_ffx.CreateContext(&m_context, &create.header, nullptr); rc != FFX_API_RETURN_OK)
            {
                LOG_GPU(ERROR, "FSR: creating the Vulkan upscaling context failed (%u)", rc);
                m_context = nullptr;
                return false;
            }
            ffxQueryGetProviderVersion version{};
            version.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
            if (m_ffx.Query(&m_context, &version.header) == FFX_API_RETURN_OK && version.versionName != nullptr)
                m_name = std::string("AMD FSR ") + version.versionName;
            else
                m_name = "AMD FSR";
            LOG_GPU(INFO, "FSR: %s (Vulkan), render %ux%u, output %ux%u", m_name.c_str(), desc.render_width, desc.render_height,
                    desc.display_width, desc.display_height);
            return true;
        }

        const std::string& Name() const override { return m_name; }

        bool Dispatch(VkCommandBuffer cb, const Rhi::Vulkan::UpscaleResources& r, const Rhi::UpscaleParams& p) override
        {
            ffxDispatchDescUpscale d{};
            d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
            d.commandList = cb;
            d.color = Resource(r.colour, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.depth = Resource(r.depth, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.motionVectors = Resource(r.motion, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.exposure = Resource({}, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.reactive = Resource({}, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.transparencyAndComposition = Resource({}, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            d.output = Resource(r.output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
            // As on D3D12: the offset the picture was drawn with, in pixels (+x right, +y down).
            d.jitterOffset = {p.jitter[0], p.jitter[1]};
            d.motionVectorScale = {1.0f, 1.0f}; // already in pixels
            d.renderSize = {p.render_width, p.render_height};
            d.upscaleSize = {r.output.width, r.output.height};
            d.enableSharpening = p.sharpness > 0.0f;
            d.sharpness = p.sharpness;
            d.frameTimeDelta = p.frame_ms;
            d.preExposure = 1.0f;
            d.reset = p.reset;
            d.cameraNear = p.near_plane;
            d.cameraFar = FLT_MAX;
            d.cameraFovAngleVertical = p.fov_y;
            d.viewSpaceToMetersFactor = 0.0f; // unknown: FSR's default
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

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateFsrUpscaler(const DeviceInfo& device, const UpscalerDesc& desc)
{
    auto upscaler = std::make_unique<FsrUpscaler>();
    if (!upscaler->Init(device, desc))
        return nullptr;
    return upscaler;
}

#else

std::unique_ptr<Rhi::Vulkan::UpscalerBackend> Rhi::Vulkan::CreateFsrUpscaler(const DeviceInfo& device, const UpscalerDesc& desc)
{
    (void)device, (void)desc;
    LOG_GPU(WARN, "FSR: this build has no FSR SDK for Vulkan (run tools/fetch_sdks.py, then reconfigure and rebuild)");
    return nullptr;
}

#endif

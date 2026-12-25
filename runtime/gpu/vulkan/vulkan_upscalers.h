#pragma once
// Vendor upscaler SDKs inside the Vulkan backend (Phase 6 milestone 5), as d3d12_upscalers.h is
// for D3D12. Each SDK records into the backend's command buffer with raw Vulkan objects;
// vulkan_device.cpp wraps one in Rhi::Upscaler, moves the images to the layouts below around the
// dispatch, and rebinds its own state afterwards.

#include "vulkan_common.h"
#include "rhi.h"

#include <memory>
#include <string>

namespace Rhi::Vulkan
{
    // An image the SDK reads or writes, with what the SDKs ask about it. 2D, one mip, one layer.
    struct UpscaleImage
    {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE; // the whole image, no swizzle
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkImageUsageFlags usage = 0;
        uint32_t width = 0, height = 0;
        VkDeviceMemory memory = VK_NULL_HANDLE; // the allocation it is bound to (Streamline asks)
    };

    // The frame's images. On entry and on return: the inputs in SHADER_READ_ONLY_OPTIMAL, the
    // output in GENERAL.
    struct UpscaleResources
    {
        UpscaleImage colour, depth, motion, output;
        // Ray Reconstruction's guides (UpscalerBackend::ray_reconstruction only).
        UpscaleImage diffuse_albedo, specular_albedo, specular_hit_distance, normal_roughness; // hit distance optional
    };

    // The device, for the SDKs that make their own pipelines and resources on it.
    struct DeviceInfo
    {
        VkInstance instance = VK_NULL_HANDLE;
        VkPhysicalDevice adapter = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        uint32_t queue_family = 0;
    };

    class UpscalerBackend
    {
    public:
        virtual ~UpscalerBackend() = default;
        virtual const std::string& Name() const = 0;
        // As Rhi::D3D12::UpscalerBackend's.
        uint32_t render_size[2] = {};
        uint32_t min_render_size[2] = {};
        bool ray_reconstruction = false;
        // Records into cb (outside a rendering scope); the compute bind point's pipeline and sets
        // are the SDK's afterwards. False on failure (logged).
        virtual bool Dispatch(VkCommandBuffer cb, const UpscaleResources& resources, const UpscaleParams& params) = 0;
    };

    // AMD FSR through the FSR SDK's Vulkan API loader (amd_fidelityfx_loader_vk.dll next to the
    // executable, vulkan_upscaler_fsr.cpp). nullptr if this build has no FSR SDK, or the DLLs
    // are missing or refuse the device (logged).
    std::unique_ptr<UpscalerBackend> CreateFsrUpscaler(const DeviceInfo& device, const UpscalerDesc& desc);

    // Intel XeSS through libxess.dll's Vulkan entry points (vulkan_upscaler_xess.cpp); nullptr as
    // above. XeSS asks for instance and device extensions (XessInstanceExtensions and
    // XessDeviceExtensions, before those are made).
    std::unique_ptr<UpscalerBackend> CreateXessUpscaler(const DeviceInfo& device, const UpscalerDesc& desc);

    // NVIDIA DLSS: vulkan_streamline.h.
}

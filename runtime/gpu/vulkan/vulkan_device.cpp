// Vulkan RHI backend (Phase 6, docs/phase6-vulkan.md): the sibling of runtime/gpu/d3d12/
// behind the same Rhi::Device interface. DOWNPOURGpuVulkan is the only target that includes
// Vulkan headers (CLAUDE.md §2, RHI boundary).
//
// Milestones 1 to 4 (this file so far): instance (validation layer with --gpu-validation, built
// by tools/build_vulkan_layers.py), adapter choice, device, Win32 surface, swap chain, frames in
// flight, textures and buffers (Vulkan Memory Allocator) with their uploads, clears, copies,
// read-back, debug labels; raster pipelines, bindless texture views and samplers, constants and
// draws; the present pass (present_shaders.h, as the D3D12 backend's: SDR or HDR10, the colour
// matrix), the Dear ImGui overlay, --capture-output, GPU frame time and video memory; ray
// tracing (Phase 5's runtime/rt/): acceleration structures, ray queries in compute and pixel
// shaders, compute pipelines (bindless, and fixed-binding for NRD's SPIR-V), the scene capture
// through transform feedback, buffer copies and texture reads without waiting.
//
// Binding model (as the D3D12 backend's root signature; xenos_shader_common.h):
//   set 0-2  bindless 2D / 3D / cube texture views (t0 space0-2), one index space for all three
//   set 3    bindless samplers (s0 space3)
//   set 4    the constant blocks b0-b3 space4 (vertex, pixel, shared, previous), dynamic uniform
//            buffers in the frame's upload memory
//            (and binding 5: the raster ray constants, b5 space4)
//   set 5    with ray tracing: the raster ray bindings (t0-t2 space5: scene, two buffers)
//   push constants: the buffer addresses of the vertex, pixel and shared blocks, which the
//            translated shaders' SPIR-V branch reads (g_PushConstants)
// Compute (m_compute_layout): sets 0-3 as above, set 4 Rhi::ComputeBindings (ComputeBindArgs
// maps the registers); fixed-binding pipelines have layouts of their own, one set per register
// space. Their sets last a frame (AllocateFrameSet).

#include "vulkan_backend.h"
#include "vulkan_common.h"
#include "vulkan_ntc.h"
#include "vulkan_streamline.h"
#include "vulkan_upscalers.h"
#include "vulkan_xess.h"
#include "display_info.h"
#include "log.h"
#include "present_shaders.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cwchar>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <condition_variable>

#include <imgui.h>
#include <imgui_impl_vulkan.h>

namespace
{
    using Rhi::Vulkan::VkStruct;

    constexpr uint32_t kFramesInFlight = 3;
    // Frames the game thread may start ahead of the GPU (LatencySleep), as the D3D12 backend's
    // kMaxFrameLatency.
    constexpr uint32_t kMaxFrameLatency = 2;
    constexpr VkDeviceSize kStagingChunk = VkDeviceSize(16) << 20;
    constexpr uint32_t kConstantBlocks = 4;        // Rhi::ConstantBlock
    constexpr uint32_t kBlockSlots = 5;            // those, then the raster ray constants (b5 space4: set 4 binding 5)
    constexpr uint32_t kComputeOutputs = 6;        // Rhi::ComputeBindings output, more_outputs (u0-u5)
    constexpr VkDeviceSize kConstantRange = 4352;  // bytes a constant block binding covers (256 float4 + a row of extras)
    constexpr uint32_t kBindlessViews = 65536;     // as the D3D12 backend's view heap, within the device's limits
    constexpr uint32_t kSamplerCount = 256;        // as the D3D12 backend's sampler heap
    constexpr uint32_t kPushConstantBytes = 24;    // three buffer addresses (xenos_shader_common.h PushConstants)
    constexpr VkFormat kOverlayFormat = VK_FORMAT_R8G8B8A8_UNORM; // Dear ImGui's target (Rhi R8G8B8A8_UNORM)

    bool Check(VkResult result, const char* what)
    {
        if (result == VK_SUCCESS)
            return true;
        LOG_GPU(ERROR, "Vulkan: %s failed (VkResult %d)", what, int(result));
        return false;
    }

    VkFormat ToVk(Rhi::Format format)
    {
        switch (format)
        {
        case Rhi::Format::R8_UNORM: return VK_FORMAT_R8_UNORM;
        case Rhi::Format::R8G8_UNORM: return VK_FORMAT_R8G8_UNORM;
        case Rhi::Format::R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case Rhi::Format::R8G8B8A8_SNORM: return VK_FORMAT_R8G8B8A8_SNORM;
        case Rhi::Format::R8G8B8A8_UINT: return VK_FORMAT_R8G8B8A8_UINT;
        case Rhi::Format::R10G10B10A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32; // DXGI R10G10B10A2 bit order
        case Rhi::Format::R16G16_FLOAT: return VK_FORMAT_R16G16_SFLOAT;
        case Rhi::Format::R16G16B16A16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case Rhi::Format::R32_FLOAT: return VK_FORMAT_R32_SFLOAT;
        case Rhi::Format::R32G32_FLOAT: return VK_FORMAT_R32G32_SFLOAT;
        case Rhi::Format::R32G32B32_FLOAT: return VK_FORMAT_R32G32B32_SFLOAT;
        case Rhi::Format::R32G32B32A32_FLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case Rhi::Format::BC1_UNORM: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case Rhi::Format::BC2_UNORM: return VK_FORMAT_BC2_UNORM_BLOCK;
        case Rhi::Format::BC3_UNORM: return VK_FORMAT_BC3_UNORM_BLOCK;
        case Rhi::Format::BC5_UNORM: return VK_FORMAT_BC5_UNORM_BLOCK;
        case Rhi::Format::D32_FLOAT_S8: return VK_FORMAT_D32_SFLOAT_S8_UINT;
        case Rhi::Format::R8_UINT: return VK_FORMAT_R8_UINT;
        case Rhi::Format::R16_FLOAT: return VK_FORMAT_R16_SFLOAT;
        case Rhi::Format::R16_UNORM: return VK_FORMAT_R16_UNORM;
        case Rhi::Format::R16_UINT: return VK_FORMAT_R16_UINT;
        case Rhi::Format::R32_UINT: return VK_FORMAT_R32_UINT;
        case Rhi::Format::R16G16B16A16_UNORM: return VK_FORMAT_R16G16B16A16_UNORM;
        case Rhi::Format::R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM;
        case Rhi::Format::BC7_UNORM: return VK_FORMAT_BC7_UNORM_BLOCK;
        case Rhi::Format::Unknown: break;
        }
        return VK_FORMAT_UNDEFINED;
    }

    // Set 4's binding for a constant slot: b0-b3 space4, then the raster ray constants at b5.
    constexpr uint32_t SlotBinding(uint32_t slot) { return slot < kConstantBlocks ? slot : 5; }

    bool IntegerFormat(Rhi::Format format)
    {
        return format == Rhi::Format::R8G8B8A8_UINT || format == Rhi::Format::R8_UINT || format == Rhi::Format::R16_UINT ||
               format == Rhi::Format::R32_UINT;
    }

    // Rhi::BlendFactor in its own order; Rhi::BlendOp, CompareFunc and StencilOp follow Vulkan's
    // enums' order (as they follow D3D12's).
    VkBlendFactor ToVk(Rhi::BlendFactor f)
    {
        switch (f)
        {
        case Rhi::BlendFactor::Zero: return VK_BLEND_FACTOR_ZERO;
        case Rhi::BlendFactor::One: return VK_BLEND_FACTOR_ONE;
        case Rhi::BlendFactor::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
        case Rhi::BlendFactor::InvSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case Rhi::BlendFactor::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
        case Rhi::BlendFactor::InvSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case Rhi::BlendFactor::DestColor: return VK_BLEND_FACTOR_DST_COLOR;
        case Rhi::BlendFactor::InvDestColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case Rhi::BlendFactor::DestAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
        case Rhi::BlendFactor::InvDestAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case Rhi::BlendFactor::Constant: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case Rhi::BlendFactor::InvConstant: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case Rhi::BlendFactor::SrcAlphaSaturate: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        }
        return VK_BLEND_FACTOR_ONE;
    }

    VkSamplerAddressMode ToVk(Rhi::AddressMode m)
    {
        switch (m)
        {
        case Rhi::AddressMode::Wrap: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case Rhi::AddressMode::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case Rhi::AddressMode::Clamp: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case Rhi::AddressMode::Border: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        }
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }

    VkComponentSwizzle ToVk(uint8_t c)
    {
        switch (c)
        {
        case 0: return VK_COMPONENT_SWIZZLE_R;
        case 1: return VK_COMPONENT_SWIZZLE_G;
        case 2: return VK_COMPONENT_SWIZZLE_B;
        case 3: return VK_COMPONENT_SWIZZLE_A;
        case 4: return VK_COMPONENT_SWIZZLE_ZERO;
        default: return VK_COMPONENT_SWIZZLE_ONE;
        }
    }

    constexpr VkAccessFlags2 kWriteAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
                                            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_SHADER_WRITE_BIT |
                                            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    constexpr VkPipelineStageFlags2 kSampleStages =
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr VkAccessFlags2 kStorageAccess = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    // What a buffer's later readers may be: draws (vertex and index fetch, the pixel shaders'
    // ray queries), compute shaders, structure builds, copies.
    constexpr VkAccessFlags2 kAnyRead = VK_ACCESS_2_MEMORY_READ_BIT;
    constexpr VkPipelineStageFlags2 kDepthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    class VulkanDevice;

    struct TextureView
    {
        Rhi::Swizzle swizzle;
        uint32_t index = 0;
        VkImageView view = VK_NULL_HANDLE;
    };

    class VulkanTexture final : public Rhi::Texture
    {
    public:
        ~VulkanTexture() override; // hands the image and its views to the device (Retire)
        uint32_t Width() const override { return desc.width; }
        uint32_t Height() const override { return desc.height; }
        Rhi::Format GetFormat() const override { return desc.format; }

        Rhi::TextureDesc desc;
        std::string name;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        VkImageUsageFlags usage = 0; // as created (the upscaler SDKs describe images by it)
        uint32_t layers = 1;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView attachment = VK_NULL_HANDLE; // render-target / depth-stencil view (2D textures)
        VkImageView direct = VK_NULL_HANDLE;     // 2D, no swizzle: compute storage and fixed-binding views (DirectView)
        std::vector<TextureView> views;          // bindless views (TextureIndex)
        // Last use, for barriers.
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_NONE;
        VkAccessFlags2 access = VK_ACCESS_2_NONE;
        std::weak_ptr<VulkanDevice*> owner; // expires with the device
    };

    class VulkanBuffer final : public Rhi::Buffer
    {
    public:
        ~VulkanBuffer() override; // hands the buffer to the device (Retire)
        uint32_t Size() const override { return size; }

        uint32_t size = 0;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkDeviceAddress address = 0; // with ray tracing (structure builds read through it)
        // CreateStreamOutputBuffer: transform feedback writes it; its byte counter is the u32 at
        // offset size. so_reset: the next capture starts at offset 0 (SetStreamOutput).
        bool stream_output = false, so_reset = false;
        std::weak_ptr<VulkanDevice*> owner;
    };

    class VulkanPipeline final : public Rhi::Pipeline
    {
    public:
        ~VulkanPipeline() override; // hands the pipeline to the device (Retire)
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool stream_output = false; // the scene capture (transform feedback, nothing rasterized)
        std::weak_ptr<VulkanDevice*> owner;
    };

    // An acceleration structure in a buffer of its own that grows as needed (as the D3D12
    // backend's), with its build scratch.
    class VulkanAccelerationStructure final : public Rhi::AccelerationStructure
    {
    public:
        ~VulkanAccelerationStructure() override; // hands everything to the device (Retire)
        std::string name;
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        VkDeviceAddress address = 0; // of the structure (instances refer to bottom levels by it)
        VkBuffer buffer = VK_NULL_HANDLE, scratch = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE, scratch_allocation = VK_NULL_HANDLE;
        VkDeviceSize size = 0, scratch_size = 0;
        VkDeviceAddress scratch_address = 0;
        std::weak_ptr<VulkanDevice*> owner;
    };

    // A compute pipeline: the bindless one (m_compute_layout; Rhi::ComputeBindings) or a
    // fixed-binding one with its own layout (Rhi::FixedComputeDesc).
    class VulkanComputePipeline final : public Rhi::ComputePipeline
    {
    public:
        ~VulkanComputePipeline() override; // hands the pipeline (and its own layouts) to the device
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool fixed = false;
        // Fixed: the layout, one set layout per register space (index = set), and where the
        // constants, textures and storage textures are.
        VkPipelineLayout layout = VK_NULL_HANDLE;
        std::vector<VkDescriptorSetLayout> set_layouts;
        std::vector<bool> set_used;
        uint32_t constants_set = 0, constants_binding = 0;
        uint32_t resources_set = 0, texture_binding = 0, storage_binding = 0;
        uint32_t textures = 0, storage_textures = 0;
        std::weak_ptr<VulkanDevice*> owner;
    };

    // Per-frame upload memory: host-visible chunks, reused once the frame's fence has passed.
    // Each has the descriptor set of its constant-block bindings (set 4) and its address.
    struct StagingChunk
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        uint8_t* mapped = nullptr;
        VkDeviceSize size = 0;
        VkDeviceAddress address = 0;
        VkDescriptorSet constants = VK_NULL_HANDLE;
    };

    struct StagingSpan
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        uint8_t* data = nullptr;
        size_t chunk = 0;
    };

    struct Frame
    {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        bool timed = false; // its start and end timestamps were written (GpuFrameMs)
        std::vector<uint64_t> counted; // the tags of its counting draws (CountPixels)
        std::vector<StagingChunk> staging;
        size_t staging_chunk = 0;
        VkDeviceSize staging_offset = 0;
        // Descriptor sets that last one frame (compute dispatches, the raster ray bindings),
        // from pools reset when the frame's slot is reused.
        std::vector<VkDescriptorPool> descriptor_pools;
        size_t descriptor_pool = 0;
    };

    // A texture read without waiting (RequestRead / FetchRead): host memory, filled by the frame
    // `frame` recorded in slot `slot`.
    struct PendingRead
    {
        uint64_t ticket = 0, frame = 0;
        uint32_t slot = 0, row_bytes = 0, rows = 0;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkDeviceSize capacity = 0;
        const uint8_t* mapped = nullptr;
    };

    // Resources released while the GPU may still use them, freed once frame `frame` is done.
    struct Garbage
    {
        uint64_t frame = 0;
        VkImage image = VK_NULL_HANDLE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkAccelerationStructureKHR structure = VK_NULL_HANDLE; // destroyed before its buffer
        VkPipelineLayout layout = VK_NULL_HANDLE;
        std::vector<VkDescriptorSetLayout> set_layouts;
        std::vector<VkImageView> views;
        std::vector<uint32_t> indices; // bindless view indices, free again afterwards
    };

    VKAPI_ATTR VkBool32 VKAPI_CALL OnValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                       VkDebugUtilsMessageTypeFlagsEXT type,
                                                       const VkDebugUtilsMessengerCallbackDataEXT* data, void* user)
    {
        (void)type, (void)user;
        const char* message = data != nullptr && data->pMessage != nullptr ? data->pMessage : "";
        if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
            LOG_GPU(ERROR, "Vulkan validation: %s", message);
        else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
            LOG_GPU(WARN, "Vulkan validation: %s", message);
        return VK_FALSE;
    }

    // The validation layer built by tools/build_vulkan_layers.py: build/vulkan-layers/install/bin,
    // found from the executable's folder (build/runtime/Condemned2.exe in a development build).
    std::filesystem::path FindValidationLayer()
    {
#ifdef _WIN32
        wchar_t module[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, module, MAX_PATH) == 0)
            return {};
        std::filesystem::path dir = std::filesystem::path(module).parent_path();
#else
        std::error_code exe_ec;
        std::filesystem::path dir = std::filesystem::read_symlink("/proc/self/exe", exe_ec).parent_path();
        if (exe_ec)
            return {};
#endif
        for (int up = 0; up < 3 && !dir.empty(); ++up, dir = dir.parent_path())
        {
            std::error_code ec;
            const auto bin = dir / "vulkan-layers" / "install" / "bin";
            if (std::filesystem::exists(bin / "VkLayer_khronos_validation.json", ec))
                return bin;
            if (dir == dir.parent_path())
                break;
        }
        return {};
    }

    class VulkanDevice final : public Rhi::Device
    {
    public:
        ~VulkanDevice() override { Shutdown(); }

        bool Init(const Rhi::DeviceDesc& desc)
        {
            m_width = desc.width;
            m_height = desc.height;
            m_hwnd = desc.window.hwnd;
            m_window = desc.window;
            m_hdr_requested = desc.hdr;
            m_peak_requested = m_peak = desc.peak_nits;
            m_paper_white_requested = m_paper_white = desc.paper_white_nits; // 0: Windows' SDR content brightness (ChooseOutputFormat)
            if (!Check(volkInitialize(), "volkInitialize (vulkan-1.dll)"))
                return false;
            const uint32_t loader_version = volkGetInstanceVersion();
            if (loader_version < VK_API_VERSION_1_3)
            {
                LOG_GPU(ERROR, "Vulkan: the loader offers Vulkan %u.%u; the backend needs 1.3", VK_API_VERSION_MAJOR(loader_version),
                        VK_API_VERSION_MINOR(loader_version));
                return false;
            }
            // NVIDIA Streamline (DLSS, Reflex; vulkan_streamline.h): initialised before the
            // instance, then every Vulkan function is loaded through its interposer.
            if (!desc.streamline)
                LOG_GPU(INFO, "Streamline: off (--no-streamline)");
            else if (!NvidiaPresent())
                LOG_GPU(INFO, "Streamline: no NVIDIA GPU; DLSS and Reflex are unavailable");
            else if ((m_streamline = Rhi::Vulkan::Streamline::Create()) != nullptr)
                volkInitializeCustom(m_streamline->GetInstanceProcAddr());
            if (!CreateInstance(desc.validation || desc.gpu_based_validation, desc.gpu_based_validation) || !ChooseAdapter() ||
                !CreateDevice() || !CreateSurface(desc.window) || !CreateFrames() || !CreateBindings())
                return false;
            OpenDiskCache(desc.cache_dir);
            CreateFrameTimer(); // optional (GpuFrameMs then reports 0); before the first frame opens
            CreateCounts();     // optional (PixelsCounted then says so)
            m_display_key = Rhi::WindowDisplayKey(m_hwnd);
            ChooseOutputFormat();
            if (!CreateSwapchain())
                return false;
            m_self = std::make_shared<VulkanDevice*>(this);
            if (!CreateDefaults())
                return false;
            if (m_ray_tracing && !CreateRayDefaults())
            {
                LOG_GPU(ERROR, "Vulkan: the ray tracing defaults could not be made");
                return false;
            }
            m_linear_clamp = SamplerIndex(Rhi::SamplerDesc{});
            StartPrebuild();
            return true;
        }

        std::string AdapterName() const override { return m_adapter_name; }
        // render_caps.h. DXR 1.2 and SM 6.10 LinAlg are D3D12 features; this backend reports ray
        // queries (what the port's RT uses) and leaves those at "no".
        Rhi::RenderCaps Capabilities() const override
        {
            Rhi::RenderCaps c;
            c.api = "Vulkan";
            c.adapter = m_adapter_name;
            c.vram_mb = m_vram_mb;
            c.vendor = m_vendor_id == 0x10DE   ? Rhi::GpuVendor::Nvidia
                       : m_vendor_id == 0x1002 ? Rhi::GpuVendor::Amd
                       : m_vendor_id == 0x8086 ? Rhi::GpuVendor::Intel
                                               : Rhi::GpuVendor::Other;
            c.ray_tracing = m_ray_tracing;
            if (m_streamline != nullptr)
            {
                c.dlss = m_streamline->DlssSupported();
                c.dlss_rr = m_streamline->RayReconstructionSupported();
            }
            return c;
        }

        // ---- Low latency: AMD Anti-Lag 2 (VK_AMD_anti_lag) --------------------------------
        // As the D3D12 backend's (d3d12_antilag.h): no markers and no Boost. The driver delays
        // the input stage (LatencySleep, the game thread before input is read) so the CPU does
        // not run ahead of the GPU; the present stage of the same frame is reported just before
        // vkQueuePresentKHR (EndFrame), for the frame of the last RenderSubmitEnd, as D3D12's
        // present markers. With it off, both calls pass mode OFF.

        // With Streamline, NVIDIA Reflex as on D3D12 (its sleep and PC Latency markers; the
        // present markers in EndFrame).
        bool LowLatencyAvailable() const override
        {
            return m_anti_lag || (m_streamline != nullptr && m_streamline->ReflexAvailable());
        }

        void SetLowLatency(Rhi::LowLatencyMode mode) override
        {
            m_anti_lag_on = m_anti_lag && mode != Rhi::LowLatencyMode::Off; // Anti-Lag 2 has no Boost
            if (m_streamline != nullptr)
                m_streamline->SetReflexMode(mode);
        }

        // VSync pacing (FIFO). D3D12's frame latency object releases the game thread one
        // refresh after a present is shown; here the frames could queue up to the swap chain's
        // three images, each a refresh of latency (27 ms against 15 ms on D3D12 at 144 Hz in the
        // menus). So after presenting frame `id`, the render thread (the swap chain's only
        // user while it holds m_swapchain_use, as vkWaitForPresentKHR requires) waits until
        // frame id - 1 is on screen. At most one frame then waits for the display, and the
        // pacing in LatencySleep follows. Up to 100 ms: a minimized or covered window may never
        // show its frames.
        void VsyncPace(uint64_t id)
        {
            m_present_frame[id % m_present_frame.size()] = m_frames_submitted;
            if (!m_present_wait || !m_vsync || id < 2)
            {
                FrameShown(m_frames_submitted);
                return;
            }
            const VkResult r = vkWaitForPresentKHR(m_device, m_swapchain, id - 1, 100'000'000ull);
            if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
                m_swapchain_dirty = true;
            else if (r != VK_SUCCESS && r != VK_TIMEOUT && !m_present_wait_logged)
            {
                m_present_wait_logged = true;
                LOG_GPU(WARN, "Vulkan: vkWaitForPresentKHR returned %d; VSync pacing continues without it", int(r));
            }
            // On screen (or given up on): the frame of present id - 1.
            FrameShown(m_present_frame[(id - 1) % m_present_frame.size()]);
        }

        // The last frame (submission count) known to be on screen; LatencySleep waits on it
        // with VSync, as D3D12's game thread waits on the frame latency object.
        void FrameShown(uint64_t frame)
        {
            {
                std::lock_guard lock(m_shown_mutex);
                if (frame <= m_frames_shown)
                    return;
                m_frames_shown = frame;
            }
            m_shown_changed.notify_all();
        }

        bool PacedByPresent() const
        {
            return m_present_wait && m_vsync && m_swapchain != VK_NULL_HANDLE;
        }

        // Frame pacing, as the D3D12 backend's: before each frame's simulation the game thread
        // waits until the GPU has finished all but kMaxFrameLatency - 1 of the frames it started
        // (D3D12 waits on the swap chain's frame latency object; here on the timeline the
        // frames' submissions signal). Each wait is matched by an ended frame, so a frame that
        // has not ended does not leave the game thread waiting for one that will not come.
        void LatencySleep(uint64_t frame) override
        {
            if (m_frames_done != VK_NULL_HANDLE && m_slot_waits < m_frames_ended.load() + kMaxFrameLatency)
            {
                const uint64_t n = ++m_slot_waits;
                if (n > kMaxFrameLatency && PacedByPresent())
                {
                    // VSync: until frame n - kMaxFrameLatency is on screen (VsyncPace), so at
                    // most one frame waits for the display, as on D3D12.
                    const uint64_t value = n - kMaxFrameLatency;
                    std::unique_lock lock(m_shown_mutex);
                    if (!m_shown_changed.wait_for(lock, std::chrono::seconds(1), [&] { return m_frames_shown >= value; }) &&
                        !m_slot_timeout_logged)
                    {
                        m_slot_timeout_logged = true;
                        LOG_GPU(WARN, "Vulkan: frame %llu not shown after 1 s (frame %llu); continuing",
                                static_cast<unsigned long long>(value), static_cast<unsigned long long>(frame));
                    }
                }
                else if (n > kMaxFrameLatency)
                {
                    const uint64_t value = n - kMaxFrameLatency;
                    VkSemaphoreWaitInfo wait = VkStruct<VkSemaphoreWaitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO);
                    wait.semaphoreCount = 1;
                    wait.pSemaphores = &m_frames_done;
                    wait.pValues = &value;
                    if (vkWaitSemaphores(m_device, &wait, 1000000000ull) == VK_TIMEOUT && !m_slot_timeout_logged)
                    {
                        m_slot_timeout_logged = true;
                        LOG_GPU(WARN, "Vulkan: frame %llu not finished after 1 s (frame %llu); continuing",
                                static_cast<unsigned long long>(value), static_cast<unsigned long long>(frame));
                    }
                }
            }
            AntiLagUpdate(VK_ANTI_LAG_STAGE_INPUT_AMD, frame);
            if (m_streamline != nullptr)
            {
                std::shared_lock lock(m_swapchain_use);
                m_streamline->Sleep(frame);
            }
        }

        void MarkLatency(Rhi::LatencyMarker marker, uint64_t frame) override
        {
            // Anti-Lag 2 has no markers but the frame of the last submission.
            if (marker == Rhi::LatencyMarker::RenderSubmitEnd)
                m_latency_frame = frame;
            if (m_streamline != nullptr)
            {
                std::shared_lock lock(m_swapchain_use);
                m_streamline->Mark(marker, frame);
            }
        }

        void AntiLagUpdate(VkAntiLagStageAMD stage, uint64_t frame)
        {
            if (!m_anti_lag || vkAntiLagUpdateAMD == nullptr)
                return;
            VkAntiLagPresentationInfoAMD info = VkStruct<VkAntiLagPresentationInfoAMD>(VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD);
            info.stage = stage;
            info.frameIndex = frame;
            VkAntiLagDataAMD data = VkStruct<VkAntiLagDataAMD>(VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD);
            data.mode = m_anti_lag_on ? VK_ANTI_LAG_MODE_ON_AMD : VK_ANTI_LAG_MODE_OFF_AMD;
            data.maxFPS = 0; // no limit (the game's own frame cap applies)
            data.pPresentationInfo = &info;
            vkAntiLagUpdateAMD(m_device, &data);
        }

        // ---- Upscalers (vulkan_upscalers.h) ------------------------------------------------

        class Upscaler final : public Rhi::Upscaler
        {
        public:
            Upscaler(VulkanDevice& owner, std::unique_ptr<Rhi::Vulkan::UpscalerBackend> backend)
                : m_owner(owner), m_backend(std::move(backend))
            {
            }
            // A setting changed mid-game (PC Settings: an upscaler, or DLSS Ray Reconstruction
            // turned on): the frame being recorded may already use this upscaler, so it goes only
            // once that frame is submitted and the GPU is done with it (RetireUpscaler).
            ~Upscaler() override { m_owner.RetireUpscaler(std::move(m_backend)); }
            const std::string& Name() const override { return m_backend->Name(); }
            void RenderSize(uint32_t& width, uint32_t& height) const override
            {
                width = m_backend->render_size[0], height = m_backend->render_size[1];
            }
            void MinRenderSize(uint32_t& width, uint32_t& height) const override
            {
                width = m_backend->min_render_size[0], height = m_backend->min_render_size[1];
            }
            bool Dispatch(const Rhi::UpscaleParams& params) override { return m_owner.DispatchUpscaler(*m_backend, params); }
            bool RayReconstruction() const override { return m_backend->ray_reconstruction; }

        private:
            VulkanDevice& m_owner;
            std::unique_ptr<Rhi::Vulkan::UpscalerBackend> m_backend;
        };

        std::unique_ptr<Rhi::Upscaler> CreateUpscaler(const Rhi::UpscalerDesc& desc) override
        {
            const Rhi::Vulkan::DeviceInfo info{m_instance, m_adapter, m_device, m_queue, m_queue_family};
            std::unique_ptr<Rhi::Vulkan::UpscalerBackend> backend;
            switch (desc.kind)
            {
            case Rhi::UpscalerKind::Fsr:
                backend = Rhi::Vulkan::CreateFsrUpscaler(info, desc);
                break;
            case Rhi::UpscalerKind::Xess:
                backend = Rhi::Vulkan::CreateXessUpscaler(info, desc);
                break;
            case Rhi::UpscalerKind::Dlss:
                backend = CreateDlss(desc);
                break;
            }
            if (backend == nullptr)
                return nullptr;
            return std::make_unique<Upscaler>(*this, std::move(backend));
        }

        // The SDK's view of a texture; empty for nullptr.
        Rhi::Vulkan::UpscaleImage UpscaleImageOf(VulkanTexture* t)
        {
            if (t == nullptr)
                return {};
            VmaAllocationInfo info{};
            vmaGetAllocationInfo(m_allocator, t->allocation, &info);
            return {t->image, DirectView(*t), t->format, t->usage, t->desc.width, t->desc.height, info.deviceMemory};
        }

        bool DispatchUpscaler(Rhi::Vulkan::UpscalerBackend& backend, const Rhi::UpscaleParams& p)
        {
            if (p.colour == nullptr || p.depth == nullptr || p.motion == nullptr || p.output == nullptr || !EnsureOpen())
                return false;
            auto get = [](Rhi::Texture* t) { return t != nullptr ? static_cast<VulkanTexture*>(t) : nullptr; };
            VulkanTexture* in[7] = {get(p.colour), get(p.depth), get(p.motion), nullptr, nullptr, nullptr, nullptr};
            if (backend.ray_reconstruction)
            {
                if (p.diffuse_albedo == nullptr || p.specular_albedo == nullptr || p.normal_roughness == nullptr)
                    return false;
                in[3] = get(p.diffuse_albedo), in[4] = get(p.specular_albedo), in[5] = get(p.normal_roughness);
                in[6] = get(p.specular_hit_distance);
            }
            VulkanTexture* out = get(p.output);
            if (!out->desc.unordered_access)
            {
                LOG_GPU(ERROR, "Vulkan: upscaler output '%s' was not made with unordered_access", out->name.c_str());
                return false;
            }
            BeginCompute();
            PushMarker(backend.Name().c_str());
            // The layouts of vulkan_upscalers.h; the SDKs' own barriers start from them.
            for (VulkanTexture* t : in)
                if (t != nullptr)
                    Use(*t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_READ_BIT);
            Use(*out, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, kStorageAccess);
            Rhi::Vulkan::UpscaleResources r;
            r.colour = UpscaleImageOf(in[0]);
            r.depth = UpscaleImageOf(in[1]);
            r.motion = UpscaleImageOf(in[2]);
            r.diffuse_albedo = UpscaleImageOf(in[3]);
            r.specular_albedo = UpscaleImageOf(in[4]);
            r.normal_roughness = UpscaleImageOf(in[5]);
            r.specular_hit_distance = UpscaleImageOf(in[6]);
            r.output = UpscaleImageOf(out);
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            const bool ok = backend.Dispatch(cb, r, p);
            // The SDK's work is done, as far as later uses can tell, with a full barrier; its
            // bindings are its own: the draws' sets are bound again.
            MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
            out->stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, out->access = kStorageAccess;
            PopMarker();
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 0, 4, m_bindless, 0, nullptr);
            m_constants_dirty = true;
            m_bound_pipeline = VK_NULL_HANDLE;
            return ok;
        }

        // An upscaler no longer wanted: freed now between frames, else after this frame's
        // submission (EndFrame), after waiting for the GPU either way.
        void RetireUpscaler(std::unique_ptr<Rhi::Vulkan::UpscalerBackend> backend)
        {
            if (backend == nullptr)
                return;
            if (!m_open)
            {
                WaitIdle();
                backend.reset();
                return;
            }
            m_retired_upscalers.push_back(std::move(backend));
        }

        // DLSS (vulkan_streamline.cpp), or nullptr without Streamline (logged).
        std::unique_ptr<Rhi::Vulkan::UpscalerBackend> CreateDlss(const Rhi::UpscalerDesc& desc)
        {
            return Rhi::Vulkan::CreateDlssUpscaler(m_streamline.get(), desc);
        }

        // Whether Vulkan sees an NVIDIA GPU, through a throwaway instance made with vulkan-1.dll's
        // own functions (Streamline's guide: test instances are not made through it).
        static bool NvidiaPresent()
        {
            VkApplicationInfo app = VkStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
            app.apiVersion = VK_API_VERSION_1_3;
            VkInstanceCreateInfo ci = VkStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
            ci.pApplicationInfo = &app;
            VkInstance probe = VK_NULL_HANDLE;
            if (vkCreateInstance(&ci, nullptr, &probe) != VK_SUCCESS)
                return false;
            auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(vkGetInstanceProcAddr(probe, "vkEnumeratePhysicalDevices"));
            auto properties =
                reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(vkGetInstanceProcAddr(probe, "vkGetPhysicalDeviceProperties"));
            auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(vkGetInstanceProcAddr(probe, "vkDestroyInstance"));
            bool found = false;
            uint32_t count = 0;
            if (enumerate != nullptr && properties != nullptr && enumerate(probe, &count, nullptr) == VK_SUCCESS)
            {
                std::vector<VkPhysicalDevice> adapters(count);
                if (enumerate(probe, &count, adapters.data()) == VK_SUCCESS)
                    for (VkPhysicalDevice a : adapters)
                    {
                        VkPhysicalDeviceProperties p{};
                        properties(a, &p);
                        found = found || p.vendorID == 0x10DE;
                    }
            }
            if (destroy != nullptr)
                destroy(probe, nullptr);
            return found;
        }

        // ---- Frames ------------------------------------------------------------------------

        bool EndFrame(Rhi::Texture* present, uint32_t sync_interval) override
        {
            if (!EnsureOpen())
                return false;
            EndRendering();
            Frame& f = m_frames[m_frame_slot];
            const bool vsync = sync_interval != 0;
            if (vsync != m_vsync)
            {
                m_vsync = vsync;
                m_swapchain_dirty = true;
            }
            if (m_swapchain_dirty)
            {
                WaitIdle();
                std::unique_lock lock(m_swapchain_use);
                CreateSwapchain();
            }
            uint32_t image = UINT32_MAX;
            if (m_swapchain != VK_NULL_HANDLE)
            {
                std::unique_lock lock(m_swapchain_use);
                const VkResult r = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &image);
                if (r == VK_ERROR_OUT_OF_DATE_KHR)
                    m_swapchain_dirty = true, image = UINT32_MAX;
                else if (r == VK_SUBOPTIMAL_KHR)
                    m_swapchain_dirty = true;
                else if (r != VK_SUCCESS)
                {
                    Check(r, "vkAcquireNextImageKHR");
                    image = UINT32_MAX;
                }
            }
            VkCommandBuffer cb = f.commands;
            if (image != UINT32_MAX)
                RecordPresent(image, present);
            m_overlay_data = nullptr;
            PopMarker(); // "Frame"
            if (m_timestamps != VK_NULL_HANDLE)
            {
                vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_timestamps, m_frame_slot * 2 + 1);
                f.timed = true;
            }
            if (!Check(vkEndCommandBuffer(cb), "vkEndCommandBuffer"))
                return false;
            m_open = false;

            VkCommandBufferSubmitInfo command = VkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
            command.commandBuffer = cb;
            VkSemaphoreSubmitInfo wait = VkStruct<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
            wait.semaphore = f.acquired;
            // Only the present pass waits for the image (RecordPresent: its first barrier, then
            // colour attachment writes): the frame's own rendering, recorded before it in the
            // same submission, starts at once. Waiting at every stage held the whole frame
            // until the display gave an image back (FIFO), adding refreshes of latency.
            wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
            // Signalled: the frame's count on the pacing timeline (LatencySleep), and the
            // image's present semaphore.
            VkSemaphoreSubmitInfo signal[2] = {VkStruct<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO), VkStruct<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO)};
            signal[0].semaphore = m_frames_done;
            signal[0].value = m_frames_submitted + 1;
            signal[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            VkSubmitInfo2 submit = VkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
            submit.commandBufferInfoCount = 1;
            submit.pCommandBufferInfos = &command;
            submit.signalSemaphoreInfoCount = 1;
            submit.pSignalSemaphoreInfos = signal;
            if (image != UINT32_MAX)
            {
                signal[1].semaphore = m_presented[image];
                signal[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                submit.waitSemaphoreInfoCount = 1;
                submit.pWaitSemaphoreInfos = &wait;
                submit.signalSemaphoreInfoCount = 2;
            }
            vkResetFences(m_device, 1, &f.fence);
            const VkResult submitted = vkQueueSubmit2(m_queue, 1, &submit, f.fence);
            if (submitted == VK_ERROR_DEVICE_LOST)
            {
                LOG_GPU(ERROR, "Vulkan: device lost on vkQueueSubmit2");
                return false;
            }
            if (!Check(submitted, "vkQueueSubmit2"))
                return false;
            m_frames_submitted++;
            m_frames_ended.store(m_frames_submitted);
            if (!m_retired_upscalers.empty())
            {
                WaitIdle();
                m_retired_upscalers.clear();
            }
            if (m_capture.buffer != VK_NULL_HANDLE)
                WriteCapture(f);
            m_frame_slot = (m_frame_slot + 1) % kFramesInFlight;
            // New pipelines go to the disk cache at most every 300 frames (and at exit).
            if (++m_frames_since_save >= 300)
                SaveDiskCache(), m_frames_since_save = 0;
            if (image == UINT32_MAX)
            {
                FrameShown(m_frames_submitted); // nothing to wait for on screen
                return true;                    // nothing to present (minimized, or the swap chain is being remade)
            }

            const uint64_t latency_frame = m_latency_frame.load();
            AntiLagUpdate(VK_ANTI_LAG_STAGE_PRESENT_AMD, latency_frame);
            std::unique_lock swapchain_lock(m_swapchain_use);
            if (m_streamline != nullptr)
                m_streamline->Mark(Rhi::LatencyMarker::PresentStart, latency_frame);
            VkPresentInfoKHR info = VkStruct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
            info.waitSemaphoreCount = 1;
            info.pWaitSemaphores = &m_presented[image];
            info.swapchainCount = 1;
            info.pSwapchains = &m_swapchain;
            info.pImageIndices = &image;
            // Present ids count this swap chain's presents (VsyncPace waits on them).
            VkPresentIdKHR present_id = VkStruct<VkPresentIdKHR>(VK_STRUCTURE_TYPE_PRESENT_ID_KHR);
            const uint64_t id = m_present_wait ? ++m_present_count : 0;
            if (m_present_wait)
            {
                present_id.swapchainCount = 1;
                present_id.pPresentIds = &id;
                info.pNext = &present_id;
            }
            const VkResult r = vkQueuePresentKHR(m_queue, &info);
            if (m_streamline != nullptr)
                m_streamline->Mark(Rhi::LatencyMarker::PresentEnd, latency_frame);
            if (r == VK_SUCCESS)
                VsyncPace(id);
            else
                FrameShown(m_frames_submitted);
            swapchain_lock.unlock();
            if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
                m_swapchain_dirty = true;
            else if (r == VK_ERROR_DEVICE_LOST)
            {
                LOG_GPU(ERROR, "Vulkan: device lost on vkQueuePresentKHR");
                return false;
            }
            else if (!Check(r, "vkQueuePresentKHR"))
                return false;
            return true;
        }

        // Inside a frame as on D3D12 (one-off resolves the title's CPU reads, such as Big Bumpin's
        // Create Character save thumbnail): the frame so far is submitted with the copy and
        // waited for, then its command buffer is reopened and the frame goes on (SplitFrame).
        bool CanReadTextureInFrame() const override { return true; }

        bool ReadTexture(Rhi::Texture& texture, std::vector<uint8_t>& rgba) override
        {
            auto& t = static_cast<VulkanTexture&>(texture);
            if (Rhi::IsBlockCompressed(t.desc.format) || t.desc.depth_stencil)
            {
                LOG_GPU(ERROR, "Vulkan: ReadTexture of a %s texture is not supported", t.desc.depth_stencil ? "depth" : "compressed");
                return false;
            }
            const uint32_t row = t.desc.width * Rhi::FormatBytes(t.desc.format);
            const VkDeviceSize bytes = VkDeviceSize(row) * t.desc.height;
            VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
            bi.size = bytes;
            bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO;
            ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VkBuffer buffer = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            VmaAllocationInfo info{};
            if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &buffer, &allocation, &info), "vmaCreateBuffer (read-back)"))
                return false;
            auto record = [&](VkCommandBuffer cb) {
                UseOn(cb, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
                VkBufferImageCopy region{};
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.imageExtent = {t.desc.width, t.desc.height, 1};
                vkCmdCopyImageToBuffer(cb, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
                VkMemoryBarrier2 b = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
                b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
                b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
                VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
                di.memoryBarrierCount = 1;
                di.pMemoryBarriers = &b;
                vkCmdPipelineBarrier2(cb, &di);
            };
            const bool ok = m_open ? SplitFrame(record) : OneTimeCommands(record);
            if (ok)
            {
                vmaInvalidateAllocation(m_allocator, allocation, 0, VK_WHOLE_SIZE);
                const auto* p = static_cast<const uint8_t*>(info.pMappedData);
                rgba.assign(p, p + bytes);
            }
            vmaDestroyBuffer(m_allocator, buffer, allocation);
            return ok;
        }

        void CaptureNextPresent(const std::string& path) override { m_capture_path = path; }

        // Colour transform of the presented picture (the colour-blind filters), as on D3D12:
        // three rows of four, the first row's w = 1 when set.
        void SetGammaRamp(const uint32_t* entries) override
        {
            std::memset(m_ramp, 0, sizeof(m_ramp));
            if (entries == nullptr)
                return;
            m_ramp[0] = 1; // g_RampSet.x
            std::memcpy(m_ramp + 4, entries, 256 * sizeof(uint32_t));
        }

        void SetColorMatrix(const float* matrix) override
        {
            std::memset(m_color, 0, sizeof(m_color));
            if (matrix == nullptr)
                return;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    m_color[r * 4 + c] = matrix[r * 3 + c];
            m_color[3] = 1.0f;
        }

        // ---- Overlay (Dear ImGui's Vulkan backend) -----------------------------------------
        // ImGui draws into m_overlay_target (R8G8B8A8, its own pipeline and descriptor pool,
        // dynamic rendering); the present pass then blends the target over the picture with
        // kOverlayPixel / kOverlayPixelHdr, as the D3D12 backend does.

        bool InitOverlay() override
        {
            if (m_overlay_ready)
                return true;
            ImGui_ImplVulkan_InitInfo info{};
            info.ApiVersion = VK_API_VERSION_1_3;
            info.Instance = m_instance;
            info.PhysicalDevice = m_adapter;
            info.Device = m_device;
            info.QueueFamily = m_queue_family;
            info.Queue = m_queue;
            info.DescriptorPoolSize = 16; // the font atlas and a few more (ImGui's minimum is 8)
            info.MinImageCount = 2;
            info.ImageCount = kFramesInFlight;
            info.UseDynamicRendering = true;
            info.PipelineInfoMain.PipelineRenderingCreateInfo = VkStruct<VkPipelineRenderingCreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
            info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
            info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &kOverlayFormat;
            info.CheckVkResultFn = [](VkResult r) {
                if (r < 0)
                    LOG_GPU(ERROR, "Vulkan: Dear ImGui's Vulkan backend: VkResult %d", int(r));
            };
            if (!ImGui_ImplVulkan_Init(&info))
            {
                LOG_GPU(ERROR, "Vulkan: Dear ImGui Vulkan backend initialisation failed; no overlay");
                return false;
            }
            m_overlay_ready = true;
            return true;
        }

        void BeginOverlayFrame() override
        {
            if (!m_overlay_ready)
                return;
            ImGui_ImplVulkan_NewFrame();
            ImGui::GetIO().DisplaySize = ImVec2(float(m_width), float(m_height));
        }

        void SetOverlay(ImDrawData* draw_data) override { m_overlay_data = m_overlay_ready ? draw_data : nullptr; }

        // ---- Measurements ------------------------------------------------------------------

        float GpuFrameMs() const override { return m_gpu_frame_ms.load(); }

        // This process's use of the GPU's own memory and the budget the driver gives it
        // (VK_EXT_memory_budget through VMA), over the device-local heaps.
        bool QueryVideoMemory(uint64_t& used, uint64_t& budget) override
        {
            if (!m_memory_budget || m_allocator == VK_NULL_HANDLE)
                return false;
            VmaBudget budgets[VK_MAX_MEMORY_HEAPS] = {};
            vmaGetHeapBudgets(m_allocator, budgets);
            const VkPhysicalDeviceMemoryProperties* mp = nullptr;
            vmaGetMemoryProperties(m_allocator, &mp);
            used = budget = 0;
            for (uint32_t i = 0; i < mp->memoryHeapCount; ++i)
                if (mp->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                    used += budgets[i].usage, budget += budgets[i].budget;
            return budget != 0;
        }

        // Debug labels (VK_EXT_debug_utils): RenderDoc and Nsight show them as PIX shows the D3D12
        // backend's events (CLAUDE.md §8). Without the extension they are not recorded.
        void PushMarker(const char* name) override
        {
            if (!EnsureOpen() || vkCmdBeginDebugUtilsLabelEXT == nullptr)
                return;
            VkDebugUtilsLabelEXT label = VkStruct<VkDebugUtilsLabelEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
            label.pLabelName = name;
            vkCmdBeginDebugUtilsLabelEXT(m_frames[m_frame_slot].commands, &label);
            m_labels.emplace_back(name); // reopened after a split
        }

        void PopMarker() override
        {
            if (!m_open || vkCmdEndDebugUtilsLabelEXT == nullptr)
                return;
            vkCmdEndDebugUtilsLabelEXT(m_frames[m_frame_slot].commands);
            if (!m_labels.empty())
                m_labels.pop_back();
        }

        bool Resize(uint32_t width, uint32_t height) override
        {
            if (width == 0 || height == 0 || (width == m_width && height == m_height))
                return true;
            if (m_open)
                return false; // only between frames
            m_width = width;
            m_height = height;
            WaitIdle();
            std::unique_lock lock(m_swapchain_use);
            if (!CreateSwapchain())
                return false;
            LOG_GPU(INFO, "Vulkan swap chain resized to %ux%u", m_extent.width, m_extent.height);
            return true;
        }

        // ---- Shaders and pipelines -----------------------------------------------------------

        bool CompileShader(const std::string& hlsl, bool pixel, std::vector<uint8_t>& bytecode, std::string& error) override
        {
            return CompileCached(hlsl, ShaderProfile(hlsl, pixel), {}, bytecode, error);
        }

        bool PrecompileShader(const std::string& hlsl, bool pixel, std::string& error) override
        {
            error.clear();
            if (m_cache_dir.empty())
                return false;
            std::vector<uint8_t> spirv;
            bool compiled = false;
            return CompileCached(hlsl, ShaderProfile(hlsl, pixel), {}, spirv, error, &compiled) && compiled;
        }

        std::unique_ptr<Rhi::Pipeline> CreatePipeline(const Rhi::PipelineDesc& desc) override
        {
            return CreatePipelineFor(desc, ToVk(desc.color_format));
        }

        // color0: the first target's format (the present pass's pipelines use the swap chain's).
        // A pre-built one if the manifest had it (StartPrebuild), else made and remembered.
        std::unique_ptr<Rhi::Pipeline> CreatePipelineFor(const Rhi::PipelineDesc& desc, VkFormat color0)
        {
            if (m_cache_dir.empty() || desc.vertex_shader == nullptr)
                return MakeGraphicsPipeline(desc, color0);
            std::vector<uint8_t> payload = GraphicsPayload(desc, color0);
            const uint64_t vs = Hash(*desc.vertex_shader), ps = desc.pixel_shader != nullptr ? Hash(*desc.pixel_shader) : 0;
            const uint64_t key = RecipeKey(kRecipeGraphics, payload, {vs, ps});
            if (auto p = TakePrebuilt(m_prebuilt, key))
                return p;
            auto p = MakeGraphicsPipeline(desc, color0);
            if (p != nullptr)
            {
                m_pipelines_made++;
                Remember(key, kRecipeGraphics, std::move(payload), {desc.vertex_shader, desc.pixel_shader});
            }
            return p;
        }

        // Thread-safe (the pre-build thread makes them too).
        std::unique_ptr<Rhi::Pipeline> MakeGraphicsPipeline(const Rhi::PipelineDesc& desc, VkFormat color0)
        {
            if (desc.stream_output)
                return CreateStreamOutputPipeline(desc); // nullptr without ray tracing, as the D3D12 backend
            if (desc.vertex_shader == nullptr || desc.pixel_shader == nullptr)
            {
                LOG_GPU(ERROR, "Vulkan: CreatePipeline without a vertex or pixel shader");
                return nullptr;
            }
            VkShaderModule modules[2] = {};
            const std::vector<uint8_t>* code[2] = {desc.vertex_shader, desc.pixel_shader};
            for (int i = 0; i < 2; ++i)
            {
                VkShaderModuleCreateInfo mi = VkStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
                mi.codeSize = code[i]->size();
                mi.pCode = reinterpret_cast<const uint32_t*>(code[i]->data());
                if (!Check(vkCreateShaderModule(m_device, &mi, nullptr, &modules[i]), "vkCreateShaderModule"))
                {
                    if (i == 1)
                        vkDestroyShaderModule(m_device, modules[0], nullptr);
                    return nullptr;
                }
            }
            VkPipelineShaderStageCreateInfo stages[2]{};
            for (int i = 0; i < 2; ++i)
            {
                stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
                stages[i].stage = i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
                stages[i].module = modules[i];
                stages[i].pName = "main";
            }

            // Vertex input: element TEXCOORDn at location n (vulkan_shader_compiler.cpp,
            // LinkBySemantic); strides come with the buffers (dynamic state).
            std::vector<VkVertexInputAttributeDescription> attributes;
            std::vector<VkVertexInputBindingDescription> bindings;
            for (const auto& e : desc.elements)
            {
                attributes.push_back({e.semantic_index, e.slot, ToVk(e.format), e.offset});
                if (std::none_of(bindings.begin(), bindings.end(), [&](const VkVertexInputBindingDescription& b) { return b.binding == e.slot; }))
                    bindings.push_back({e.slot, 0, VK_VERTEX_INPUT_RATE_VERTEX});
            }
            VkPipelineVertexInputStateCreateInfo vi = VkStruct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
            vi.vertexBindingDescriptionCount = uint32_t(bindings.size());
            vi.pVertexBindingDescriptions = bindings.data();
            vi.vertexAttributeDescriptionCount = uint32_t(attributes.size());
            vi.pVertexAttributeDescriptions = attributes.data();

            VkPipelineInputAssemblyStateCreateInfo ia = VkStruct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
            switch (desc.topology)
            {
            case Rhi::Topology::PointList: ia.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
            case Rhi::Topology::LineList: ia.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
            case Rhi::Topology::LineStrip: ia.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
            case Rhi::Topology::TriangleList: ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
            case Rhi::Topology::TriangleStrip: ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
            }
            if (desc.topology == Rhi::Topology::PointList && !m_maintenance5 && !m_points_logged)
            {
                m_points_logged = true;
                LOG_GPU(WARN, "Vulkan: point lists without VK_KHR_maintenance5: point size is undefined on this driver");
            }
            VkPipelineViewportStateCreateInfo vp = VkStruct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
            vp.viewportCount = 1;
            vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs = VkStruct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = desc.cull == Rhi::CullMode::None    ? VK_CULL_MODE_NONE
                          : desc.cull == Rhi::CullMode::Front ? VK_CULL_MODE_FRONT_BIT
                                                              : VK_CULL_MODE_BACK_BIT;
            // The viewport is flipped (SetViewport), so the framebuffer matches D3D's and so does
            // the winding.
            rs.frontFace = desc.front_ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
            // No depth clipping: depth clamp (it also turns depth clipping off), where the GPU has it.
            rs.depthClampEnable = !desc.depth_clip && m_depth_clamp ? VK_TRUE : VK_FALSE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms = VkStruct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo ds = VkStruct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
            if (desc.depth_format != Rhi::Format::Unknown)
            {
                ds.depthTestEnable = desc.depth_test || desc.depth_write ? VK_TRUE : VK_FALSE;
                ds.depthWriteEnable = desc.depth_write ? VK_TRUE : VK_FALSE;
                ds.depthCompareOp = desc.depth_test ? VkCompareOp(desc.depth_func) : VK_COMPARE_OP_ALWAYS;
                ds.stencilTestEnable = desc.stencil_test ? VK_TRUE : VK_FALSE;
                auto face = [&](const Rhi::StencilFace& f) {
                    VkStencilOpState s{};
                    s.failOp = VkStencilOp(f.fail);
                    s.passOp = VkStencilOp(f.pass);
                    s.depthFailOp = VkStencilOp(f.depth_fail);
                    s.compareOp = VkCompareOp(f.func);
                    s.compareMask = desc.stencil_read_mask;
                    s.writeMask = desc.stencil_write_mask;
                    return s;
                };
                ds.front = face(desc.front);
                ds.back = face(desc.back);
                ds.maxDepthBounds = 1.0f;
            }
            VkPipelineColorBlendAttachmentState blend[2]{};
            blend[0].blendEnable = desc.blend ? VK_TRUE : VK_FALSE;
            blend[0].srcColorBlendFactor = ToVk(desc.src);
            blend[0].dstColorBlendFactor = ToVk(desc.dst);
            blend[0].colorBlendOp = VkBlendOp(desc.op);
            blend[0].srcAlphaBlendFactor = ToVk(desc.src_alpha);
            blend[0].dstAlphaBlendFactor = ToVk(desc.dst_alpha);
            blend[0].alphaBlendOp = VkBlendOp(desc.op_alpha);
            blend[0].colorWriteMask = desc.write_mask & 0xF; // R G B A bits as D3D12's
            blend[1].colorWriteMask = 0xF;                    // the second target: no blending, all channels
            const bool second = desc.second_format != Rhi::Format::Unknown;
            VkPipelineColorBlendStateCreateInfo cb = VkStruct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
            cb.attachmentCount = second ? 2 : 1;
            cb.pAttachments = blend;
            // Blend constants: D3D12's command lists start with a zero blend factor, and the
            // renderer never sets one.
            const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
                                              VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
            VkPipelineDynamicStateCreateInfo dy = VkStruct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
            // Without vertex buffers (the present pass's full-screen triangles) there are no strides
            // to set: their draws can follow Dear ImGui's pipeline, which resets that state.
            dy.dynamicStateCount = uint32_t(std::size(dynamic)) - (bindings.empty() ? 1 : 0);
            dy.pDynamicStates = dynamic;

            const VkFormat colors[2] = {color0, ToVk(desc.second_format)};
            VkPipelineRenderingCreateInfo ri = VkStruct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
            ri.colorAttachmentCount = second ? 2 : 1;
            ri.pColorAttachmentFormats = colors;
            if (desc.depth_format != Rhi::Format::Unknown)
            {
                ri.depthAttachmentFormat = ToVk(desc.depth_format);
                ri.stencilAttachmentFormat = desc.depth_format == Rhi::Format::D32_FLOAT_S8 ? ri.depthAttachmentFormat : VK_FORMAT_UNDEFINED;
            }

            VkGraphicsPipelineCreateInfo pi = VkStruct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
            pi.pNext = &ri;
            pi.stageCount = 2;
            pi.pStages = stages;
            pi.pVertexInputState = &vi;
            pi.pInputAssemblyState = &ia;
            pi.pViewportState = &vp;
            pi.pRasterizationState = &rs;
            pi.pMultisampleState = &ms;
            pi.pDepthStencilState = &ds;
            pi.pColorBlendState = &cb;
            pi.pDynamicState = &dy;
            pi.layout = m_pipeline_layout;
            auto p = std::make_unique<VulkanPipeline>();
            const VkResult r = vkCreateGraphicsPipelines(m_device, m_pipeline_cache, 1, &pi, nullptr, &p->pipeline);
            vkDestroyShaderModule(m_device, modules[0], nullptr);
            vkDestroyShaderModule(m_device, modules[1], nullptr);
            if (!Check(r, "vkCreateGraphicsPipelines"))
            {
                LOG_GPU(ERROR, "  pipeline: blend %d, colour fmt %d, second fmt %d, depth fmt %d, topology %d, %zu elements",
                        int(desc.blend), int(desc.color_format), int(desc.second_format), int(desc.depth_format), int(desc.topology),
                        desc.elements.size());
                return nullptr;
            }
            p->owner = m_self;
            std::lock_guard lock(m_garbage_mutex);
            m_live_pipelines.insert(p.get());
            return p;
        }

        // ---- Resources -----------------------------------------------------------------------

        std::unique_ptr<Rhi::Texture> CreateTexture(const Rhi::TextureDesc& desc) override
        {
            auto t = std::make_unique<VulkanTexture>();
            t->desc = desc;
            t->name = desc.name != nullptr ? desc.name : "";
            t->desc.name = nullptr;
            t->format = ToVk(desc.format);
            if (t->format == VK_FORMAT_UNDEFINED)
            {
                LOG_GPU(ERROR, "Vulkan: texture '%s': no Vulkan format for RHI format %d", t->name.c_str(), int(desc.format));
                return nullptr;
            }
            t->aspect = desc.depth_stencil ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
            VkImageCreateInfo ci = VkStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
            ci.imageType = desc.kind == Rhi::TextureKind::Texture3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
            ci.format = t->format;
            ci.extent = {desc.width, desc.height, desc.kind == Rhi::TextureKind::Texture3D ? desc.depth : 1};
            ci.mipLevels = desc.mips;
            t->layers = desc.kind == Rhi::TextureKind::Cube ? 6 : 1;
            ci.arrayLayers = t->layers;
            if (desc.kind == Rhi::TextureKind::Cube)
                ci.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
            ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.tiling = VK_IMAGE_TILING_OPTIMAL;
            ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            if (desc.render_target)
                ci.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            if (desc.depth_stencil)
                ci.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
            if (desc.unordered_access)
                ci.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
            t->usage = ci.usage;
            ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            VkImageFormatProperties props{};
            if (vkGetPhysicalDeviceImageFormatProperties(m_adapter, ci.format, ci.imageType, ci.tiling, ci.usage, ci.flags, &props) !=
                VK_SUCCESS)
            {
                LOG_GPU(ERROR, "Vulkan: texture '%s': format %d with usage 0x%X is not supported by this GPU", t->name.c_str(),
                        int(ci.format), unsigned(ci.usage));
                return nullptr;
            }
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO;
            if (desc.render_target || desc.depth_stencil || desc.unordered_access)
                ai.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
            if (!Check(vmaCreateImage(m_allocator, &ci, &ai, &t->image, &t->allocation, nullptr), "vmaCreateImage"))
                return nullptr;
            if ((desc.render_target || desc.depth_stencil) && desc.kind == Rhi::TextureKind::Texture2D)
            {
                VkImageViewCreateInfo vi = VkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
                vi.image = t->image;
                vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = t->format;
                vi.subresourceRange = {t->aspect, 0, 1, 0, 1};
                if (!Check(vkCreateImageView(m_device, &vi, nullptr, &t->attachment), "vkCreateImageView (attachment)"))
                {
                    vmaDestroyImage(m_allocator, t->image, t->allocation);
                    return nullptr;
                }
            }
            Name(VK_OBJECT_TYPE_IMAGE, uint64_t(t->image), t->name.c_str());
            t->owner = m_self;
            {
                std::lock_guard lock(m_garbage_mutex);
                m_live_textures.insert(t.get());
            }
            return t;
        }

        void UploadTexture(Rhi::Texture& texture, const void* data, uint32_t row_pitch, uint32_t slice, uint32_t mip) override
        {
            auto& t = static_cast<VulkanTexture&>(texture);
            if (!EnsureOpen())
                return;
            EndRendering();
            if (mip >= t.desc.mips)
                return;
            const uint32_t width = std::max(t.desc.width >> mip, 1u), height = std::max(t.desc.height >> mip, 1u);
            const bool bc = Rhi::IsBlockCompressed(t.desc.format);
            const uint32_t unit = Rhi::FormatBytes(t.desc.format); // per texel, or per 4x4 block
            const uint32_t columns = bc ? (width + 3) / 4 : width;
            const uint32_t rows = bc ? (height + 3) / 4 : height;
            const uint32_t row_bytes = columns * unit;
            if (row_pitch < row_bytes)
            {
                LOG_GPU(ERROR, "Vulkan: UploadTexture '%s': row pitch %u is less than a row (%u bytes)", t.name.c_str(), row_pitch,
                        row_bytes);
                return;
            }
            const StagingSpan span = Stage(VkDeviceSize(row_bytes) * rows, unit % 3 == 0 ? 48 : 16);
            if (span.data == nullptr)
                return;
            const auto* src = static_cast<const uint8_t*>(data);
            for (uint32_t y = 0; y < rows; ++y)
                std::memcpy(span.data + size_t(y) * row_bytes, src + size_t(y) * row_pitch, row_bytes);
            Use(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = span.offset;
            region.imageSubresource = {t.aspect, mip, t.desc.kind == Rhi::TextureKind::Cube ? slice : 0, 1};
            region.imageOffset = {0, 0, t.desc.kind == Rhi::TextureKind::Texture3D ? int32_t(slice) : 0};
            region.imageExtent = {width, height, 1};
            vkCmdCopyBufferToImage(m_frames[m_frame_slot].commands, span.buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        }

        // A view of the texture with the swizzle, at an index of the set for its kind (2D, 3D
        // or cube; one index space for the three, as D3D12's one heap). The texture is moved to
        // a shader-readable layout before the next draw (as the D3D12 backend's pending views).
        uint32_t TextureIndex(Rhi::Texture& texture, const Rhi::Swizzle& swizzle) override
        {
            auto& t = static_cast<VulkanTexture&>(texture);
            if (std::find(m_pending_sampled.begin(), m_pending_sampled.end(), &t) == m_pending_sampled.end())
                m_pending_sampled.push_back(&t);
            for (const auto& v : t.views)
                if (v.swizzle == swizzle)
                    return v.index;
            uint32_t index = 0;
            if (!m_free_views.empty())
            {
                index = m_free_views.back();
                m_free_views.pop_back();
            }
            else if (m_next_view < m_view_capacity)
                index = m_next_view++;
            else
            {
                if (!m_views_full_logged)
                {
                    m_views_full_logged = true;
                    LOG_GPU(ERROR, "Vulkan: out of bindless texture views (%u)", m_view_capacity);
                }
                return 0;
            }
            VkImageView view = CreateSampledView(t, swizzle);
            if (view == VK_NULL_HANDLE)
            {
                m_free_views.push_back(index);
                return 0;
            }
            WriteView(t.desc.kind, index, view);
            t.views.push_back({swizzle, index, view});
            return index;
        }

        uint32_t SamplerIndex(const Rhi::SamplerDesc& desc) override
        {
            for (size_t i = 0; i < m_sampler_descs.size(); ++i)
                if (m_sampler_descs[i] == desc)
                    return uint32_t(i);
            if (m_sampler_descs.size() >= m_sampler_capacity)
            {
                LOG_GPU(ERROR, "Vulkan: out of samplers (%u)", m_sampler_capacity);
                return 0;
            }
            VkSamplerCreateInfo si = VkStruct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
            si.magFilter = desc.mag == Rhi::Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            si.minFilter = desc.min == Rhi::Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            si.mipmapMode = desc.mip == Rhi::Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
            si.addressModeU = ToVk(desc.u);
            si.addressModeV = ToVk(desc.v);
            si.addressModeW = ToVk(desc.w);
            si.maxLod = VK_LOD_CLAMP_NONE;
            si.mipLodBias = desc.mip_bias;
            si.anisotropyEnable = desc.anisotropy > 1 && m_anisotropy ? VK_TRUE : VK_FALSE;
            si.maxAnisotropy = float(desc.anisotropy);
            if (desc.anisotropy > 1)
                si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; // as D3D12_FILTER_ANISOTROPIC
            si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; // D3D12's default border colour (0, 0, 0, 0)
            VkSampler sampler = VK_NULL_HANDLE;
            if (!Check(vkCreateSampler(m_device, &si, nullptr, &sampler), "vkCreateSampler"))
                return 0;
            const uint32_t index = uint32_t(m_sampler_descs.size());
            VkDescriptorImageInfo ii{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
            VkWriteDescriptorSet w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = m_bindless[3];
            w.dstArrayElement = index;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            w.pImageInfo = &ii;
            vkUpdateDescriptorSets(m_device, 1, &w, 0, nullptr);
            m_sampler_descs.push_back(desc);
            m_samplers.push_back(sampler);
            return index;
        }

        std::unique_ptr<Rhi::Buffer> CreateBuffer(uint32_t size, const char* name) override
        {
            auto b = std::make_unique<VulkanBuffer>();
            b->size = size;
            if (!MakeBuffer(*b, size, 0, name))
                return nullptr;
            return b;
        }

        void UploadBuffer(Rhi::Buffer& buffer, uint32_t offset, const void* data, uint32_t size) override
        {
            auto& b = static_cast<VulkanBuffer&>(buffer);
            if (size == 0 || !EnsureOpen())
                return;
            if (uint64_t(offset) + size > b.size)
            {
                LOG_GPU(ERROR, "Vulkan: UploadBuffer of %u bytes at %u overruns a %u-byte buffer", size, offset, b.size);
                return;
            }
            EndRendering();
            const StagingSpan span = Stage(size, 16);
            if (span.data == nullptr)
                return;
            std::memcpy(span.data, data, size);
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            // Earlier reads of the buffer finish before the copy; the copy finishes before later
            // reads (ordered with the draws recorded around it, as the RHI requires).
            MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            const VkBufferCopy region{span.offset, offset, size};
            vkCmdCopyBuffer(cb, span.buffer, b.buffer, 1, &region);
            MemoryBarrier(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        }

        // ---- Render target operations --------------------------------------------------------

        void ClearTexture(Rhi::Texture& target, const float rgba[4], const Rhi::Rect* rect) override
        {
            // As the D3D12 backend: only render targets are cleared (it clears through their
            // render-target views); a clear of any other texture does nothing.
            auto& t = static_cast<VulkanTexture&>(target);
            if (!t.desc.render_target || !EnsureOpen())
                return;
            EndRendering();
            VkClearColorValue value{};
            if (IntegerFormat(t.desc.format))
                for (int i = 0; i < 4; ++i)
                    value.uint32[i] = uint32_t(std::max(0.0f, rgba[i]));
            else
                std::memcpy(value.float32, rgba, sizeof(value.float32));
            if (rect == nullptr || Whole(t, *rect))
            {
                Use(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, t.layers};
                vkCmdClearColorImage(m_frames[m_frame_slot].commands, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
                return;
            }
            VkClearValue clear{};
            clear.color = value;
            ClearRect(t, clear, *rect);
        }

        void ClearDepth(Rhi::Texture& depth, float value, uint8_t stencil, const Rhi::Rect* rect) override
        {
            auto& t = static_cast<VulkanTexture&>(depth);
            if (!t.desc.depth_stencil || !EnsureOpen()) // as the D3D12 backend: depth-stencil textures only
                return;
            EndRendering();
            const VkClearDepthStencilValue ds{value, stencil};
            if (rect == nullptr || Whole(t, *rect))
            {
                Use(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                const VkImageSubresourceRange range{t.aspect, 0, 1, 0, 1};
                vkCmdClearDepthStencilImage(m_frames[m_frame_slot].commands, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &ds, 1, &range);
                return;
            }
            VkClearValue clear{};
            clear.depthStencil = ds;
            ClearRect(t, clear, *rect);
        }

        void CopyTexture(Rhi::Texture& dst, uint32_t dst_x, uint32_t dst_y, Rhi::Texture& src, uint32_t src_x, uint32_t src_y,
                         uint32_t width, uint32_t height) override
        {
            auto& d = static_cast<VulkanTexture&>(dst);
            auto& s = static_cast<VulkanTexture&>(src);
            // As the D3D12 backend: a copy within one texture is skipped, and the rectangle is
            // clipped to both textures.
            if (!EnsureOpen() || &d == &s)
                return;
            width = std::min({width, s.desc.width - std::min(src_x, s.desc.width), d.desc.width - std::min(dst_x, d.desc.width)});
            height = std::min({height, s.desc.height - std::min(src_y, s.desc.height), d.desc.height - std::min(dst_y, d.desc.height)});
            if (width == 0 || height == 0)
                return;
            EndRendering();
            const VkImageLayout src_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            Use(s, src_layout, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            Use(d, dst_layout, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageCopy regions[2]{};
            uint32_t count = 0;
            for (VkImageAspectFlags aspect : {VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT), VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT),
                                              VkImageAspectFlags(VK_IMAGE_ASPECT_STENCIL_BIT)})
            {
                if (!(s.aspect & aspect) || !(d.aspect & aspect))
                    continue;
                VkImageCopy& r = regions[count++];
                r.srcSubresource = {aspect, 0, 0, 1};
                r.srcOffset = {int32_t(src_x), int32_t(src_y), 0};
                r.dstSubresource = {aspect, 0, 0, 1};
                r.dstOffset = {int32_t(dst_x), int32_t(dst_y), 0};
                r.extent = {width, height, 1};
            }
            if (count == 0)
            {
                LOG_GPU(ERROR, "Vulkan: CopyTexture between '%s' and '%s': no common aspect", s.name.c_str(), d.name.c_str());
                return;
            }
            vkCmdCopyImage(m_frames[m_frame_slot].commands, s.image, src_layout, d.image, dst_layout, count, regions);
        }

        // Vulkan copies no stencil into a colour image (before VK_KHR_maintenance8): the stencil
        // aspect goes to a buffer (one byte a texel, tightly packed) and from it into the R8
        // image. The buffer is the device's, kept for the next copy.
        void CopyStencil(Rhi::Texture& dst, Rhi::Texture& depth_stencil) override
        {
            auto& d = static_cast<VulkanTexture&>(dst);
            auto& s = static_cast<VulkanTexture&>(depth_stencil);
            if (!EnsureOpen() || s.desc.format != Rhi::Format::D32_FLOAT_S8 || d.desc.format != Rhi::Format::R8_UNORM ||
                d.desc.width != s.desc.width || d.desc.height != s.desc.height)
                return;
            const uint32_t bytes = s.desc.width * s.desc.height;
            if (m_stencil_scratch == nullptr || m_stencil_scratch->Size() < bytes)
            {
                m_stencil_scratch.reset();
                m_stencil_scratch = CreateBuffer(bytes, "stencil copy (depth resolves)");
                if (m_stencil_scratch == nullptr)
                    return;
            }
            auto& b = static_cast<VulkanBuffer&>(*m_stencil_scratch);
            EndRendering();
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            Use(s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            Use(d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            auto buffer_barrier = [&](VkAccessFlags2 from, VkAccessFlags2 to) {
                VkBufferMemoryBarrier2 bb = VkStruct<VkBufferMemoryBarrier2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
                bb.srcStageMask = bb.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                bb.srcAccessMask = from;
                bb.dstAccessMask = to;
                bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bb.buffer = b.buffer;
                bb.size = VK_WHOLE_SIZE;
                VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
                di.bufferMemoryBarrierCount = 1;
                di.pBufferMemoryBarriers = &bb;
                vkCmdPipelineBarrier2(cb, &di);
            };
            // The last copy's read of the buffer is done before this one writes it.
            buffer_barrier(VK_ACCESS_2_TRANSFER_READ_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkBufferImageCopy c{};
            c.imageSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
            c.imageExtent = {s.desc.width, s.desc.height, 1};
            vkCmdCopyImageToBuffer(cb, s.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.buffer, 1, &c);
            buffer_barrier(VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            vkCmdCopyBufferToImage(cb, b.buffer, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }

        // ---- Draw state and draws ------------------------------------------------------------

        void SetRenderTarget(Rhi::Texture& target, Rhi::Texture* depth) override
        {
            // As the D3D12 backend: a texture without a render-target view leaves the target as
            // it was; one without a depth view means no depth.
            auto& t = static_cast<VulkanTexture&>(target);
            if (t.attachment != VK_NULL_HANDLE && t.desc.render_target)
                m_rt = &t;
            auto* d = static_cast<VulkanTexture*>(depth);
            m_depth = d != nullptr && d->attachment != VK_NULL_HANDLE && d->desc.depth_stencil ? d : nullptr;
            m_rt2 = nullptr;
        }

        void SetRenderTargets(Rhi::Texture& target, Rhi::Texture& second, Rhi::Texture* depth) override
        {
            SetRenderTarget(target, depth);
            auto& s = static_cast<VulkanTexture&>(second);
            m_rt2 = s.attachment != VK_NULL_HANDLE && s.desc.render_target ? &s : nullptr;
        }

        void SetViewport(float x, float y, float width, float height, float nearest, float farthest) override
        {
            m_viewport = {x, y, width, height, nearest, farthest};
        }

        void SetScissor(int32_t left, int32_t top, int32_t right, int32_t bottom) override { m_scissor = {left, top, right, bottom}; }

        void SetPipeline(Rhi::Pipeline& pipeline) override { m_pipeline = &static_cast<VulkanPipeline&>(pipeline); }

        void SetStencilRef(uint8_t ref) override { m_stencil_ref = ref; }

        // Copied into the frame's upload memory; bound at the next draw, both as the block's
        // uniform buffer (set 4) and, for the vertex, pixel and shared blocks, as its address.
        void SetConstants(Rhi::ConstantBlock block, const void* data, uint32_t size) override
        {
            const uint32_t b = uint32_t(block);
            if (b >= kConstantBlocks || size == 0 || !EnsureOpen())
                return;
            const StagingSpan span = Stage(size, m_constant_alignment, kConstantRange);
            if (span.data == nullptr)
                return;
            std::memcpy(span.data, data, size);
            m_blocks[b] = {span.chunk, span.offset, std::min<VkDeviceSize>(size, kConstantRange)};
            m_constants_dirty = true;
        }

        void SetVertexBuffer(uint32_t slot, const void* data, uint32_t size, uint32_t stride) override
        {
            if (size == 0 || !EnsureOpen())
                return;
            const StagingSpan span = Stage(size, 16);
            if (span.data == nullptr)
                return;
            std::memcpy(span.data, data, size);
            BindVertexBuffer(slot, span.buffer, span.offset, size, stride);
        }

        void SetIndexBuffer(const void* data, uint32_t size, bool index32) override
        {
            if (size == 0 || !EnsureOpen())
                return;
            const StagingSpan span = Stage(size, 16);
            if (span.data == nullptr)
                return;
            std::memcpy(span.data, data, size);
            vkCmdBindIndexBuffer(m_frames[m_frame_slot].commands, span.buffer, span.offset, index32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
        }

        void SetVertexBuffer(uint32_t slot, Rhi::Buffer& buffer, uint32_t offset, uint32_t size, uint32_t stride) override
        {
            auto& b = static_cast<VulkanBuffer&>(buffer);
            if (!EnsureOpen())
                return;
            BindVertexBuffer(slot, b.buffer, offset, size, stride);
        }

        void SetIndexBuffer(Rhi::Buffer& buffer, uint32_t offset, uint32_t size, bool index32) override
        {
            (void)size; // the draw's index count bounds the read
            auto& b = static_cast<VulkanBuffer&>(buffer);
            if (!EnsureOpen())
                return;
            vkCmdBindIndexBuffer(m_frames[m_frame_slot].commands, b.buffer, offset, index32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
        }

        void CountPixels(uint64_t tag) override { m_count_next = tag; }
        bool PixelsCounted(uint64_t tag, uint64_t& pixels) const override
        {
            const auto it = m_counted.find(tag);
            if (it == m_counted.end())
                return false;
            pixels = it->second;
            return true;
        }

        void Draw(uint32_t vertex_count, uint32_t first_vertex) override
        {
            if (PrepareDraw())
            {
                Counted([&](VkCommandBuffer cb) { vkCmdDraw(cb, vertex_count, 1, first_vertex, 0); });
                FinishDraw();
            }
            m_count_next.reset(); // also of a draw that could not be made
        }

        void DrawIndexed(uint32_t index_count, int32_t base_vertex) override
        {
            if (PrepareDraw())
            {
                Counted([&](VkCommandBuffer cb) { vkCmdDrawIndexed(cb, index_count, 1, 0, base_vertex, 0); });
                FinishDraw();
            }
            m_count_next.reset(); // also of a draw that could not be made
        }

        // ---- Ray tracing, compute, stream output, reads (milestone 4) --------------------------

        bool RayTracingSupported() const override { return m_ray_tracing; }
        // Ray queries work in every stage where the device has them.
        bool RasterRayQueries() const override { return m_ray_tracing; }

        // Set 5 of the frame's draws (xenos_shader_common.h: t0-t2 space5), and the ray
        // constants (b5 space4: the fifth constant slot). Absent parts get the empty scene and
        // the small buffer, which the shaders do not read (they trace only when the draw's
        // constants say so).
        void SetRasterRayBindings(const Rhi::RasterRayBindings* bindings) override
        {
            if (!m_ray_tracing || !EnsureOpen())
                return;
            VkAccelerationStructureKHR scene = static_cast<VulkanAccelerationStructure&>(*m_empty_scene).handle;
            VkBuffer buffers[2] = {static_cast<VulkanBuffer&>(*m_dummy_buffer).buffer, static_cast<VulkanBuffer&>(*m_dummy_buffer).buffer};
            if (bindings != nullptr)
            {
                auto* s = static_cast<VulkanAccelerationStructure*>(bindings->scene);
                if (s != nullptr && s->handle != VK_NULL_HANDLE)
                    scene = s->handle;
                for (int i = 0; i < 2; ++i)
                    if (auto* b = static_cast<VulkanBuffer*>(bindings->buffers[i]); b != nullptr)
                        buffers[i] = b->buffer;
                if (bindings->constants_size != 0)
                {
                    const StagingSpan span = Stage(bindings->constants_size, m_constant_alignment, kConstantRange);
                    if (span.data == nullptr)
                        return;
                    std::memcpy(span.data, bindings->constants, bindings->constants_size);
                    m_blocks[kConstantBlocks] = {span.chunk, span.offset, std::min<VkDeviceSize>(bindings->constants_size, kConstantRange)};
                    m_constants_dirty = true;
                }
            }
            BindRasterRays(scene, buffers);
        }

        std::unique_ptr<Rhi::Buffer> CreateStreamOutputBuffer(uint32_t size, const char* name) override
        {
            if (!m_ray_tracing)
                return nullptr;
            auto b = std::make_unique<VulkanBuffer>();
            b->size = (size + 15) & ~15u;
            b->stream_output = true;
            // + the transform feedback byte counter (u32) at offset size, as the D3D12 backend's
            // filled-size counter.
            if (!MakeBuffer(*b, VkDeviceSize(b->size) + 16,
                            VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT | VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT,
                            name))
                return nullptr;
            return b;
        }

        void SetStreamOutput(Rhi::Buffer* buffer, bool reset) override
        {
            if (!m_ray_tracing || !EnsureOpen())
                return;
            auto* b = static_cast<VulkanBuffer*>(buffer);
            m_stream_output = b != nullptr && b->stream_output ? b : nullptr;
            if (m_stream_output != nullptr && reset)
                m_stream_output->so_reset = true; // the next capture writes from offset 0 (no counter)
        }

        std::unique_ptr<Rhi::AccelerationStructure> CreateAccelerationStructure(const char* name) override
        {
            if (!m_ray_tracing)
                return nullptr;
            auto a = std::make_unique<VulkanAccelerationStructure>();
            a->name = name != nullptr ? name : "";
            a->owner = m_self;
            std::lock_guard lock(m_garbage_mutex);
            m_live_structures.insert(a.get());
            return a;
        }

        bool BuildBottomLevel(Rhi::AccelerationStructure& blas, const std::vector<Rhi::RayGeometry>& geometry, bool fast_build) override
        {
            if (!m_ray_tracing || geometry.empty() || !EnsureOpen())
                return false;
            std::vector<VkAccelerationStructureGeometryKHR> geometries;
            std::vector<uint32_t> counts;
            for (const auto& g : geometry)
            {
                auto* b = static_cast<VulkanBuffer*>(g.vertices);
                if (b == nullptr || b->address == 0 || g.vertex_count < 3)
                    continue;
                VkAccelerationStructureGeometryKHR d = VkStruct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
                d.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
                d.flags = g.opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;
                // VERIFIED_NOOP: g.opacity (opacity micromaps) is given only where RenderCaps::omm_on,
                // which this backend never reports; the triangles stay ordinary.
                auto& t = d.geometry.triangles;
                t.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
                t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
                t.vertexData.deviceAddress = b->address + g.offset;
                t.vertexStride = g.stride;
                const uint32_t vertices = g.vertex_count - g.vertex_count % 3;
                t.maxVertex = vertices - 1;
                t.indexType = VK_INDEX_TYPE_NONE_KHR;
                geometries.push_back(d);
                counts.push_back(vertices / 3);
            }
            if (geometries.empty())
                return false;
            Rhi::ScopedMarker marker(*this, "BLAS build");
            return BuildStructure(m_frames[m_frame_slot].commands, static_cast<VulkanAccelerationStructure&>(blas),
                                  VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                  fast_build ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR
                                             : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
                                  geometries, counts);
        }

        bool BuildTopLevel(Rhi::AccelerationStructure& tlas, const std::vector<Rhi::RayInstance>& instances) override
        {
            if (!m_ray_tracing || instances.empty() || !EnsureOpen())
                return false;
            const StagingSpan span = Stage(instances.size() * sizeof(VkAccelerationStructureInstanceKHR), 16);
            if (span.data == nullptr)
                return false;
            auto* out = reinterpret_cast<VkAccelerationStructureInstanceKHR*>(span.data);
            uint32_t n = 0;
            for (const auto& i : instances)
            {
                auto* blas = static_cast<VulkanAccelerationStructure*>(i.blas);
                if (blas == nullptr || blas->handle == VK_NULL_HANDLE)
                    continue;
                // The same 64 bytes as D3D12_RAYTRACING_INSTANCE_DESC: a 3x4 row-major transform,
                // the 24-bit id (InstanceID(): the custom index), the mask, the structure's address.
                VkAccelerationStructureInstanceKHR d{};
                std::memcpy(&d.transform, i.transform, sizeof(d.transform));
                d.instanceCustomIndex = i.id & 0xFFFFFF;
                d.mask = i.mask;
                d.accelerationStructureReference = blas->address;
                out[n++] = d;
            }
            if (n == 0)
                return false;
            VkAccelerationStructureGeometryKHR g = VkStruct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
            g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
            g.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
            g.geometry.instances.data.deviceAddress = m_frames[m_frame_slot].staging[span.chunk].address + span.offset;
            Rhi::ScopedMarker marker(*this, "TLAS build");
            return BuildStructure(m_frames[m_frame_slot].commands, static_cast<VulkanAccelerationStructure&>(tlas),
                                  VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
                                  {g}, {n});
        }

        void CopyBuffer(Rhi::Buffer& dst, uint32_t dst_offset, Rhi::Buffer& src, uint32_t src_offset, uint32_t size) override
        {
            auto& d = static_cast<VulkanBuffer&>(dst);
            auto& s = static_cast<VulkanBuffer&>(src);
            if (size == 0 || &d == &s || dst_offset + uint64_t(size) > d.size || src_offset + uint64_t(size) > s.size || !EnsureOpen())
                return;
            EndRendering();
            MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
            const VkBufferCopy region{src_offset, dst_offset, size};
            vkCmdCopyBuffer(m_frames[m_frame_slot].commands, s.buffer, d.buffer, 1, &region);
            MemoryBarrier(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          kAnyRead | VK_ACCESS_2_MEMORY_WRITE_BIT);
            m_so_sync = true;
        }

        uint64_t RequestRead(Rhi::Texture& texture) override
        {
            auto& t = static_cast<VulkanTexture&>(texture);
            if (t.desc.kind != Rhi::TextureKind::Texture2D || t.desc.depth_stencil || Rhi::IsBlockCompressed(t.desc.format) ||
                Rhi::FormatBytes(t.desc.format) == 0 || !EnsureOpen())
                return 0;
            EndRendering();
            PendingRead r;
            r.row_bytes = t.desc.width * Rhi::FormatBytes(t.desc.format);
            r.rows = t.desc.height;
            const VkDeviceSize bytes = VkDeviceSize(r.row_bytes) * r.rows;
            // A buffer from an earlier read if one is big enough (reads made every frame).
            for (size_t i = 0; i < m_read_pool.size() && r.buffer == VK_NULL_HANDLE; ++i)
                if (m_read_pool[i].capacity >= bytes)
                {
                    r.buffer = m_read_pool[i].buffer, r.allocation = m_read_pool[i].allocation;
                    r.capacity = m_read_pool[i].capacity, r.mapped = m_read_pool[i].mapped;
                    m_read_pool.erase(m_read_pool.begin() + std::ptrdiff_t(i));
                }
            if (r.buffer == VK_NULL_HANDLE)
            {
                VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
                bi.size = bytes;
                bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
                VmaAllocationCreateInfo ai{};
                ai.usage = VMA_MEMORY_USAGE_AUTO;
                ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                VmaAllocationInfo info{};
                if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &r.buffer, &r.allocation, &info), "vmaCreateBuffer (RequestRead)"))
                    return 0;
                r.capacity = bytes;
                r.mapped = static_cast<const uint8_t*>(info.pMappedData);
            }
            Use(t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {t.desc.width, t.desc.height, 1};
            vkCmdCopyImageToBuffer(m_frames[m_frame_slot].commands, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.buffer, 1, &region);
            MemoryBarrier(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                          VK_ACCESS_2_HOST_READ_BIT);
            r.ticket = m_next_read++;
            r.frame = m_frame_number;
            r.slot = m_frame_slot;
            // Reads never fetched (their requester went away) go, oldest first, once the GPU is
            // done with them.
            if (m_reads.size() >= 64)
            {
                RetireReadBuffer(m_reads.front());
                m_reads.erase(m_reads.begin());
            }
            m_reads.push_back(r);
            return r.ticket;
        }

        bool FetchRead(uint64_t ticket, std::vector<uint8_t>& data) override
        {
            for (size_t i = 0; i < m_reads.size(); ++i)
            {
                PendingRead& r = m_reads[i];
                if (r.ticket != ticket)
                    continue;
                if (!FrameDone(r.frame, r.slot))
                    return false;
                vmaInvalidateAllocation(m_allocator, r.allocation, 0, VK_WHOLE_SIZE);
                data.assign(r.mapped, r.mapped + size_t(r.row_bytes) * r.rows);
                if (m_read_pool.size() < 8)
                    m_read_pool.push_back(r); // the GPU is done with it
                else
                    vmaDestroyBuffer(m_allocator, r.buffer, r.allocation);
                m_reads.erase(m_reads.begin() + std::ptrdiff_t(i));
                return true;
            }
            return false;
        }

        std::unique_ptr<Rhi::ComputePipeline> CreateComputePipeline(const std::string& hlsl, const char* name, std::string& error) override
        {
            Bytes payload;
            payload.PutString(name != nullptr ? name : "");
            const uint64_t key = RecipeKey(kRecipeCompute, payload.data, {Hash(hlsl.data(), hlsl.size())});
            if (auto p = TakePrebuilt(m_prebuilt_compute, key))
                return p;
            const auto t0 = std::chrono::steady_clock::now();
            std::vector<uint8_t> spirv;
            std::unique_ptr<Rhi::ComputePipeline> p;
            if (!m_ray_tracing)
                error = "no ray tracing on this device";
            else if (CompileCached(hlsl, L"cs_6_5", ComputeBindArgs(), spirv, error))
                p = MakeComputeFromSpirv(spirv, name, error);
            if (p != nullptr)
                Remember(key, kRecipeCompute, std::move(payload.data), {&spirv});
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        // Rhi::ComputeBindings through set 4 of m_compute_layout (CreateRayBindings), the
        // bindless textures and samplers through sets 0 and 3, as the draws'.
        void Dispatch(Rhi::ComputePipeline& pipeline, const Rhi::ComputeBindings& bindings, uint32_t x, uint32_t y, uint32_t z) override
        {
            auto& p = static_cast<VulkanComputePipeline&>(pipeline);
            if (static bool logged = false; bindings.output_buffer != nullptr && !logged)
            {
                // Only the opacity bake writes a buffer, and it runs only where RenderCaps::omm_on
                // (D3D12, DXR 1.2); this backend does not bind u6.
                logged = true;
                LOG_GPU(WARN, "Vulkan: a compute dispatch's buffer output (u6) is not bound by this backend; ignored");
            }
            if (!m_ray_tracing || p.fixed || !EnsureOpen())
                return;
            BeginCompute();
            Frame& f = m_frames[m_frame_slot];
            VkDescriptorSet set = AllocateFrameSet(m_compute_set_layout);
            if (set == VK_NULL_HANDLE)
                return;
            const StagingSpan constants = Stage(std::max<uint32_t>(bindings.constants_size, 16), m_constant_alignment, kConstantRange);
            if (constants.data == nullptr)
                return;
            std::memset(constants.data, 0, 16);
            if (bindings.constants_size != 0)
                std::memcpy(constants.data, bindings.constants, bindings.constants_size);
            auto* scene = static_cast<VulkanAccelerationStructure*>(bindings.scene);
            VkAccelerationStructureKHR structure = scene != nullptr && scene->handle != VK_NULL_HANDLE
                                                       ? scene->handle
                                                       : static_cast<VulkanAccelerationStructure&>(*m_empty_scene).handle;
            VkWriteDescriptorSetAccelerationStructureKHR as = VkStruct<VkWriteDescriptorSetAccelerationStructureKHR>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR);
            as.accelerationStructureCount = 1;
            as.pAccelerationStructures = &structure;
            VkDescriptorBufferInfo ubo{constants.buffer, constants.offset, std::max<VkDeviceSize>(bindings.constants_size, kConstantRange)};
            VkDescriptorBufferInfo ssbo[2];
            for (int i = 0; i < 2; ++i)
            {
                auto* b = static_cast<VulkanBuffer*>(bindings.buffers[i]);
                ssbo[i] = {b != nullptr ? b->buffer : static_cast<VulkanBuffer&>(*m_dummy_buffer).buffer, 0, VK_WHOLE_SIZE};
            }
            Rhi::Texture* outputs[kComputeOutputs] = {bindings.output, bindings.more_outputs[0], bindings.more_outputs[1],
                                                      bindings.more_outputs[2], bindings.more_outputs[3], bindings.more_outputs[4]};
            VkDescriptorImageInfo images[kComputeOutputs];
            for (uint32_t i = 0; i < kComputeOutputs; ++i)
            {
                auto* t = static_cast<VulkanTexture*>(outputs[i]);
                if (t != nullptr && (!t->desc.unordered_access || t->desc.kind != Rhi::TextureKind::Texture2D))
                {
                    LOG_GPU(ERROR, "Vulkan: compute output '%s' was not made with unordered_access", t->name.c_str());
                    t = nullptr;
                }
                if (t == nullptr)
                    t = &static_cast<VulkanTexture&>(*m_dummy_storage);
                VkImageView view = DirectView(*t);
                if (view == VK_NULL_HANDLE)
                    return;
                Use(*t, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, kStorageAccess);
                images[i] = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
            }
            VkWriteDescriptorSet writes[5]{};
            for (auto& w : writes)
            {
                w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w.dstSet = set;
            }
            writes[0].dstBinding = 0, writes[0].descriptorCount = 1, writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[0].pBufferInfo = &ubo;
            writes[1].pNext = &as;
            writes[1].dstBinding = 1, writes[1].descriptorCount = 1;
            writes[1].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            writes[2].dstBinding = 2, writes[2].descriptorCount = 1, writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[2].pBufferInfo = &ssbo[0];
            writes[3].dstBinding = 3, writes[3].descriptorCount = 1, writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[3].pBufferInfo = &ssbo[1];
            writes[4].dstBinding = 4, writes[4].descriptorCount = kComputeOutputs; // across bindings 4-9 (consecutive, alike)
            writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[4].pImageInfo = images;
            vkUpdateDescriptorSets(m_device, 5, writes, 0, nullptr);
            VkCommandBuffer cb = f.commands;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_compute_layout, 0, 4, m_bindless, 0, nullptr);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_compute_layout, 4, 1, &set, 0, nullptr);
            vkCmdDispatch(cb, x, y, z);
        }

        std::unique_ptr<Rhi::ComputePipeline> CreateFixedComputePipeline(const Rhi::FixedComputeDesc& desc, std::string& error) override
        {
            uint64_t key = 0;
            std::vector<uint8_t> payload;
            if (!m_cache_dir.empty() && desc.spirv != nullptr)
            {
                payload = FixedPayload(desc);
                key = RecipeKey(kRecipeFixed, payload, {Hash(desc.spirv, desc.spirv_size)});
                if (auto p = TakePrebuilt(m_prebuilt_compute, key))
                    return p;
            }
            const auto t0 = std::chrono::steady_clock::now();
            auto p = MakeFixedComputePipeline(desc, error);
            if (p != nullptr && key != 0)
            {
                const std::vector<uint8_t> spirv(static_cast<const uint8_t*>(desc.spirv),
                                                 static_cast<const uint8_t*>(desc.spirv) + desc.spirv_size);
                Remember(key, kRecipeFixed, std::move(payload), {&spirv});
            }
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        void DispatchFixed(Rhi::ComputePipeline& pipeline, const Rhi::FixedComputeBindings& bindings, uint32_t x, uint32_t y,
                           uint32_t z) override
        {
            auto& p = static_cast<VulkanComputePipeline&>(pipeline);
            if (!p.fixed || !EnsureOpen())
                return;
            if (bindings.texture_count != p.textures || bindings.storage_count != p.storage_textures)
            {
                LOG_GPU(ERROR, "Vulkan: a fixed-binding dispatch got %u textures and %u storage textures for %u and %u",
                        bindings.texture_count, bindings.storage_count, p.textures, p.storage_textures);
                return;
            }
            std::vector<VkDescriptorImageInfo> images(p.textures + p.storage_textures);
            for (uint32_t i = 0; i < images.size(); ++i)
            {
                const bool storage = i >= p.textures;
                auto* t = static_cast<VulkanTexture*>(storage ? bindings.storage[i - p.textures] : bindings.textures[i]);
                if (t == nullptr || t->desc.kind != Rhi::TextureKind::Texture2D || (storage && !t->desc.unordered_access))
                {
                    LOG_GPU(ERROR, "Vulkan: a fixed-binding dispatch's resource %u is missing", i);
                    return;
                }
            }
            BeginCompute();
            for (uint32_t i = 0; i < images.size(); ++i)
            {
                const bool storage = i >= p.textures;
                auto& t = static_cast<VulkanTexture&>(storage ? *bindings.storage[i - p.textures] : *bindings.textures[i]);
                VkImageView view = DirectView(t);
                if (view == VK_NULL_HANDLE)
                    return;
                // Each dispatch waits for the writes of the dispatches before it: a storage use
                // always has its barrier, and a texture written before changes layout.
                if (storage)
                    Use(t, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, kStorageAccess);
                else
                    Use(t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                images[i] = {VK_NULL_HANDLE, view, storage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
            }
            const StagingSpan constants = Stage(std::max<uint32_t>(bindings.constants_size, 16), m_constant_alignment, kConstantRange);
            if (constants.data == nullptr)
                return;
            std::memset(constants.data, 0, 16);
            if (bindings.constants_size != 0)
                std::memcpy(constants.data, bindings.constants, bindings.constants_size);
            const VkDescriptorBufferInfo ubo{constants.buffer, constants.offset, std::max<VkDeviceSize>(bindings.constants_size, 16)};
            std::vector<VkDescriptorSet> sets(p.set_layouts.size(), VK_NULL_HANDLE);
            std::vector<VkWriteDescriptorSet> writes;
            for (uint32_t s = 0; s < sets.size(); ++s)
            {
                if (!p.set_used[s])
                    continue;
                sets[s] = AllocateFrameSet(p.set_layouts[s]);
                if (sets[s] == VK_NULL_HANDLE)
                    return;
            }
            VkWriteDescriptorSet w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = sets[p.constants_set];
            w.dstBinding = p.constants_binding;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.pBufferInfo = &ubo;
            writes.push_back(w);
            if (p.textures != 0)
            {
                w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                w.dstSet = sets[p.resources_set];
                w.dstBinding = p.texture_binding;
                w.descriptorCount = p.textures;
                w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                w.pImageInfo = images.data();
                writes.push_back(w);
            }
            if (p.storage_textures != 0)
            {
                w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                w.dstSet = sets[p.resources_set];
                w.dstBinding = p.storage_binding;
                w.descriptorCount = p.storage_textures;
                w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                w.pImageInfo = images.data() + p.textures;
                writes.push_back(w);
            }
            vkUpdateDescriptorSets(m_device, uint32_t(writes.size()), writes.data(), 0, nullptr);
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
            for (uint32_t s = 0; s < sets.size(); ++s)
                if (sets[s] != VK_NULL_HANDLE)
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, s, 1, &sets[s], 0, nullptr);
            vkCmdDispatch(cb, x, y, z);
        }

        void TakeComputeWork(double& ms, uint32_t& count) override
        {
            ms = m_compute_work_ms;
            count = m_compute_work_count;
            m_compute_work_ms = 0.0;
            m_compute_work_count = 0;
        }

        // ---- Lifetime ------------------------------------------------------------------------

        void Retire(VulkanTexture& t)
        {
            if (&t == m_rt || &t == m_rt2 || &t == m_depth)
            {
                if (m_open && m_rendering)
                    EndRendering();
                m_rt = &t == m_rt ? nullptr : m_rt;
                m_rt2 = &t == m_rt2 ? nullptr : m_rt2;
                m_depth = &t == m_depth ? nullptr : m_depth;
            }
            if (m_rendering && (&t == m_rendering_targets[0] || &t == m_rendering_targets[1] || &t == m_rendering_targets[2]))
                EndRendering();
            m_pending_sampled.erase(std::remove(m_pending_sampled.begin(), m_pending_sampled.end(), &t), m_pending_sampled.end());
            std::lock_guard lock(m_garbage_mutex);
            m_live_textures.erase(&t);
            Garbage g;
            g.frame = m_frame_number;
            g.image = t.image;
            g.allocation = t.allocation;
            if (t.attachment != VK_NULL_HANDLE)
                g.views.push_back(t.attachment);
            if (t.direct != VK_NULL_HANDLE)
                g.views.push_back(t.direct);
            for (const auto& v : t.views)
            {
                g.views.push_back(v.view);
                g.indices.push_back(v.index);
            }
            m_garbage.push_back(std::move(g));
        }

        void Retire(VulkanBuffer& b)
        {
            if (m_stream_output == &b)
                m_stream_output = nullptr;
            std::lock_guard lock(m_garbage_mutex);
            m_live_buffers.erase(&b);
            Garbage g;
            g.frame = m_frame_number;
            g.buffer = b.buffer;
            g.allocation = b.allocation;
            m_garbage.push_back(std::move(g));
        }

        void Retire(VulkanPipeline& p)
        {
            if (m_pipeline == &p)
                m_pipeline = nullptr;
            if (m_bound_pipeline == p.pipeline)
                m_bound_pipeline = VK_NULL_HANDLE;
            std::lock_guard lock(m_garbage_mutex);
            m_live_pipelines.erase(&p);
            Garbage g;
            g.frame = m_frame_number;
            g.pipeline = p.pipeline;
            m_garbage.push_back(std::move(g));
        }

        void Retire(VulkanAccelerationStructure& a)
        {
            std::lock_guard lock(m_garbage_mutex);
            m_live_structures.erase(&a);
            Garbage g;
            g.frame = m_frame_number;
            g.structure = a.handle;
            g.buffer = a.buffer;
            g.allocation = a.allocation;
            m_garbage.push_back(std::move(g));
            Garbage s;
            s.frame = m_frame_number;
            s.buffer = a.scratch;
            s.allocation = a.scratch_allocation;
            m_garbage.push_back(std::move(s));
        }

        void Retire(VulkanComputePipeline& p)
        {
            std::lock_guard lock(m_garbage_mutex);
            m_live_compute.erase(&p);
            Garbage g;
            g.frame = m_frame_number;
            g.pipeline = p.pipeline;
            g.layout = p.layout;
            g.set_layouts = std::move(p.set_layouts);
            m_garbage.push_back(std::move(g));
        }

    private:
        // ---- Setup ---------------------------------------------------------------------------

        bool CreateInstance(bool validation, bool gpu_based)
        {
            uint32_t count = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
            std::vector<VkExtensionProperties> available(count);
            vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
            auto has = [&](const char* name) {
                return std::any_of(available.begin(), available.end(), [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
            };
#ifdef _WIN32
            std::vector<const char*> extensions{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
#else
            // The window system's surface extensions, from the windowing layer (rhi.h NativeWindow).
            std::vector<const char*> extensions;
            if (m_window.vulkan_instance_extensions == nullptr || m_window.create_vulkan_surface == nullptr)
            {
                LOG_GPU(ERROR, "Vulkan: the window gives no surface functions (NativeWindow)");
                return false;
            }
            uint32_t window_count = 0;
            const char* const* window_extensions = m_window.vulkan_instance_extensions(&window_count);
            for (uint32_t i = 0; window_extensions != nullptr && i < window_count; ++i)
                extensions.push_back(window_extensions[i]);
            if (std::none_of(extensions.begin(), extensions.end(),
                             [](const char* e) { return std::strcmp(e, VK_KHR_SURFACE_EXTENSION_NAME) == 0; }))
                extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
#endif
            for (const char* e : extensions)
                if (!has(e))
                {
                    LOG_GPU(ERROR, "Vulkan: the instance has no %s", e);
                    return false;
                }
            m_debug_utils = has(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            if (m_debug_utils)
                extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            m_colorspace_ext = has(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME); // HDR10's colour space
            if (m_colorspace_ext)
                extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
            // XeSS's instance extensions (vulkan_xess.h), when libxess.dll is there and the
            // instance has every one; otherwise XeSS is left out on Vulkan.
            uint32_t api_version = VK_API_VERSION_1_3;
            {
                std::vector<const char*> xess;
                uint32_t xess_api = 0;
                if (Rhi::Vulkan::XessInstanceExtensions(xess, xess_api))
                {
                    const char* missing = nullptr;
                    for (const char* e : xess)
                        if (!has(e))
                            missing = e;
                    if (missing != nullptr)
                        LOG_GPU(INFO, "Vulkan: XeSS left out: the instance has no %s", missing);
                    else
                    {
                        for (const char* e : xess)
                            if (std::none_of(extensions.begin(), extensions.end(), [&](const char* x) { return std::strcmp(x, e) == 0; }))
                                extensions.push_back(e);
                        api_version = std::max(api_version, xess_api);
                        m_xess_instance = true;
                    }
                }
            }

            std::vector<const char*> layers;
            bool validation_on = false;
            if (validation)
            {
                // The layer built from source (tools/build_vulkan_layers.py), for this process only:
                // nothing is registered on the system.
                const auto layer_dir = FindValidationLayer();
                if (!layer_dir.empty())
                {
#ifdef _WIN32
                    SetEnvironmentVariableW(L"VK_ADD_LAYER_PATH", layer_dir.wstring().c_str());
#else
                    setenv("VK_ADD_LAYER_PATH", layer_dir.string().c_str(), 1);
#endif
                }
                uint32_t layer_count = 0;
                vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
                std::vector<VkLayerProperties> props(layer_count);
                vkEnumerateInstanceLayerProperties(&layer_count, props.data());
                validation_on = std::any_of(props.begin(), props.end(), [](const VkLayerProperties& p) {
                    return std::strcmp(p.layerName, "VK_LAYER_KHRONOS_validation") == 0;
                });
                if (validation_on)
                {
                    layers.push_back("VK_LAYER_KHRONOS_validation");
                    LOG_GPU(INFO, "Vulkan: validation layer on%s (%s)", gpu_based ? ", GPU-assisted" : "",
                            layer_dir.empty() ? "found by the loader" : layer_dir.string().c_str());
                }
                else
                    LOG_GPU(WARN, "Vulkan: --gpu-validation asked for, but VK_LAYER_KHRONOS_validation was not found (build it "
                                  "with tools/build_vulkan_layers.py); running without validation");
            }

            VkApplicationInfo app = VkStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
            app.pApplicationName = DOWNPOUR_GAME_TITLE;
            app.pEngineName = DOWNPOUR_GAME_TITLE " PC port";
            app.apiVersion = api_version;
            VkInstanceCreateInfo ci = VkStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
            ci.pApplicationInfo = &app;
            ci.enabledLayerCount = uint32_t(layers.size());
            ci.ppEnabledLayerNames = layers.data();
            ci.enabledExtensionCount = uint32_t(extensions.size());
            ci.ppEnabledExtensionNames = extensions.data();
            const VkValidationFeatureEnableEXT gpu_features[] = {VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT};
            VkValidationFeaturesEXT features = VkStruct<VkValidationFeaturesEXT>(VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT);
            features.enabledValidationFeatureCount = 1;
            features.pEnabledValidationFeatures = gpu_features;
            if (validation_on && gpu_based)
                ci.pNext = &features;
            if (!Check(vkCreateInstance(&ci, nullptr, &m_instance), "vkCreateInstance"))
                return false;
            volkLoadInstanceOnly(m_instance);
            if (validation_on && m_debug_utils)
            {
                VkDebugUtilsMessengerCreateInfoEXT mi = VkStruct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
                mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
                mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
                mi.pfnUserCallback = OnValidationMessage;
                Check(vkCreateDebugUtilsMessengerEXT(m_instance, &mi, nullptr, &m_messenger), "vkCreateDebugUtilsMessengerEXT");
            }
            return true;
        }

        // The adapter: a Vulkan 1.3 GPU with a graphics queue that can present to a Win32 window
        // and VK_KHR_swapchain; discrete before integrated, then the most device-local memory
        // (as the D3D12 backend's choice).
        bool ChooseAdapter()
        {
            uint32_t count = 0;
            vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
            std::vector<VkPhysicalDevice> devices(count);
            vkEnumeratePhysicalDevices(m_instance, &count, devices.data());
            int best_score = -1;
            uint64_t best_memory = 0;
            for (VkPhysicalDevice d : devices)
            {
                VkPhysicalDeviceProperties p{};
                vkGetPhysicalDeviceProperties(d, &p);
                if (p.apiVersion < VK_API_VERSION_1_3)
                    continue;
                uint32_t ext_count = 0;
                vkEnumerateDeviceExtensionProperties(d, nullptr, &ext_count, nullptr);
                std::vector<VkExtensionProperties> exts(ext_count);
                vkEnumerateDeviceExtensionProperties(d, nullptr, &ext_count, exts.data());
                if (std::none_of(exts.begin(), exts.end(), [](const VkExtensionProperties& e) {
                        return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
                    }))
                    continue;
                uint32_t qcount = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, nullptr);
                std::vector<VkQueueFamilyProperties> queues(qcount);
                vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, queues.data());
                uint32_t family = UINT32_MAX;
                for (uint32_t i = 0; i < qcount; ++i)
                    // Windows can ask about presentation before the surface exists; elsewhere
                    // CreateSurface checks it once the surface is made.
                    if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (queues[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
#ifdef _WIN32
                        && vkGetPhysicalDeviceWin32PresentationSupportKHR(d, i)
#endif
                    )
                    {
                        family = i;
                        break;
                    }
                if (family == UINT32_MAX)
                    continue;
                const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
                VkPhysicalDeviceMemoryProperties mp{};
                vkGetPhysicalDeviceMemoryProperties(d, &mp);
                uint64_t memory = 0;
                for (uint32_t i = 0; i < mp.memoryHeapCount; ++i)
                    if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                        memory += mp.memoryHeaps[i].size;
                if (score > best_score || (score == best_score && memory > best_memory))
                {
                    best_score = score;
                    best_memory = memory;
                    m_adapter = d;
                    m_queue_family = family;
                    m_adapter_name = p.deviceName;
                    m_vendor_id = p.vendorID;
                    m_vram_mb = uint32_t(memory >> 20);
                    m_api_version = p.apiVersion;
                    m_driver_version = p.driverVersion;
                    auto has_ext = [&](const char* name) {
                        return std::any_of(exts.begin(), exts.end(), [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
                    };
                    m_maintenance5 = has_ext(VK_KHR_MAINTENANCE_5_EXTENSION_NAME);
                    m_hdr_metadata = has_ext(VK_EXT_HDR_METADATA_EXTENSION_NAME);
                    m_memory_budget = has_ext(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
                    // Ray tracing's extensions (CreateDevice then checks their features).
                    m_ray_tracing = has_ext(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && has_ext(VK_KHR_RAY_QUERY_EXTENSION_NAME) &&
                                    has_ext(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME) &&
                                    has_ext(VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME);
                    m_derivatives_nv = has_ext(VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
                    m_derivatives_khr = has_ext(VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
                    m_anti_lag = has_ext(VK_AMD_ANTI_LAG_EXTENSION_NAME); // AMD's drivers with Anti-Lag 2
                    // VK_NV_low_latency2 (Streamline adds it for Reflex) needs present ids.
                    // VSync pacing (EndFrame) waits for presents by their ids (VK_KHR_present_wait).
                    m_present_id = has_ext(VK_KHR_PRESENT_ID_EXTENSION_NAME);
                    m_present_wait = m_present_id && has_ext(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
                }
            }
            if (m_adapter == VK_NULL_HANDLE)
            {
                LOG_GPU(ERROR, "Vulkan: no GPU with Vulkan 1.3, a graphics queue that presents to a window, and VK_KHR_swapchain");
                return false;
            }
            LOG_GPU(INFO, "Vulkan: %s (Vulkan %u.%u.%u, driver 0x%08X, %llu MB device-local)", m_adapter_name.c_str(),
                    VK_API_VERSION_MAJOR(m_api_version), VK_API_VERSION_MINOR(m_api_version), VK_API_VERSION_PATCH(m_api_version),
                    m_driver_version, static_cast<unsigned long long>(best_memory >> 20));
            return true;
        }

        // Features: dynamic rendering and synchronization2 (1.3); descriptor indexing for the
        // bindless sets, buffer device addresses and 64-bit integers for the constant blocks'
        // addresses, scalar block layout for D3D12's constant packing (1.2 and 1.0);
        // independent blending (the motion target); maintenance5's default point size when
        // the driver has it.
        bool CreateDevice()
        {
            VkPhysicalDeviceMaintenance5FeaturesKHR supported_m5 = VkStruct<VkPhysicalDeviceMaintenance5FeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR);
            VkPhysicalDeviceVulkan13Features supported13 = VkStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
            VkPhysicalDeviceVulkan12Features supported12 = VkStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
            supported13.pNext = &supported12;
            supported12.pNext = m_maintenance5 ? &supported_m5 : nullptr;
            VkPhysicalDeviceFeatures2 supported = VkStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            supported.pNext = &supported13;
            // Ray tracing's and compute derivatives' features, where their extensions are.
            VkPhysicalDeviceAccelerationStructureFeaturesKHR supported_as = VkStruct<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
            VkPhysicalDeviceRayQueryFeaturesKHR supported_rq = VkStruct<VkPhysicalDeviceRayQueryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
            VkPhysicalDeviceTransformFeedbackFeaturesEXT supported_tf = VkStruct<VkPhysicalDeviceTransformFeedbackFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT);
            VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR supported_cd = VkStruct<VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR); // = the NV structure
            void** tail = &supported12.pNext;
            while (*tail != nullptr)
                tail = reinterpret_cast<void**>(&static_cast<VkBaseOutStructure*>(*tail)->pNext);
            auto chain = [&](auto& feature) {
                *tail = &feature;
                tail = &feature.pNext;
            };
            if (m_ray_tracing)
            {
                chain(supported_as);
                chain(supported_rq);
                chain(supported_tf);
            }
            if (m_derivatives_nv || m_derivatives_khr)
                chain(supported_cd);
            VkPhysicalDeviceAntiLagFeaturesAMD supported_al = VkStruct<VkPhysicalDeviceAntiLagFeaturesAMD>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD);
            if (m_anti_lag)
                chain(supported_al);
            VkPhysicalDevicePresentIdFeaturesKHR supported_pid = VkStruct<VkPhysicalDevicePresentIdFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
            if (m_present_id)
                chain(supported_pid);
            VkPhysicalDevicePresentWaitFeaturesKHR supported_pw = VkStruct<VkPhysicalDevicePresentWaitFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
            if (m_present_wait)
                chain(supported_pw);
            vkGetPhysicalDeviceFeatures2(m_adapter, &supported);
            m_anti_lag = m_anti_lag && supported_al.antiLag;
            m_present_id = m_present_id && supported_pid.presentId;
            m_present_wait = m_present_wait && m_present_id && supported_pw.presentWait;
            m_maintenance5 = m_maintenance5 && supported_m5.maintenance5;
            if (m_ray_tracing)
            {
                const char* missing = !supported_as.accelerationStructure                     ? "accelerationStructure"
                                      : !supported_rq.rayQuery                                ? "rayQuery"
                                      : !supported_tf.transformFeedback                       ? "transformFeedback"
                                      : !supported.features.shaderStorageImageReadWithoutFormat ? "shaderStorageImageReadWithoutFormat"
                                      : !supported.features.shaderStorageImageWriteWithoutFormat
                                          ? "shaderStorageImageWriteWithoutFormat"
                                          : nullptr;
                if (missing != nullptr)
                {
                    LOG_GPU(INFO, "Vulkan: no ray tracing: %s lacks the %s feature", m_adapter_name.c_str(), missing);
                    m_ray_tracing = false;
                }
            }
            else
                LOG_GPU(INFO, "Vulkan: no ray tracing: %s lacks VK_KHR_acceleration_structure, VK_KHR_ray_query or "
                              "VK_EXT_transform_feedback", m_adapter_name.c_str());
            if (!supported_cd.computeDerivativeGroupQuads)
                m_derivatives_nv = m_derivatives_khr = false;
            if (m_derivatives_khr)
                m_derivatives_nv = false; // one of the two is enough (the KHR one where both are)
            const struct
            {
                VkBool32 have;
                const char* name;
            } required[] = {
                {supported13.dynamicRendering, "dynamicRendering"},
                {supported13.synchronization2, "synchronization2"},
                {supported13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation"},
                {supported12.descriptorIndexing, "descriptorIndexing"},
                {supported12.runtimeDescriptorArray, "runtimeDescriptorArray"},
                {supported12.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound"},
                {supported12.descriptorBindingSampledImageUpdateAfterBind, "descriptorBindingSampledImageUpdateAfterBind"},
                {supported12.descriptorBindingUpdateUnusedWhilePending, "descriptorBindingUpdateUnusedWhilePending"},
                {supported12.bufferDeviceAddress, "bufferDeviceAddress"},
                {supported12.scalarBlockLayout, "scalarBlockLayout"},
                {supported.features.shaderInt64, "shaderInt64"},
                {supported.features.independentBlend, "independentBlend"},
            };
            for (const auto& r : required)
                if (!r.have)
                {
                    LOG_GPU(ERROR, "Vulkan: %s lacks the %s feature", m_adapter_name.c_str(), r.name);
                    return false;
                }
            VkPhysicalDeviceMaintenance5FeaturesKHR enable_m5 = VkStruct<VkPhysicalDeviceMaintenance5FeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR);
            enable_m5.maintenance5 = VK_TRUE;
            VkPhysicalDeviceVulkan12Features enable12 = VkStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
            enable12.descriptorIndexing = VK_TRUE;
            enable12.runtimeDescriptorArray = VK_TRUE;
            enable12.descriptorBindingPartiallyBound = VK_TRUE;
            enable12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
            enable12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
            enable12.bufferDeviceAddress = VK_TRUE;
            enable12.timelineSemaphore = VK_TRUE; // frame pacing (LatencySleep); required by Vulkan 1.2
            enable12.scalarBlockLayout = VK_TRUE;
            enable12.pNext = m_maintenance5 ? &enable_m5 : nullptr;
            VkPhysicalDeviceVulkan13Features enable13 = VkStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
            enable13.dynamicRendering = VK_TRUE;
            enable13.synchronization2 = VK_TRUE;
            enable13.shaderDemoteToHelperInvocation = VK_TRUE; // HLSL discard (SM 6.0 with DXC's SPIR-V)
            enable13.pNext = &enable12;
            VkPhysicalDeviceFeatures2 enable = VkStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            enable.features.shaderInt64 = VK_TRUE;
            enable.features.independentBlend = VK_TRUE;
            enable.features.depthClamp = supported.features.depthClamp;
            m_depth_clamp = supported.features.depthClamp == VK_TRUE;
            enable.features.samplerAnisotropy = supported.features.samplerAnisotropy;
            enable.features.occlusionQueryPrecise = supported.features.occlusionQueryPrecise;
            m_counts_exactly = supported.features.occlusionQueryPrecise == VK_TRUE;
            m_anisotropy = supported.features.samplerAnisotropy == VK_TRUE; // 16x: every GPU with the feature
            enable.pNext = &enable13;
            VkPhysicalDeviceAccelerationStructureFeaturesKHR enable_as = VkStruct<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
            enable_as.accelerationStructure = VK_TRUE;
            VkPhysicalDeviceRayQueryFeaturesKHR enable_rq = VkStruct<VkPhysicalDeviceRayQueryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
            enable_rq.rayQuery = VK_TRUE;
            VkPhysicalDeviceTransformFeedbackFeaturesEXT enable_tf = VkStruct<VkPhysicalDeviceTransformFeedbackFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT);
            enable_tf.transformFeedback = VK_TRUE;
            VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR enable_cd = VkStruct<VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR);
            enable_cd.computeDerivativeGroupQuads = VK_TRUE;
            // Where the GPU has them, for the upscaler SDKs' own shaders (FSR's declare Int16 and
            // linear compute derivatives).
            enable_cd.computeDerivativeGroupLinear = supported_cd.computeDerivativeGroupLinear;
            enable.features.shaderInt16 = supported.features.shaderInt16;
            void** enable_tail = m_maintenance5 ? &enable_m5.pNext : &enable12.pNext;
            auto enable_chain = [&](auto& feature) {
                *enable_tail = &feature;
                enable_tail = &feature.pNext;
            };
            if (m_ray_tracing)
            {
                enable.features.shaderStorageImageReadWithoutFormat = VK_TRUE;
                enable.features.shaderStorageImageWriteWithoutFormat = VK_TRUE;
                enable_chain(enable_as);
                enable_chain(enable_rq);
                enable_chain(enable_tf);
            }
            if (m_derivatives_nv || m_derivatives_khr)
                enable_chain(enable_cd);
            VkPhysicalDeviceAntiLagFeaturesAMD enable_al = VkStruct<VkPhysicalDeviceAntiLagFeaturesAMD>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD);
            enable_al.antiLag = VK_TRUE;
            if (m_anti_lag)
                enable_chain(enable_al);
            VkPhysicalDevicePresentIdFeaturesKHR enable_pid = VkStruct<VkPhysicalDevicePresentIdFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
            enable_pid.presentId = VK_TRUE;
            if (m_present_id)
                enable_chain(enable_pid);
            VkPhysicalDevicePresentWaitFeaturesKHR enable_pw = VkStruct<VkPhysicalDevicePresentWaitFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
            enable_pw.presentWait = VK_TRUE;
            if (m_present_wait)
                enable_chain(enable_pw);
            // Private data (1.3) where the GPU has it: Streamline's and DLSS's own use.
            enable13.privateData = supported13.privateData;
            // Integer dot products (1.3) where the GPU has them: the neural texture decoder's
            // DP4a (vulkan_ntc.cpp).
            enable13.shaderIntegerDotProduct = supported13.shaderIntegerDotProduct;
            m_int_dot = supported13.shaderIntegerDotProduct == VK_TRUE;
            const float priority = 1.0f;
            VkDeviceQueueCreateInfo qi = VkStruct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
            qi.queueFamilyIndex = m_queue_family;
            qi.queueCount = 1;
            qi.pQueuePriorities = &priority;
            std::vector<const char*> extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
            if (m_maintenance5)
                extensions.push_back(VK_KHR_MAINTENANCE_5_EXTENSION_NAME);
            if (m_hdr_metadata) // HDR10 mastering metadata (optional, as on D3D12)
                extensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
            if (m_memory_budget) // this process's video memory and its budget (QueryVideoMemory)
                extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            if (m_ray_tracing)
                for (const char* e : {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                      VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME, VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME})
                    extensions.push_back(e);
            if (m_derivatives_nv)
                extensions.push_back(VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
            if (m_derivatives_khr)
                extensions.push_back(VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
            if (m_anti_lag)
                extensions.push_back(VK_AMD_ANTI_LAG_EXTENSION_NAME);
            if (m_present_id)
                extensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
            if (m_present_wait)
                extensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
            VkDeviceCreateInfo ci = VkStruct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
            ci.pNext = &enable;
            ci.queueCreateInfoCount = 1;
            ci.pQueueCreateInfos = &qi;
            // XeSS's device extensions and features (vulkan_xess.h), where the device has every
            // extension; XeSS patches the feature chain. If the device cannot be made with them,
            // it is made again without (our own structures restored), and XeSS is left out.
            const size_t own_extensions = extensions.size();
            const VkPhysicalDeviceFeatures2 own_enable = enable;
            const VkPhysicalDeviceVulkan12Features own12 = enable12;
            const VkPhysicalDeviceVulkan13Features own13 = enable13;
            void* const own_tail = *enable_tail;
            bool xess = false;
            if (m_xess_instance)
            {
                std::vector<const char*> wanted;
                uint32_t count = 0;
                vkEnumerateDeviceExtensionProperties(m_adapter, nullptr, &count, nullptr);
                std::vector<VkExtensionProperties> available(count);
                vkEnumerateDeviceExtensionProperties(m_adapter, nullptr, &count, available.data());
                const char* missing = nullptr;
                if (Rhi::Vulkan::XessDeviceExtensions(m_instance, m_adapter, wanted))
                    for (const char* e : wanted)
                        if (std::none_of(available.begin(), available.end(), [&](const VkExtensionProperties& a) { return std::strcmp(a.extensionName, e) == 0; }))
                            missing = e;
                if (missing != nullptr)
                    LOG_GPU(INFO, "Vulkan: XeSS left out: %s has no %s", m_adapter_name.c_str(), missing);
                else
                {
                    for (const char* e : wanted)
                        if (std::none_of(extensions.begin(), extensions.end(), [&](const char* x) { return std::strcmp(x, e) == 0; }))
                            extensions.push_back(e);
                    void* chain = &enable;
                    xess = Rhi::Vulkan::XessDeviceFeatures(m_instance, m_adapter, &chain);
                    if (xess)
                        ci.pNext = chain;
                    else
                        extensions.resize(own_extensions);
                }
            }
            ci.enabledExtensionCount = uint32_t(extensions.size());
            ci.ppEnabledExtensionNames = extensions.data();
            VkResult created = vkCreateDevice(m_adapter, &ci, nullptr, &m_device);
            if (created != VK_SUCCESS && xess)
            {
                LOG_GPU(WARN, "Vulkan: the device could not be made with XeSS's extensions and features (%d); XeSS left out", int(created));
                xess = false;
                extensions.resize(own_extensions);
                enable = own_enable, enable12 = own12, enable13 = own13;
                *enable_tail = own_tail;
                ci.pNext = &enable;
                ci.enabledExtensionCount = uint32_t(extensions.size());
                ci.ppEnabledExtensionNames = extensions.data();
                created = vkCreateDevice(m_adapter, &ci, nullptr, &m_device);
            }
            if (!Check(created, "vkCreateDevice"))
                return false;
            Rhi::Vulkan::XessSetEnabled(xess);
            if (m_streamline != nullptr)
                m_streamline->DeviceReady(m_adapter);
            volkLoadDevice(m_device);
            LOG_GPU(INFO, "Vulkan: AMD Anti-Lag 2 %s", m_anti_lag ? "available (VK_AMD_anti_lag)" : "not available (no VK_AMD_anti_lag: not an AMD driver with it)");
            vkGetDeviceQueue(m_device, m_queue_family, 0, &m_queue);

            VkPhysicalDeviceVulkan12Properties props12 = VkStruct<VkPhysicalDeviceVulkan12Properties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES);
            VkPhysicalDeviceAccelerationStructurePropertiesKHR props_as = VkStruct<VkPhysicalDeviceAccelerationStructurePropertiesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR);
            VkPhysicalDeviceProperties2 props = VkStruct<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
            props.pNext = &props12;
            props12.pNext = m_ray_tracing ? &props_as : nullptr;
            vkGetPhysicalDeviceProperties2(m_adapter, &props);
            if (m_ray_tracing)
            {
                m_scratch_alignment = std::max<VkDeviceSize>(props_as.minAccelerationStructureScratchOffsetAlignment, 16);
                // Graphics pipelines bind six sets (the raster ray bindings are set 5).
                if (props.properties.limits.maxBoundDescriptorSets < 6)
                {
                    LOG_GPU(INFO, "Vulkan: no ray tracing: %s binds fewer than 6 descriptor sets", m_adapter_name.c_str());
                    m_ray_tracing = false;
                }
            }
            m_constant_alignment = std::max<VkDeviceSize>(16, props.properties.limits.minUniformBufferOffsetAlignment);
            m_view_capacity = std::min({kBindlessViews, props12.maxDescriptorSetUpdateAfterBindSampledImages / 3,
                                        props12.maxPerStageDescriptorUpdateAfterBindSampledImages / 3});
            m_sampler_capacity = std::min({kSamplerCount, props12.maxDescriptorSetUpdateAfterBindSamplers,
                                           props12.maxPerStageDescriptorUpdateAfterBindSamplers});
            if (props.properties.limits.maxBoundDescriptorSets < 5 || props.properties.limits.maxUniformBufferRange < kConstantRange)
            {
                LOG_GPU(ERROR, "Vulkan: %s binds fewer than 5 descriptor sets or uniform buffers under %llu bytes", m_adapter_name.c_str(),
                        static_cast<unsigned long long>(kConstantRange));
                return false;
            }

            VmaVulkanFunctions functions{};
            functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
            functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
            VmaAllocatorCreateInfo ai{};
            ai.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT | (m_memory_budget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0);
            ai.vulkanApiVersion = VK_API_VERSION_1_3;
            ai.physicalDevice = m_adapter;
            ai.device = m_device;
            ai.instance = m_instance;
            ai.pVulkanFunctions = &functions;
            return Check(vmaCreateAllocator(&ai, &m_allocator), "vmaCreateAllocator");
        }

        bool CreateSurface(const Rhi::NativeWindow& window)
        {
#ifdef _WIN32
            VkWin32SurfaceCreateInfoKHR si = VkStruct<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
            si.hinstance = GetModuleHandleW(nullptr);
            si.hwnd = static_cast<HWND>(window.hwnd);
            if (!Check(vkCreateWin32SurfaceKHR(m_instance, &si, nullptr, &m_surface), "vkCreateWin32SurfaceKHR"))
                return false;
#else
            uint64_t surface = 0;
            if (!window.create_vulkan_surface(window.handle, m_instance, &surface))
            {
                LOG_GPU(ERROR, "Vulkan: the window's surface could not be made");
                return false;
            }
            m_surface = reinterpret_cast<VkSurfaceKHR>(surface);
#endif
            VkBool32 supported = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(m_adapter, m_queue_family, m_surface, &supported);
            if (!supported)
            {
                LOG_GPU(ERROR, "Vulkan: the queue cannot present to the window's surface");
                return false;
            }
            return true;
        }

        bool CreateFrames()
        {
            VkSemaphoreTypeCreateInfo timeline = VkStruct<VkSemaphoreTypeCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO);
            timeline.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
            VkSemaphoreCreateInfo paced = VkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
            paced.pNext = &timeline;
            if (!Check(vkCreateSemaphore(m_device, &paced, nullptr, &m_frames_done), "vkCreateSemaphore (frame pacing)"))
                return false;
            for (Frame& f : m_frames)
            {
                VkCommandPoolCreateInfo pi = VkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
                pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
                pi.queueFamilyIndex = m_queue_family;
                if (!Check(vkCreateCommandPool(m_device, &pi, nullptr, &f.pool), "vkCreateCommandPool"))
                    return false;
                VkCommandBufferAllocateInfo ai = VkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
                ai.commandPool = f.pool;
                ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                ai.commandBufferCount = 1;
                if (!Check(vkAllocateCommandBuffers(m_device, &ai, &f.commands), "vkAllocateCommandBuffers"))
                    return false;
                VkFenceCreateInfo fi = VkStruct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
                fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
                VkSemaphoreCreateInfo si = VkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
                if (!Check(vkCreateFence(m_device, &fi, nullptr, &f.fence), "vkCreateFence") ||
                    !Check(vkCreateSemaphore(m_device, &si, nullptr, &f.acquired), "vkCreateSemaphore"))
                    return false;
            }
            return true;
        }

        // The pipeline layout every raster pipeline shares, its bindless sets (0-3, written as
        // views and samplers are made, update-after-bind) and the constant blocks' set layout
        // (4: four dynamic uniform buffers; one set per upload chunk).
        bool CreateBindings()
        {
            const VkDescriptorBindingFlags bindless_flags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                                            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                                            VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
            for (int i = 0; i < 2; ++i)
            {
                const bool samplers = i == 1;
                VkDescriptorSetLayoutBinding b{};
                b.binding = 0;
                b.descriptorType = samplers ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                b.descriptorCount = samplers ? m_sampler_capacity : m_view_capacity;
                b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
                VkDescriptorSetLayoutBindingFlagsCreateInfo fi = VkStruct<VkDescriptorSetLayoutBindingFlagsCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
                fi.bindingCount = 1;
                fi.pBindingFlags = &bindless_flags;
                VkDescriptorSetLayoutCreateInfo li = VkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
                li.pNext = &fi;
                li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
                li.bindingCount = 1;
                li.pBindings = &b;
                if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, samplers ? &m_sampler_layout : &m_view_layout),
                           "vkCreateDescriptorSetLayout (bindless)"))
                    return false;
            }
            VkDescriptorSetLayoutBinding blocks[kBlockSlots]{};
            for (uint32_t i = 0; i < kBlockSlots; ++i)
            {
                blocks[i].binding = SlotBinding(i);
                blocks[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                blocks[i].descriptorCount = 1;
                blocks[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            }
            VkDescriptorSetLayoutCreateInfo li = VkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
            li.bindingCount = kBlockSlots;
            li.pBindings = blocks;
            if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, &m_constant_layout), "vkCreateDescriptorSetLayout (constants)"))
                return false;
            if (m_ray_tracing && !CreateRayBindings())
                return false;
            const VkDescriptorSetLayout sets[6] = {m_view_layout, m_view_layout,     m_view_layout,
                                                   m_sampler_layout, m_constant_layout, m_raster_ray_layout};
            const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, kPushConstantBytes};
            VkPipelineLayoutCreateInfo pi = VkStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
            pi.setLayoutCount = m_ray_tracing ? 6 : 5;
            pi.pSetLayouts = sets;
            pi.pushConstantRangeCount = 1;
            pi.pPushConstantRanges = &push;
            if (!Check(vkCreatePipelineLayout(m_device, &pi, nullptr, &m_pipeline_layout), "vkCreatePipelineLayout"))
                return false;
            if (m_ray_tracing)
            {
                const VkDescriptorSetLayout compute_sets[5] = {m_view_layout, m_view_layout, m_view_layout, m_sampler_layout,
                                                               m_compute_set_layout};
                VkPipelineLayoutCreateInfo ci = VkStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
                ci.setLayoutCount = 5;
                ci.pSetLayouts = compute_sets;
                if (!Check(vkCreatePipelineLayout(m_device, &ci, nullptr, &m_compute_layout), "vkCreatePipelineLayout (compute)"))
                    return false;
            }

            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_view_capacity * 3},
                                                  {VK_DESCRIPTOR_TYPE_SAMPLER, m_sampler_capacity}};
            VkDescriptorPoolCreateInfo dpi = VkStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
            dpi.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
            dpi.maxSets = 4;
            dpi.poolSizeCount = uint32_t(std::size(sizes));
            dpi.pPoolSizes = sizes;
            if (!Check(vkCreateDescriptorPool(m_device, &dpi, nullptr, &m_bindless_pool), "vkCreateDescriptorPool (bindless)"))
                return false;
            const VkDescriptorSetLayout bindless_layouts[4] = {m_view_layout, m_view_layout, m_view_layout, m_sampler_layout};
            VkDescriptorSetAllocateInfo ai = VkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
            ai.descriptorPool = m_bindless_pool;
            ai.descriptorSetCount = 4;
            ai.pSetLayouts = bindless_layouts;
            if (!Check(vkAllocateDescriptorSets(m_device, &ai, m_bindless), "vkAllocateDescriptorSets (bindless)"))
                return false;
            LOG_GPU(INFO, "Vulkan: %u bindless texture views per kind, %u samplers", m_view_capacity, m_sampler_capacity);
            return true;
        }

        // Bindless index 0: black textures (2D, 3D, cube; opaque, as the D3D12 backend's) and a
        // point-clamp sampler, for unset slots. They stay shader-readable.
        bool CreateDefaults()
        {
            const Rhi::TextureKind kinds[3] = {Rhi::TextureKind::Texture2D, Rhi::TextureKind::Texture3D, Rhi::TextureKind::Cube};
            const uint32_t black = 0xFF000000;
            for (int k = 0; k < 3; ++k)
            {
                Rhi::TextureDesc td;
                td.kind = kinds[k];
                td.name = "Default black texture";
                m_black[k] = CreateTexture(td);
                if (m_black[k] == nullptr)
                    return false;
                auto& t = static_cast<VulkanTexture&>(*m_black[k]);
                for (uint32_t slice = 0; slice < t.layers; ++slice)
                    UploadTexture(t, &black, 4, slice, 0);
                Use(t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                if (k == 0)
                {
                    if (TextureIndex(t, Rhi::Swizzle{}) != 0)
                        return false;
                }
                else
                {
                    VkImageView view = CreateSampledView(t, Rhi::Swizzle{});
                    if (view == VK_NULL_HANDLE)
                        return false;
                    WriteView(t.desc.kind, 0, view);
                    t.views.push_back({Rhi::Swizzle{}, 0, view});
                }
            }
            m_pending_sampled.clear();
            Rhi::SamplerDesc point;
            point.min = point.mag = Rhi::Filter::Point;
            return SamplerIndex(point) == 0;
        }

        // HDR10 when requested and the display that holds the window is in HDR mode (Windows HDR
        // on), as the D3D12 backend chooses: paper white 0 = Windows' SDR content brightness for
        // that display (200 if unreadable); peak 0 = the display's reported peak, at most
        // kAutoPeakRatio x paper white (the picture is SDR-mastered). Logs the choice. The swap
        // chain then looks for an HDR10 surface format (CreateSwapchain).
        void ChooseOutputFormat()
        {
            m_hdr = false;
            if (!m_hdr_requested)
                return;
            const Rhi::DisplayHdrInfo display = Rhi::QueryWindowDisplay(m_hwnd);
            if (!display.found)
            {
                LOG_GPU(WARN, "Vulkan: HDR requested but the window's display was not found; presenting SDR");
                return;
            }
            LOG_GPU(INFO, "Vulkan: display %s: %s, %.0f nits peak, %.0f nits full-frame", display.name.c_str(),
                    display.hdr_mode ? "HDR mode" : "SDR mode (Windows HDR off)", double(display.max_nits),
                    double(display.max_full_frame_nits));
            if (!display.hdr_mode)
            {
                LOG_GPU(WARN, "Vulkan: HDR requested but the display is not in HDR mode; presenting SDR");
                return;
            }
            if (!m_colorspace_ext)
            {
                LOG_GPU(WARN, "Vulkan: HDR requested but the driver has no VK_EXT_swapchain_colorspace; presenting SDR");
                return;
            }
            const float windows = Rhi::SdrWhiteLevelNits(display.gdi_name.c_str());
            m_auto_paper_white = windows >= 80.0f ? windows : 200.0f;
            m_display_peak = display.max_nits > 0.0f ? display.max_nits : 1000.0f;
            if (m_paper_white_requested <= 0.0f)
                LOG_GPU(INFO, "Vulkan: paper white auto: %.0f nits (%s)", double(m_auto_paper_white),
                        windows >= 80.0f ? "Windows SDR content brightness" : "SDR content brightness unknown; default");
            ResolveHdrLevels(m_paper_white_requested, m_peak_requested);
            if (m_peak_requested <= 0.0f)
                LOG_GPU(INFO, "Vulkan: peak brightness auto: %.0f nits (display %.0f, at most %.0fx paper white)", double(m_peak),
                        double(m_display_peak), double(kAutoPeakRatio));
            m_hdr = true;
        }

        // HDR10 mastering metadata (VK_EXT_hdr_metadata), the values the D3D12 backend sets:
        // Rec.2020 primaries, D65 white, the peak as the mastering and content maximum, paper
        // white as the frame-average maximum.
        // The levels in use from the requested ones (0 = automatic, see ChooseOutputFormat).
        void ResolveHdrLevels(float paper_white, float peak)
        {
            m_peak_requested = peak;
            m_paper_white_requested = paper_white;
            m_paper_white = paper_white > 0.0f ? paper_white : m_auto_paper_white;
            m_peak = peak > 0.0f ? peak : std::min(m_display_peak, kAutoPeakRatio * m_paper_white);
            m_peak = std::max(m_peak, m_paper_white);
        }

    public:
        HdrState Hdr() const override
        {
            return {m_hdr, m_paper_white, m_peak, m_display_peak, m_auto_paper_white};
        }

        void SetHdrLevels(float paper_white_nits, float peak_nits, float black) override
        {
            m_hdr_black = std::clamp(black, -0.2f, 0.2f);
            if (!m_hdr)
            {
                // Kept for when the window reaches an HDR display (CheckOutput).
                m_paper_white_requested = paper_white_nits;
                m_peak_requested = peak_nits;
                return;
            }
            const float pw = m_paper_white, peak = m_peak;
            ResolveHdrLevels(paper_white_nits, peak_nits);
            if ((pw != m_paper_white || peak != m_peak) && m_hdr_metadata && m_swapchain != VK_NULL_HANDLE)
                SetHdrMetadata();
            LOG_GPU(INFO, "Vulkan: HDR levels: paper white %.0f nits, peak %.0f nits, black point %+.3f", double(m_paper_white),
                    double(m_peak), double(m_hdr_black));
        }

        // The window's display, between frames (as the D3D12 backend): when the window has
        // moved to another display or a display's mode changed (Rhi::WindowDisplayKey), HDR10
        // or SDR is chosen again (ChooseOutputFormat) and on a change the swap chain is made
        // again with the matching surface format and colour space (HDR10_ST2084 or
        // SRGB_NONLINEAR); the present pipelines follow its format (EnsurePresentPipelines).
        // HDR off in graphics.ini stays SDR.
        bool CheckOutput() override
        {
            if (!m_hdr_requested || m_open)
                return false;
            const uint64_t key = Rhi::WindowDisplayKey(m_hwnd);
            if (key == m_display_key)
                return false;
            m_display_key = key;
            const bool was_hdr = m_hdr;
            const float paper_white = m_paper_white, peak = m_peak;
            ChooseOutputFormat();
            if (m_hdr == was_hdr)
            {
                if (!m_hdr || (paper_white == m_paper_white && peak == m_peak))
                    return false;
                if (m_hdr_metadata && m_swapchain != VK_NULL_HANDLE)
                    SetHdrMetadata(); // another HDR display: its levels
                LOG_GPU(INFO, "Vulkan: HDR levels for this display: paper white %.0f nits, peak %.0f nits", double(m_paper_white),
                        double(m_peak));
                return true;
            }
            LOG_GPU(INFO, "Vulkan: the window's display is now %s: output switches from %s to %s", m_hdr ? "in HDR mode" : "SDR",
                    was_hdr ? "HDR10" : "SDR", m_hdr ? "HDR10" : "SDR");
            WaitIdle();
            std::unique_lock lock(m_swapchain_use);
            m_hdr_logged = false; // log the HDR10 output line again
            if (!CreateSwapchain())
                LOG_GPU(ERROR, "Vulkan: the swap chain could not be made again for %s", m_hdr ? "HDR10" : "SDR");
            return true;
        }

        void SetHdrTestPattern(bool on) override
        {
            m_test_pattern = on;
        }

    private:
        void SetHdrMetadata()
        {
            VkHdrMetadataEXT md = VkStruct<VkHdrMetadataEXT>(VK_STRUCTURE_TYPE_HDR_METADATA_EXT);
            md.displayPrimaryRed = {0.708f, 0.292f};
            md.displayPrimaryGreen = {0.170f, 0.797f};
            md.displayPrimaryBlue = {0.131f, 0.046f};
            md.whitePoint = {0.3127f, 0.3290f};
            md.maxLuminance = m_peak;
            md.minLuminance = 0.0001f;
            md.maxContentLightLevel = std::min(m_peak, 10000.0f);
            md.maxFrameAverageLightLevel = std::min(m_paper_white, 10000.0f);
            vkSetHdrMetadataEXT(m_device, 1, &m_swapchain, &md);
        }

        // (Re)create the swap chain for the window's size and the VSync setting: FIFO with VSync;
        // without it IMMEDIATE (tearing, as D3D12's ALLOW_TEARING), else MAILBOX, else FIFO.
        // Format: HDR10 (A2B10G10R10, ST.2084) when ChooseOutputFormat chose it, else R8G8B8A8 as
        // the D3D12 backend's back buffer (B8G8R8A8 if the surface has no R8G8B8A8).
        // The caller has waited for the GPU. A minimized window (extent 0) has none until restored.
        bool CreateSwapchain()
        {
            m_swapchain_dirty = false;
            VkSurfaceCapabilitiesKHR caps{};
            if (!Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_adapter, m_surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
                return false;
            VkExtent2D extent = caps.currentExtent;
            if (extent.width == UINT32_MAX)
                extent = {std::clamp(m_width, caps.minImageExtent.width, caps.maxImageExtent.width),
                          std::clamp(m_height, caps.minImageExtent.height, caps.maxImageExtent.height)};
            if (extent.width == 0 || extent.height == 0)
            {
                m_swapchain_dirty = true; // try again at the next frame
                return true;
            }
            uint32_t count = 0;
            vkGetPhysicalDeviceSurfaceFormatsKHR(m_adapter, m_surface, &count, nullptr);
            std::vector<VkSurfaceFormatKHR> formats(count);
            vkGetPhysicalDeviceSurfaceFormatsKHR(m_adapter, m_surface, &count, formats.data());
            if (formats.empty())
            {
                LOG_GPU(ERROR, "Vulkan: the window's surface offers no formats");
                return false;
            }
            auto find = [&](VkFormat wanted, VkColorSpaceKHR space) {
                return std::find_if(formats.begin(), formats.end(),
                                    [&](const VkSurfaceFormatKHR& f) { return f.format == wanted && f.colorSpace == space; });
            };
            VkSurfaceFormatKHR format = formats[0];
            bool chosen = false;
            if (m_hdr)
            {
                auto it = find(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT);
                if (it != formats.end())
                    format = *it, chosen = true;
                else
                {
                    LOG_GPU(WARN, "Vulkan: the window's surface has no HDR10 format (A2B10G10R10, ST.2084); presenting SDR");
                    m_hdr = false;
                }
            }
            for (VkFormat wanted : {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM})
            {
                auto it = find(wanted, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
                if (!chosen && it != formats.end())
                    format = *it, chosen = true;
            }
            vkGetPhysicalDeviceSurfacePresentModesKHR(m_adapter, m_surface, &count, nullptr);
            std::vector<VkPresentModeKHR> modes(count);
            vkGetPhysicalDeviceSurfacePresentModesKHR(m_adapter, m_surface, &count, modes.data());
            VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
            if (!m_vsync)
                for (VkPresentModeKHR wanted : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
                    if (std::find(modes.begin(), modes.end(), wanted) != modes.end())
                    {
                        mode = wanted;
                        break;
                    }
            uint32_t images = std::max(caps.minImageCount + 1, 3u);
            if (caps.maxImageCount != 0)
                images = std::min(images, caps.maxImageCount);
            VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            if ((caps.supportedUsageFlags & usage) != usage)
            {
                LOG_GPU(ERROR, "Vulkan: the swap chain cannot be a render target");
                return false;
            }
            m_swapchain_readable = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0; // --capture-output
            if (m_swapchain_readable)
                usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            VkSwapchainCreateInfoKHR ci = VkStruct<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
            ci.surface = m_surface;
            ci.minImageCount = images;
            ci.imageFormat = format.format;
            ci.imageColorSpace = format.colorSpace;
            ci.imageExtent = extent;
            ci.imageArrayLayers = 1;
            ci.imageUsage = usage;
            ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            ci.preTransform = caps.currentTransform;
            ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            ci.presentMode = mode;
            ci.clipped = VK_TRUE;
            ci.oldSwapchain = m_swapchain;
            VkSwapchainKHR swapchain = VK_NULL_HANDLE;
            const bool ok = Check(vkCreateSwapchainKHR(m_device, &ci, nullptr, &swapchain), "vkCreateSwapchainKHR");
            DestroySwapchain();
            if (!ok)
                return false;
            m_swapchain = swapchain;
            m_present_count = 0; // present ids start again on a new swap chain
            m_extent = extent;
            m_surface_format = format.format;
            vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, nullptr);
            m_swapchain_images.resize(count);
            vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, m_swapchain_images.data());
            for (VkImage image : m_swapchain_images)
            {
                VkImageViewCreateInfo vi = VkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
                vi.image = image;
                vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = format.format;
                vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                VkImageView view = VK_NULL_HANDLE;
                if (!Check(vkCreateImageView(m_device, &vi, nullptr, &view), "vkCreateImageView (swap chain)"))
                    return false;
                m_swapchain_views.push_back(view);
            }
            if (m_hdr)
            {
                if (m_hdr_metadata)
                    SetHdrMetadata();
                if (!m_hdr_logged)
                {
                    m_hdr_logged = true;
                    LOG_GPU(INFO,
                            "Vulkan: HDR10 output: colour space HDR10_ST2084 (ST.2084, Rec.2020), format A2B10G10R10_UNORM, paper "
                            "white %.0f nits, peak %.0f nits; metadata %s",
                            double(m_paper_white), double(m_peak), m_hdr_metadata ? "set (VK_EXT_hdr_metadata)" : "not set (no VK_EXT_hdr_metadata)");
                }
            }
            m_presented.resize(count);
            for (VkSemaphore& s : m_presented)
            {
                VkSemaphoreCreateInfo si = VkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
                if (!Check(vkCreateSemaphore(m_device, &si, nullptr, &s), "vkCreateSemaphore"))
                    return false;
            }
            const char* mode_name = mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "FIFO (VSync)";
            LOG_GPU(INFO, "Vulkan swap chain: %ux%u, %u images, format %d, %s%s", extent.width, extent.height, count, int(format.format),
                    mode_name, m_vsync && m_present_wait ? ", paced by present wait" : "");
            return true;
        }

        void DestroySwapchain()
        {
            for (VkImageView v : m_swapchain_views)
                vkDestroyImageView(m_device, v, nullptr);
            m_swapchain_views.clear();
            for (VkSemaphore s : m_presented)
                vkDestroySemaphore(m_device, s, nullptr);
            m_presented.clear();
            m_swapchain_images.clear();
            if (m_swapchain != VK_NULL_HANDLE)
                vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
            m_swapchain = VK_NULL_HANDLE;
        }

        void Shutdown()
        {
            m_prebuild_stop = true;
            if (m_prebuild.joinable())
                m_prebuild.join();
            if (m_ntc_prepare.joinable())
                m_ntc_prepare.join();
            if (m_device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(m_device);
                SaveDiskCache();
                m_retired_upscalers.clear();
                m_ntc.reset();
                if (!m_cache_dir.empty())
                    LOG_GPU(INFO, "Vulkan: pipelines this run: %u pre-built and used, %u made (%zu pre-built unused)", m_prebuilt_hits,
                            m_pipelines_made, m_prebuilt.size() + m_prebuilt_compute.size());
                m_prebuilt.clear();
                m_prebuilt_compute.clear();
                if (m_pipeline_cache != VK_NULL_HANDLE)
                    vkDestroyPipelineCache(m_device, m_pipeline_cache, nullptr);
                m_pipeline_cache = VK_NULL_HANDLE;
                if (m_overlay_ready)
                {
                    ImGui_ImplVulkan_Shutdown();
                    m_overlay_ready = false;
                }
                if (m_capture.buffer != VK_NULL_HANDLE)
                    vmaDestroyBuffer(m_allocator, m_capture.buffer, m_capture.allocation);
                m_capture = {};
                if (m_open)
                {
                    vkEndCommandBuffer(m_frames[m_frame_slot].commands); // recorded, never submitted
                    m_open = false;
                }
                for (auto& black : m_black)
                    black.reset();
                m_present.reset();
                m_overlay_blit.reset();
                m_overlay_target.reset();
                m_dummy_buffer.reset();
                m_stencil_scratch.reset();
                m_dummy_storage.reset();
                m_empty_scene.reset();
                for (PendingRead& r : m_reads)
                    vmaDestroyBuffer(m_allocator, r.buffer, r.allocation);
                for (PendingRead& r : m_read_pool)
                    vmaDestroyBuffer(m_allocator, r.buffer, r.allocation);
                m_reads.clear();
                m_read_pool.clear();
                m_self.reset(); // textures, buffers and pipelines that outlive the device no longer hand back
                {
                    std::lock_guard lock(m_garbage_mutex);
                    for (VulkanTexture* t : m_live_textures)
                    {
                        if (t->attachment != VK_NULL_HANDLE)
                            vkDestroyImageView(m_device, t->attachment, nullptr);
                        if (t->direct != VK_NULL_HANDLE)
                            vkDestroyImageView(m_device, t->direct, nullptr);
                        for (const auto& v : t->views)
                            vkDestroyImageView(m_device, v.view, nullptr);
                        vmaDestroyImage(m_allocator, t->image, t->allocation);
                        t->image = VK_NULL_HANDLE, t->attachment = VK_NULL_HANDLE, t->allocation = VK_NULL_HANDLE;
                        t->views.clear();
                    }
                    for (VulkanBuffer* b : m_live_buffers)
                    {
                        vmaDestroyBuffer(m_allocator, b->buffer, b->allocation);
                        b->buffer = VK_NULL_HANDLE, b->allocation = VK_NULL_HANDLE;
                    }
                    for (VulkanPipeline* p : m_live_pipelines)
                    {
                        vkDestroyPipeline(m_device, p->pipeline, nullptr);
                        p->pipeline = VK_NULL_HANDLE;
                    }
                    m_live_textures.clear();
                    m_live_buffers.clear();
                    for (VulkanAccelerationStructure* a : m_live_structures)
                    {
                        if (a->handle != VK_NULL_HANDLE)
                            vkDestroyAccelerationStructureKHR(m_device, a->handle, nullptr);
                        if (a->buffer != VK_NULL_HANDLE)
                            vmaDestroyBuffer(m_allocator, a->buffer, a->allocation);
                        if (a->scratch != VK_NULL_HANDLE)
                            vmaDestroyBuffer(m_allocator, a->scratch, a->scratch_allocation);
                        a->handle = VK_NULL_HANDLE, a->buffer = a->scratch = VK_NULL_HANDLE;
                    }
                    for (VulkanComputePipeline* p : m_live_compute)
                    {
                        vkDestroyPipeline(m_device, p->pipeline, nullptr);
                        if (p->layout != VK_NULL_HANDLE)
                            vkDestroyPipelineLayout(m_device, p->layout, nullptr);
                        for (VkDescriptorSetLayout l : p->set_layouts)
                            vkDestroyDescriptorSetLayout(m_device, l, nullptr);
                        p->pipeline = VK_NULL_HANDLE, p->layout = VK_NULL_HANDLE;
                        p->set_layouts.clear();
                    }
                    m_live_pipelines.clear();
                    m_live_structures.clear();
                    m_live_compute.clear();
                }
                m_completed = UINT64_MAX;
                CollectGarbage();
                for (Frame& f : m_frames)
                {
                    for (StagingChunk& c : f.staging)
                        vmaDestroyBuffer(m_allocator, c.buffer, c.allocation);
                    f.staging.clear();
                    for (VkDescriptorPool pool : f.descriptor_pools)
                        vkDestroyDescriptorPool(m_device, pool, nullptr);
                    f.descriptor_pools.clear();
                    vkDestroySemaphore(m_device, f.acquired, nullptr);
                    vkDestroyFence(m_device, f.fence, nullptr);
                    vkDestroyCommandPool(m_device, f.pool, nullptr);
                }
                if (m_frames_done != VK_NULL_HANDLE)
                    vkDestroySemaphore(m_device, m_frames_done, nullptr);
                for (VkSampler s : m_samplers)
                    vkDestroySampler(m_device, s, nullptr);
                if (m_timestamps != VK_NULL_HANDLE)
                    vkDestroyQueryPool(m_device, m_timestamps, nullptr);
                if (m_counts != VK_NULL_HANDLE)
                    vkDestroyQueryPool(m_device, m_counts, nullptr);
                for (VkDescriptorPool p : m_constant_pools)
                    vkDestroyDescriptorPool(m_device, p, nullptr);
                vkDestroyDescriptorPool(m_device, m_bindless_pool, nullptr);
                vkDestroyPipelineLayout(m_device, m_pipeline_layout, nullptr);
                vkDestroyDescriptorSetLayout(m_device, m_view_layout, nullptr);
                vkDestroyDescriptorSetLayout(m_device, m_sampler_layout, nullptr);
                vkDestroyDescriptorSetLayout(m_device, m_constant_layout, nullptr);
                for (VkSampler sampler : m_fixed_samplers)
                    if (sampler != VK_NULL_HANDLE)
                        vkDestroySampler(m_device, sampler, nullptr);
                if (m_compute_layout != VK_NULL_HANDLE)
                    vkDestroyPipelineLayout(m_device, m_compute_layout, nullptr);
                if (m_compute_set_layout != VK_NULL_HANDLE)
                    vkDestroyDescriptorSetLayout(m_device, m_compute_set_layout, nullptr);
                if (m_raster_ray_layout != VK_NULL_HANDLE)
                    vkDestroyDescriptorSetLayout(m_device, m_raster_ray_layout, nullptr);
                DestroySwapchain();
                if (m_allocator != VK_NULL_HANDLE)
                    vmaDestroyAllocator(m_allocator);
                m_streamline.reset(); // slShutdown: after its swap chain, before the device
                vkDestroyDevice(m_device, nullptr);
                m_device = VK_NULL_HANDLE;
            }
            if (m_instance != VK_NULL_HANDLE)
            {
                if (m_surface != VK_NULL_HANDLE)
                    vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
                if (m_messenger != VK_NULL_HANDLE)
                    vkDestroyDebugUtilsMessengerEXT(m_instance, m_messenger, nullptr);
                vkDestroyInstance(m_instance, nullptr);
                m_instance = VK_NULL_HANDLE;
            }
        }

        // ---- Ray tracing and compute (milestone 4) ---------------------------------------------

        // A device-local buffer (CreateBuffer, CreateStreamOutputBuffer) with `extra` usage;
        // with ray tracing also readable by structure builds through its address.
        bool MakeBuffer(VulkanBuffer& b, VkDeviceSize bytes, VkBufferUsageFlags extra, const char* name)
        {
            VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
            bi.size = std::max<VkDeviceSize>(bytes, 4);
            bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | extra;
            if (m_ray_tracing)
                bi.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &b.buffer, &b.allocation, nullptr), "vmaCreateBuffer"))
                return false;
            if (m_ray_tracing)
            {
                VkBufferDeviceAddressInfo address = VkStruct<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
                address.buffer = b.buffer;
                b.address = vkGetBufferDeviceAddress(m_device, &address);
            }
            Name(VK_OBJECT_TYPE_BUFFER, uint64_t(b.buffer), name);
            b.owner = m_self;
            std::lock_guard lock(m_garbage_mutex);
            m_live_buffers.insert(&b);
            return true;
        }

        // The ray tracing layouts (CreateBindings): set 5 of the draws (the raster ray bindings:
        // scene, two ByteAddressBuffers), set 4 of the bindless compute pipelines (as
        // Rhi::ComputeBindings: constants, scene, two buffers, six storage images), the frame
        // descriptor pools' sizes and the fixed-binding pipelines' static samplers.
        bool CreateRayBindings()
        {
            const VkDescriptorSetLayoutBinding raster[3] = {
                {0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            };
            const VkDescriptorSetLayoutBinding compute[4 + kComputeOutputs] = {
                {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, // u0-u5: 4-9, one each
                {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                {9, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            };
            VkDescriptorSetLayoutCreateInfo li = VkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
            li.bindingCount = 3;
            li.pBindings = raster;
            if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, &m_raster_ray_layout), "vkCreateDescriptorSetLayout (raster rays)"))
                return false;
            li.bindingCount = uint32_t(std::size(compute));
            li.pBindings = compute;
            if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, &m_compute_set_layout), "vkCreateDescriptorSetLayout (compute)"))
                return false;
            m_frame_pool_sizes = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 256},     {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 512},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1536},     {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2048},
                                  {VK_DESCRIPTOR_TYPE_SAMPLER, 1024},           {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 256}};
            for (int i = 0; i < 2; ++i)
            {
                VkSamplerCreateInfo si = VkStruct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
                si.magFilter = si.minFilter = i == 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
                si.mipmapMode = i == 1 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
                si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                si.maxLod = VK_LOD_CLAMP_NONE;
                if (!Check(vkCreateSampler(m_device, &si, nullptr, &m_fixed_samplers[i]), "vkCreateSampler (fixed-binding)"))
                    return false;
            }
            return true;
        }

        // What absent bindings get (CreateRayBindings): a small buffer, a 1x1 storage image and
        // a scene with no instances, built once here.
        bool CreateRayDefaults()
        {
            m_dummy_buffer = CreateBuffer(256, "ray tracing: absent buffer");
            Rhi::TextureDesc td;
            td.format = Rhi::Format::R16G16B16A16_FLOAT;
            td.unordered_access = true;
            td.name = "ray tracing: absent storage image";
            m_dummy_storage = CreateTexture(td);
            m_empty_scene = CreateAccelerationStructure("ray tracing: empty scene");
            if (m_dummy_buffer == nullptr || m_dummy_storage == nullptr || m_empty_scene == nullptr ||
                DirectView(static_cast<VulkanTexture&>(*m_dummy_storage)) == VK_NULL_HANDLE)
                return false;
            auto& dummy = static_cast<VulkanBuffer&>(*m_dummy_buffer);
            bool built = false;
            const bool ok = OneTimeCommands([&](VkCommandBuffer cb) {
                vkCmdFillBuffer(cb, dummy.buffer, 0, VK_WHOLE_SIZE, 0);
                VkMemoryBarrier2 b = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
                b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                b.dstAccessMask = kAnyRead;
                VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
                di.memoryBarrierCount = 1;
                di.pMemoryBarriers = &b;
                vkCmdPipelineBarrier2(cb, &di);
                UseOn(cb, static_cast<VulkanTexture&>(*m_dummy_storage), VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      kStorageAccess);
                // No instances: the instance data's address is never read.
                VkAccelerationStructureGeometryKHR g = VkStruct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
                g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
                g.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
                g.geometry.instances.data.deviceAddress = dummy.address;
                built = BuildStructure(cb, static_cast<VulkanAccelerationStructure&>(*m_empty_scene), VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                                       VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, {g}, {0});
            });
            if (!ok || !built)
                return false;
            if (m_open)
                BindNoRasterRays(); // the frame CreateDefaults opened
            LOG_GPU(INFO, "Vulkan: ray tracing (acceleration structures, ray queries, transform feedback); NRD's shaders %s",
                    m_derivatives_nv || m_derivatives_khr ? "with compute shader derivatives" : "unavailable (no compute shader derivatives)");
            return true;
        }

        // A 2D view without a swizzle (storage images, the fixed-binding pipelines' textures);
        // a depth texture's through its depth.
        VkImageView DirectView(VulkanTexture& t)
        {
            if (t.direct != VK_NULL_HANDLE)
                return t.direct;
            VkImageViewCreateInfo vi = VkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = t.image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = t.format;
            vi.subresourceRange = {t.desc.depth_stencil ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) : t.aspect, 0, 1, 0, 1};
            Check(vkCreateImageView(m_device, &vi, nullptr, &t.direct), "vkCreateImageView (direct)");
            return t.direct;
        }

        // A descriptor set that lasts the frame (its slot's pools are reset when the slot is
        // reused, EnsureOpen).
        VkDescriptorSet AllocateFrameSet(VkDescriptorSetLayout layout)
        {
            Frame& f = m_frames[m_frame_slot];
            for (;;)
            {
                const bool fresh = f.descriptor_pool >= f.descriptor_pools.size();
                if (fresh)
                {
                    VkDescriptorPoolCreateInfo pi = VkStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
                    pi.maxSets = 256;
                    pi.poolSizeCount = uint32_t(m_frame_pool_sizes.size());
                    pi.pPoolSizes = m_frame_pool_sizes.data();
                    VkDescriptorPool pool = VK_NULL_HANDLE;
                    if (!Check(vkCreateDescriptorPool(m_device, &pi, nullptr, &pool), "vkCreateDescriptorPool (frame)"))
                        return VK_NULL_HANDLE;
                    f.descriptor_pools.push_back(pool);
                    f.descriptor_pool = f.descriptor_pools.size() - 1;
                }
                VkDescriptorSetAllocateInfo ai = VkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
                ai.descriptorPool = f.descriptor_pools[f.descriptor_pool];
                ai.descriptorSetCount = 1;
                ai.pSetLayouts = &layout;
                VkDescriptorSet set = VK_NULL_HANDLE;
                const VkResult r = vkAllocateDescriptorSets(m_device, &ai, &set);
                if (r == VK_SUCCESS)
                    return set;
                if (fresh || (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL))
                {
                    Check(r, "vkAllocateDescriptorSets (frame)");
                    return VK_NULL_HANDLE;
                }
                ++f.descriptor_pool; // full: the next pool, or a new one
            }
        }

        // No raster ray bindings until SetRasterRayBindings (set 5 must be bound for the
        // pipelines that declare it): the empty scene and the small buffer.
        void BindNoRasterRays()
        {
            const VkBuffer none[2] = {static_cast<VulkanBuffer&>(*m_dummy_buffer).buffer, static_cast<VulkanBuffer&>(*m_dummy_buffer).buffer};
            BindRasterRays(static_cast<VulkanAccelerationStructure&>(*m_empty_scene).handle, none);
        }

        // Set 5 of the draws (SetRasterRayBindings, and the empty one each frame opens with).
        void BindRasterRays(VkAccelerationStructureKHR scene, const VkBuffer buffers[2])
        {
            VkDescriptorSet set = AllocateFrameSet(m_raster_ray_layout);
            if (set == VK_NULL_HANDLE)
                return;
            VkWriteDescriptorSetAccelerationStructureKHR as = VkStruct<VkWriteDescriptorSetAccelerationStructureKHR>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR);
            as.accelerationStructureCount = 1;
            as.pAccelerationStructures = &scene;
            const VkDescriptorBufferInfo infos[2] = {{buffers[0], 0, VK_WHOLE_SIZE}, {buffers[1], 0, VK_WHOLE_SIZE}};
            VkWriteDescriptorSet writes[2]{};
            writes[0].sType = writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[0].pNext = &as;
            writes[0].dstSet = writes[1].dstSet = set;
            writes[0].dstBinding = 0;
            writes[0].descriptorCount = 1;
            writes[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            writes[1].dstBinding = 1;
            writes[1].descriptorCount = 2;
            writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[1].pBufferInfo = infos;
            vkUpdateDescriptorSets(m_device, 2, writes, 0, nullptr);
            vkCmdBindDescriptorSets(m_frames[m_frame_slot].commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 5, 1, &set, 0, nullptr);
            m_raster_ray_set = set;
        }

        // Before a dispatch: no rendering scope; as the D3D12 backend, no render targets (the
        // next draw binds its own), so the textures the draws rendered to can be read; the
        // textures given to TextureIndex made readable; the writes of copies, uploads, captures
        // and structure builds visible to the compute shader.
        void BeginCompute()
        {
            EndRendering();
            m_rt = m_rt2 = m_depth = nullptr;
            for (VulkanTexture* t : m_pending_sampled)
                Use(*t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            m_pending_sampled.clear();
            MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                          VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
            m_so_sync = true; // a capture after this waits for it (the buffers it reads)
        }

        // (Re)builds a structure into cb: grows its buffer (a new structure object on it) and
        // scratch as needed, then a barrier so that later builds and traces see it.
        bool BuildStructure(VkCommandBuffer cb, VulkanAccelerationStructure& a, VkAccelerationStructureTypeKHR type,
                            VkBuildAccelerationStructureFlagsKHR flags, const std::vector<VkAccelerationStructureGeometryKHR>& geometries,
                            const std::vector<uint32_t>& counts)
        {
            if (cb == m_frames[m_frame_slot].commands)
                EndRendering();
            VkAccelerationStructureBuildGeometryInfoKHR info = VkStruct<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
            info.type = type;
            info.flags = flags;
            info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            info.geometryCount = uint32_t(geometries.size());
            info.pGeometries = geometries.data();
            VkAccelerationStructureBuildSizesInfoKHR sizes = VkStruct<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
            vkGetAccelerationStructureBuildSizesKHR(m_device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts.data(), &sizes);
            if (sizes.accelerationStructureSize == 0)
                return false;
            if (a.handle == VK_NULL_HANDLE || a.size < sizes.accelerationStructureSize)
            {
                if (a.handle != VK_NULL_HANDLE)
                {
                    std::lock_guard lock(m_garbage_mutex);
                    Garbage g;
                    g.frame = m_frame_number;
                    g.structure = a.handle;
                    g.buffer = a.buffer;
                    g.allocation = a.allocation;
                    m_garbage.push_back(std::move(g));
                    a.handle = VK_NULL_HANDLE, a.buffer = VK_NULL_HANDLE, a.allocation = VK_NULL_HANDLE, a.size = 0;
                }
                const VkDeviceSize grown = std::max<VkDeviceSize>(sizes.accelerationStructureSize + sizes.accelerationStructureSize / 4, 64 * 1024);
                VkDeviceAddress unused = 0;
                if (!MakeRayBuffer(grown, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, 256, a.name.c_str(), a.buffer, a.allocation, unused))
                    return false;
                a.size = grown;
                VkAccelerationStructureCreateInfoKHR ci = VkStruct<VkAccelerationStructureCreateInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR);
                ci.buffer = a.buffer;
                ci.size = grown;
                ci.type = type;
                if (!Check(vkCreateAccelerationStructureKHR(m_device, &ci, nullptr, &a.handle), "vkCreateAccelerationStructureKHR"))
                    return false;
                Name(VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR, uint64_t(a.handle), a.name.c_str());
                VkAccelerationStructureDeviceAddressInfoKHR ai = VkStruct<VkAccelerationStructureDeviceAddressInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR);
                ai.accelerationStructure = a.handle;
                a.address = vkGetAccelerationStructureDeviceAddressKHR(m_device, &ai);
            }
            if (a.scratch == VK_NULL_HANDLE || a.scratch_size < sizes.buildScratchSize)
            {
                if (a.scratch != VK_NULL_HANDLE)
                {
                    std::lock_guard lock(m_garbage_mutex);
                    Garbage g;
                    g.frame = m_frame_number;
                    g.buffer = a.scratch;
                    g.allocation = a.scratch_allocation;
                    m_garbage.push_back(std::move(g));
                    a.scratch = VK_NULL_HANDLE, a.scratch_allocation = VK_NULL_HANDLE, a.scratch_size = 0;
                }
                const VkDeviceSize grown = std::max<VkDeviceSize>(sizes.buildScratchSize + sizes.buildScratchSize / 4, 64 * 1024);
                if (!MakeRayBuffer(grown, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, m_scratch_alignment, (a.name + " scratch").c_str(), a.scratch,
                                   a.scratch_allocation, a.scratch_address))
                    return false;
                a.scratch_size = grown;
            }
            info.dstAccelerationStructure = a.handle;
            info.scratchData.deviceAddress = a.scratch_address;
            std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(counts.size());
            for (size_t i = 0; i < counts.size(); ++i)
                ranges[i] = {counts[i], 0, 0, 0};
            const VkAccelerationStructureBuildRangeInfoKHR* range_pointer = ranges.data();
            // The geometry's writers (captures, copies, uploads) and the structure's and
            // scratch's earlier users finish first.
            VkMemoryBarrier2 before = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            before.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            before.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
            before.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            before.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR |
                                   VK_ACCESS_2_SHADER_READ_BIT;
            VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            di.memoryBarrierCount = 1;
            di.pMemoryBarriers = &before;
            vkCmdPipelineBarrier2(cb, &di);
            vkCmdBuildAccelerationStructuresKHR(cb, 1, &info, &range_pointer);
            // Read by the next build (the top level) or a trace only after this one ends.
            VkMemoryBarrier2 after = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            after.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            after.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            after.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            after.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            di.pMemoryBarriers = &after;
            vkCmdPipelineBarrier2(cb, &di);
            m_so_sync = true;
            return true;
        }

        bool MakeRayBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceSize alignment, const char* name, VkBuffer& buffer,
                           VmaAllocation& allocation, VkDeviceAddress& address)
        {
            VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
            bi.size = size;
            bi.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            if (!Check(vmaCreateBufferWithAlignment(m_allocator, &bi, &ai, alignment, &buffer, &allocation, nullptr),
                       "vmaCreateBuffer (acceleration structure)"))
                return false;
            Name(VK_OBJECT_TYPE_BUFFER, uint64_t(buffer), name);
            VkBufferDeviceAddressInfo a = VkStruct<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
            a.buffer = buffer;
            address = vkGetBufferDeviceAddress(m_device, &a);
            return true;
        }

        // The bindless compute contract (Rhi::ComputeBindings, rhi.h) as DXC register bindings:
        // b0, t0-t2, u0-u5 -> set 4 bindings 0-9; t0 space10 -> set 0 (the 2D views); s0 space11
        // -> set 3 (the samplers).
        static const std::vector<std::wstring>& ComputeBindArgs()
        {
            static const std::vector<std::wstring> args = [] {
                std::vector<std::wstring> a;
                auto bind = [&](const wchar_t* reg, const wchar_t* space, uint32_t binding, uint32_t set) {
                    a.insert(a.end(), {L"-fvk-bind-register", reg, space, std::to_wstring(binding), std::to_wstring(set)});
                };
                bind(L"b0", L"0", 0, 4);
                bind(L"t0", L"0", 1, 4);
                bind(L"t1", L"0", 2, 4);
                bind(L"t2", L"0", 3, 4);
                for (uint32_t u = 0; u < kComputeOutputs; ++u)
                    bind((L"u" + std::to_wstring(u)).c_str(), L"0", 4 + u, 4);
                bind(L"t0", L"10", 0, 0);
                bind(L"s0", L"11", 0, 3);
                return a;
            }();
            return args;
        }

        // A bindless compute pipeline from its SPIR-V as DXC wrote it. Thread-safe.
        std::unique_ptr<Rhi::ComputePipeline> MakeComputeFromSpirv(std::vector<uint8_t> spirv, const char* name, std::string& error)
        {
            if (!m_ray_tracing)
            {
                error = "no ray tracing on this device";
                return nullptr;
            }
            if (!Rhi::Vulkan::UnknownStorageFormats(spirv, error))
                return nullptr;
            auto p = std::make_unique<VulkanComputePipeline>();
            if (!CreateComputeState(spirv, m_compute_layout, name, p->pipeline, error))
                return nullptr;
            p->owner = m_self;
            std::lock_guard lock(m_garbage_mutex);
            m_live_compute.insert(p.get());
            return p;
        }

        bool CreateComputeState(const std::vector<uint8_t>& spirv, VkPipelineLayout layout, const char* name, VkPipeline& pipeline,
                                std::string& error)
        {
            VkShaderModuleCreateInfo mi = VkStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
            mi.codeSize = spirv.size();
            mi.pCode = reinterpret_cast<const uint32_t*>(spirv.data());
            VkShaderModule module = VK_NULL_HANDLE;
            if (!Check(vkCreateShaderModule(m_device, &mi, nullptr, &module), "vkCreateShaderModule (compute)"))
            {
                error = "vkCreateShaderModule failed";
                return false;
            }
            VkComputePipelineCreateInfo ci = VkStruct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
            ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            ci.stage.module = module;
            ci.stage.pName = "main";
            ci.layout = layout;
            const VkResult r = vkCreateComputePipelines(m_device, m_pipeline_cache, 1, &ci, nullptr, &pipeline);
            vkDestroyShaderModule(m_device, module, nullptr);
            if (!Check(r, "vkCreateComputePipelines"))
            {
                error = "vkCreateComputePipelines failed";
                return false;
            }
            Name(VK_OBJECT_TYPE_PIPELINE, uint64_t(pipeline), name);
            return true;
        }

        // A library's precompiled SPIR-V (NRD's) with its registers at the library's own
        // shifts: one set layout per register space; the static samplers immutable.
        std::unique_ptr<Rhi::ComputePipeline> MakeFixedComputePipeline(const Rhi::FixedComputeDesc& desc, std::string& error)
        {
            if (!m_ray_tracing)
            {
                error = "no ray tracing on this device";
                return nullptr;
            }
            if (desc.spirv == nullptr || desc.spirv_size == 0)
            {
                error = "no SPIR-V for this shader";
                return nullptr;
            }
            if (desc.sampler_count > 4)
            {
                error = "unsupported fixed-binding pipeline";
                return nullptr;
            }
            std::vector<uint8_t> spirv(static_cast<const uint8_t*>(desc.spirv), static_cast<const uint8_t*>(desc.spirv) + desc.spirv_size);
            // NRD's quad intrinsics (compute shader derivatives): the NV extension's name where
            // the device has only the KHR one (same capabilities).
            const bool derivatives = Rhi::Vulkan::RenameExtension(spirv, "SPV_NV_compute_shader_derivatives",
                                                                  m_derivatives_khr ? "SPV_KHR_compute_shader_derivatives"
                                                                                    : "SPV_NV_compute_shader_derivatives") ||
                                     Rhi::Vulkan::RenameExtension(spirv, "SPV_KHR_compute_shader_derivatives",
                                                                  m_derivatives_nv ? "SPV_NV_compute_shader_derivatives"
                                                                                   : "SPV_KHR_compute_shader_derivatives");
            if (derivatives && !m_derivatives_nv && !m_derivatives_khr)
            {
                error = "the shader needs compute shader derivatives, which this device lacks";
                return nullptr;
            }
            if (!Rhi::Vulkan::UnknownStorageFormats(spirv, error))
                return nullptr;
            const uint32_t spaces = std::max(desc.constants_space, std::max(desc.samplers_space, desc.resources_space)) + 1;
            if (spaces > 4)
            {
                error = "register spaces beyond 3";
                return nullptr;
            }
            std::vector<std::vector<VkDescriptorSetLayoutBinding>> bindings(spaces);
            bool clash = false; // two registers at one binding (shifts that overlap)
            auto add = [&](uint32_t space, uint32_t binding, VkDescriptorType type, uint32_t count, const VkSampler* immutable) {
                for (const auto& b : bindings[space])
                    clash = clash || b.binding == binding;
                bindings[space].push_back({binding, type, count, VK_SHADER_STAGE_COMPUTE_BIT, immutable});
            };
            auto p = std::make_unique<VulkanComputePipeline>();
            p->fixed = true;
            p->constants_set = desc.constants_space;
            p->constants_binding = desc.constants_register + desc.spirv_constant_shift;
            p->resources_set = desc.resources_space;
            p->texture_binding = desc.resources_register + desc.spirv_texture_shift;
            p->storage_binding = desc.resources_register + desc.spirv_storage_shift;
            p->textures = desc.textures;
            p->storage_textures = desc.storage_textures;
            add(desc.constants_space, p->constants_binding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, nullptr);
            for (uint32_t i = 0; i < desc.sampler_count; ++i)
                add(desc.samplers_space, desc.samplers_register + desc.spirv_sampler_shift + i, VK_DESCRIPTOR_TYPE_SAMPLER, 1,
                    &m_fixed_samplers[desc.sampler_linear[i] ? 1 : 0]);
            // One binding per register (SPIR-V numbers each), filled by one write each for the
            // textures and the storage textures (consecutive alike bindings).
            for (uint32_t i = 0; i < desc.textures; ++i)
                add(desc.resources_space, p->texture_binding + i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, nullptr);
            for (uint32_t i = 0; i < desc.storage_textures; ++i)
                add(desc.resources_space, p->storage_binding + i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, nullptr);
            if (clash)
            {
                error = "its registers' SPIR-V bindings overlap (the library's binding shifts)";
                return nullptr;
            }
            p->owner = m_self; // from here its destructor hands back what it holds
            for (uint32_t s = 0; s < spaces; ++s)
            {
                VkDescriptorSetLayoutCreateInfo li = VkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
                li.bindingCount = uint32_t(bindings[s].size());
                li.pBindings = bindings[s].data();
                VkDescriptorSetLayout layout = VK_NULL_HANDLE;
                if (!Check(vkCreateDescriptorSetLayout(m_device, &li, nullptr, &layout), "vkCreateDescriptorSetLayout (fixed-binding)"))
                {
                    error = "vkCreateDescriptorSetLayout failed";
                    return nullptr;
                }
                p->set_layouts.push_back(layout);
                p->set_used.push_back(!bindings[s].empty());
            }
            VkPipelineLayoutCreateInfo pi = VkStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
            pi.setLayoutCount = uint32_t(p->set_layouts.size());
            pi.pSetLayouts = p->set_layouts.data();
            if (!Check(vkCreatePipelineLayout(m_device, &pi, nullptr, &p->layout), "vkCreatePipelineLayout (fixed-binding)"))
            {
                error = "vkCreatePipelineLayout failed";
                return nullptr;
            }
            if (!CreateComputeState(spirv, p->layout, desc.name, p->pipeline, error))
                return nullptr;
            std::lock_guard lock(m_garbage_mutex);
            m_live_compute.insert(p.get());
            return p;
        }

        // ---- Disk caches (CLAUDE.md §5.3 and §8) -------------------------------------------
        //
        // In <cache_dir>/vulkan/ (D3D12's caches are beside it):
        // - shaders/<hash>.spv: compiled SPIR-V, keyed by the HLSL, the profile and kCacheVersion;
        // - pipelines.vkcache: the VkPipelineCache, used by every pipeline made, saved every 300
        //   frames when it grew and at exit; one of another driver or GPU is not loaded;
        // - pipelines.manifest and blobs/<hash>.spv: each pipeline made, with what is needed to
        //   make it again (its SPIR-V, its state). At launch a background thread makes them all
        //   (StartPrebuild), so the first draw or dispatch that needs one finds it ready.

        // SPIR-V compile options, the pipeline layouts and the manifest's format: bump when
        // any changes (older caches are then rebuilt).
        static constexpr uint32_t kCacheVersion = 1;
        static constexpr uint32_t kManifestMagic = 0x4D4B5056; // "VPKM"
        enum : uint32_t { kRecipeGraphics = 0, kRecipeCompute = 1, kRecipeFixed = 2 };

        struct Recipe
        {
            uint64_t key = 0;
            uint32_t kind = kRecipeGraphics;
            std::vector<uint8_t> payload; // the state (graphics), the name (compute), the description (fixed)
            std::vector<uint64_t> blobs;  // XXH3 of each SPIR-V (blobs/<hash>.spv); 0: none
        };

        // Byte writer and reader for recipes (little-endian host).
        struct Bytes
        {
            std::vector<uint8_t> data;
            template <class T> void Put(const T& v)
            {
                const auto* p = reinterpret_cast<const uint8_t*>(&v);
                data.insert(data.end(), p, p + sizeof(T));
            }
            void PutString(const std::string& s)
            {
                Put(uint32_t(s.size()));
                data.insert(data.end(), s.begin(), s.end());
            }
        };
        struct Reader
        {
            const std::vector<uint8_t>& data;
            size_t at = 0;
            bool ok = true;
            template <class T> T Get()
            {
                T v{};
                if (at + sizeof(T) > data.size())
                    ok = false;
                else
                    std::memcpy(&v, data.data() + at, sizeof(T)), at += sizeof(T);
                return v;
            }
            std::string GetString()
            {
                const uint32_t n = Get<uint32_t>();
                if (!ok || at + n > data.size())
                {
                    ok = false;
                    return {};
                }
                std::string s(reinterpret_cast<const char*>(data.data() + at), n);
                at += n;
                return s;
            }
        };

        static uint64_t Hash(const void* data, size_t size) { return XXH3_64bits(data, size); }
        static uint64_t Hash(const std::vector<uint8_t>& v) { return Hash(v.data(), v.size()); }

        // A graphics pipeline's description without its shaders (CreatePipelineFor).
        static std::vector<uint8_t> GraphicsPayload(const Rhi::PipelineDesc& d, VkFormat color0)
        {
            Bytes b;
            b.Put(uint32_t(color0));
            const uint8_t fields[] = {uint8_t(d.topology), uint8_t(d.cull), uint8_t(d.front_ccw), uint8_t(d.blend),
                                      uint8_t(d.src), uint8_t(d.dst), uint8_t(d.src_alpha), uint8_t(d.dst_alpha),
                                      uint8_t(d.op), uint8_t(d.op_alpha), d.write_mask, uint8_t(d.color_format),
                                      uint8_t(d.depth_format), uint8_t(d.depth_test), uint8_t(d.depth_write), uint8_t(d.depth_func),
                                      uint8_t(d.stencil_test), uint8_t(d.front.func), uint8_t(d.front.fail), uint8_t(d.front.depth_fail),
                                      uint8_t(d.front.pass), uint8_t(d.back.func), uint8_t(d.back.fail), uint8_t(d.back.depth_fail),
                                      uint8_t(d.back.pass), d.stencil_read_mask, d.stencil_write_mask, uint8_t(d.second_format),
                                      uint8_t(d.stream_output)};
            for (uint8_t f : fields)
                b.Put(f);
            b.Put(uint32_t(d.elements.size()));
            for (const auto& e : d.elements)
            {
                b.Put(e.semantic_index);
                b.Put(uint32_t(e.format));
                b.Put(e.slot);
                b.Put(e.offset);
            }
            return b.data;
        }

        static bool GraphicsFromPayload(const std::vector<uint8_t>& payload, Rhi::PipelineDesc& d, VkFormat& color0)
        {
            Reader r{payload};
            color0 = VkFormat(r.Get<uint32_t>());
            uint8_t f[29];
            for (uint8_t& v : f)
                v = r.Get<uint8_t>();
            d.topology = Rhi::Topology(f[0]), d.cull = Rhi::CullMode(f[1]), d.front_ccw = f[2] != 0, d.blend = f[3] != 0;
            d.src = Rhi::BlendFactor(f[4]), d.dst = Rhi::BlendFactor(f[5]), d.src_alpha = Rhi::BlendFactor(f[6]),
            d.dst_alpha = Rhi::BlendFactor(f[7]);
            d.op = Rhi::BlendOp(f[8]), d.op_alpha = Rhi::BlendOp(f[9]), d.write_mask = f[10], d.color_format = Rhi::Format(f[11]);
            d.depth_format = Rhi::Format(f[12]), d.depth_test = f[13] != 0, d.depth_write = f[14] != 0,
            d.depth_func = Rhi::CompareFunc(f[15]);
            d.stencil_test = f[16] != 0;
            d.front = {Rhi::CompareFunc(f[17]), Rhi::StencilOp(f[18]), Rhi::StencilOp(f[19]), Rhi::StencilOp(f[20])};
            d.back = {Rhi::CompareFunc(f[21]), Rhi::StencilOp(f[22]), Rhi::StencilOp(f[23]), Rhi::StencilOp(f[24])};
            d.stencil_read_mask = f[25], d.stencil_write_mask = f[26], d.second_format = Rhi::Format(f[27]), d.stream_output = f[28] != 0;
            const uint32_t n = r.Get<uint32_t>();
            for (uint32_t i = 0; r.ok && i < n && i < 64; ++i)
            {
                Rhi::VertexElement e;
                e.semantic_index = r.Get<uint32_t>();
                e.format = Rhi::Format(r.Get<uint32_t>());
                e.slot = r.Get<uint32_t>();
                e.offset = r.Get<uint32_t>();
                d.elements.push_back(e);
            }
            return r.ok && r.at == payload.size();
        }

        // A fixed-binding pipeline's description without its SPIR-V (CreateFixedComputePipeline).
        static std::vector<uint8_t> FixedPayload(const Rhi::FixedComputeDesc& d)
        {
            Bytes b;
            b.PutString(d.name != nullptr ? d.name : "");
            const uint32_t fields[] = {d.constants_register, d.constants_space, d.samplers_register, d.samplers_space,
                                       d.sampler_count, d.resources_register, d.resources_space, d.textures, d.storage_textures,
                                       d.spirv_sampler_shift, d.spirv_texture_shift, d.spirv_constant_shift, d.spirv_storage_shift};
            for (uint32_t f : fields)
                b.Put(f);
            for (bool linear : d.sampler_linear)
                b.Put(uint8_t(linear));
            return b.data;
        }

        static bool FixedFromPayload(const std::vector<uint8_t>& payload, Rhi::FixedComputeDesc& d, std::string& name)
        {
            Reader r{payload};
            name = r.GetString();
            uint32_t* fields[] = {&d.constants_register, &d.constants_space, &d.samplers_register, &d.samplers_space,
                                  &d.sampler_count, &d.resources_register, &d.resources_space, &d.textures, &d.storage_textures,
                                  &d.spirv_sampler_shift, &d.spirv_texture_shift, &d.spirv_constant_shift, &d.spirv_storage_shift};
            for (uint32_t* f : fields)
                *f = r.Get<uint32_t>();
            for (bool& linear : d.sampler_linear)
                linear = r.Get<uint8_t>() != 0;
            d.name = name.c_str();
            return r.ok && r.at == payload.size();
        }

        static uint64_t RecipeKey(uint32_t kind, const std::vector<uint8_t>& payload, std::initializer_list<uint64_t> extra)
        {
            XXH3_state_t* state = XXH3_createState();
            XXH3_64bits_reset(state);
            XXH3_64bits_update(state, &kCacheVersion, sizeof(kCacheVersion));
            XXH3_64bits_update(state, &kind, sizeof(kind));
            XXH3_64bits_update(state, payload.data(), payload.size());
            for (uint64_t e : extra)
                XXH3_64bits_update(state, &e, sizeof(e));
            const uint64_t key = XXH3_64bits_digest(state);
            XXH3_freeState(state);
            return key;
        }

        static std::string HexName(uint64_t hash)
        {
            char name[24];
            std::snprintf(name, sizeof(name), "%016llx.spv", static_cast<unsigned long long>(hash));
            return name;
        }

        static bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& data)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return false;
            data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return !data.empty();
        }

        // Written whole or not at all (a temporary file renamed over it).
        static bool WriteFile(const std::filesystem::path& path, const void* data, size_t size)
        {
            std::filesystem::path temp = path;
            temp += ".tmp";
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                if (!out)
                    return false;
                out.write(static_cast<const char*>(data), std::streamsize(size));
                if (!out)
                    return false;
            }
            std::error_code ec;
            std::filesystem::rename(temp, path, ec);
            if (ec)
                std::filesystem::remove(temp, ec);
            return !ec;
        }

        // Before the first pipeline: the folders, the pipeline cache and the manifest.
        void OpenDiskCache(const std::string& dir)
        {
            if (dir.empty())
                return;
            std::error_code ec;
            m_cache_dir = std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "vulkan"; // UTF-8 (SDL_GetBasePath)
            std::filesystem::create_directories(m_cache_dir / "shaders", ec);
            if (!ec)
                std::filesystem::create_directories(m_cache_dir / "blobs", ec);
            if (ec)
            {
                LOG_GPU(WARN, "Vulkan: shader cache folder %s could not be created (%s); no disk cache", dir.c_str(),
                        ec.message().c_str());
                m_cache_dir.clear();
                return;
            }
            std::vector<uint8_t> data;
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(m_adapter, &props);
            if (ReadFile(m_cache_dir / "pipelines.vkcache", data))
            {
                // VkPipelineCacheHeaderVersionOne: the driver checks it too, but one of another
                // GPU or driver would only be ignored, and saved over.
                VkPipelineCacheHeaderVersionOne header{};
                if (data.size() < sizeof(header))
                    data.clear();
                else
                {
                    std::memcpy(&header, data.data(), sizeof(header));
                    if (header.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || header.vendorID != props.vendorID ||
                        header.deviceID != props.deviceID ||
                        std::memcmp(header.pipelineCacheUUID, props.pipelineCacheUUID, VK_UUID_SIZE) != 0)
                    {
                        LOG_GPU(INFO, "Vulkan: pipeline cache is from another GPU or driver; rebuilding it");
                        data.clear();
                    }
                }
            }
            VkPipelineCacheCreateInfo ci = VkStruct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
            ci.initialDataSize = data.size();
            ci.pInitialData = data.empty() ? nullptr : data.data();
            if (!Check(vkCreatePipelineCache(m_device, &ci, nullptr, &m_pipeline_cache), "vkCreatePipelineCache"))
            {
                ci.initialDataSize = 0, ci.pInitialData = nullptr;
                data.clear();
                if (!Check(vkCreatePipelineCache(m_device, &ci, nullptr, &m_pipeline_cache), "vkCreatePipelineCache (empty)"))
                    m_pipeline_cache = VK_NULL_HANDLE;
            }
            m_cache_saved_size = data.size();
            LoadManifest();
            LOG_GPU(INFO, "Vulkan: disk cache in %s (pipeline cache %zu bytes loaded, %zu pipelines listed)",
                    (dir + "/vulkan").c_str(), data.size(), m_manifest.size());
        }

        void LoadManifest()
        {
            std::vector<uint8_t> data;
            if (!ReadFile(m_cache_dir / "pipelines.manifest", data))
                return;
            Reader r{data};
            if (r.Get<uint32_t>() != kManifestMagic || r.Get<uint32_t>() != kCacheVersion || r.Get<uint32_t>() != uint32_t(m_ray_tracing))
            {
                LOG_GPU(INFO, "Vulkan: pipeline manifest is from another version or device; rebuilding it");
                return;
            }
            const uint32_t count = r.Get<uint32_t>();
            for (uint32_t i = 0; r.ok && i < count; ++i)
            {
                Recipe e;
                e.key = r.Get<uint64_t>();
                e.kind = r.Get<uint32_t>();
                const uint32_t bytes = r.Get<uint32_t>();
                if (!r.ok || r.at + bytes > data.size())
                    break;
                e.payload.assign(data.begin() + std::ptrdiff_t(r.at), data.begin() + std::ptrdiff_t(r.at + bytes));
                r.at += bytes;
                const uint32_t blobs = r.Get<uint32_t>();
                for (uint32_t b = 0; r.ok && b < blobs && b < 4; ++b)
                    e.blobs.push_back(r.Get<uint64_t>());
                if (!r.ok)
                    break;
                if (m_manifest_keys.insert(e.key).second)
                    m_manifest.push_back(std::move(e));
            }
        }

        // A pipeline made (not pre-built): into the manifest with its SPIR-V, once.
        void Remember(uint64_t key, uint32_t kind, std::vector<uint8_t> payload, std::initializer_list<const std::vector<uint8_t>*> spirv)
        {
            if (m_cache_dir.empty())
                return;
            Recipe e;
            e.key = key;
            e.kind = kind;
            e.payload = std::move(payload);
            for (const auto* s : spirv)
            {
                if (s == nullptr || s->empty())
                {
                    e.blobs.push_back(0);
                    continue;
                }
                const uint64_t h = Hash(*s);
                e.blobs.push_back(h);
                std::error_code ec;
                const auto path = m_cache_dir / "blobs" / HexName(h);
                if (!std::filesystem::exists(path, ec))
                    WriteFile(path, s->data(), s->size());
            }
            std::lock_guard lock(m_manifest_mutex);
            if (m_manifest_keys.insert(key).second)
            {
                m_manifest.push_back(std::move(e));
                m_manifest_dirty = true;
            }
        }

        // A pre-built pipeline for this key, taken (each is used once), or nullptr.
        template <class T> std::unique_ptr<T> TakePrebuilt(std::unordered_map<uint64_t, std::unique_ptr<T>>& from, uint64_t key)
        {
            std::lock_guard lock(m_prebuilt_mutex);
            const auto it = from.find(key);
            if (it == from.end())
                return nullptr;
            auto p = std::move(it->second);
            from.erase(it);
            m_prebuilt_hits++;
            return p;
        }

        // Every manifest pipeline, made on a background thread with the pipeline cache.
        void StartPrebuild()
        {
            if (m_manifest.empty())
                return;
            m_prebuild = std::thread([this, recipes = m_manifest] {
                const auto t0 = std::chrono::steady_clock::now();
                std::unordered_map<uint64_t, std::vector<uint8_t>> blobs;
                auto blob = [&](uint64_t h) -> const std::vector<uint8_t>* {
                    if (h == 0)
                        return nullptr;
                    auto [it, made] = blobs.try_emplace(h);
                    if (made && !ReadFile(m_cache_dir / "blobs" / HexName(h), it->second))
                        it->second.clear();
                    return it->second.empty() ? nullptr : &it->second;
                };
                uint32_t made = 0, compute = 0, failed = 0;
                for (const Recipe& e : recipes)
                {
                    if (m_prebuild_stop)
                        return;
                    std::string error;
                    if (e.kind == kRecipeGraphics && e.blobs.size() == 2)
                    {
                        Rhi::PipelineDesc d;
                        VkFormat color0 = VK_FORMAT_UNDEFINED;
                        d.vertex_shader = blob(e.blobs[0]);
                        d.pixel_shader = blob(e.blobs[1]);
                        std::unique_ptr<Rhi::Pipeline> p;
                        if (GraphicsFromPayload(e.payload, d, color0) && d.vertex_shader != nullptr &&
                            (d.stream_output || d.pixel_shader != nullptr))
                            p = MakeGraphicsPipeline(d, color0);
                        if (p == nullptr)
                        {
                            failed++;
                            continue;
                        }
                        std::lock_guard lock(m_prebuilt_mutex);
                        m_prebuilt.emplace(e.key, std::move(p));
                    }
                    else if ((e.kind == kRecipeCompute || e.kind == kRecipeFixed) && e.blobs.size() == 1)
                    {
                        const std::vector<uint8_t>* spirv = blob(e.blobs[0]);
                        std::unique_ptr<Rhi::ComputePipeline> p;
                        if (spirv != nullptr && e.kind == kRecipeCompute)
                        {
                            Reader r{e.payload};
                            const std::string name = r.GetString();
                            if (r.ok)
                                p = MakeComputeFromSpirv(*spirv, name.c_str(), error);
                        }
                        else if (spirv != nullptr)
                        {
                            Rhi::FixedComputeDesc d;
                            std::string name;
                            if (FixedFromPayload(e.payload, d, name))
                            {
                                d.spirv = spirv->data();
                                d.spirv_size = spirv->size();
                                p = MakeFixedComputePipeline(d, error);
                            }
                        }
                        if (p == nullptr)
                        {
                            failed++;
                            continue;
                        }
                        compute++;
                        std::lock_guard lock(m_prebuilt_mutex);
                        m_prebuilt_compute.emplace(e.key, std::move(p));
                    }
                    else
                    {
                        failed++;
                        continue;
                    }
                    made++;
                }
                LOG_GPU(INFO, "Vulkan: pre-built %u pipelines (%u of them compute) in %.1f ms (%u not made)", made, compute,
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), failed);
            });
        }

        // The pipeline cache when it grew, and the manifest when it changed.
        void SaveCaches() override
        {
            if (m_device != VK_NULL_HANDLE)
                SaveDiskCache();
        }

        void SaveDiskCache()
        {
            if (m_cache_dir.empty())
                return;
            std::lock_guard save_lock(m_cache_save_mutex); // the render thread's periodic save and the exit hook's
            if (m_pipeline_cache != VK_NULL_HANDLE)
            {
                size_t size = 0;
                if (vkGetPipelineCacheData(m_device, m_pipeline_cache, &size, nullptr) == VK_SUCCESS && size != m_cache_saved_size)
                {
                    std::vector<uint8_t> data(size);
                    if (vkGetPipelineCacheData(m_device, m_pipeline_cache, &size, data.data()) == VK_SUCCESS &&
                        WriteFile(m_cache_dir / "pipelines.vkcache", data.data(), size))
                        m_cache_saved_size = size;
                }
            }
            std::lock_guard lock(m_manifest_mutex);
            if (!m_manifest_dirty)
                return;
            Bytes b;
            b.Put(kManifestMagic);
            b.Put(kCacheVersion);
            b.Put(uint32_t(m_ray_tracing));
            b.Put(uint32_t(m_manifest.size()));
            for (const Recipe& e : m_manifest)
            {
                b.Put(e.key);
                b.Put(e.kind);
                b.Put(uint32_t(e.payload.size()));
                b.data.insert(b.data.end(), e.payload.begin(), e.payload.end());
                b.Put(uint32_t(e.blobs.size()));
                for (uint64_t h : e.blobs)
                    b.Put(h);
            }
            if (WriteFile(m_cache_dir / "pipelines.manifest", b.data.data(), b.data.size()))
                m_manifest_dirty = false;
        }

        // SPIR-V from shaders/ (keyed by the HLSL, the profile and kCacheVersion), else
        // compiled and stored there. compiled: whether DXC ran.
        bool CompileCached(const std::string& hlsl, const wchar_t* profile, const std::vector<std::wstring>& extra,
                           std::vector<uint8_t>& spirv, std::string& error, bool* compiled = nullptr)
        {
            if (compiled != nullptr)
                *compiled = false;
            std::filesystem::path path;
            if (!m_cache_dir.empty())
            {
                XXH3_state_t* state = XXH3_createState();
                XXH3_64bits_reset(state);
                XXH3_64bits_update(state, &kCacheVersion, sizeof(kCacheVersion));
                XXH3_64bits_update(state, profile, std::wcslen(profile) * sizeof(wchar_t));
                for (const auto& a : extra)
                    XXH3_64bits_update(state, a.data(), a.size() * sizeof(wchar_t));
                XXH3_64bits_update(state, hlsl.data(), hlsl.size());
                path = m_cache_dir / "shaders" / HexName(XXH3_64bits_digest(state));
                XXH3_freeState(state);
                if (ReadFile(path, spirv))
                    return true;
            }
            if (!Rhi::Vulkan::CompileSpirv(hlsl, profile, spirv, error, extra))
                return false;
            if (compiled != nullptr)
                *compiled = true;
            if (!path.empty())
                WriteFile(path, spirv.data(), spirv.size());
            return true;
        }

        const wchar_t* ShaderProfile(const std::string& hlsl, bool pixel) const
        {
            // As the D3D12 backend: pixel shaders that sample a cube map are compiled for shader
            // model 6.5 where the device traces rays (xenos_shader_common.h: their ray-traced
            // reflections use RayQuery), and those that shade by a shadow map (traced shadows); everything else for 6.0.
            const bool ray_query = pixel && m_ray_tracing && (hlsl.find("tfetchCube(s") != std::string::npos || hlsl.find("xenosShadowTap(0,") != std::string::npos);
            return ray_query ? L"ps_6_5" : pixel ? L"ps_6_0" : L"vs_6_0";
        }

        // Whether frame `frame` (recorded in slot `slot`) is done on the GPU.
        bool FrameDone(uint64_t frame, uint32_t slot)
        {
            if (m_open && frame == m_frame_number)
                return false;
            if (frame <= m_completed)
                return true;
            // Its slot has not been reused (that would have waited for it): its fence is its own.
            return vkGetFenceStatus(m_device, m_frames[slot].fence) == VK_SUCCESS;
        }

        void RetireReadBuffer(const PendingRead& r)
        {
            std::lock_guard lock(m_garbage_mutex);
            Garbage g;
            g.frame = r.frame;
            g.buffer = r.buffer;
            g.allocation = r.allocation;
            m_garbage.push_back(std::move(g));
        }

        // The scene capture's pipeline (PipelineDesc::stream_output): the vertex shader with
        // transform feedback (Rhi::Vulkan::AddTransformFeedback), nothing rasterized.
        std::unique_ptr<Rhi::Pipeline> CreateStreamOutputPipeline(const Rhi::PipelineDesc& desc)
        {
            if (!m_ray_tracing || desc.vertex_shader == nullptr)
                return nullptr;
            std::vector<uint8_t> spirv = *desc.vertex_shader;
            std::string error;
            if (!Rhi::Vulkan::AddTransformFeedback(spirv, Rhi::kCapturedVertexBytes, error))
            {
                LOG_GPU(ERROR, "Vulkan: scene capture pipeline: %s", error.c_str());
                return nullptr;
            }
            VkShaderModuleCreateInfo mi = VkStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
            mi.codeSize = spirv.size();
            mi.pCode = reinterpret_cast<const uint32_t*>(spirv.data());
            VkShaderModule module = VK_NULL_HANDLE;
            if (!Check(vkCreateShaderModule(m_device, &mi, nullptr, &module), "vkCreateShaderModule (capture)"))
                return nullptr;
            VkPipelineShaderStageCreateInfo stage = VkStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
            stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
            stage.module = module;
            stage.pName = "main";
            std::vector<VkVertexInputAttributeDescription> attributes;
            std::vector<VkVertexInputBindingDescription> bindings;
            for (const auto& e : desc.elements)
            {
                attributes.push_back({e.semantic_index, e.slot, ToVk(e.format), e.offset});
                if (std::none_of(bindings.begin(), bindings.end(), [&](const VkVertexInputBindingDescription& b) { return b.binding == e.slot; }))
                    bindings.push_back({e.slot, 0, VK_VERTEX_INPUT_RATE_VERTEX});
            }
            VkPipelineVertexInputStateCreateInfo vi = VkStruct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
            vi.vertexBindingDescriptionCount = uint32_t(bindings.size());
            vi.pVertexBindingDescriptions = bindings.data();
            vi.vertexAttributeDescriptionCount = uint32_t(attributes.size());
            vi.pVertexAttributeDescriptions = attributes.data();
            VkPipelineInputAssemblyStateCreateInfo ia = VkStruct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
            ia.topology = desc.topology == Rhi::Topology::TriangleStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineRasterizationStateCreateInfo rs = VkStruct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
            rs.rasterizerDiscardEnable = VK_TRUE;
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
            VkPipelineDynamicStateCreateInfo dy = VkStruct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
            dy.dynamicStateCount = bindings.empty() ? 0 : 1;
            dy.pDynamicStates = dynamic;
            VkPipelineRenderingCreateInfo ri = VkStruct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO); // no attachments
            VkGraphicsPipelineCreateInfo pi = VkStruct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
            pi.pNext = &ri;
            pi.stageCount = 1;
            pi.pStages = &stage;
            pi.pVertexInputState = &vi;
            pi.pInputAssemblyState = &ia;
            pi.pRasterizationState = &rs;
            pi.pDynamicState = &dy;
            pi.layout = m_pipeline_layout;
            auto p = std::make_unique<VulkanPipeline>();
            p->stream_output = true;
            const VkResult r = vkCreateGraphicsPipelines(m_device, m_pipeline_cache, 1, &pi, nullptr, &p->pipeline);
            vkDestroyShaderModule(m_device, module, nullptr);
            if (!Check(r, "vkCreateGraphicsPipelines (capture)"))
                return nullptr;
            p->owner = m_self;
            std::lock_guard lock(m_garbage_mutex);
            m_live_pipelines.insert(p.get());
            return p;
        }

        // A capture draw (PrepareDraw): a rendering scope of its own with no attachments, its
        // vertices appended to the stream-output buffer (from offset 0 after a reset, else from
        // where the last capture stopped: the counter), then closed by FinishDraw.
        bool PrepareCaptureDraw()
        {
            VulkanBuffer* so = m_stream_output;
            if (so == nullptr)
                return false;
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            EndRendering();
            for (VulkanTexture* t : m_pending_sampled)
                Use(*t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            m_pending_sampled.clear();
            if (m_so_sync)
            {
                // The buffer's readers (copies, builds, dispatches) finish before it is written.
                MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                              VK_PIPELINE_STAGE_2_TRANSFORM_FEEDBACK_BIT_EXT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
                              VK_ACCESS_2_TRANSFORM_FEEDBACK_WRITE_BIT_EXT | VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT |
                                  VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT);
                m_so_sync = false;
            }
            VkRenderingInfo ri = VkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            ri.renderArea = {{0, 0}, {1, 1}};
            ri.layerCount = 1;
            vkCmdBeginRendering(cb, &ri);
            if (m_bound_pipeline != m_pipeline->pipeline)
            {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->pipeline);
                m_bound_pipeline = m_pipeline->pipeline;
            }
            BindConstants(cb);
            const VkDeviceSize zero = 0, size = so->size, counter_offset = so->size;
            vkCmdBindTransformFeedbackBuffersEXT(cb, 0, 1, &so->buffer, &zero, &size);
            if (so->so_reset)
            {
                vkCmdBeginTransformFeedbackEXT(cb, 0, 0, nullptr, nullptr);
                so->so_reset = false;
            }
            else
                vkCmdBeginTransformFeedbackEXT(cb, 0, 1, &so->buffer, &counter_offset);
            m_capturing = true;
            return true;
        }

        // After a draw: a capture draw's transform feedback and rendering scope end, and its
        // writes (vertices, counter) are visible to whatever reads them next.
        void FinishDraw()
        {
            if (!m_capturing)
                return;
            m_capturing = false;
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            const VkDeviceSize counter_offset = m_stream_output->size;
            vkCmdEndTransformFeedbackEXT(cb, 0, 1, &m_stream_output->buffer, &counter_offset);
            vkCmdEndRendering(cb);
            MemoryBarrier(VK_PIPELINE_STAGE_2_TRANSFORM_FEEDBACK_BIT_EXT,
                          VK_ACCESS_2_TRANSFORM_FEEDBACK_WRITE_BIT_EXT | VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT,
                          VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, kAnyRead | VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT);
        }

        // ---- Present pass --------------------------------------------------------------------

        // EndFrame's present pass into swap-chain image `image`, as the D3D12 backend's: cleared
        // black, the presented texture drawn with its aspect kept (the SDR blit or the HDR10
        // expansion, with the colour matrix), the overlay blended on top; then copied out for
        // --capture-output when asked, and handed to presentation.
        void RecordPresent(uint32_t image, Rhi::Texture* present)
        {
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            PushMarker("Present");
            EnsurePresentPipelines();
            const bool overlay =
                m_overlay_data != nullptr && m_overlay_data->CmdListsCount > 0 && m_overlay_blit != nullptr && DrawOverlayTarget();
            auto* src = static_cast<VulkanTexture*>(present);
            if (src != nullptr && (src->desc.width == 0 || src->desc.height == 0))
                src = nullptr;
            uint32_t src_index = 0, overlay_index = 0;
            if (src != nullptr)
            {
                src_index = TextureIndex(*src, Rhi::Swizzle{});
                Use(*src, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
            if (overlay)
            {
                auto& t = static_cast<VulkanTexture&>(*m_overlay_target);
                overlay_index = TextureIndex(t, Rhi::Swizzle{});
                Use(t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
            m_pending_sampled.clear();

            const VkImage target = m_swapchain_images[image];
            ImageBarrier(target, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo a = VkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            a.imageView = m_swapchain_views[image];
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
            VkRenderingInfo ri = VkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            ri.renderArea = {{0, 0}, m_extent};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &a;
            vkCmdBeginRendering(cb, &ri);
            if (src != nullptr && m_present != nullptr)
            {
                // Fit with the aspect ratio kept.
                const float sx = float(m_extent.width) / float(src->desc.width), sy = float(m_extent.height) / float(src->desc.height);
                const float s = std::min(sx, sy);
                const float w = float(src->desc.width) * s, h = float(src->desc.height) * s;
                struct
                {
                    uint32_t texture, sampler;
                    float paper_white, peak;
                    float color[12];
                    uint32_t ramp[4 + 256];
                } constants{src_index, m_linear_clamp, m_paper_white, m_peak, {}, {}};
                std::memcpy(constants.color, m_color, sizeof(m_color));
                std::memcpy(constants.ramp, m_ramp, sizeof(m_ramp));
                constants.color[7] = m_hdr ? m_hdr_black : 0.0f;                // g_Color1.w
                constants.color[11] = m_hdr && m_test_pattern ? 1.0f : 0.0f; // g_Color2.w
                DrawFullscreen(*m_present, (float(m_extent.width) - w) * 0.5f, (float(m_extent.height) - h) * 0.5f, w, h, &constants,
                               sizeof(constants));
            }
            if (overlay)
            {
                const struct
                {
                    uint32_t texture, sampler;
                    float paper_white, peak;
                } constants{overlay_index, 0 /* point clamp */, m_paper_white, m_peak};
                DrawFullscreen(*m_overlay_blit, 0.0f, 0.0f, float(m_extent.width), float(m_extent.height), &constants, sizeof(constants));
            }
            vkCmdEndRendering(cb);
            const bool captured = !m_capture_path.empty() && RecordCapture(target);
            ImageBarrier(target, VK_IMAGE_ASPECT_COLOR_BIT, captured ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         captured ? VK_PIPELINE_STAGE_2_TRANSFER_BIT : VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         captured ? VK_ACCESS_2_NONE : VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
            PopMarker();
        }

        // A full-screen triangle with one of the present pass's pipelines, inside its rendering
        // scope, into the rectangle (x, y, w, h); constants go to the shared block.
        void DrawFullscreen(Rhi::Pipeline& pipeline, float x, float y, float w, float h, const void* constants, uint32_t size)
        {
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            const VkPipeline p = static_cast<VulkanPipeline&>(pipeline).pipeline;
            if (m_bound_pipeline != p)
            {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
                m_bound_pipeline = p;
            }
            const VkViewport viewport{x, y + h, w, -h, 0.0f, 1.0f}; // flipped as the draws' (the shaders are D3D's)
            vkCmdSetViewport(cb, 0, 1, &viewport);
            const VkRect2D scissor{{0, 0}, m_extent};
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
            SetConstants(Rhi::ConstantBlock::Shared, constants, size);
            BindConstants(cb);
            vkCmdDraw(cb, 3, 1, 0, 0);
        }

        // The present and overlay-blend pipelines for the swap chain's format (made again if a
        // new swap chain has another): present_shaders.h compiled to SPIR-V.
        void EnsurePresentPipelines()
        {
            if (m_present_format == m_surface_format)
                return;
            m_present_format = m_surface_format;
            m_present.reset();
            m_overlay_blit.reset();
            using namespace Rhi::PresentShaders;
            const std::string common = kBlitCommon;
            std::vector<uint8_t> vs, ps, overlay;
            std::string error;
            if (!Rhi::Vulkan::CompileSpirv(common + kBlitVertex, L"vs_6_0", vs, error) ||
                !Rhi::Vulkan::CompileSpirv(m_hdr ? common + kPq + kBlitPixelHdr : common + kBlitPixel, L"ps_6_0", ps, error) ||
                !Rhi::Vulkan::CompileSpirv(m_hdr ? common + kPq + kOverlayPixelHdr : common + kOverlayPixel, L"ps_6_0", overlay, error))
            {
                LOG_GPU(ERROR, "Vulkan: present shader compilation failed (the window stays black): %s", error.c_str());
                return;
            }
            Rhi::PipelineDesc pd;
            pd.vertex_shader = &vs;
            pd.pixel_shader = &ps;
            m_present = CreatePipelineFor(pd, m_surface_format);
            pd.pixel_shader = &overlay;
            pd.blend = true;
            pd.src = Rhi::BlendFactor::SrcAlpha;
            pd.dst = Rhi::BlendFactor::InvSrcAlpha;
            pd.src_alpha = Rhi::BlendFactor::Zero;
            pd.dst_alpha = Rhi::BlendFactor::One;
            m_overlay_blit = CreatePipelineFor(pd, m_surface_format);
        }

        // Within the present pass, before the swap chain's rendering scope: the overlay into its
        // own target. Dear ImGui binds its own pipeline layout, so the bindless sets are bound
        // again afterwards and the constants and pipeline at the next draw.
        bool DrawOverlayTarget()
        {
            if (m_overlay_target == nullptr || m_overlay_target->Width() != m_extent.width || m_overlay_target->Height() != m_extent.height)
            {
                Rhi::TextureDesc td;
                td.width = m_extent.width;
                td.height = m_extent.height;
                td.format = Rhi::Format::R8G8B8A8_UNORM;
                td.render_target = true;
                td.name = "overlay";
                m_overlay_target = CreateTexture(td);
                if (m_overlay_target == nullptr)
                    return false;
            }
            auto& t = static_cast<VulkanTexture&>(*m_overlay_target);
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            PushMarker("Overlay");
            Use(t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo a = VkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            a.imageView = t.attachment;
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
            VkRenderingInfo ri = VkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            ri.renderArea = {{0, 0}, {t.desc.width, t.desc.height}};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &a;
            vkCmdBeginRendering(cb, &ri);
            ImGui_ImplVulkan_RenderDrawData(m_overlay_data, cb);
            vkCmdEndRendering(cb);
            PopMarker();
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 0, 4, m_bindless, 0, nullptr);
            m_constants_dirty = true;
            m_bound_pipeline = VK_NULL_HANDLE;
            return true;
        }

        // --capture-output: the back buffer (COLOR_ATTACHMENT_OPTIMAL after the present pass)
        // copied to host memory; written by WriteCapture after the frame's submit, in the file
        // format of rhi.h with the DXGI number of the swap chain's format.
        bool RecordCapture(VkImage target)
        {
            if (!m_swapchain_readable)
            {
                LOG_GPU(ERROR, "Vulkan: --capture-output: this driver's swap chain cannot be read back; %s is not written",
                        m_capture_path.c_str());
                m_capture_path.clear();
                return false;
            }
            uint32_t dxgi = 0;
            switch (m_surface_format)
            {
            case VK_FORMAT_R8G8B8A8_UNORM: dxgi = 28; break;           // DXGI_FORMAT_R8G8B8A8_UNORM
            case VK_FORMAT_B8G8R8A8_UNORM: dxgi = 87; break;           // DXGI_FORMAT_B8G8R8A8_UNORM
            case VK_FORMAT_A2B10G10R10_UNORM_PACK32: dxgi = 24; break; // DXGI_FORMAT_R10G10B10A2_UNORM (same bits)
            default: break;
            }
            VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
            bi.size = VkDeviceSize(m_extent.width) * m_extent.height * 4;
            bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO;
            ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VmaAllocationInfo info{};
            Capture c;
            if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &c.buffer, &c.allocation, &info), "vmaCreateBuffer (capture)"))
            {
                m_capture_path.clear();
                return false;
            }
            c.data = info.pMappedData;
            c.extent = m_extent;
            c.dxgi_format = dxgi;
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            ImageBarrier(target, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_ACCESS_2_TRANSFER_READ_BIT);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {m_extent.width, m_extent.height, 1};
            vkCmdCopyImageToBuffer(cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.buffer, 1, &region);
            m_capture = c;
            return true;
        }

        // After the capturing frame's submit: wait for it and write the file (format in rhi.h).
        void WriteCapture(Frame& f)
        {
            const Capture c = m_capture;
            m_capture = {};
            const std::string path = std::move(m_capture_path);
            m_capture_path.clear();
            if (Check(vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences (capture)"))
            {
                vmaInvalidateAllocation(m_allocator, c.allocation, 0, VK_WHOLE_SIZE);
                std::ofstream out(path, std::ios::binary);
                const uint32_t header[5] = {0x46554242u /* "BBUF" */, c.extent.width, c.extent.height, c.dxgi_format, m_hdr ? 1u : 0u};
                const float levels[2] = {m_paper_white, m_peak};
                out.write(reinterpret_cast<const char*>(header), sizeof(header));
                out.write(reinterpret_cast<const char*>(levels), sizeof(levels));
                out.write(static_cast<const char*>(c.data), std::streamsize(c.extent.width) * c.extent.height * 4);
                if (out)
                    LOG_GPU(INFO, "Vulkan: back buffer %ux%u (format %u, %s) written to %s", c.extent.width, c.extent.height, c.dxgi_format,
                            m_hdr ? "HDR10" : "SDR", path.c_str());
                else
                    LOG_GPU(ERROR, "Vulkan: back buffer capture %s could not be written", path.c_str());
            }
            vmaDestroyBuffer(m_allocator, c.buffer, c.allocation);
        }

        // GPU frame time (GpuFrameMs, for dynamic resolution), as on D3D12: a timestamp when a
        // frame's command buffer opens and one before it closes, two per frame slot, read when the
        // slot is next used (its fence has passed by then).
        void CreateFrameTimer()
        {
            uint32_t count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(m_adapter, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(m_adapter, &count, families.data());
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(m_adapter, &props);
            const uint32_t bits = m_queue_family < count ? families[m_queue_family].timestampValidBits : 0;
            if (bits == 0 || props.limits.timestampPeriod <= 0.0f)
            {
                LOG_GPU(WARN, "Vulkan: the queue has no timestamps; GPU frame time unknown");
                return;
            }
            VkQueryPoolCreateInfo qi = VkStruct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = kFramesInFlight * 2;
            if (!Check(vkCreateQueryPool(m_device, &qi, nullptr, &m_timestamps), "vkCreateQueryPool (timestamps)"))
                return;
            m_ms_per_tick = double(props.limits.timestampPeriod) / 1e6;
            m_timestamp_mask = bits >= 64 ? ~uint64_t(0) : (uint64_t(1) << bits) - 1;
        }

        void ReadFrameTime(Frame& f)
        {
            if (!f.timed)
                return;
            f.timed = false;
            uint64_t t[2] = {};
            if (vkGetQueryPoolResults(m_device, m_timestamps, m_frame_slot * 2, 2, sizeof(t), t, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) !=
                VK_SUCCESS)
                return;
            t[0] &= m_timestamp_mask;
            t[1] &= m_timestamp_mask;
            if (t[1] > t[0])
                m_gpu_frame_ms.store(float(double(t[1] - t[0]) * m_ms_per_tick));
        }

        // Counting draws (CountPixels), as on D3D12: kCountsPerFrame queries per frame slot, made
        // when a frame opens that may use them, read when the slot is next used. Exact counts need
        // occlusionQueryPrecise; without it a query only says whether anything was seen, so there
        // is no counting.
        template <typename F> void Counted(F&& draw)
        {
            const std::optional<uint64_t> tag = std::exchange(m_count_next, std::nullopt);
            Frame& f = m_frames[m_frame_slot];
            if (!tag || m_counts == VK_NULL_HANDLE || f.counted.size() >= kCountsPerFrame)
                return draw(f.commands);
            const uint32_t query = m_frame_slot * kCountsPerFrame + uint32_t(f.counted.size());
            f.counted.push_back(*tag);
            vkCmdBeginQuery(f.commands, m_counts, query, VK_QUERY_CONTROL_PRECISE_BIT);
            draw(f.commands);
            vkCmdEndQuery(f.commands, m_counts, query);
        }
        void CreateCounts()
        {
            if (!m_counts_exactly)
            {
                LOG_GPU(WARN, "Vulkan: the GPU has no exact pixel counts (occlusionQueryPrecise)");
                return;
            }
            VkQueryPoolCreateInfo qi = VkStruct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
            qi.queryType = VK_QUERY_TYPE_OCCLUSION;
            qi.queryCount = kFramesInFlight * kCountsPerFrame;
            Check(vkCreateQueryPool(m_device, &qi, nullptr, &m_counts), "vkCreateQueryPool (pixel counts)");
        }
        void ReadCounts(Frame& f)
        {
            m_counted.clear();
            if (m_counts == VK_NULL_HANDLE)
                return;
            std::array<uint64_t, kCountsPerFrame> pixels{};
            if (!f.counted.empty() && vkGetQueryPoolResults(m_device, m_counts, m_frame_slot * kCountsPerFrame, uint32_t(f.counted.size()), sizeof(pixels), pixels.data(),
                                                            sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            {
                for (size_t i = 0; i < f.counted.size(); ++i)
                    m_counted[f.counted[i]] = pixels[i];
            }
            f.counted.clear();
            vkCmdResetQueryPool(f.commands, m_counts, m_frame_slot * kCountsPerFrame, kCountsPerFrame);
        }

        // ---- Recording helpers ---------------------------------------------------------------

        // Opens the frame on the first recording call after EndFrame: waits until the GPU is done
        // with the frame that last used this slot, then frees what was retired up to it.
        bool EnsureOpen()
        {
            if (m_open)
                return true;
            if (m_device == VK_NULL_HANDLE)
                return false;
            Frame& f = m_frames[m_frame_slot];
            if (!Check(vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences"))
                return false;
            // The slot's previous frame was frame m_frame_number + 1 - kFramesInFlight.
            if (m_frame_number + 1 > kFramesInFlight)
                m_completed = std::max<uint64_t>(m_completed, m_frame_number + 1 - kFramesInFlight);
            CollectGarbage();
            f.staging_chunk = 0;
            f.staging_offset = 0;
            vkResetCommandPool(m_device, f.pool, 0);
            for (VkDescriptorPool pool : f.descriptor_pools)
                vkResetDescriptorPool(m_device, pool, 0);
            f.descriptor_pool = 0;
            VkCommandBufferBeginInfo bi = VkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            if (!Check(vkBeginCommandBuffer(f.commands, &bi), "vkBeginCommandBuffer"))
                return false;
            if (m_timestamps != VK_NULL_HANDLE)
            {
                ReadFrameTime(f);
                vkCmdResetQueryPool(f.commands, m_timestamps, m_frame_slot * 2, 2);
                vkCmdWriteTimestamp2(f.commands, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, m_timestamps, m_frame_slot * 2);
            }
            ReadCounts(f);
            m_open = true;
            ++m_frame_number;
            m_labels.clear();
            m_raster_ray_set = VK_NULL_HANDLE;
            PushMarker("Frame");
            // Frame state, as the D3D12 backend's command list starts: no targets, no pipeline;
            // the bindless sets bound; every constant block zero until set.
            m_rt = m_rt2 = m_depth = nullptr;
            m_pipeline = nullptr;
            m_bound_pipeline = VK_NULL_HANDLE;
            m_pending_sampled.clear();
            vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 0, 4, m_bindless, 0, nullptr);
            m_capturing = false;
            m_so_sync = true;
            if (m_ray_tracing && m_empty_scene != nullptr) // (the first frame opens during Init, before CreateRayDefaults)
                BindNoRasterRays();
            const StagingSpan zero = Stage(kConstantRange, m_constant_alignment);
            if (zero.data != nullptr)
            {
                std::memset(zero.data, 0, size_t(kConstantRange));
                for (auto& b : m_blocks)
                    b = {zero.chunk, zero.offset, kConstantRange};
            }
            m_constants_dirty = true;
            return true;
        }

        void WaitIdle()
        {
            vkDeviceWaitIdle(m_device);
            if (m_frame_number > 0)
                m_completed = m_open ? m_frame_number - 1 : m_frame_number;
            CollectGarbage();
        }

        // Frees retired resources whose last frame (the frame being recorded or last submitted
        // when they were retired, m_frame_number) has completed on the GPU.
        void CollectGarbage()
        {
            std::lock_guard lock(m_garbage_mutex);
            auto done = [&](const Garbage& g) { return m_completed == UINT64_MAX || g.frame <= m_completed; };
            for (const Garbage& g : m_garbage)
                if (done(g))
                {
                    for (VkImageView v : g.views)
                        vkDestroyImageView(m_device, v, nullptr);
                    if (g.image != VK_NULL_HANDLE)
                        vmaDestroyImage(m_allocator, g.image, g.allocation);
                    if (g.structure != VK_NULL_HANDLE)
                        vkDestroyAccelerationStructureKHR(m_device, g.structure, nullptr);
                    if (g.buffer != VK_NULL_HANDLE)
                        vmaDestroyBuffer(m_allocator, g.buffer, g.allocation);
                    if (g.pipeline != VK_NULL_HANDLE)
                        vkDestroyPipeline(m_device, g.pipeline, nullptr);
                    if (g.layout != VK_NULL_HANDLE)
                        vkDestroyPipelineLayout(m_device, g.layout, nullptr);
                    for (VkDescriptorSetLayout l : g.set_layouts)
                        vkDestroyDescriptorSetLayout(m_device, l, nullptr);
                    m_free_views.insert(m_free_views.end(), g.indices.begin(), g.indices.end());
                }
            m_garbage.erase(std::remove_if(m_garbage.begin(), m_garbage.end(), done), m_garbage.end());
        }

        // Upload memory in the current frame, aligned; `reserve` bytes from its start stay inside
        // the chunk (a constant block's binding covers kConstantRange bytes).
        StagingSpan Stage(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize reserve = 0)
        {
            Frame& f = m_frames[m_frame_slot];
            const VkDeviceSize need = std::max(size, reserve);
            for (;;)
            {
                if (f.staging_chunk < f.staging.size())
                {
                    StagingChunk& c = f.staging[f.staging_chunk];
                    const VkDeviceSize offset = (f.staging_offset + alignment - 1) / alignment * alignment;
                    if (offset + need <= c.size)
                    {
                        f.staging_offset = offset + size;
                        return {c.buffer, offset, c.mapped + offset, f.staging_chunk};
                    }
                    ++f.staging_chunk; // on to the next chunk (kept from earlier frames), or a new one
                    f.staging_offset = 0;
                    continue;
                }
                // A new chunk at the end (a large upload gets one of its own size).
                StagingChunk c;
                c.size = std::max(kStagingChunk, need);
                VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
                bi.size = c.size;
                bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                           VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                           VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
                if (m_ray_tracing) // top-level builds read their instances from here
                    bi.usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
                VmaAllocationCreateInfo ai{};
                ai.usage = VMA_MEMORY_USAGE_AUTO;
                ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                VmaAllocationInfo info{};
                if (!Check(vmaCreateBuffer(m_allocator, &bi, &ai, &c.buffer, &c.allocation, &info), "vmaCreateBuffer (upload memory)"))
                    return {};
                c.mapped = static_cast<uint8_t*>(info.pMappedData);
                VkBufferDeviceAddressInfo address = VkStruct<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
                address.buffer = c.buffer;
                c.address = vkGetBufferDeviceAddress(m_device, &address);
                c.constants = AllocateConstantSet(c.buffer);
                if (c.constants == VK_NULL_HANDLE)
                {
                    vmaDestroyBuffer(m_allocator, c.buffer, c.allocation);
                    return {};
                }
                Name(VK_OBJECT_TYPE_BUFFER, uint64_t(c.buffer), "frame upload memory");
                f.staging.push_back(c);
                f.staging_chunk = f.staging.size() - 1;
                f.staging_offset = 0;
            }
        }

        // Set 4 for an upload chunk: the four constant blocks, each a dynamic uniform buffer of
        // kConstantRange bytes in the chunk (the offsets come with each draw).
        VkDescriptorSet AllocateConstantSet(VkBuffer buffer)
        {
            VkDescriptorSet set = VK_NULL_HANDLE;
            VkDescriptorSetAllocateInfo ai = VkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &m_constant_layout;
            ai.descriptorPool = m_constant_pools.empty() ? VK_NULL_HANDLE : m_constant_pools.back();
            if (ai.descriptorPool == VK_NULL_HANDLE || vkAllocateDescriptorSets(m_device, &ai, &set) != VK_SUCCESS)
            {
                const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 64 * kBlockSlots};
                VkDescriptorPoolCreateInfo pi = VkStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
                pi.maxSets = 64;
                pi.poolSizeCount = 1;
                pi.pPoolSizes = &size;
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (!Check(vkCreateDescriptorPool(m_device, &pi, nullptr, &pool), "vkCreateDescriptorPool (constants)"))
                    return VK_NULL_HANDLE;
                m_constant_pools.push_back(pool);
                ai.descriptorPool = pool;
                if (!Check(vkAllocateDescriptorSets(m_device, &ai, &set), "vkAllocateDescriptorSets (constants)"))
                    return VK_NULL_HANDLE;
            }
            VkDescriptorBufferInfo infos[kBlockSlots];
            VkWriteDescriptorSet writes[kBlockSlots];
            for (uint32_t i = 0; i < kBlockSlots; ++i)
            {
                infos[i] = {buffer, 0, kConstantRange};
                writes[i] = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                writes[i].dstSet = set;
                writes[i].dstBinding = SlotBinding(i);
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                writes[i].pBufferInfo = &infos[i];
            }
            vkUpdateDescriptorSets(m_device, kBlockSlots, writes, 0, nullptr);
            return set;
        }

        VkImageView CreateSampledView(VulkanTexture& t, const Rhi::Swizzle& swizzle)
        {
            VkImageViewCreateInfo vi = VkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = t.image;
            vi.viewType = t.desc.kind == Rhi::TextureKind::Texture3D ? VK_IMAGE_VIEW_TYPE_3D
                          : t.desc.kind == Rhi::TextureKind::Cube    ? VK_IMAGE_VIEW_TYPE_CUBE
                                                                     : VK_IMAGE_VIEW_TYPE_2D;
            vi.format = t.format;
            vi.components = {ToVk(swizzle.c[0]), ToVk(swizzle.c[1]), ToVk(swizzle.c[2]), ToVk(swizzle.c[3])};
            // A depth-stencil texture is sampled through its depth (as red).
            vi.subresourceRange = {t.desc.depth_stencil ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) : t.aspect, 0, t.desc.mips, 0, t.layers};
            VkImageView view = VK_NULL_HANDLE;
            if (!Check(vkCreateImageView(m_device, &vi, nullptr, &view), "vkCreateImageView (sampled)"))
                return VK_NULL_HANDLE;
            return view;
        }

        void WriteView(Rhi::TextureKind kind, uint32_t index, VkImageView view)
        {
            const uint32_t set = kind == Rhi::TextureKind::Texture3D ? 1 : kind == Rhi::TextureKind::Cube ? 2 : 0;
            VkDescriptorImageInfo ii{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = m_bindless[set];
            w.dstArrayElement = index;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w.pImageInfo = &ii;
            vkUpdateDescriptorSets(m_device, 1, &w, 0, nullptr);
        }

        void BindVertexBuffer(uint32_t slot, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size, uint32_t stride)
        {
            const VkDeviceSize stride64 = stride;
            vkCmdBindVertexBuffers2(m_frames[m_frame_slot].commands, slot, 1, &buffer, &offset, &size, &stride64);
        }

        // Before a draw: the sampled textures' layouts, the render targets (a rendering scope,
        // kept open while the targets stay and nothing needs a barrier), pipeline, dynamic state
        // and constants. False if the draw cannot be made (as the D3D12 backend: no pipeline,
        // no target, or an empty scissor rectangle).
        bool PrepareDraw()
        {
            if (!EnsureOpen() || m_pipeline == nullptr)
                return false;
            if (m_pipeline->stream_output)
                return PrepareCaptureDraw(); // vertex shader and transform feedback only
            if (m_rt == nullptr)
                return false;
            if (m_scissor.left >= m_scissor.right || m_scissor.top >= m_scissor.bottom || m_viewport[2] <= 0.0f ||
                m_viewport[3] <= 0.0f)
                return false;
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            VulkanTexture* targets[3] = {m_rt, m_rt2, m_depth};
            bool barriers = false;
            for (VulkanTexture* t : m_pending_sampled)
                if (t != m_rt && t != m_rt2 && t != m_depth)
                    barriers = barriers || NeedsBarrier(*t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            const bool same_targets = m_rendering && std::equal(std::begin(targets), std::end(targets), std::begin(m_rendering_targets));
            if (m_rendering && (barriers || !same_targets))
                EndRendering();
            for (VulkanTexture* t : m_pending_sampled)
                if (t != m_rt && t != m_rt2 && t != m_depth)
                    Use(*t, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, kSampleStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            m_pending_sampled.clear();
            if (!m_rendering)
            {
                VkRenderingAttachmentInfo colors[2]{};
                VkRenderingAttachmentInfo depth = VkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
                uint32_t width = m_rt->desc.width, height = m_rt->desc.height;
                uint32_t color_count = 0;
                for (VulkanTexture* t : {m_rt, m_rt2})
                {
                    if (t == nullptr)
                        continue;
                    Use(*t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
                    VkRenderingAttachmentInfo& a = colors[color_count++];
                    a.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    a.imageView = t->attachment;
                    a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    width = std::min(width, t->desc.width);
                    height = std::min(height, t->desc.height);
                }
                VkRenderingInfo ri = VkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
                ri.layerCount = 1;
                ri.colorAttachmentCount = color_count;
                ri.pColorAttachments = colors;
                if (m_depth != nullptr)
                {
                    Use(*m_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, kDepthStages,
                        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
                    depth.imageView = m_depth->attachment;
                    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    ri.pDepthAttachment = &depth;
                    ri.pStencilAttachment = &depth;
                    width = std::min(width, m_depth->desc.width);
                    height = std::min(height, m_depth->desc.height);
                }
                ri.renderArea = {{0, 0}, {width, height}};
                vkCmdBeginRendering(cb, &ri);
                m_rendering = true;
                m_render_area = {width, height};
                std::copy(std::begin(targets), std::end(targets), std::begin(m_rendering_targets));
            }
            if (m_bound_pipeline != m_pipeline->pipeline)
            {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->pipeline);
                m_bound_pipeline = m_pipeline->pipeline;
            }
            // D3D's viewport, flipped: y up in clip space is up in the image, as on D3D12.
            const VkViewport viewport{m_viewport[0], m_viewport[1] + m_viewport[3], m_viewport[2], -m_viewport[3], m_viewport[4], m_viewport[5]};
            vkCmdSetViewport(cb, 0, 1, &viewport);
            const int32_t left = std::max(0, m_scissor.left), top = std::max(0, m_scissor.top);
            const int32_t right = std::min(m_scissor.right, int32_t(m_render_area.width));
            const int32_t bottom = std::min(m_scissor.bottom, int32_t(m_render_area.height));
            if (right <= left || bottom <= top)
                return false;
            const VkRect2D scissor{{left, top}, {uint32_t(right - left), uint32_t(bottom - top)}};
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, m_stencil_ref);
            BindConstants(cb);
            return true;
        }

        // The constant blocks of the next draw: all in one upload chunk (the chunk's set 4 holds
        // all four bindings), so blocks set before the frame moved to a newer chunk are copied
        // into it; then their offsets and addresses.
        void BindConstants(VkCommandBuffer cb)
        {
            Frame& f = m_frames[m_frame_slot];
            for (int pass = 0; pass < 4; ++pass)
            {
                bool moved = false;
                for (auto& b : m_blocks)
                    if (b.chunk != f.staging_chunk)
                    {
                        const uint8_t* old = f.staging[b.chunk].mapped + b.offset;
                        const StagingSpan span = Stage(b.size, m_constant_alignment, kConstantRange);
                        if (span.data == nullptr)
                            return;
                        std::memcpy(span.data, old, size_t(b.size));
                        b = {span.chunk, span.offset, b.size};
                        moved = true;
                    }
                if (moved)
                    m_constants_dirty = true;
                else
                    break;
            }
            if (!m_constants_dirty)
                return;
            m_constants_dirty = false;
            const StagingChunk& c = f.staging[f.staging_chunk];
            uint32_t offsets[kBlockSlots]; // in binding order (the ray constants' binding 5 last)
            for (uint32_t i = 0; i < kBlockSlots; ++i)
                offsets[i] = uint32_t(m_blocks[i].offset);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 4, 1, &c.constants, kBlockSlots, offsets);
            const uint64_t addresses[3] = {c.address + m_blocks[0].offset, c.address + m_blocks[1].offset, c.address + m_blocks[2].offset};
            vkCmdPushConstants(cb, m_pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, kPushConstantBytes,
                               addresses);
        }

        void EndRendering()
        {
            if (!m_rendering)
                return;
            vkCmdEndRendering(m_frames[m_frame_slot].commands);
            m_rendering = false;
            std::fill(std::begin(m_rendering_targets), std::end(m_rendering_targets), nullptr);
        }

        void ImageBarrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                          VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, uint32_t layers = 1,
                          VkCommandBuffer cb = VK_NULL_HANDLE)
        {
            VkImageMemoryBarrier2 b = VkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
            b.srcStageMask = src_stage;
            b.srcAccessMask = src_access;
            b.dstStageMask = dst_stage;
            b.dstAccessMask = dst_access;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, layers};
            VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            di.imageMemoryBarrierCount = 1;
            di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cb != VK_NULL_HANDLE ? cb : m_frames[m_frame_slot].commands, &di);
        }

        void MemoryBarrier(VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access)
        {
            VkMemoryBarrier2 b = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            b.srcStageMask = src_stage;
            b.srcAccessMask = src_access;
            b.dstStageMask = dst_stage;
            b.dstAccessMask = dst_access;
            VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            di.memoryBarrierCount = 1;
            di.pMemoryBarriers = &b;
            vkCmdPipelineBarrier2(m_frames[m_frame_slot].commands, &di);
        }

        static bool NeedsBarrier(const VulkanTexture& t, VkImageLayout layout, VkAccessFlags2 access)
        {
            return t.layout != layout || ((t.access | access) & kWriteAccess) != 0;
        }

        // Moves a texture to the layout and access of its next use, with a barrier when the
        // layout changes or either use writes.
        void UseOn(VkCommandBuffer cb, VulkanTexture& t, VkImageLayout layout, VkPipelineStageFlags2 stage, VkAccessFlags2 access)
        {
            if (NeedsBarrier(t, layout, access))
                ImageBarrier(t.image, t.aspect, t.layout, layout, t.stage == VK_PIPELINE_STAGE_2_NONE ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT : t.stage,
                             t.access, stage, access, t.layers, cb);
            t.layout = layout;
            t.stage = stage;
            t.access = access;
        }

        void Use(VulkanTexture& t, VkImageLayout layout, VkPipelineStageFlags2 stage, VkAccessFlags2 access)
        {
            UseOn(m_frames[m_frame_slot].commands, t, layout, stage, access);
        }

        static bool Whole(const VulkanTexture& t, const Rhi::Rect& r)
        {
            return r.left <= 0 && r.top <= 0 && r.right >= int32_t(t.desc.width) && r.bottom >= int32_t(t.desc.height);
        }

        // Clears a rectangle of a render target or depth-stencil texture (vkCmdClearAttachments
        // inside a rendering scope of its own; vkCmdClear*Image clears only whole images).
        void ClearRect(VulkanTexture& t, const VkClearValue& value, const Rhi::Rect& rect)
        {
            if (t.attachment == VK_NULL_HANDLE)
            {
                LOG_GPU(ERROR, "Vulkan: a rectangle clear of '%s', which is not a 2D render target", t.name.c_str());
                return;
            }
            const int32_t left = std::clamp(rect.left, 0, int32_t(t.desc.width)), top = std::clamp(rect.top, 0, int32_t(t.desc.height));
            const int32_t right = std::clamp(rect.right, left, int32_t(t.desc.width)), bottom = std::clamp(rect.bottom, top, int32_t(t.desc.height));
            if (right == left || bottom == top)
                return;
            const bool depth = t.desc.depth_stencil;
            VkRenderingAttachmentInfo attachment = VkStruct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            attachment.imageView = t.attachment;
            attachment.imageLayout = depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            if (depth)
                Use(t, attachment.imageLayout, kDepthStages,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            else
                Use(t, attachment.imageLayout, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingInfo ri = VkStruct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            ri.renderArea = {{0, 0}, {t.desc.width, t.desc.height}};
            ri.layerCount = 1;
            if (depth)
                ri.pDepthAttachment = &attachment, ri.pStencilAttachment = &attachment;
            else
                ri.colorAttachmentCount = 1, ri.pColorAttachments = &attachment;
            VkCommandBuffer cb = m_frames[m_frame_slot].commands;
            vkCmdBeginRendering(cb, &ri);
            VkClearAttachment clear{};
            clear.aspectMask = t.aspect;
            clear.colorAttachment = 0;
            clear.clearValue = value;
            const VkClearRect r{{{left, top}, {uint32_t(right - left), uint32_t(bottom - top)}}, 0, 1};
            vkCmdClearAttachments(cb, 1, &clear, 1, &r);
            vkCmdEndRendering(cb);
        }

        // NVIDIA Neural Texture Compression (vulkan_ntc.cpp), as D3D12Device's: the decoder is
        // made once, by the warm-up thread or the first decode, under m_ntc_mutex.
        void PrepareNeuralTextures(bool bc7) override
        {
            if (m_ntc_prepare.joinable())
                return;
            m_ntc_prepare = std::thread([this, bc7] {
                std::lock_guard<std::mutex> lock(m_ntc_mutex);
                const auto start = std::chrono::steady_clock::now();
                if (!MakeNtcDecoder())
                    return;
                std::string error;
                if (!m_ntc->Prepare(bc7, error))
                    LOG_GPU(WARN, "Neural textures: %s", error.c_str());
                else
                    LOG_GPU(INFO, "Neural textures: decoder%s ready in %.0f ms, ahead of the first .ntc file", bc7 ? " and BC7 encoder" : "",
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            });
        }

        bool MakeNtcDecoder()
        {
            if (m_ntc == nullptr && !m_ntc_failed)
            {
                const Rhi::Vulkan::DeviceInfo info{m_instance, m_adapter, m_device, m_queue, m_queue_family};
                m_ntc = Rhi::Vulkan::CreateNtcDecoder(
                    info, m_allocator, m_int_dot,
                    [this](const std::function<void(VkCommandBuffer)>& record) { return OneTimeCommands([&](VkCommandBuffer cb) { record(cb); }); },
                    m_ntc_error);
                m_ntc_failed = m_ntc == nullptr;
                if (m_ntc != nullptr)
                    LOG_GPU(INFO, "Neural textures: %s", m_ntc->Name().c_str());
                else
                    LOG_GPU(WARN, "Neural textures: no decoder (%s); .ntc files are not used", m_ntc_error.c_str());
            }
            return m_ntc != nullptr;
        }

        // The decode runs on the caller's thread (the GPU thread, which owns the queue's
        // submissions) through OneTimeCommands.
        bool DecodeNeuralTexture(const void* data, size_t size, bool bc7, Rhi::NeuralTextureImage& out, std::string& error) override
        {
            std::lock_guard<std::mutex> lock(m_ntc_mutex);
            if (!MakeNtcDecoder())
            {
                error = m_ntc_error;
                return false;
            }
            return m_ntc->Decode(data, size, bc7, out, error);
        }

        // Inside a frame: records `record` at the end of the frame so far, submits it and waits,
        // then reopens the frame's command buffer with the state a draw needs that a new command
        // buffer loses: the bindless sets, set 5 (the raster ray bindings), the debug labels
        // open at the split; the pipeline and constants are bound again at the next draw, and
        // the rendering scope reopens with LOAD. The frame's upload memory and descriptor sets
        // stay (the slot is not recycled), so later commands can use what was set before.
        template <typename Record>
        bool SplitFrame(Record record)
        {
            Frame& f = m_frames[m_frame_slot];
            EndRendering();
            record(f.commands);
            const std::vector<std::string> labels = m_labels;
            if (vkCmdEndDebugUtilsLabelEXT != nullptr)
                for (size_t i = 0; i < labels.size(); i++)
                    vkCmdEndDebugUtilsLabelEXT(f.commands);
            if (!Check(vkEndCommandBuffer(f.commands), "vkEndCommandBuffer (split)"))
                return false;
            VkCommandBufferSubmitInfo command = VkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
            command.commandBuffer = f.commands;
            VkSubmitInfo2 submit = VkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
            submit.commandBufferInfoCount = 1;
            submit.pCommandBufferInfos = &command;
            const VkResult submitted = vkQueueSubmit2(m_queue, 1, &submit, VK_NULL_HANDLE);
            if (submitted == VK_ERROR_DEVICE_LOST)
                LOG_GPU(ERROR, "Vulkan: device lost on vkQueueSubmit2 (split)");
            bool ok = Check(submitted, "vkQueueSubmit2 (split)") && Check(vkQueueWaitIdle(m_queue), "vkQueueWaitIdle (split)");
            // Reopen: the pool's buffer is free again once the queue is idle.
            vkResetCommandPool(m_device, f.pool, 0);
            VkCommandBufferBeginInfo bi = VkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            if (!Check(vkBeginCommandBuffer(f.commands, &bi), "vkBeginCommandBuffer (split)"))
            {
                m_open = false; // nothing can be recorded; the next call opens a new frame
                return false;
            }
            if (!f.counted.empty())
                ReadCounts(f);
            vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 0, 4, m_bindless, 0, nullptr);
            if (m_raster_ray_set != VK_NULL_HANDLE)
                vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 5, 1, &m_raster_ray_set, 0, nullptr);
            if (vkCmdBeginDebugUtilsLabelEXT != nullptr)
                for (const std::string& name : labels)
                {
                    VkDebugUtilsLabelEXT label = VkStruct<VkDebugUtilsLabelEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
                    label.pLabelName = name.c_str();
                    vkCmdBeginDebugUtilsLabelEXT(f.commands, &label);
                }
            m_bound_pipeline = VK_NULL_HANDLE;
            m_constants_dirty = true;
            m_so_sync = true;
            return ok;
        }

        // Records and runs commands outside the frame, waiting for them (ReadTexture).
        template <typename Record>
        bool OneTimeCommands(Record record)
        {
            VkCommandPoolCreateInfo pi = VkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
            pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            pi.queueFamilyIndex = m_queue_family;
            VkCommandPool pool = VK_NULL_HANDLE;
            if (!Check(vkCreateCommandPool(m_device, &pi, nullptr, &pool), "vkCreateCommandPool"))
                return false;
            VkCommandBufferAllocateInfo ai = VkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
            ai.commandPool = pool;
            ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            ai.commandBufferCount = 1;
            VkCommandBuffer cb = VK_NULL_HANDLE;
            bool ok = Check(vkAllocateCommandBuffers(m_device, &ai, &cb), "vkAllocateCommandBuffers");
            if (ok)
            {
                VkCommandBufferBeginInfo bi = VkStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
                bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                vkBeginCommandBuffer(cb, &bi);
                record(cb);
                vkEndCommandBuffer(cb);
                VkCommandBufferSubmitInfo command = VkStruct<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
                command.commandBuffer = cb;
                VkSubmitInfo2 submit = VkStruct<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
                submit.commandBufferInfoCount = 1;
                submit.pCommandBufferInfos = &command;
                ok = Check(vkQueueSubmit2(m_queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2") &&
                     Check(vkQueueWaitIdle(m_queue), "vkQueueWaitIdle");
            }
            vkDestroyCommandPool(m_device, pool, nullptr);
            return ok;
        }

        void Name(VkObjectType type, uint64_t handle, const char* name)
        {
            if (vkSetDebugUtilsObjectNameEXT == nullptr || name == nullptr || name[0] == '\0')
                return;
            VkDebugUtilsObjectNameInfoEXT ni = VkStruct<VkDebugUtilsObjectNameInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT);
            ni.objectType = type;
            ni.objectHandle = handle;
            ni.pObjectName = name;
            vkSetDebugUtilsObjectNameEXT(m_device, &ni);
        }

        struct Block
        {
            size_t chunk = 0;
            VkDeviceSize offset = 0, size = 0;
        };

        // A back buffer being captured (--capture-output): host memory and what the file needs.
        struct Capture
        {
            VkBuffer buffer = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            const void* data = nullptr;
            VkExtent2D extent{};
            uint32_t dxgi_format = 0;
        };

        VkInstance m_instance = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
        bool m_debug_utils = false;
        VkPhysicalDevice m_adapter = VK_NULL_HANDLE;
        uint32_t m_vram_mb = 0; // its device-local heaps
        std::string m_adapter_name;
        uint32_t m_vendor_id = 0;
        uint32_t m_api_version = 0, m_driver_version = 0;
        uint32_t m_queue_family = 0;
        bool m_maintenance5 = false;
        bool m_colorspace_ext = false, m_hdr_metadata = false, m_memory_budget = false;
        VkDevice m_device = VK_NULL_HANDLE;
        VkQueue m_queue = VK_NULL_HANDLE;
        VmaAllocator m_allocator = VK_NULL_HANDLE;
        VkSurfaceKHR m_surface = VK_NULL_HANDLE;
        VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
        std::vector<VkImage> m_swapchain_images;
        std::vector<VkImageView> m_swapchain_views;
        std::vector<VkSemaphore> m_presented; // per swap-chain image: the frame's commands are done
        VkExtent2D m_extent{};
        VkFormat m_surface_format = VK_FORMAT_UNDEFINED;
        bool m_swapchain_readable = false; // TRANSFER_SRC usage: --capture-output
        void* m_hwnd = nullptr;
        Rhi::NativeWindow m_window;

        // Output (ChooseOutputFormat) and the present pass.
        bool m_hdr_requested = false, m_hdr = false, m_hdr_logged = false;
        float m_peak = 0.0f, m_paper_white = 0.0f;
        float m_peak_requested = 0.0f, m_paper_white_requested = 0.0f; // 0 = automatic
        uint64_t m_display_key = 0;                                    // Rhi::WindowDisplayKey (CheckOutput)
        float m_auto_paper_white = 200.0f, m_display_peak = 1000.0f;  // ChooseOutputFormat
        float m_hdr_black = 0.0f;                                      // SetHdrLevels
        bool m_test_pattern = false;                                   // SetHdrTestPattern
        VkFormat m_present_format = VK_FORMAT_UNDEFINED; // the format m_present and m_overlay_blit were made for
        std::unique_ptr<Rhi::Pipeline> m_present, m_overlay_blit;
        uint32_t m_linear_clamp = 0;
        uint32_t m_ramp[4 + 256] = {}; // SetGammaRamp: g_RampSet, g_Ramp (present_shaders.h)
        float m_color[12] = {}; // SetColorMatrix: three rows of four (w of the first = 1 when set)
        bool m_overlay_ready = false;
        ImDrawData* m_overlay_data = nullptr;
        std::unique_ptr<Rhi::Texture> m_overlay_target;
        std::string m_capture_path;
        Capture m_capture;

        // GPU frame time (CreateFrameTimer).
        VkQueryPool m_timestamps = VK_NULL_HANDLE;
        // Counting draws (CountPixels).
        VkQueryPool m_counts = VK_NULL_HANDLE;
        bool m_counts_exactly = false;
        std::optional<uint64_t> m_count_next;
        std::unordered_map<uint64_t, uint64_t> m_counted; // of the newest finished frame
        double m_ms_per_tick = 0.0;
        uint64_t m_timestamp_mask = ~uint64_t(0);
        std::atomic<float> m_gpu_frame_ms{0.0f};
        bool m_swapchain_dirty = false;
        bool m_vsync = true;
        uint32_t m_width = 0, m_height = 0;

        // Bindings (CreateBindings).
        VkDescriptorSetLayout m_view_layout = VK_NULL_HANDLE, m_sampler_layout = VK_NULL_HANDLE, m_constant_layout = VK_NULL_HANDLE;
        VkPipelineLayout m_pipeline_layout = VK_NULL_HANDLE;
        VkDescriptorPool m_bindless_pool = VK_NULL_HANDLE;
        VkDescriptorSet m_bindless[4] = {};
        std::vector<VkDescriptorPool> m_constant_pools;
        uint32_t m_view_capacity = 0, m_sampler_capacity = 0;
        uint32_t m_next_view = 0;
        std::vector<uint32_t> m_free_views;
        std::vector<Rhi::SamplerDesc> m_sampler_descs;
        std::vector<VkSampler> m_samplers;
        VkDeviceSize m_constant_alignment = 256;
        std::unique_ptr<Rhi::Texture> m_black[3];

        std::array<Frame, kFramesInFlight> m_frames;
        uint32_t m_frame_slot = 0;
        bool m_open = false;
        std::vector<std::unique_ptr<Rhi::Vulkan::UpscalerBackend>> m_retired_upscalers; // RetireUpscaler
        uint64_t m_frame_number = 0; // frames opened so far; the open (or last) frame is m_frame_number
        uint64_t m_completed = 0;    // frames up to this number are done on the GPU (UINT64_MAX: all, at shutdown)

        // Draw state.
        VulkanTexture *m_rt = nullptr, *m_rt2 = nullptr, *m_depth = nullptr;
        VulkanPipeline* m_pipeline = nullptr;
        VkPipeline m_bound_pipeline = VK_NULL_HANDLE;
        std::array<float, 6> m_viewport = {}; // x, y, width, height, depth of what is nearest and farthest
        Rhi::Rect m_scissor;
        uint8_t m_stencil_ref = 0;
        Block m_blocks[kBlockSlots];
        bool m_constants_dirty = true;
        std::vector<VulkanTexture*> m_pending_sampled;
        bool m_rendering = false;
        VulkanTexture* m_rendering_targets[3] = {};
        VkExtent2D m_render_area{};

        std::mutex m_garbage_mutex;
        std::vector<Garbage> m_garbage;
        std::unordered_set<VulkanTexture*> m_live_textures;
        std::unordered_set<VulkanBuffer*> m_live_buffers;
        std::unordered_set<VulkanPipeline*> m_live_pipelines;
        std::shared_ptr<VulkanDevice*> m_self;

        bool m_points_logged = false, m_views_full_logged = false;
        bool m_depth_clamp = false; // VkPhysicalDeviceFeatures::depthClamp enabled (PipelineDesc::depth_clip)
        bool m_anisotropy = false;

        // Ray tracing (milestone 4): acceleration structures, ray queries in compute and pixel
        // shaders, transform feedback for the scene capture, storage images without a format
        // (CreateDevice decides; all or none, as the D3D12 backend's DXR 1.1).
        bool m_ray_tracing = false;
        std::unique_ptr<Rhi::Vulkan::Streamline> m_streamline; // NVIDIA Streamline (Init), or nullptr
        // Reflex's calls name the swap chain (VK_NV_low_latency2, from the game thread) while
        // acquire, present and remaking it need it externally synchronised (the render thread):
        // shared for the former, exclusive for the latter.
        std::shared_mutex m_swapchain_use;
        // Frame pacing (LatencySleep): a timeline the submissions count up on.
        VkSemaphore m_frames_done = VK_NULL_HANDLE;
        uint64_t m_frames_submitted = 0;            // render thread
        std::atomic<uint64_t> m_frames_ended{0};    // the same, for the game thread
        uint64_t m_slot_waits = 0;                  // game thread
        bool m_slot_timeout_logged = false;
        bool m_xess_instance = false;           // the instance has XeSS's extensions (CreateInstance)
        bool m_anti_lag = false;                // VK_AMD_anti_lag with its feature
        bool m_int_dot = false;                 // shaderIntegerDotProduct (1.3) enabled: the NTC decoder
        std::unique_ptr<Rhi::Buffer> m_stencil_scratch; // CopyStencil's buffer
        std::mutex m_ntc_mutex;                 // the NTC decoder: the warm-up thread and the decodes
        std::thread m_ntc_prepare;              // PrepareNeuralTextures (joined in Shutdown)
        std::unique_ptr<Rhi::Vulkan::NeuralTextureDecoder> m_ntc;
        bool m_ntc_failed = false;
        std::string m_ntc_error;
        bool m_present_id = false;              // VK_KHR_present_id (VSync pacing; Streamline's VK_NV_low_latency2)
        bool m_present_wait = false;            // VK_KHR_present_wait (VsyncPace)
        bool m_present_wait_logged = false;
        uint64_t m_present_count = 0;           // present ids given on this swap chain
        std::mutex m_cache_save_mutex;          // SaveDiskCache
        std::array<uint64_t, 8> m_present_frame{}; // present id % 8 -> its frame (submission count)
        std::mutex m_shown_mutex;
        std::condition_variable m_shown_changed;
        uint64_t m_frames_shown = 0;            // under m_shown_mutex
        std::atomic<bool> m_anti_lag_on{false}; // SetLowLatency (game thread); read where the stages are reported
        std::atomic<uint64_t> m_latency_frame{0}; // the frame of the last RenderSubmitEnd: the one presented next
        bool m_derivatives_nv = false, m_derivatives_khr = false; // compute shader derivatives: NRD's quad intrinsics
        VkDeviceSize m_scratch_alignment = 256;
        VkDescriptorSetLayout m_compute_set_layout = VK_NULL_HANDLE, m_raster_ray_layout = VK_NULL_HANDLE;
        VkPipelineLayout m_compute_layout = VK_NULL_HANDLE;
        std::vector<VkDescriptorPoolSize> m_frame_pool_sizes;
        // Disk caches (OpenDiskCache): empty m_cache_dir: none.
        std::filesystem::path m_cache_dir;
        VkPipelineCache m_pipeline_cache = VK_NULL_HANDLE;
        size_t m_cache_saved_size = 0;
        uint32_t m_frames_since_save = 0, m_pipelines_made = 0, m_prebuilt_hits = 0;
        std::mutex m_manifest_mutex; // m_manifest, m_manifest_keys, m_manifest_dirty
        std::vector<Recipe> m_manifest;
        std::unordered_set<uint64_t> m_manifest_keys;
        bool m_manifest_dirty = false;
        std::mutex m_prebuilt_mutex; // m_prebuilt, m_prebuilt_compute, m_prebuilt_hits
        std::unordered_map<uint64_t, std::unique_ptr<Rhi::Pipeline>> m_prebuilt;               // recipe key -> pipeline, taken on first use
        std::unordered_map<uint64_t, std::unique_ptr<Rhi::ComputePipeline>> m_prebuilt_compute; // likewise
        std::thread m_prebuild;
        std::atomic<bool> m_prebuild_stop{false};
        VkSampler m_fixed_samplers[2] = {}; // point and linear, clamped: fixed-binding pipelines' static samplers
        // What an absent binding gets (shaders do not read it): a small buffer, a 1x1 storage
        // image and a scene with no instances.
        std::unique_ptr<Rhi::Buffer> m_dummy_buffer;
        std::unique_ptr<Rhi::Texture> m_dummy_storage;
        std::unique_ptr<Rhi::AccelerationStructure> m_empty_scene;
        VulkanBuffer* m_stream_output = nullptr; // SetStreamOutput
        bool m_capturing = false;                // a capture draw is recording (FinishDraw ends it)
        std::vector<std::string> m_labels;              // debug labels open in the frame's command buffer
        VkDescriptorSet m_raster_ray_set = VK_NULL_HANDLE; // set 5 as last bound in the frame
        bool m_so_sync = true;                   // the next capture waits for the buffers' other users
        std::unordered_set<VulkanAccelerationStructure*> m_live_structures;
        std::unordered_set<VulkanComputePipeline*> m_live_compute;
        double m_compute_work_ms = 0.0;
        uint32_t m_compute_work_count = 0;

        // RequestRead / FetchRead.
        std::vector<PendingRead> m_reads, m_read_pool;
        uint64_t m_next_read = 1;
    };

    VulkanTexture::~VulkanTexture()
    {
        if (auto owner = this->owner.lock())
            (*owner)->Retire(*this);
    }

    VulkanBuffer::~VulkanBuffer()
    {
        if (auto owner = this->owner.lock())
            (*owner)->Retire(*this);
    }

    VulkanPipeline::~VulkanPipeline()
    {
        if (auto owner = this->owner.lock())
            (*owner)->Retire(*this);
    }

    VulkanAccelerationStructure::~VulkanAccelerationStructure()
    {
        if (auto owner = this->owner.lock())
            (*owner)->Retire(*this);
    }

    VulkanComputePipeline::~VulkanComputePipeline()
    {
        if (auto owner = this->owner.lock())
            (*owner)->Retire(*this);
    }
}

std::unique_ptr<Rhi::Device> Rhi::CreateVulkanDevice(const DeviceDesc& desc)
{
    auto device = std::make_unique<VulkanDevice>();
    if (!device->Init(desc))
        return nullptr; // logged; the device's destructor releases what was made
    return device;
}

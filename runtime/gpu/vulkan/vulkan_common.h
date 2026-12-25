#pragma once
// Vulkan headers for the Vulkan RHI backend (Phase 6, docs/phase6-vulkan.md). Only files in
// runtime/gpu/vulkan/ include this (CLAUDE.md §2, RHI boundary).
//
// volk loads Vulkan's functions at run time from the driver's loader (vulkan-1.dll), so the game
// starts on systems without Vulkan; Vulkan Memory Allocator takes its functions from volk.
// Both are compiled once, in vulkan_libs.cpp.

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#endif

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

#include <cstdint>
#include <string>
#include <vector>

namespace Rhi::Vulkan
{
    // A Vulkan structure with its type set and everything else zero.
    template <typename T>
    T VkStruct(VkStructureType type)
    {
        T s{};
        s.sType = type;
        return s;
    }

    // HLSL (XenosRecomp output with xenos_shader_common.h, or the backend's own shaders) to
    // SPIR-V with the DirectX Shader Compiler next to the executable (vulkan_shader_compiler.cpp).
    // profile: "vs_6_0", "ps_6_0", "cs_6_5" ... Thread-safe. False with the compiler's messages.
    // extra: more DXC arguments (the compute shaders' -fvk-bind-register mapping).
    bool CompileSpirv(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& spirv, std::string& error,
                      const std::vector<std::wstring>& extra = {});

    // The scene capture's vertex shader (Rhi::PipelineDesc::stream_output) for transform
    // feedback: its position (BuiltIn Position) at offset 0 and TEXCOORD0 (location 0, after
    // CompileSpirv's semantic linking) at offset 16 of each `stride`-byte vertex in buffer 0, as
    // the D3D12 backend's stream-output declaration. DXC has no HLSL syntax for these
    // decorations, so they are added to the SPIR-V. False (error set) if there is no position.
    bool AddTransformFeedback(std::vector<uint8_t>& spirv, uint32_t stride, std::string& error);

    // Storage images to the Unknown format, as D3D's typed UAVs (any view format): DXC 1.8.2407
    // types RWTexture2D<float4> as Rgba32f and ignores [[vk::image_format("unknown")]] (which
    // NRD's outputs carry), and a view of another format would then read and write undefined
    // values. Image types that become alike are merged; the without-format capabilities added.
    bool UnknownStorageFormats(std::vector<uint8_t>& spirv, std::string& error);

    // Renames an OpExtension (NRD's SPIR-V declares SPV_NV_compute_shader_derivatives; a device
    // with only VK_KHR_compute_shader_derivatives takes the KHR name, same capability values).
    // True if it was there.
    bool RenameExtension(std::vector<uint8_t>& spirv, const char* from, const char* to);
}

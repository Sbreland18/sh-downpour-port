#pragma once
// Entry point of the Vulkan RHI backend (Phase 6, docs/phase6-vulkan.md). Only rhi.cpp and the
// backend's own files include this.

#include "rhi.h"

#include <memory>
#include <string>

namespace Rhi
{
    // nullptr (logged) where Vulkan cannot start: no Vulkan driver, or the backend is not built
    // yet. The caller then uses D3D12 (presenter.cpp).
    std::unique_ptr<Device> CreateVulkanDevice(const DeviceDesc& desc);

    // Compiles the present pass's shaders (present_shaders.h: SDR, HDR10, overlay) to SPIR-V,
    // for the present_shaders test. built: false in a build without the Vulkan backend (then
    // nothing is compiled and the result is true).
    bool CompileVulkanPresentShaders(std::string& error, bool& built);
}

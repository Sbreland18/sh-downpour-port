// The Vulkan backend's entry point for builds without its third-party headers (Vulkan-Headers,
// volk, Vulkan Memory Allocator; tools/fetch_sdks.py, docs/phase6-vulkan.md): it says so, and the
// presenter uses D3D12.

#include "vulkan_backend.h"
#include "log.h"

std::unique_ptr<Rhi::Device> Rhi::CreateVulkanDevice(const DeviceDesc& desc)
{
    (void)desc;
    LOG_GPU(ERROR, "Vulkan: this build has no Vulkan backend (Vulkan-Headers, volk and VMA were not fetched: run "
                   "tools/fetch_sdks.py and rebuild)");
    return nullptr;
}

bool Rhi::CompileVulkanPresentShaders(std::string& error, bool& built)
{
    error.clear();
    built = false;
    return true;
}

// RHI backend selection. The only place outside the backend folders that names a backend.

#include "rhi.h"
#if DOWNPOUR_RHI_D3D12
#include "d3d12/d3d12_backend.h"
#endif
#include "vulkan/vulkan_backend.h"
#include "log.h"

std::unique_ptr<Rhi::Device> Rhi::CreateDevice(Backend backend, const DeviceDesc& desc)
{
    switch (backend)
    {
    case Backend::D3D12:
#if DOWNPOUR_RHI_D3D12
        return CreateD3D12Device(desc);
#else
        LOG_GPU(ERROR, "RHI: this build has no D3D12 backend (DOWNPOUR_RHI_D3D12 off)");
        return nullptr;
#endif
    case Backend::Vulkan:
        return CreateVulkanDevice(desc);
    }
    LOG_GPU(ERROR, "RHI: unknown backend %d", int(backend));
    return nullptr;
}
uint32_t Rhi::FormatBytes(Format format)
{
    switch (format)
    {
    case Format::R8_UNORM:
    case Format::R8_UINT: return 1;
    case Format::R16_FLOAT:
    case Format::R16_UNORM:
    case Format::R16_UINT: return 2;
    case Format::R8G8_UNORM: return 2;
    case Format::R8G8B8A8_UNORM:
    case Format::R8G8B8A8_SNORM:
    case Format::R8G8B8A8_UINT:
    case Format::R10G10B10A2_UNORM:
    case Format::R16G16_FLOAT:
    case Format::R32_FLOAT:
    case Format::R32_UINT: return 4;
    case Format::R16G16B16A16_FLOAT:
    case Format::R16G16B16A16_UNORM:
    case Format::R16G16B16A16_SNORM:
    case Format::R32G32_FLOAT: return 8;
    case Format::R32G32B32_FLOAT: return 12;
    case Format::R32G32B32A32_FLOAT: return 16;
    case Format::BC1_UNORM:
    case Format::D32_FLOAT_S8: return 8;
    case Format::BC2_UNORM:
    case Format::BC3_UNORM: return 16;
    case Format::BC5_UNORM: return 16;
    case Format::BC7_UNORM: return 16;
    case Format::Unknown: break;
    }
    return 0;
}

bool Rhi::IsBlockCompressed(Format format)
{
    return format == Format::BC1_UNORM || format == Format::BC2_UNORM || format == Format::BC3_UNORM ||
           format == Format::BC5_UNORM || format == Format::BC7_UNORM;
}
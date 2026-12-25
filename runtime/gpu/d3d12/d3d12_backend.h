#pragma once
// Entry points of the D3D12 RHI backend. Only rhi.cpp and the backend's own files include this.

#include "display_info.h" // SdrWhiteLevelNits
#include "rhi.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Rhi
{
    std::unique_ptr<Device> CreateD3D12Device(const DeviceDesc& desc);

    // HLSL -> signed DXIL with dxcompiler.dll (d3d12_shader_compiler.cpp).
    // sm65: shader model 6.5 rather than 6.0 (pixel shaders that trace rays, RayQuery).
    bool CompileD3D12Shader(const std::string& hlsl, bool pixel, std::vector<uint8_t>& bytecode, std::string& error,
                            bool sm65 = false);
    // The same for another target profile, e.g. L"cs_6_5" (ray-tracing compute shaders).
    bool CompileD3D12ShaderProfile(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& bytecode,
                                   std::string& error);

    // Compiles the present pass's shaders (SDR and HDR10), for the present_shaders test.
    bool CompileD3D12PresentShaders(std::string& error);
}
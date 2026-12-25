#pragma once
// NVIDIA Neural Texture Compression in the Vulkan backend (vulkan_ntc.cpp), as
// d3d12_upscalers.h's NeuralTextureDecoder is for D3D12: Rhi::Device::DecodeNeuralTexture.

#include "vulkan_common.h"
#include "vulkan_upscalers.h"
#include "rhi.h"

#include <functional>
#include <memory>
#include <string>

namespace Rhi::Vulkan
{
    class NeuralTextureDecoder
    {
    public:
        virtual ~NeuralTextureDecoder() = default;
        virtual const std::string& Name() const = 0;
        // Makes the pipelines ahead of the first file (with bc7, the encoder's too). Any thread.
        virtual bool Prepare(bool bc7, std::string& error) = 0;
        // Rhi::Device::DecodeNeuralTexture: the decode, and with bc7 its BC7 encoding.
        virtual bool Decode(const void* data, size_t size, bool bc7, Rhi::NeuralTextureImage& out, std::string& error) = 0;
    };

    // Records commands, runs them on the device's queue and waits for them (the device's own
    // one-off submit, so the queue keeps one owner). false if they could not run.
    using RunCommands = std::function<bool(const std::function<void(VkCommandBuffer)>&)>;

    // LibNTC's Vulkan context on the device; nullptr (error set) without LibNTC, without
    // libntc.dll next to the executable, or when the GPU lacks what the Int8 decoder needs
    // (shaderIntegerDotProduct, the A4R4G4B4 latent format). int_dot: the device was made with
    // VkPhysicalDeviceVulkan13Features::shaderIntegerDotProduct.
    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(const DeviceInfo& device, VmaAllocator allocator, bool int_dot,
                                                           RunCommands run, std::string& error);
}

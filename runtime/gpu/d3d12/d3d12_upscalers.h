#pragma once
// Vendor upscaler SDKs inside the D3D12 backend. Each SDK records into the backend's command
// list with raw D3D12 objects; d3d12_device.cpp wraps one in Rhi::Upscaler, keeps its own
// resource state tracking right around the dispatch and restores its root state afterwards.

#include "rhi.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace Rhi::D3D12
{
    // The frame's resources. On entry and on return: the inputs in PIXEL_SHADER_RESOURCE |
    // NON_PIXEL_SHADER_RESOURCE, the output in UNORDERED_ACCESS.
    struct UpscaleResources
    {
        ID3D12Resource* colour = nullptr;
        ID3D12Resource* depth = nullptr;
        ID3D12Resource* motion = nullptr;
        ID3D12Resource* output = nullptr;
        // Ray Reconstruction's guides (UpscalerBackend::ray_reconstruction only).
        ID3D12Resource* diffuse_albedo = nullptr;
        ID3D12Resource* specular_albedo = nullptr;
        ID3D12Resource* specular_hit_distance = nullptr; // optional
        ID3D12Resource* normal_roughness = nullptr;
    };

    class UpscalerBackend
    {
    public:
        virtual ~UpscalerBackend() = default;
        virtual const std::string& Name() const = 0;
        // The render resolution chosen at creation (UpscalerDesc's proposal unless the SDK has
        // its own optimum for the mode).
        uint32_t render_size[2] = {};
        // The smallest render resolution the SDK takes (dynamic resolution).
        uint32_t min_render_size[2] = {};
        // DLSS Ray Reconstruction: Dispatch takes the guides too.
        bool ray_reconstruction = false;
        // Records into list; the list's descriptor heaps and root signatures are the SDK's
        // afterwards. False on failure (logged).
        virtual bool Dispatch(ID3D12GraphicsCommandList* list, const UpscaleResources& resources, const UpscaleParams& params) = 0;
    };

    // AMD FSR through the FSR SDK's API loader (amd_fidelityfx_loader_dx12.dll next to the
    // executable, d3d12_upscaler_fsr.cpp). nullptr if this build has no FSR SDK, or the DLLs
    // are missing or refuse the device (logged).
    std::unique_ptr<UpscalerBackend> CreateFsrUpscaler(ID3D12Device* device, const UpscalerDesc& desc);

    // AMD FSR Ray Regeneration through the same API loader (amd_fidelityfx_denoiser_dx12.dll,
    // d3d12_ray_regeneration.cpp). Resources as for UpscaleResources: inputs readable, outputs
    // in UNORDERED_ACCESS, on entry and on return.
    class RayDenoiserBackend
    {
    public:
        virtual ~RayDenoiserBackend() = default;
        virtual const std::string& Name() const = 0;
        struct Resources
        {
            ID3D12Resource* linear_depth = nullptr;
            ID3D12Resource* motion = nullptr;
            ID3D12Resource* normals = nullptr;
            ID3D12Resource* diffuse_albedo = nullptr;
            ID3D12Resource* specular_albedo = nullptr; // with specular only
            ID3D12Resource* diffuse = nullptr;
            ID3D12Resource* specular = nullptr;
            ID3D12Resource* diffuse_out = nullptr;
            ID3D12Resource* specular_out = nullptr;
        };
        virtual bool Dispatch(ID3D12GraphicsCommandList* list, const Resources& resources, const RayDenoiseParams& params) = 0;
    };
    // nullptr (error set) without the SDK in the build, without the DLLs, or where the GPU or
    // driver has no FSR Ray Regeneration.
    std::unique_ptr<RayDenoiserBackend> CreateFsrRayDenoiser(ID3D12Device* device, const RayDenoiserDesc& desc, std::string& error);

    // Intel XeSS through libxess.dll next to the executable (d3d12_upscaler_xess.cpp); nullptr
    // as above.
    std::unique_ptr<UpscalerBackend> CreateXessUpscaler(ID3D12Device* device, const UpscalerDesc& desc);
}

struct ID3D12Device5;
struct ID3D12GraphicsCommandList4;
struct ID3D12CommandQueue;

namespace Rhi::D3D12
{
    // NVIDIA Neural Radiance Cache through NRC_D3D12.dll next to the executable
    // (d3d12_radiance_cache.cpp; the RHI's RadianceCache). The SDK allocates its buffers and
    // records into the backend's list with its own pipelines; d3d12_device.cpp wraps them and
    // restores its root state after each call.
    class RadianceCacheBackend
    {
    public:
        virtual ~RadianceCacheBackend() = default;
        virtual const std::string& Name() const = 0;
        // Closes an open frame on queue first (its commands submitted, the GPU idle).
        virtual bool Configure(const RadianceCacheSettings& settings, ID3D12CommandQueue* queue) = 0;
        virtual void TrainingSize(uint32_t& width, uint32_t& height) const = 0;
        // Begins this frame in list (a frame still open is closed on queue first).
        virtual bool BeginFrame(ID3D12GraphicsCommandList4* list, ID3D12CommandQueue* queue, float max_radiance) = 0;
        // Closes the open frame, if any, on queue: called once the command list holding the
        // frame's NRC work has been submitted (the SDK's rule for EndFrame).
        virtual void EndFrame(ID3D12CommandQueue* queue) = 0;
        virtual void Constants(void* out) const = 0;
        // RadianceCache::ShaderBuffer's order; null before Configure. generation: changes when
        // Configure makes new buffers.
        virtual ID3D12Resource* ShaderBuffer(uint32_t index, uint64_t& size) const = 0;
        virtual uint64_t Generation() const = 0;
        virtual bool QueryAndTrain(ID3D12GraphicsCommandList4* list) = 0;
    };
    // nullptr (error set) without the SDK in the build, without its DLLs next to the executable,
    // or where the GPU or driver refuses it.
    std::unique_ptr<RadianceCacheBackend> CreateNrcRadianceCache(ID3D12Device5* device, std::string& error);

    // NVIDIA Neural Texture Compression through libntc.dll next to the executable
    // (d3d12_ntc.cpp; Rhi::Device::DecodeNeuralTexture): decodes an NTC file's first texture,
    // top level, to RGBA8 on the GPU (inference on load, the Int8 / DP4a shader) on its own
    // command list on queue, and waits for it.
    class NeuralTextureDecoder
    {
    public:
        virtual ~NeuralTextureDecoder() = default;
        virtual const std::string& Name() const = 0;
        // Makes the pipelines that do not depend on a file (the BC7 encoder and the difference
        // pass, with bc7); false (error set) if LibNTC has no such shader.
        virtual bool Prepare(bool bc7, std::string& error) = 0;
        // Rhi::Device::DecodeNeuralTexture: the decode, and with bc7 its BC7 encoding.
        virtual bool Decode(const void* data, size_t size, bool bc7, Rhi::NeuralTextureImage& out, std::string& error) = 0;
    };
    // nullptr (error set) without LibNTC in the build or its DLL next to the executable.
    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error);
}

// NVIDIA Neural Texture Compression (LibNTC 0.10.1) in the D3D12 backend: inference on load
// (d3d12_upscalers.h, Rhi::Device::DecodeNeuralTexture; docs/phase5-rt.md "Neural Texture
// Compression"). LibNTC (runtime/thirdparty/ntc, tools/fetch_sdks.py; NVIDIA RTX SDKs License)
// is built by runtime/CMakeLists.txt into libntc.dll next to the executable, delay-loaded, so
// the game starts without it.
//
// The library only describes the work: this file makes the latent texture, the weight buffer
// and the output texture, runs LibNTC's decompression shader on its own command list on the
// device's queue, waits for it, and reads the decoded RGBA texels back. The texels then go the
// way of a DDS replacement (material_overrides). The shader is the Int8 one (DP4a): CoopVec is
// turned off, as LibNTC's D3D12 CoopVec path is marked for testing only.
//
// With BC7 (graphics.ini NeuralTexturesBc7) the same command list then runs LibNTC's BC7
// encoder on the decoded texels and reads back the blocks instead, so the texture takes a
// quarter of the video memory. It also copies the blocks into a BC7 texture and runs LibNTC's
// image difference pass on it against the decode, for the quality the log reports.

#include "d3d12_upscalers.h"

#include "log.h"

#if defined(DOWNPOUR_HAS_NTC)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#endif
#include <windows.h>

#include <d3d12.h>
#include <wrl/client.h>

#include <libntc/ntc.h>
#include <libntc/shaders/Bindings.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#endif

namespace Rhi::D3D12
{
#if defined(DOWNPOUR_HAS_NTC)
    namespace
    {
        using Microsoft::WRL::ComPtr;

        std::string NtcError(const char* what, ntc::Status s)
        {
            const char* detail = ntc::GetLastErrorMessage();
            return std::string(what) + ": " + ntc::StatusToString(s) + (detail != nullptr && *detail ? std::string(" (") + detail + ")" : "");
        }

        D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
        {
            D3D12_RESOURCE_BARRIER b = {};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = r;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = from;
            b.Transition.StateAfter = to;
            return b;
        }

        class NtcDecoder final : public NeuralTextureDecoder
        {
        public:
            ~NtcDecoder() override
            {
                if (m_context != nullptr)
                    ntc::DestroyContext(m_context);
                if (m_event != nullptr)
                    CloseHandle(m_event);
            }

            bool Init(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error)
            {
                m_device = device;
                m_queue = queue;
                ntc::ContextParameters params;
                params.graphicsApi = ntc::GraphicsAPI::D3D12;
                params.d3d12Device = device;
                params.enableCooperativeVector = false; // the Int8 (DP4a) shader only
                const ntc::Status s = ntc::CreateContext(&m_context, params);
                // CudaUnavailable: no CUDA device (not NVIDIA); decoding on D3D12 still works.
                if (s != ntc::Status::Ok && s != ntc::Status::CudaUnavailable)
                {
                    error = NtcError("LibNTC context", s);
                    m_context = nullptr;
                    return false;
                }
                // Root signature (Bindings.h): b0, t1 (latents), t2 (weights, raw), s3 static
                // bilinear wrap; u0 space1 (the output).
                D3D12_DESCRIPTOR_RANGE ranges[2] = {};
                ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                ranges[0].NumDescriptors = 1;
                ranges[0].BaseShaderRegister = NTC_BINDING_DECOMPRESSION_LATENT_TEXTURE;
                ranges[0].RegisterSpace = NTC_BINDING_DECOMPRESSION_INPUT_SPACE;
                ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                ranges[1].NumDescriptors = 1;
                ranges[1].BaseShaderRegister = NTC_BINDING_DECOMPRESSION_OUTPUT_TEXTURES;
                ranges[1].RegisterSpace = NTC_BINDING_DECOMPRESSION_OUTPUT_SPACE;
                ranges[1].OffsetInDescriptorsFromTableStart = 1;
                D3D12_ROOT_PARAMETER root[3] = {};
                root[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                root[0].Descriptor.ShaderRegister = NTC_BINDING_DECOMPRESSION_CONSTANT_BUFFER;
                root[0].Descriptor.RegisterSpace = NTC_BINDING_DECOMPRESSION_INPUT_SPACE;
                root[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                root[1].Descriptor.ShaderRegister = NTC_BINDING_DECOMPRESSION_WEIGHT_BUFFER;
                root[1].Descriptor.RegisterSpace = NTC_BINDING_DECOMPRESSION_INPUT_SPACE;
                root[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                root[2].DescriptorTable.NumDescriptorRanges = 2;
                root[2].DescriptorTable.pDescriptorRanges = ranges;
                D3D12_STATIC_SAMPLER_DESC sampler = {};
                sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
                sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
                sampler.MaxLOD = D3D12_FLOAT32_MAX;
                sampler.ShaderRegister = NTC_BINDING_DECOMPRESSION_LATENT_SAMPLER;
                sampler.RegisterSpace = NTC_BINDING_DECOMPRESSION_INPUT_SPACE;
                D3D12_ROOT_SIGNATURE_DESC rs = {};
                rs.NumParameters = 3;
                rs.pParameters = root;
                rs.NumStaticSamplers = 1;
                rs.pStaticSamplers = &sampler;
                ComPtr<ID3DBlob> blob, message;
                if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &message)) ||
                    FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_root))))
                {
                    error = "the decompression root signature could not be made";
                    return false;
                }
                // The BC7 encoder and the image difference pass (Bindings.h): b0, t1 and t2, u3.
                // The encoder's t2 (the BC7 mode buffer) is not used: a null view.
                D3D12_DESCRIPTOR_RANGE bc_ranges[2] = {};
                bc_ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                bc_ranges[0].NumDescriptors = 2;
                bc_ranges[0].BaseShaderRegister = NTC_BINDING_BC_INPUT_TEXTURE;
                bc_ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                bc_ranges[1].NumDescriptors = 1;
                bc_ranges[1].BaseShaderRegister = NTC_BINDING_BC_OUTPUT_TEXTURE;
                bc_ranges[1].OffsetInDescriptorsFromTableStart = 2;
                static_assert(NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_A == NTC_BINDING_BC_INPUT_TEXTURE &&
                              NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_B == NTC_BINDING_BC_MODE_BUFFER &&
                              NTC_BINDING_IMAGE_DIFF_OUTPUT_BUFFER == NTC_BINDING_BC_OUTPUT_TEXTURE &&
                              NTC_BINDING_IMAGE_DIFF_CONSTANT_BUFFER == NTC_BINDING_BC_CONSTANT_BUFFER,
                              "one root signature serves both passes");
                D3D12_ROOT_PARAMETER bc_root[2] = {};
                bc_root[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                bc_root[0].Descriptor.ShaderRegister = NTC_BINDING_BC_CONSTANT_BUFFER;
                bc_root[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                bc_root[1].DescriptorTable.NumDescriptorRanges = 2;
                bc_root[1].DescriptorTable.pDescriptorRanges = bc_ranges;
                D3D12_ROOT_SIGNATURE_DESC bc_rs = {};
                bc_rs.NumParameters = 2;
                bc_rs.pParameters = bc_root;
                blob.Reset();
                message.Reset();
                if (FAILED(D3D12SerializeRootSignature(&bc_rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &message)) ||
                    FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_bc_root))))
                {
                    error = "the BC7 encoder's root signature could not be made";
                    return false;
                }
                D3D12_DESCRIPTOR_HEAP_DESC hd = {};
                hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
                hd.NumDescriptors = kDescriptors;
                hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
                if (FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_heap))) ||
                    FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_allocator))) ||
                    FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_allocator.Get(), nullptr, IID_PPV_ARGS(&m_list))) ||
                    FAILED(m_list->Close()) || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence))))
                {
                    error = "the decoder's command list could not be made";
                    return false;
                }
                m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                m_name = "NVIDIA Neural Texture Compression 0.10.1 (Int8 decoding on load, BC7 encoding on the GPU)";
                return m_event != nullptr;
            }

            const std::string& Name() const override { return m_name; }

            bool Prepare(bool bc7, std::string& error) override
            {
                if (!bc7)
                    return true;
                ntc::ComputePassDesc bc_pass, diff_pass;
                return MakeBcPasses(4, 4, bc_pass, diff_pass, error);
            }

            bool Decode(const void* data, size_t size, bool bc7, Rhi::NeuralTextureImage& out, std::string& error) override
            {
                ntc::IStream* stream = nullptr;
                ntc::Status s = m_context->OpenReadOnlyMemory(data, size, &stream);
                if (s != ntc::Status::Ok)
                {
                    error = NtcError("reading the file", s);
                    return false;
                }
                ntc::ITextureSetMetadata* metadata = nullptr;
                s = m_context->CreateTextureSetMetadataFromStream(stream, &metadata);
                bool ok = false;
                if (s != ntc::Status::Ok)
                    error = NtcError("the texture set's header", s);
                else
                {
                    out = {};
                    ok = Run(*metadata, data, size, bc7, out, error);
                    m_context->DestroyTextureSetMetadata(metadata);
                }
                m_context->CloseMemory(stream);
                return ok;
            }

        private:
            // The descriptor heap: the decode's table (latents, output), then the BC7 encoder's
            // (decoded texels, null mode buffer, blocks), then the difference pass's (decoded
            // texels, BC7 texture, result buffer).
            static constexpr UINT kDecodeTable = 0, kBcTable = 2, kDiffTable = 5, kDescriptors = 8;

            ComPtr<ID3D12Resource> MakeBuffer(uint64_t bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state,
                                              D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
            {
                D3D12_HEAP_PROPERTIES hp = {};
                hp.Type = heap;
                D3D12_RESOURCE_DESC rd = {};
                rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rd.Width = std::max<uint64_t>(bytes, 256);
                rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
                rd.SampleDesc.Count = 1;
                rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                rd.Flags = flags;
                ComPtr<ID3D12Resource> r;
                if (FAILED(m_device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, IID_PPV_ARGS(&r))))
                    return nullptr;
                return r;
            }

            bool Run(ntc::ITextureSetMetadata& metadata, const void* file, size_t file_size, bool want_bc7, Rhi::NeuralTextureImage& image,
                     std::string& error)
            {
                uint32_t& width = image.width;
                uint32_t& height = image.height;
                const ntc::TextureSetDesc& desc = metadata.GetDesc();
                if (metadata.GetTextureCount() < 1 || desc.width <= 0 || desc.height <= 0)
                {
                    error = "the texture set holds no texture";
                    return false;
                }
                int first_channel = 0, channels = 0;
                metadata.GetTexture(0)->GetChannels(first_channel, channels);
                width = uint32_t(desc.width);
                height = uint32_t(desc.height);

                // The weights: Int8 (the DP4a shader), never the CoopVec layouts.
                const ntc::InferenceWeightType weight_type = ntc::InferenceWeightType::GenericInt8;
                if (!metadata.IsInferenceWeightTypeSupported(weight_type))
                {
                    error = "the texture set has no Int8 weights (it was saved for CoopVec only)";
                    return false;
                }
                const void* weights = nullptr;
                size_t weights_size = 0, converted_size = 0;
                ntc::Status s = metadata.GetInferenceWeights(weight_type, &weights, &weights_size, &converted_size);
                if (s != ntc::Status::Ok)
                {
                    error = NtcError("the inference weights", s);
                    return false;
                }

                // The pass: mip 0 of the first texture, into one RGBA output, values as stored
                // (linear: the texels are the game's bytes, encoded as the game samples them).
                ntc::OutputTextureDesc out = {};
                out.descriptorIndex = 0;
                out.firstChannel = first_channel;
                out.numChannels = std::min(channels, 4);
                out.rgbColorSpace = out.alphaColorSpace = ntc::ColorSpace::Linear;
                out.ditherScale = 0.0f;               // no noise: the decoded texels are repeatable
                out.quantizationScale = 1.0f / 255.0f; // 8-bit output (ntc.h)
                ntc::MakeDecompressionComputePassParameters mp;
                mp.textureSetMetadata = &metadata;
                mp.weightType = weight_type;
                mp.mipLevel = 0;
                mp.pOutputTextures = &out;
                mp.numOutputTextures = 1;
                ntc::ComputePassDesc pass;
                s = m_context->MakeDecompressionComputePass(mp, &pass);
                if (s != ntc::Status::Ok)
                {
                    error = NtcError("the decompression pass", s);
                    return false;
                }
                if (!MakePipeline(m_root.Get(), pass, m_pipeline, m_shader, error))
                    return false;

                // BC7: the encoder over the whole texture, and the difference between its blocks and
                // the decode. Sizes that are not a multiple of 4 stay RGBA8.
                const bool bc7 = want_bc7 && width % 4 == 0 && height % 4 == 0;
                ntc::ComputePassDesc bc_pass, diff_pass;
                if (bc7 && !MakeBcPasses(width, height, bc_pass, diff_pass, error))
                    return false;

                // The latent texture: B4G4R4A4 array, every mip and layer from the file.
                const ntc::LatentTextureDesc ld = metadata.GetLatentTextureDesc();
                D3D12_HEAP_PROPERTIES def = {};
                def.Type = D3D12_HEAP_TYPE_DEFAULT;
                D3D12_RESOURCE_DESC td = {};
                td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                td.Width = uint64_t(ld.width);
                td.Height = uint32_t(ld.height);
                td.DepthOrArraySize = uint16_t(ld.arraySize);
                td.MipLevels = uint16_t(ld.mipLevels);
                td.Format = DXGI_FORMAT_B4G4R4A4_UNORM;
                td.SampleDesc.Count = 1;
                ComPtr<ID3D12Resource> latents;
                if (FAILED(m_device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                             IID_PPV_ARGS(&latents))))
                {
                    error = "the latent texture could not be made";
                    return false;
                }
                const uint32_t subresources = uint32_t(ld.mipLevels) * uint32_t(ld.arraySize);
                std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(subresources);
                std::vector<UINT> rows(subresources);
                std::vector<UINT64> row_bytes(subresources);
                UINT64 latent_upload_size = 0;
                m_device->GetCopyableFootprints(&td, 0, subresources, 0, footprints.data(), rows.data(), row_bytes.data(),
                                                &latent_upload_size);

                // The output texture and its readback.
                D3D12_RESOURCE_DESC od = {};
                od.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                od.Width = width;
                od.Height = height;
                od.DepthOrArraySize = od.MipLevels = 1;
                od.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                od.SampleDesc.Count = 1;
                od.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                ComPtr<ID3D12Resource> output;
                if (FAILED(m_device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &od, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                             nullptr, IID_PPV_ARGS(&output))))
                {
                    error = "the output texture could not be made";
                    return false;
                }
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT out_fp = {};
                UINT64 readback_size = 0;
                m_device->GetCopyableFootprints(&od, 0, 1, 0, &out_fp, nullptr, nullptr, &readback_size);

                // BC7: the blocks (one 128-bit texel each), their readback, the BC7 texture they are
                // copied into, and the difference pass's result buffer (4 uint64, cleared) and readback.
                ComPtr<ID3D12Resource> blocks, bc7_texture, diff, diff_readback, blocks_readback;
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT blocks_fp = {};
                UINT64 blocks_readback_size = 0;
                if (bc7)
                {
                    D3D12_RESOURCE_DESC bd = od;
                    bd.Width = width / 4;
                    bd.Height = height / 4;
                    bd.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                    D3D12_RESOURCE_DESC cd = od;
                    cd.Format = DXGI_FORMAT_BC7_UNORM;
                    cd.Flags = D3D12_RESOURCE_FLAG_NONE;
                    if (FAILED(m_device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                                 nullptr, IID_PPV_ARGS(&blocks))) ||
                        FAILED(m_device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &cd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                 IID_PPV_ARGS(&bc7_texture))))
                    {
                        error = "the BC7 textures could not be made";
                        return false;
                    }
                    m_device->GetCopyableFootprints(&bd, 0, 1, 0, &blocks_fp, nullptr, nullptr, &blocks_readback_size);
                    blocks_readback = MakeBuffer(blocks_readback_size, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COMMON);
                    diff = MakeBuffer(kDiffBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON,
                                      D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    diff_readback = MakeBuffer(kDiffBytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COMMON);
                    if (blocks_readback == nullptr || diff == nullptr || diff_readback == nullptr)
                    {
                        error = "the BC7 buffers could not be made";
                        return false;
                    }
                }

                // One upload buffer: constants, weights, latents (each 512-byte aligned); with BC7,
                // then the encoder's and the difference pass's constants and the zeros that clear
                // the difference result.
                const uint64_t cb_size = (pass.constantBufferSize + 255) & ~uint64_t(255);
                const uint64_t weights_offset = (cb_size + 511) & ~uint64_t(511);
                const uint64_t latents_offset = (weights_offset + weights_size + 511) & ~uint64_t(511);
                const uint64_t bc_cb_offset = (latents_offset + latent_upload_size + 511) & ~uint64_t(511);
                const uint64_t diff_cb_offset = (bc_cb_offset + bc_pass.constantBufferSize + 255) & ~uint64_t(255);
                const uint64_t zeros_offset = (diff_cb_offset + diff_pass.constantBufferSize + 255) & ~uint64_t(255);
                const uint64_t upload_size = bc7 ? zeros_offset + kDiffBytes : latents_offset + latent_upload_size;
                ComPtr<ID3D12Resource> upload = MakeBuffer(upload_size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
                // Buffers start in COMMON (D3D12 ignores other initial states for buffers); the copy
                // into the weights promotes them to COPY_DEST.
                ComPtr<ID3D12Resource> weight_buffer = MakeBuffer(weights_size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
                ComPtr<ID3D12Resource> readback = MakeBuffer(readback_size, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COMMON);
                uint8_t* mapped = nullptr;
                if (upload == nullptr || weight_buffer == nullptr || readback == nullptr ||
                    FAILED(upload->Map(0, nullptr, reinterpret_cast<void**>(&mapped))))
                {
                    error = "the decoder's buffers could not be made";
                    return false;
                }
                std::memcpy(mapped, pass.constantBufferData, pass.constantBufferSize);
                std::memcpy(mapped + weights_offset, weights, weights_size);
                if (bc7)
                {
                    std::memcpy(mapped + bc_cb_offset, bc_pass.constantBufferData, bc_pass.constantBufferSize);
                    std::memcpy(mapped + diff_cb_offset, diff_pass.constantBufferData, diff_pass.constantBufferSize);
                    std::memset(mapped + zeros_offset, 0, kDiffBytes);
                }
                const uint8_t* bytes = static_cast<const uint8_t*>(file);
                std::vector<uint8_t> unpacked;
                for (int mip = 0; mip < ld.mipLevels && error.empty(); mip++)
                    for (int layer = 0; layer < ld.arraySize; layer++)
                    {
                        ntc::LatentTextureFootprint fp;
                        s = metadata.GetLatentTextureFootprint(mip, layer, fp);
                        if (s != ntc::Status::Ok)
                        {
                            error = NtcError("a latent footprint", s);
                            break;
                        }
                        const uint64_t at = fp.buffer.rangeInStream.offset, n = fp.buffer.rangeInStream.size;
                        if (at + n > file_size)
                        {
                            error = "the file is shorter than its latents";
                            break;
                        }
                        const uint8_t* src = bytes + at;
                        if (fp.buffer.compressionType != ntc::CompressionType::None)
                        {
                            unpacked.resize(size_t(fp.buffer.uncompressedSize));
                            s = m_context->DecompressBuffer(fp.buffer.compressionType, src, size_t(n), unpacked.data(), unpacked.size(),
                                                            fp.buffer.uncompressedCrc32);
                            if (s != ntc::Status::Ok)
                            {
                                error = NtcError("unpacking the latents (GDeflate)", s);
                                break;
                            }
                            src = unpacked.data();
                        }
                        const uint32_t sub = uint32_t(mip) + uint32_t(layer) * uint32_t(ld.mipLevels);
                        const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& f = footprints[sub];
                        const size_t copy = std::min<size_t>(size_t(fp.rowPitch), size_t(row_bytes[sub]));
                        for (UINT y = 0; y < rows[sub]; y++)
                            std::memcpy(mapped + latents_offset + f.Offset + uint64_t(y) * f.Footprint.RowPitch, src + y * fp.rowPitch, copy);
                    }
                upload->Unmap(0, nullptr);
                if (!error.empty())
                    return false;

                // Views.
                const UINT inc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                D3D12_CPU_DESCRIPTOR_HANDLE cpu = m_heap->GetCPUDescriptorHandleForHeapStart();
                D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
                sv.Format = DXGI_FORMAT_B4G4R4A4_UNORM;
                sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                sv.Texture2DArray.MipLevels = UINT(ld.mipLevels);
                sv.Texture2DArray.ArraySize = UINT(ld.arraySize);
                m_device->CreateShaderResourceView(latents.Get(), &sv, cpu);
                cpu.ptr += inc;
                D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
                uv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                m_device->CreateUnorderedAccessView(output.Get(), nullptr, &uv, cpu);
                if (bc7)
                {
                    auto at = [&](UINT slot) {
                        D3D12_CPU_DESCRIPTOR_HANDLE h = m_heap->GetCPUDescriptorHandleForHeapStart();
                        h.ptr += SIZE_T(slot) * inc;
                        return h;
                    };
                    D3D12_SHADER_RESOURCE_VIEW_DESC tex = {};
                    tex.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    tex.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    tex.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    tex.Texture2D.MipLevels = 1;
                    m_device->CreateShaderResourceView(output.Get(), &tex, at(kBcTable));
                    m_device->CreateShaderResourceView(output.Get(), &tex, at(kDiffTable));
                    D3D12_SHADER_RESOURCE_VIEW_DESC raw = {};
                    raw.Format = DXGI_FORMAT_R32_TYPELESS;
                    raw.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                    raw.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    raw.Buffer.NumElements = 1;
                    raw.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
                    m_device->CreateShaderResourceView(nullptr, &raw, at(kBcTable + 1));
                    D3D12_UNORDERED_ACCESS_VIEW_DESC bu = {};
                    bu.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                    bu.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    m_device->CreateUnorderedAccessView(blocks.Get(), nullptr, &bu, at(kBcTable + 2));
                    tex.Format = DXGI_FORMAT_BC7_UNORM;
                    m_device->CreateShaderResourceView(bc7_texture.Get(), &tex, at(kDiffTable + 1));
                    D3D12_UNORDERED_ACCESS_VIEW_DESC du = {};
                    du.Format = DXGI_FORMAT_R32_TYPELESS;
                    du.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                    du.Buffer.NumElements = kDiffBytes / 4;
                    du.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
                    m_device->CreateUnorderedAccessView(diff.Get(), nullptr, &du, at(kDiffTable + 2));
                }

                // Record: uploads, the decode, the readback.
                m_allocator->Reset();
                m_list->Reset(m_allocator.Get(), nullptr);
                m_list->CopyBufferRegion(weight_buffer.Get(), 0, upload.Get(), weights_offset, weights_size);
                for (uint32_t sub = 0; sub < subresources; sub++)
                {
                    D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
                    dst.pResource = latents.Get();
                    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dst.SubresourceIndex = sub;
                    src.pResource = upload.Get();
                    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    src.PlacedFootprint = footprints[sub];
                    src.PlacedFootprint.Offset += latents_offset;
                    m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                }
                const D3D12_RESOURCE_BARRIER to_read[2] = {
                    Transition(latents.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                    Transition(weight_buffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
                m_list->ResourceBarrier(2, to_read);
                ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
                m_list->SetDescriptorHeaps(1, heaps);
                m_list->SetComputeRootSignature(m_root.Get());
                m_list->SetPipelineState(m_pipeline.Get());
                m_list->SetComputeRootConstantBufferView(0, upload->GetGPUVirtualAddress());
                m_list->SetComputeRootShaderResourceView(1, weight_buffer->GetGPUVirtualAddress());
                m_list->SetComputeRootDescriptorTable(2, m_heap->GetGPUDescriptorHandleForHeapStart());
                // PIX marker: metadata 0 and a UTF-16 string, as d3d12_device.cpp's PIXBeginEvent.
                static const wchar_t kMarker[] = L"NTC: decode texture set (Int8)";
                m_list->BeginEvent(0, kMarker, sizeof(kMarker));
                m_list->Dispatch(UINT(pass.dispatchWidth), UINT(pass.dispatchHeight), 1);
                m_list->EndEvent();
                auto copy_texture = [&](ID3D12Resource* from, ID3D12Resource* to, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT* to_fp) {
                    D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
                    dst.pResource = to;
                    if (to_fp != nullptr)
                    {
                        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                        dst.PlacedFootprint = *to_fp;
                    }
                    else
                        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    src.pResource = from;
                    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                };
                if (!bc7)
                {
                    const D3D12_RESOURCE_BARRIER to_copy =
                        Transition(output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    m_list->ResourceBarrier(1, &to_copy);
                    copy_texture(output.Get(), readback.Get(), &out_fp);
                }
                else
                {
                    auto table = [&](UINT slot) {
                        D3D12_GPU_DESCRIPTOR_HANDLE h = m_heap->GetGPUDescriptorHandleForHeapStart();
                        h.ptr += uint64_t(slot) * inc;
                        return h;
                    };
                    // The encoder reads the decoded texels.
                    const D3D12_RESOURCE_BARRIER to_encode =
                        Transition(output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    m_list->ResourceBarrier(1, &to_encode);
                    m_list->SetComputeRootSignature(m_bc_root.Get());
                    m_list->SetPipelineState(m_bc_pipeline.Get());
                    m_list->SetComputeRootConstantBufferView(0, upload->GetGPUVirtualAddress() + bc_cb_offset);
                    m_list->SetComputeRootDescriptorTable(1, table(kBcTable));
                    static const wchar_t kEncode[] = L"NTC: encode BC7";
                    m_list->BeginEvent(0, kEncode, sizeof(kEncode));
                    m_list->Dispatch(UINT(bc_pass.dispatchWidth), UINT(bc_pass.dispatchHeight), 1);
                    m_list->EndEvent();
                    // The blocks to the readback and into the BC7 texture (a 128-bit texel per
                    // block: a copy D3D12 allows between the two formats); the result cleared.
                    const D3D12_RESOURCE_BARRIER to_copy =
                        Transition(blocks.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    m_list->ResourceBarrier(1, &to_copy);
                    copy_texture(blocks.Get(), blocks_readback.Get(), &blocks_fp);
                    copy_texture(blocks.Get(), bc7_texture.Get(), nullptr);
                    m_list->CopyBufferRegion(diff.Get(), 0, upload.Get(), zeros_offset, kDiffBytes);
                    const D3D12_RESOURCE_BARRIER to_compare[2] = {
                        Transition(bc7_texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        Transition(diff.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
                    m_list->ResourceBarrier(2, to_compare);
                    m_list->SetPipelineState(m_diff_pipeline.Get());
                    m_list->SetComputeRootConstantBufferView(0, upload->GetGPUVirtualAddress() + diff_cb_offset);
                    m_list->SetComputeRootDescriptorTable(1, table(kDiffTable));
                    static const wchar_t kCompare[] = L"NTC: BC7 against the decode";
                    m_list->BeginEvent(0, kCompare, sizeof(kCompare));
                    m_list->Dispatch(UINT(diff_pass.dispatchWidth), UINT(diff_pass.dispatchHeight), 1);
                    m_list->EndEvent();
                    const D3D12_RESOURCE_BARRIER to_read_diff =
                        Transition(diff.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    m_list->ResourceBarrier(1, &to_read_diff);
                    m_list->CopyBufferRegion(diff_readback.Get(), 0, diff.Get(), 0, kDiffBytes);
                }
                if (FAILED(m_list->Close()))
                {
                    error = "the decoder's command list did not close";
                    return false;
                }
                ID3D12CommandList* lists[] = {m_list.Get()};
                m_queue->ExecuteCommandLists(1, lists);
                m_queue->Signal(m_fence.Get(), ++m_fence_value);
                if (m_fence->GetCompletedValue() < m_fence_value)
                {
                    m_fence->SetEventOnCompletion(m_fence_value, m_event);
                    WaitForSingleObject(m_event, INFINITE);
                }

                // The texels (RGBA8 rows) or the blocks (rows of 16-byte BC7 blocks).
                ID3D12Resource* source = bc7 ? blocks_readback.Get() : readback.Get();
                const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& fp = bc7 ? blocks_fp : out_fp;
                const uint32_t rows_out = bc7 ? height / 4 : height;
                const size_t row_size = bc7 ? size_t(width / 4) * 16 : size_t(width) * 4;
                const uint8_t* texels = nullptr;
                D3D12_RANGE read = {0, SIZE_T(bc7 ? blocks_readback_size : readback_size)};
                if (FAILED(source->Map(0, &read, reinterpret_cast<void**>(const_cast<uint8_t**>(&texels)))))
                {
                    error = "the decoded texels could not be read back";
                    return false;
                }
                image.texels.resize(row_size * rows_out);
                for (uint32_t y = 0; y < rows_out; y++)
                    std::memcpy(image.texels.data() + y * row_size, texels + fp.Offset + uint64_t(y) * fp.Footprint.RowPitch, row_size);
                D3D12_RANGE none = {0, 0};
                source->Unmap(0, &none);
                image.bc7 = bc7;
                if (bc7)
                {
                    // Per-channel mean squared error (16.48 fixed point); PSNR over the colour channels.
                    const uint64_t* mse = nullptr;
                    D3D12_RANGE diff_read = {0, kDiffBytes};
                    if (FAILED(diff_readback->Map(0, &diff_read, reinterpret_cast<void**>(const_cast<uint64_t**>(&mse)))))
                    {
                        error = "the BC7 difference could not be read back";
                        return false;
                    }
                    const double rgb = (ntc::DecodeImageDifferenceResult(mse[0]) + ntc::DecodeImageDifferenceResult(mse[1]) +
                                        ntc::DecodeImageDifferenceResult(mse[2])) / 3.0;
                    diff_readback->Unmap(0, &none);
                    image.bc7_psnr = rgb > 0.0 ? 10.0 * std::log10(1.0 / rgb) : 99.0;
                }
                return true;
            }

            // The BC7 encoder's and the difference pass's descriptions for a width x height
            // texture, and their pipelines.
            bool MakeBcPasses(uint32_t width, uint32_t height, ntc::ComputePassDesc& bc_pass, ntc::ComputePassDesc& diff_pass,
                              std::string& error)
            {
                ntc::MakeBlockCompressionComputePassParameters bp;
                bp.srcRect.width = int(width);
                bp.srcRect.height = int(height);
                bp.dstFormat = ntc::BlockCompressedFormat::BC7;
                ntc::Status s = m_context->MakeBlockCompressionComputePass(bp, &bc_pass);
                if (s != ntc::Status::Ok)
                {
                    error = NtcError("the BC7 encoding pass", s);
                    return false;
                }
                ntc::MakeImageDifferenceComputePassParameters dp;
                dp.extent = bp.srcRect;
                s = m_context->MakeImageDifferenceComputePass(dp, &diff_pass);
                if (s != ntc::Status::Ok)
                {
                    error = NtcError("the image difference pass", s);
                    return false;
                }
                return MakePipeline(m_bc_root.Get(), bc_pass, m_bc_pipeline, m_bc_shader, error) &&
                       MakePipeline(m_bc_root.Get(), diff_pass, m_diff_pipeline, m_diff_shader, error);
            }

            // A pipeline for one of LibNTC's shaders, kept while the pass gives the same shader.
            bool MakePipeline(ID3D12RootSignature* root, const ntc::ComputePassDesc& pass, ComPtr<ID3D12PipelineState>& pipeline,
                              const void*& shader, std::string& error)
            {
                if (pipeline != nullptr && pass.computeShader == shader)
                    return true;
                D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
                pd.pRootSignature = root;
                pd.CS.pShaderBytecode = pass.computeShader;
                pd.CS.BytecodeLength = pass.computeShaderSize;
                pipeline.Reset();
                if (pass.computeShader == nullptr || FAILED(m_device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pipeline))))
                {
                    error = "a LibNTC shader did not make a pipeline";
                    return false;
                }
                shader = pass.computeShader;
                return true;
            }

            static constexpr uint32_t kDiffBytes = 32; // the difference pass's result: 4 uint64

            ID3D12Device* m_device = nullptr;
            ID3D12CommandQueue* m_queue = nullptr;
            ntc::IContext* m_context = nullptr;
            ComPtr<ID3D12RootSignature> m_root;
            ComPtr<ID3D12PipelineState> m_pipeline;
            const void* m_shader = nullptr;
            ComPtr<ID3D12RootSignature> m_bc_root;
            ComPtr<ID3D12PipelineState> m_bc_pipeline, m_diff_pipeline;
            const void* m_bc_shader = nullptr;
            const void* m_diff_shader = nullptr;
            ComPtr<ID3D12DescriptorHeap> m_heap;
            ComPtr<ID3D12CommandAllocator> m_allocator;
            ComPtr<ID3D12GraphicsCommandList> m_list;
            ComPtr<ID3D12Fence> m_fence;
            uint64_t m_fence_value = 0;
            HANDLE m_event = nullptr;
            std::string m_name;
        };
    }

    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error)
    {
        // libntc.dll is delay-loaded: check that it is there before the first call into it.
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const std::filesystem::path dll = std::filesystem::path(exe).parent_path() / L"libntc.dll";
        HMODULE module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (module == nullptr)
        {
            error = "libntc.dll is not next to the executable";
            return nullptr;
        }
        auto decoder = std::make_unique<NtcDecoder>();
        if (!decoder->Init(device, queue, error))
            return nullptr;
        return decoder;
    }
#else
    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error)
    {
        (void)device, (void)queue;
        error = "this build has no LibNTC (run tools/fetch_sdks.py and configure again)";
        return nullptr;
    }
#endif
}

// NVIDIA Neural Texture Compression (LibNTC 0.10.1) in the Vulkan backend: inference on load
// (vulkan_ntc.h, Rhi::Device::DecodeNeuralTexture; docs/phase5-rt.md "Neural Texture
// Compression" and Phase 5 milestone 24). The port of d3d12_ntc.cpp: the same work, the same
// passes, in Vulkan objects.
//
// LibNTC (runtime/thirdparty/ntc; NVIDIA RTX SDKs License) is built by runtime/CMakeLists.txt
// with its Vulkan part on, into the libntc.dll the D3D12 backend uses (delay-loaded). It
// describes the work and hands over its SPIR-V: this file makes the latent image, the weight
// buffer and the output image, runs the Int8 decoder (DP4a: SPV_KHR_integer_dot_product) on the
// device's queue through the device's own one-off submit, waits, and reads the texels back.
//
// The decoder's output is an RGBA32F storage image: DXC types LibNTC's RWTexture2D<float4> as
// Rgba32f, so that is the format the image must have. A blit then turns it into RGBA8 (the
// shader has quantized it to 1/255: quantizationScale), which is what D3D12's decoder writes
// through its RGBA8 view, and what the BC7 encoder, the difference pass and the readback use.
//
// With BC7 the same commands then run LibNTC's BC7 encoder on the decoded texels and read the
// blocks back, copy them into a BC7 image, and run the image difference pass against the decode
// for the quality the log reports, as on D3D12.

#include "vulkan_ntc.h"

#include "log.h"

#if defined(DOWNPOUR_HAS_NTC)
#include <libntc/ntc.h>
#include <libntc/shaders/Bindings.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>
#endif

namespace Rhi::Vulkan
{
#if defined(DOWNPOUR_HAS_NTC)
    namespace
    {
        std::string NtcError(const char* what, ntc::Status s)
        {
            const char* detail = ntc::GetLastErrorMessage();
            return std::string(what) + ": " + ntc::StatusToString(s) + (detail != nullptr && *detail ? std::string(" (") + detail + ")" : "");
        }

        // A buffer or an image with its allocation, freed with the decode.
        struct Buffer
        {
            VmaAllocator allocator = VK_NULL_HANDLE;
            VkBuffer buffer = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            void* mapped = nullptr;
            Buffer() = default;
            Buffer(const Buffer&) = delete;
            Buffer& operator=(const Buffer&) = delete;
            ~Buffer()
            {
                if (buffer != VK_NULL_HANDLE)
                    vmaDestroyBuffer(allocator, buffer, allocation);
            }
        };
        struct Image
        {
            VmaAllocator allocator = VK_NULL_HANDLE;
            VkDevice device = VK_NULL_HANDLE;
            VkImage image = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            Image() = default;
            Image(const Image&) = delete;
            Image& operator=(const Image&) = delete;
            ~Image()
            {
                if (view != VK_NULL_HANDLE)
                    vkDestroyImageView(device, view, nullptr);
                if (image != VK_NULL_HANDLE)
                    vmaDestroyImage(allocator, image, allocation);
            }
        };

        // One barrier, Vulkan 1.3 synchronization2.
        void ImageBarrier(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                          VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access)
        {
            VkImageMemoryBarrier2 b = VkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
            b.srcStageMask = src_stage;
            b.srcAccessMask = src_access;
            b.dstStageMask = dst_stage;
            b.dstAccessMask = dst_access;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
            VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            di.imageMemoryBarrierCount = 1;
            di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cb, &di);
        }
        void MemoryBarrier(VkCommandBuffer cb, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                           VkAccessFlags2 dst_access)
        {
            VkMemoryBarrier2 b = VkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            b.srcStageMask = src_stage;
            b.srcAccessMask = src_access;
            b.dstStageMask = dst_stage;
            b.dstAccessMask = dst_access;
            VkDependencyInfo di = VkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            di.memoryBarrierCount = 1;
            di.pMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cb, &di);
        }

        // A debug label (RenderDoc / Nsight), as the device's markers.
        struct Label
        {
            VkCommandBuffer cb;
            Label(VkCommandBuffer c, const char* name) : cb(c)
            {
                if (vkCmdBeginDebugUtilsLabelEXT == nullptr)
                    return;
                VkDebugUtilsLabelEXT label = VkStruct<VkDebugUtilsLabelEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
                label.pLabelName = name;
                vkCmdBeginDebugUtilsLabelEXT(cb, &label);
            }
            ~Label()
            {
                if (vkCmdEndDebugUtilsLabelEXT != nullptr)
                    vkCmdEndDebugUtilsLabelEXT(cb);
            }
        };

        class NtcDecoder final : public NeuralTextureDecoder
        {
        public:
            ~NtcDecoder() override
            {
                for (VkPipeline p : {m_pipeline, m_bc_pipeline, m_diff_pipeline})
                    if (p != VK_NULL_HANDLE)
                        vkDestroyPipeline(m_device, p, nullptr);
                for (VkPipelineLayout l : {m_layout, m_bc_layout, m_diff_layout})
                    if (l != VK_NULL_HANDLE)
                        vkDestroyPipelineLayout(m_device, l, nullptr);
                for (VkDescriptorSetLayout l : {m_set_in, m_set_out, m_bc_set, m_diff_set})
                    if (l != VK_NULL_HANDLE)
                        vkDestroyDescriptorSetLayout(m_device, l, nullptr);
                if (m_pool != VK_NULL_HANDLE)
                    vkDestroyDescriptorPool(m_device, m_pool, nullptr);
                if (m_sampler != VK_NULL_HANDLE)
                    vkDestroySampler(m_device, m_sampler, nullptr);
                if (m_context != nullptr)
                    ntc::DestroyContext(m_context);
            }

            bool Init(const DeviceInfo& info, VmaAllocator allocator, RunCommands run, std::string& error)
            {
                m_device = info.device;
                m_allocator = allocator;
                m_run = std::move(run);
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(info.adapter, &props);
                m_ubo_align = std::max<VkDeviceSize>(props.limits.minUniformBufferOffsetAlignment, 256);
                m_ssbo_align = std::max<VkDeviceSize>(props.limits.minStorageBufferOffsetAlignment, 512);
                ntc::ContextParameters params;
                params.graphicsApi = ntc::GraphicsAPI::Vulkan;
                params.vkInstance = info.instance;
                params.vkPhysicalDevice = info.adapter;
                params.vkDevice = info.device;
                params.enableCooperativeVector = false; // the Int8 (DP4a) shader only, as on D3D12
                const ntc::Status s = ntc::CreateContext(&m_context, params);
                // CudaUnavailable: no CUDA device (not NVIDIA); decoding on Vulkan still works.
                if (s != ntc::Status::Ok && s != ntc::Status::CudaUnavailable)
                {
                    error = NtcError("LibNTC context", s);
                    m_context = nullptr;
                    return false;
                }

                // Bindings.h. The decoder: set 0 = b0, t1 (latents), t2 (weights), s3 (bilinear
                // wrap); set 1 = u0 (the outputs, a runtime array of one).
                const VkDescriptorSetLayoutBinding in[] = {
                    {NTC_BINDING_DECOMPRESSION_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_DECOMPRESSION_LATENT_TEXTURE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_DECOMPRESSION_WEIGHT_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_DECOMPRESSION_LATENT_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
                const VkDescriptorSetLayoutBinding out[] = {
                    {NTC_BINDING_DECOMPRESSION_OUTPUT_TEXTURES, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
                // The BC7 encoder: b0, t1 (the decoded texels), u3 (the blocks); its t2 (the mode
                // buffer) is not in the shader (USE_MODE_BUFFER 0).
                const VkDescriptorSetLayoutBinding bc[] = {
                    {NTC_BINDING_BC_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_BC_INPUT_TEXTURE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_BC_OUTPUT_TEXTURE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
                // The image difference: b0, t1 (the decode), t2 (the BC7 image), u3 (the result).
                const VkDescriptorSetLayoutBinding diff[] = {
                    {NTC_BINDING_IMAGE_DIFF_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_A, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_B, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                    {NTC_BINDING_IMAGE_DIFF_OUTPUT_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
                auto set_layout = [&](const VkDescriptorSetLayoutBinding* b, uint32_t n, VkDescriptorSetLayout& layout) {
                    VkDescriptorSetLayoutCreateInfo ci = VkStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
                    ci.bindingCount = n;
                    ci.pBindings = b;
                    return vkCreateDescriptorSetLayout(m_device, &ci, nullptr, &layout) == VK_SUCCESS;
                };
                auto pipeline_layout = [&](const VkDescriptorSetLayout* sets, uint32_t n, VkPipelineLayout& layout) {
                    VkPipelineLayoutCreateInfo ci = VkStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
                    ci.setLayoutCount = n;
                    ci.pSetLayouts = sets;
                    return vkCreatePipelineLayout(m_device, &ci, nullptr, &layout) == VK_SUCCESS;
                };
                if (!set_layout(in, 4, m_set_in) || !set_layout(out, 1, m_set_out) || !set_layout(bc, 3, m_bc_set) ||
                    !set_layout(diff, 4, m_diff_set))
                {
                    error = "the decoder's descriptor set layouts could not be made";
                    return false;
                }
                const VkDescriptorSetLayout sets[2] = {m_set_in, m_set_out};
                if (!pipeline_layout(sets, 2, m_layout) || !pipeline_layout(&m_bc_set, 1, m_bc_layout) ||
                    !pipeline_layout(&m_diff_set, 1, m_diff_layout))
                {
                    error = "the decoder's pipeline layouts could not be made";
                    return false;
                }
                // One decode at a time: its four sets, made again from a reset pool each decode.
                const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3},
                                                      {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4},
                                                      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
                                                      {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
                                                      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
                VkDescriptorPoolCreateInfo pi = VkStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
                pi.maxSets = 4;
                pi.poolSizeCount = uint32_t(std::size(sizes));
                pi.pPoolSizes = sizes;
                VkSamplerCreateInfo si = VkStruct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
                si.magFilter = si.minFilter = VK_FILTER_LINEAR;
                si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
                si.maxLod = VK_LOD_CLAMP_NONE;
                if (vkCreateDescriptorPool(m_device, &pi, nullptr, &m_pool) != VK_SUCCESS ||
                    vkCreateSampler(m_device, &si, nullptr, &m_sampler) != VK_SUCCESS)
                {
                    error = "the decoder's descriptor pool or sampler could not be made";
                    return false;
                }
                m_name = "NVIDIA Neural Texture Compression 0.10.1 on Vulkan (Int8 decoding on load, BC7 encoding on the GPU)";
                return true;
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
            static constexpr uint32_t kDiffBytes = 32; // the difference pass's result: 4 uint64

            static VkDeviceSize Align(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

            bool MakeBuffer(Buffer& b, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host, bool read_back)
            {
                b.allocator = m_allocator;
                VkBufferCreateInfo bi = VkStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
                bi.size = std::max<VkDeviceSize>(bytes, 256);
                bi.usage = usage;
                VmaAllocationCreateInfo ai{};
                ai.usage = VMA_MEMORY_USAGE_AUTO;
                if (host)
                    ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | (read_back ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                                             : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
                VmaAllocationInfo info{};
                if (vmaCreateBuffer(m_allocator, &bi, &ai, &b.buffer, &b.allocation, &info) != VK_SUCCESS)
                    return false;
                b.mapped = info.pMappedData;
                return !host || b.mapped != nullptr;
            }

            bool MakeImage(Image& im, VkFormat format, uint32_t width, uint32_t height, uint32_t mips, uint32_t layers, VkImageUsageFlags usage,
                           VkImageViewType view_type)
            {
                im.allocator = m_allocator;
                im.device = m_device;
                VkImageCreateInfo ci = VkStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
                ci.imageType = VK_IMAGE_TYPE_2D;
                ci.format = format;
                ci.extent = {width, height, 1};
                ci.mipLevels = mips;
                ci.arrayLayers = layers;
                ci.samples = VK_SAMPLE_COUNT_1_BIT;
                ci.tiling = VK_IMAGE_TILING_OPTIMAL;
                ci.usage = usage;
                ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                VmaAllocationCreateInfo ai{};
                ai.usage = VMA_MEMORY_USAGE_AUTO;
                if (vmaCreateImage(m_allocator, &ci, &ai, &im.image, &im.allocation, nullptr) != VK_SUCCESS)
                    return false;
                VkImageViewCreateInfo vi = VkStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
                vi.image = im.image;
                vi.viewType = view_type;
                vi.format = format;
                vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, layers};
                return vkCreateImageView(m_device, &vi, nullptr, &im.view) == VK_SUCCESS;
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
                // (linear), quantized to 8 bits, no dither: as d3d12_ntc.cpp.
                ntc::OutputTextureDesc out = {};
                out.descriptorIndex = 0;
                out.firstChannel = first_channel;
                out.numChannels = std::min(channels, 4);
                out.rgbColorSpace = out.alphaColorSpace = ntc::ColorSpace::Linear;
                out.ditherScale = 0.0f;
                out.quantizationScale = 1.0f / 255.0f;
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
                if (!MakePipeline(m_layout, pass, m_pipeline, m_shader, error))
                    return false;

                const bool bc7 = want_bc7 && width % 4 == 0 && height % 4 == 0;
                ntc::ComputePassDesc bc_pass, diff_pass;
                if (bc7 && !MakeBcPasses(width, height, bc_pass, diff_pass, error))
                    return false;

                // The latent image: A4R4G4B4 (the Vulkan name of D3D12's B4G4R4A4), every mip and
                // layer from the file.
                const ntc::LatentTextureDesc ld = metadata.GetLatentTextureDesc();
                const uint32_t mips = uint32_t(ld.mipLevels), layers = uint32_t(ld.arraySize);
                Image latents, output, output8, blocks, bc7_image;
                if (!MakeImage(latents, VK_FORMAT_A4R4G4B4_UNORM_PACK16, uint32_t(ld.width), uint32_t(ld.height), mips, layers,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D_ARRAY) ||
                    !MakeImage(output, VK_FORMAT_R32G32B32A32_SFLOAT, width, height, 1, 1,
                               VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D) ||
                    !MakeImage(output8, VK_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D))
                {
                    error = "the latent or output image could not be made";
                    return false;
                }
                if (bc7 && (!MakeImage(blocks, VK_FORMAT_R32G32B32A32_UINT, width / 4, height / 4, 1, 1,
                                       VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D) ||
                            !MakeImage(bc7_image, VK_FORMAT_BC7_UNORM_BLOCK, width, height, 1, 1,
                                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D)))
                {
                    error = "the BC7 images could not be made";
                    return false;
                }

                // One host buffer: constants, weights, latents (tightly packed rows, each
                // subresource 16-byte aligned); with BC7, the encoder's and the difference pass's
                // constants.
                std::vector<VkBufferImageCopy> latent_copies;
                VkDeviceSize latent_bytes = 0;
                for (uint32_t layer = 0; layer < layers; layer++)
                    for (uint32_t mip = 0; mip < mips; mip++)
                    {
                        const uint32_t w = std::max(uint32_t(ld.width) >> mip, 1u), h = std::max(uint32_t(ld.height) >> mip, 1u);
                        VkBufferImageCopy c{};
                        c.bufferOffset = latent_bytes;
                        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
                        c.imageExtent = {w, h, 1};
                        latent_copies.push_back(c);
                        latent_bytes = Align(latent_bytes + VkDeviceSize(w) * h * 2, 16);
                    }
                const VkDeviceSize weights_offset = Align(pass.constantBufferSize, m_ssbo_align);
                const VkDeviceSize latents_offset = Align(weights_offset + weights_size, 512);
                const VkDeviceSize bc_cb_offset = Align(latents_offset + latent_bytes, m_ubo_align);
                const VkDeviceSize diff_cb_offset = Align(bc_cb_offset + bc_pass.constantBufferSize, m_ubo_align);
                const VkDeviceSize upload_size = bc7 ? diff_cb_offset + diff_pass.constantBufferSize : latents_offset + latent_bytes;
                Buffer upload, readback, diff;
                const VkDeviceSize texel_bytes = VkDeviceSize(width) * height * 4; // RGBA8
                const VkDeviceSize block_bytes = bc7 ? VkDeviceSize(width / 4) * (height / 4) * 16 : 0;
                if (!MakeBuffer(upload, upload_size,
                                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true,
                                false) ||
                    !MakeBuffer(readback, bc7 ? block_bytes : texel_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                true, true) ||
                    (bc7 && !MakeBuffer(diff, kDiffBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true)))
                {
                    error = "the decoder's buffers could not be made";
                    return false;
                }
                uint8_t* mapped = static_cast<uint8_t*>(upload.mapped);
                std::memcpy(mapped, pass.constantBufferData, pass.constantBufferSize);
                std::memcpy(mapped + weights_offset, weights, weights_size);
                if (bc7)
                {
                    std::memcpy(mapped + bc_cb_offset, bc_pass.constantBufferData, bc_pass.constantBufferSize);
                    std::memcpy(mapped + diff_cb_offset, diff_pass.constantBufferData, diff_pass.constantBufferSize);
                }
                const uint8_t* bytes = static_cast<const uint8_t*>(file);
                std::vector<uint8_t> unpacked;
                size_t copy_index = 0;
                for (int layer = 0; layer < ld.arraySize && error.empty(); layer++)
                    for (int mip = 0; mip < ld.mipLevels; mip++, copy_index++)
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
                        const VkBufferImageCopy& c = latent_copies[copy_index];
                        const size_t row = size_t(c.imageExtent.width) * 2;
                        const size_t copy = std::min<size_t>(size_t(fp.rowPitch), row);
                        for (uint32_t y = 0; y < c.imageExtent.height; y++)
                            std::memcpy(mapped + latents_offset + c.bufferOffset + y * row, src + y * fp.rowPitch, copy);
                    }
                if (!error.empty())
                    return false;
                for (VkBufferImageCopy& c : latent_copies)
                    c.bufferOffset += latents_offset;
                vmaFlushAllocation(m_allocator, upload.allocation, 0, VK_WHOLE_SIZE);

                // Descriptor sets.
                vkResetDescriptorPool(m_device, m_pool, 0);
                VkDescriptorSet sets[4] = {};
                const VkDescriptorSetLayout layouts[4] = {m_set_in, m_set_out, m_bc_set, m_diff_set};
                VkDescriptorSetAllocateInfo dai = VkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
                dai.descriptorPool = m_pool;
                dai.descriptorSetCount = bc7 ? 4 : 2;
                dai.pSetLayouts = layouts;
                if (vkAllocateDescriptorSets(m_device, &dai, sets) != VK_SUCCESS)
                {
                    error = "the decoder's descriptor sets could not be made";
                    return false;
                }
                std::vector<VkWriteDescriptorSet> writes;
                std::vector<VkDescriptorBufferInfo> buffer_infos;
                std::vector<VkDescriptorImageInfo> image_infos;
                buffer_infos.reserve(8);
                image_infos.reserve(8);
                auto write_buffer = [&](VkDescriptorSet set, uint32_t binding, VkDescriptorType type, VkBuffer b, VkDeviceSize offset,
                                        VkDeviceSize range) {
                    buffer_infos.push_back({b, offset, range});
                    VkWriteDescriptorSet w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                    w.dstSet = set;
                    w.dstBinding = binding;
                    w.descriptorCount = 1;
                    w.descriptorType = type;
                    w.pBufferInfo = &buffer_infos.back();
                    writes.push_back(w);
                };
                auto write_image = [&](VkDescriptorSet set, uint32_t binding, VkDescriptorType type, VkImageView view, VkImageLayout layout) {
                    image_infos.push_back({type == VK_DESCRIPTOR_TYPE_SAMPLER ? m_sampler : VK_NULL_HANDLE, view, layout});
                    VkWriteDescriptorSet w = VkStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                    w.dstSet = set;
                    w.dstBinding = binding;
                    w.descriptorCount = 1;
                    w.descriptorType = type;
                    w.pImageInfo = &image_infos.back();
                    writes.push_back(w);
                };
                write_buffer(sets[0], NTC_BINDING_DECOMPRESSION_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, upload.buffer, 0,
                             std::max<VkDeviceSize>(pass.constantBufferSize, 16));
                write_image(sets[0], NTC_BINDING_DECOMPRESSION_LATENT_TEXTURE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, latents.view,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                write_buffer(sets[0], NTC_BINDING_DECOMPRESSION_WEIGHT_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, upload.buffer, weights_offset,
                             weights_size);
                write_image(sets[0], NTC_BINDING_DECOMPRESSION_LATENT_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLER, VK_NULL_HANDLE,
                            VK_IMAGE_LAYOUT_UNDEFINED);
                write_image(sets[1], NTC_BINDING_DECOMPRESSION_OUTPUT_TEXTURES, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, output.view,
                            VK_IMAGE_LAYOUT_GENERAL);
                if (bc7)
                {
                    write_buffer(sets[2], NTC_BINDING_BC_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, upload.buffer, bc_cb_offset,
                                 std::max<VkDeviceSize>(bc_pass.constantBufferSize, 16));
                    write_image(sets[2], NTC_BINDING_BC_INPUT_TEXTURE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, output8.view,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    write_image(sets[2], NTC_BINDING_BC_OUTPUT_TEXTURE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, blocks.view, VK_IMAGE_LAYOUT_GENERAL);
                    write_buffer(sets[3], NTC_BINDING_IMAGE_DIFF_CONSTANT_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, upload.buffer,
                                 diff_cb_offset, std::max<VkDeviceSize>(diff_pass.constantBufferSize, 16));
                    write_image(sets[3], NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_A, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, output8.view,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    write_image(sets[3], NTC_BINDING_IMAGE_DIFF_INPUT_TEXTURE_B, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, bc7_image.view,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    write_buffer(sets[3], NTC_BINDING_IMAGE_DIFF_OUTPUT_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, diff.buffer, 0, kDiffBytes);
                }
                vkUpdateDescriptorSets(m_device, uint32_t(writes.size()), writes.data(), 0, nullptr);

                // Record: the latents, the decode, then the readback or the BC7 passes.
                const bool ran = m_run([&](VkCommandBuffer cb) {
                    ImageBarrier(cb, latents.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                    vkCmdCopyBufferToImage(cb, upload.buffer, latents.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(latent_copies.size()),
                                           latent_copies.data());
                    ImageBarrier(cb, latents.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                    ImageBarrier(cb, output.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                                 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
                    {
                        Label label(cb, "NTC: decode texture set (Int8)");
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);
                        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_layout, 0, 2, sets, 0, nullptr);
                        vkCmdDispatch(cb, uint32_t(pass.dispatchWidth), uint32_t(pass.dispatchHeight), 1);
                    }
                    // RGBA32F to RGBA8: a blit, same size (nearest), rounding to the nearest byte.
                    ImageBarrier(cb, output.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                                 VK_ACCESS_2_TRANSFER_READ_BIT);
                    ImageBarrier(cb, output8.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                                 VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                    VkImageBlit blit{};
                    blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    blit.srcOffsets[1] = blit.dstOffsets[1] = {int32_t(width), int32_t(height), 1};
                    vkCmdBlitImage(cb, output.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output8.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                                   &blit, VK_FILTER_NEAREST);
                    if (!bc7)
                    {
                        ImageBarrier(cb, output8.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                     VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                                     VK_ACCESS_2_TRANSFER_READ_BIT);
                        VkBufferImageCopy c{};
                        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        c.imageExtent = {width, height, 1};
                        vkCmdCopyImageToBuffer(cb, output8.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &c);
                    }
                    else
                    {
                        // The encoder reads the decoded texels.
                        ImageBarrier(cb, output8.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                        ImageBarrier(cb, blocks.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
                        {
                            Label label(cb, "NTC: encode BC7");
                            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_bc_pipeline);
                            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_bc_layout, 0, 1, &sets[2], 0, nullptr);
                            vkCmdDispatch(cb, uint32_t(bc_pass.dispatchWidth), uint32_t(bc_pass.dispatchHeight), 1);
                        }
                        // The blocks to the readback buffer, and from it into the BC7 image (a
                        // 16-byte texel per block).
                        ImageBarrier(cb, blocks.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                                     VK_ACCESS_2_TRANSFER_READ_BIT);
                        VkBufferImageCopy c{};
                        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        c.imageExtent = {width / 4, height / 4, 1};
                        vkCmdCopyImageToBuffer(cb, blocks.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &c);
                        ImageBarrier(cb, bc7_image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                        MemoryBarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                      VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT,
                                      VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
                        c.imageExtent = {width, height, 1}; // in texels of the BC7 image
                        vkCmdCopyBufferToImage(cb, readback.buffer, bc7_image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
                        vkCmdFillBuffer(cb, diff.buffer, 0, kDiffBytes, 0);
                        ImageBarrier(cb, bc7_image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                        MemoryBarrier(cb, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                      VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
                        {
                            Label label(cb, "NTC: BC7 against the decode");
                            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_diff_pipeline);
                            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, m_diff_layout, 0, 1, &sets[3], 0, nullptr);
                            vkCmdDispatch(cb, uint32_t(diff_pass.dispatchWidth), uint32_t(diff_pass.dispatchHeight), 1);
                        }
                        MemoryBarrier(cb, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                                      VK_ACCESS_2_HOST_READ_BIT);
                    }
                    MemoryBarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                                  VK_ACCESS_2_HOST_READ_BIT);
                });
                if (!ran)
                {
                    error = "the decoder's commands did not run";
                    return false;
                }

                // The texels (RGBA8 rows) or the blocks (rows of 16-byte BC7 blocks), tightly packed.
                vmaInvalidateAllocation(m_allocator, readback.allocation, 0, VK_WHOLE_SIZE);
                image.bc7 = bc7;
                if (!bc7)
                {
                    image.texels.resize(size_t(texel_bytes));
                    std::memcpy(image.texels.data(), readback.mapped, size_t(texel_bytes));
                    return true;
                }
                image.texels.resize(size_t(block_bytes));
                std::memcpy(image.texels.data(), readback.mapped, size_t(block_bytes));
                // Per-channel mean squared error (16.48 fixed point); PSNR over the colour channels.
                vmaInvalidateAllocation(m_allocator, diff.allocation, 0, VK_WHOLE_SIZE);
                const uint64_t* mse = static_cast<const uint64_t*>(diff.mapped);
                const double rgb = (ntc::DecodeImageDifferenceResult(mse[0]) + ntc::DecodeImageDifferenceResult(mse[1]) +
                                    ntc::DecodeImageDifferenceResult(mse[2])) / 3.0;
                image.bc7_psnr = rgb > 0.0 ? 10.0 * std::log10(1.0 / rgb) : 99.0;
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
                return MakePipeline(m_bc_layout, bc_pass, m_bc_pipeline, m_bc_shader, error) &&
                       MakePipeline(m_diff_layout, diff_pass, m_diff_pipeline, m_diff_shader, error);
            }

            // A pipeline for one of LibNTC's SPIR-V shaders, kept while the pass gives the same one.
            bool MakePipeline(VkPipelineLayout layout, const ntc::ComputePassDesc& pass, VkPipeline& pipeline, const void*& shader,
                              std::string& error)
            {
                if (pipeline != VK_NULL_HANDLE && pass.computeShader == shader)
                    return true;
                if (pipeline != VK_NULL_HANDLE)
                    vkDestroyPipeline(m_device, pipeline, nullptr);
                pipeline = VK_NULL_HANDLE;
                if (pass.computeShader == nullptr || pass.computeShaderSize % 4 != 0)
                {
                    error = "LibNTC gave no SPIR-V for the pass";
                    return false;
                }
                VkShaderModuleCreateInfo mi = VkStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
                mi.codeSize = pass.computeShaderSize;
                mi.pCode = static_cast<const uint32_t*>(pass.computeShader);
                VkShaderModule module = VK_NULL_HANDLE;
                if (vkCreateShaderModule(m_device, &mi, nullptr, &module) != VK_SUCCESS)
                {
                    error = "a LibNTC shader did not make a shader module";
                    return false;
                }
                VkComputePipelineCreateInfo ci = VkStruct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
                ci.stage = VkStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
                ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
                ci.stage.module = module;
                ci.stage.pName = "main";
                ci.layout = layout;
                const VkResult r = vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline);
                vkDestroyShaderModule(m_device, module, nullptr);
                if (r != VK_SUCCESS)
                {
                    pipeline = VK_NULL_HANDLE;
                    error = "a LibNTC shader did not make a pipeline";
                    return false;
                }
                shader = pass.computeShader;
                return true;
            }

            VkDevice m_device = VK_NULL_HANDLE;
            VmaAllocator m_allocator = VK_NULL_HANDLE;
            RunCommands m_run;
            VkDeviceSize m_ubo_align = 256, m_ssbo_align = 512;
            ntc::IContext* m_context = nullptr;
            VkDescriptorSetLayout m_set_in = VK_NULL_HANDLE, m_set_out = VK_NULL_HANDLE, m_bc_set = VK_NULL_HANDLE, m_diff_set = VK_NULL_HANDLE;
            VkPipelineLayout m_layout = VK_NULL_HANDLE, m_bc_layout = VK_NULL_HANDLE, m_diff_layout = VK_NULL_HANDLE;
            VkPipeline m_pipeline = VK_NULL_HANDLE, m_bc_pipeline = VK_NULL_HANDLE, m_diff_pipeline = VK_NULL_HANDLE;
            const void* m_shader = nullptr;
            const void* m_bc_shader = nullptr;
            const void* m_diff_shader = nullptr;
            VkDescriptorPool m_pool = VK_NULL_HANDLE;
            VkSampler m_sampler = VK_NULL_HANDLE;
            std::string m_name;
        };

        // libntc.dll is delay-loaded (Windows): check that it is there before the first call into it.
        bool LibraryPresent(std::string& error)
        {
#if defined(_WIN32)
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            const std::filesystem::path dll = std::filesystem::path(exe).parent_path() / L"libntc.dll";
            if (LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) == nullptr)
            {
                error = "libntc.dll is not next to the executable";
                return false;
            }
#else
            (void)error;
#endif
            return true;
        }
    }

    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(const DeviceInfo& device, VmaAllocator allocator, bool int_dot, RunCommands run,
                                                           std::string& error)
    {
        if (!int_dot)
        {
            error = "the GPU's Vulkan driver has no shaderIntegerDotProduct (the Int8 decoder's DP4a)";
            return nullptr;
        }
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(device.adapter, VK_FORMAT_A4R4G4B4_UNORM_PACK16, &fp);
        if ((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0)
        {
            error = "the GPU cannot filter A4R4G4B4 images (the latents)";
            return nullptr;
        }
        vkGetPhysicalDeviceFormatProperties(device.adapter, VK_FORMAT_R32G32B32A32_SFLOAT, &fp);
        VkFormatProperties fp8{};
        vkGetPhysicalDeviceFormatProperties(device.adapter, VK_FORMAT_R8G8B8A8_UNORM, &fp8);
        if ((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) == 0 || (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) == 0 ||
            (fp8.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) == 0)
        {
            error = "the GPU cannot blit the decoder's RGBA32F output to RGBA8";
            return nullptr;
        }
        if (!LibraryPresent(error))
            return nullptr;
        auto decoder = std::make_unique<NtcDecoder>();
        if (!decoder->Init(device, allocator, std::move(run), error))
            return nullptr;
        return decoder;
    }
#else
    std::unique_ptr<NeuralTextureDecoder> CreateNtcDecoder(const DeviceInfo& device, VmaAllocator allocator, bool int_dot, RunCommands run,
                                                           std::string& error)
    {
        (void)device, (void)allocator, (void)int_dot, (void)run;
        error = "this build has no LibNTC (run tools/fetch_sdks.py and configure again)";
        return nullptr;
    }
#endif
}

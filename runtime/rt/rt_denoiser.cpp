#include "rt_denoiser.h"

#include "log.h"

#include <algorithm>
#include <cstring>
#include <vector>

#if DOWNPOUR_HAS_NRD
#include "NRD.h"

struct NrdDenoiser::Impl
{
    explicit Impl(Rhi::Device& d) : device(d) {}
    ~Impl()
    {
        if (instance != nullptr)
            nrd::DestroyInstance(*instance);
    }

    Rhi::Device& device;
    nrd::Instance* instance = nullptr;
    Kind kind = Kind::Diffuse;
    uint32_t width = 0, height = 0;
    std::vector<std::unique_ptr<Rhi::ComputePipeline>> pipelines;
    std::vector<uint32_t> pipeline_textures; // per pipeline: its TEXTURE descriptors (then its storage)
    std::vector<std::unique_ptr<Rhi::Texture>> permanent, transient;
    std::unique_ptr<Rhi::Texture> motion, normal_roughness, view_z, radiance, specular, penumbra;
    std::unique_ptr<Rhi::Texture> out_diffuse, out_specular, out_shadow;
    Inputs inputs;
    Outputs outputs;
    std::vector<uint8_t> constants; // the last dispatch's (constantBufferDataMatchesPreviousDispatch)
    uint32_t frame_index = 0;
    bool started = false, failed = false;
};

namespace
{
    constexpr nrd::Identifier kId = 0;

    const char* KindName(NrdDenoiser::Kind kind)
    {
        switch (kind)
        {
        case NrdDenoiser::Kind::Diffuse: return "ReBLUR diffuse";
        case NrdDenoiser::Kind::DiffuseSpecular: return "ReBLUR diffuse and specular";
        case NrdDenoiser::Kind::Shadow: return "SIGMA shadow";
        }
        return "?";
    }

    Rhi::Format ToRhi(nrd::Format f)
    {
        switch (f)
        {
        case nrd::Format::R8_UNORM: return Rhi::Format::R8_UNORM;
        case nrd::Format::R8_UINT: return Rhi::Format::R8_UINT;
        case nrd::Format::RG8_UNORM: return Rhi::Format::R8G8_UNORM;
        case nrd::Format::RGBA8_UNORM: return Rhi::Format::R8G8B8A8_UNORM;
        case nrd::Format::RGBA8_SNORM: return Rhi::Format::R8G8B8A8_SNORM;
        case nrd::Format::RGBA8_UINT: return Rhi::Format::R8G8B8A8_UINT;
        case nrd::Format::R16_SFLOAT: return Rhi::Format::R16_FLOAT;
        case nrd::Format::R16_UNORM: return Rhi::Format::R16_UNORM;
        case nrd::Format::R16_UINT: return Rhi::Format::R16_UINT;
        case nrd::Format::R32_UINT: return Rhi::Format::R32_UINT;
        case nrd::Format::RG16_SFLOAT: return Rhi::Format::R16G16_FLOAT;
        case nrd::Format::RGBA16_SFLOAT: return Rhi::Format::R16G16B16A16_FLOAT;
        case nrd::Format::RGBA16_UNORM: return Rhi::Format::R16G16B16A16_UNORM;
        case nrd::Format::RGBA16_SNORM: return Rhi::Format::R16G16B16A16_SNORM;
        case nrd::Format::R32_SFLOAT: return Rhi::Format::R32_FLOAT;
        case nrd::Format::RG32_SFLOAT: return Rhi::Format::R32G32_FLOAT;
        case nrd::Format::RGB32_SFLOAT: return Rhi::Format::R32G32B32_FLOAT;
        case nrd::Format::RGBA32_SFLOAT: return Rhi::Format::R32G32B32A32_FLOAT;
        case nrd::Format::R10_G10_B10_A2_UNORM: return Rhi::Format::R10G10B10A2_UNORM;
        default: return Rhi::Format::Unknown;
        }
    }

    std::unique_ptr<Rhi::Texture> MakeTexture(Rhi::Device& device, uint32_t width, uint32_t height, Rhi::Format format, const char* name)
    {
        Rhi::TextureDesc td;
        td.width = width;
        td.height = height;
        td.format = format;
        td.unordered_access = true;
        td.name = name;
        return device.CreateTexture(td);
    }
}

std::unique_ptr<NrdDenoiser> NrdDenoiser::Create(Rhi::Device& device, Kind kind, uint32_t width, uint32_t height, std::string& error)
{
    const nrd::LibraryDesc* lib = nrd::GetLibraryDesc();
    if (lib == nullptr || lib->versionMajor != NRD_VERSION_MAJOR || lib->versionMinor != NRD_VERSION_MINOR)
    {
        error = "the NRD library is not the version of its headers";
        return nullptr;
    }
    // The input encodings the callers' shaders use (NRDConfig.hlsli, generated with the library).
    if (lib->normalEncoding != nrd::NormalEncoding::R10_G10_B10_A2_UNORM)
    {
        error = "NRD was built with a normal encoding other than R10G10B10A2";
        return nullptr;
    }
    if (width == 0 || height == 0 || width > 65535 || height > 65535)
    {
        error = "unsupported size";
        return nullptr;
    }
    auto impl = std::make_unique<Impl>(device);
    impl->kind = kind;
    impl->width = width;
    impl->height = height;
    const nrd::DenoiserDesc denoiser{kId, kind == Kind::Shadow            ? nrd::Denoiser::SIGMA_SHADOW
                                          : kind == Kind::DiffuseSpecular ? nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR
                                                                          : nrd::Denoiser::REBLUR_DIFFUSE};
    nrd::InstanceCreationDesc cd{};
    cd.denoisers = &denoiser;
    cd.denoisersNum = 1;
    if (nrd::CreateInstance(cd, impl->instance) != nrd::Result::SUCCESS || impl->instance == nullptr)
    {
        impl->instance = nullptr;
        error = "nrd::CreateInstance failed";
        return nullptr;
    }
    const nrd::InstanceDesc& id = *nrd::GetInstanceDesc(*impl->instance);
    if (id.samplersNum > 4)
    {
        error = "NRD asks for more than four samplers";
        return nullptr;
    }
    for (uint32_t i = 0; i < id.pipelinesNum; i++)
    {
        const nrd::PipelineDesc& pd = id.pipelines[i];
        Rhi::FixedComputeDesc fd;
        fd.dxil = pd.computeShaderDXIL.bytecode;
        fd.dxil_size = size_t(pd.computeShaderDXIL.size);
        fd.spirv = pd.computeShaderSPIRV.bytecode; // NRD_EMBEDS_SPIRV_SHADERS (runtime/CMakeLists.txt)
        fd.spirv_size = size_t(pd.computeShaderSPIRV.size);
        fd.spirv_sampler_shift = lib->spirvBindingOffsets.samplerOffset;
        fd.spirv_texture_shift = lib->spirvBindingOffsets.textureOffset;
        fd.spirv_constant_shift = lib->spirvBindingOffsets.constantBufferOffset;
        fd.spirv_storage_shift = lib->spirvBindingOffsets.storageTextureAndBufferOffset;
        fd.name = pd.shaderIdentifier;
        fd.constants_register = id.constantBufferRegisterIndex;
        fd.constants_space = id.constantBufferAndSamplersSpaceIndex;
        fd.samplers_register = id.samplersBaseRegisterIndex;
        fd.samplers_space = id.constantBufferAndSamplersSpaceIndex;
        fd.sampler_count = id.samplersNum;
        for (uint32_t s = 0; s < id.samplersNum; s++)
            fd.sampler_linear[s] = id.samplers[s] == nrd::Sampler::LINEAR_CLAMP;
        fd.resources_register = id.resourcesBaseRegisterIndex;
        fd.resources_space = id.resourcesSpaceIndex;
        // Its ranges: the textures read (if any), then the storage textures.
        for (uint32_t r = 0; r < pd.resourceRangesNum; r++)
        {
            const nrd::ResourceRangeDesc& range = pd.resourceRanges[r];
            if (range.descriptorType == nrd::DescriptorType::TEXTURE && fd.storage_textures == 0)
                fd.textures += range.descriptorsNum;
            else if (range.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE)
                fd.storage_textures += range.descriptorsNum;
            else
            {
                error = std::string("unexpected resource ranges in NRD pipeline ") + pd.shaderIdentifier;
                return nullptr;
            }
        }
        std::string why;
        auto pipeline = device.CreateFixedComputePipeline(fd, why);
        if (pipeline == nullptr)
        {
            error = std::string("NRD pipeline ") + pd.shaderIdentifier + ": " + why;
            return nullptr;
        }
        impl->pipelines.push_back(std::move(pipeline));
        impl->pipeline_textures.push_back(fd.textures);
    }
    auto pool = [&](const nrd::TextureDesc* descs, uint32_t count, std::vector<std::unique_ptr<Rhi::Texture>>& out, const char* name) {
        for (uint32_t i = 0; i < count; i++)
        {
            const Rhi::Format format = ToRhi(descs[i].format);
            const uint32_t d = descs[i].downsampleFactor != 0 ? descs[i].downsampleFactor : 1;
            if (format == Rhi::Format::Unknown)
            {
                error = "NRD asks for an unsupported texture format";
                return false;
            }
            out.push_back(MakeTexture(device, (width + d - 1) / d, (height + d - 1) / d, format, name));
            if (out.back() == nullptr)
            {
                error = "NRD texture creation failed";
                return false;
            }
        }
        return true;
    };
    if (!pool(id.permanentPool, id.permanentPoolSize, impl->permanent, "NRD permanent pool") ||
        !pool(id.transientPool, id.transientPoolSize, impl->transient, "NRD transient pool"))
        return nullptr;
    impl->motion = MakeTexture(device, width, height, Rhi::Format::R16G16_FLOAT, "NRD motion");
    impl->normal_roughness = MakeTexture(device, width, height, Rhi::Format::R10G10B10A2_UNORM, "NRD normal and roughness");
    impl->view_z = MakeTexture(device, width, height, Rhi::Format::R32_FLOAT, "NRD view depth");
    bool made = impl->motion != nullptr && impl->normal_roughness != nullptr && impl->view_z != nullptr;
    if (kind == Kind::Shadow)
    {
        impl->penumbra = MakeTexture(device, width, height, Rhi::Format::R16_FLOAT, "NRD penumbra");
        impl->out_shadow = MakeTexture(device, width, height, Rhi::Format::R16_FLOAT, "NRD denoised shadow");
        made = made && impl->penumbra != nullptr && impl->out_shadow != nullptr;
    }
    else
    {
        impl->radiance = MakeTexture(device, width, height, Rhi::Format::R16G16B16A16_FLOAT, "NRD diffuse radiance");
        impl->out_diffuse = MakeTexture(device, width, height, Rhi::Format::R16G16B16A16_FLOAT, "NRD denoised diffuse");
        made = made && impl->radiance != nullptr && impl->out_diffuse != nullptr;
        if (kind == Kind::DiffuseSpecular)
        {
            impl->specular = MakeTexture(device, width, height, Rhi::Format::R16G16B16A16_FLOAT, "NRD specular radiance");
            impl->out_specular = MakeTexture(device, width, height, Rhi::Format::R16G16B16A16_FLOAT, "NRD denoised specular");
            made = made && impl->specular != nullptr && impl->out_specular != nullptr;
        }
    }
    if (!made)
    {
        error = "NRD texture creation failed";
        return nullptr;
    }
    impl->inputs = {impl->motion.get(), impl->normal_roughness.get(), impl->view_z.get(), impl->radiance.get(), impl->specular.get(),
                    impl->penumbra.get()};
    impl->outputs = {impl->out_diffuse.get(), impl->out_specular.get(), impl->out_shadow.get()};
    LOG_RT(INFO, "NRD %u.%u.%u: %s at %ux%u, %u pipelines, %u permanent and %u transient textures", lib->versionMajor,
           lib->versionMinor, lib->versionBuild, KindName(kind), width, height, id.pipelinesNum, id.permanentPoolSize,
           id.transientPoolSize);
    return std::unique_ptr<NrdDenoiser>(new NrdDenoiser(std::move(impl)));
}

const NrdDenoiser::Outputs* NrdDenoiser::Denoise(const Frame& frame)
{
    Impl& m = *m_impl;
    if (m.failed)
        return nullptr;
    nrd::CommonSettings cs{};
    std::memcpy(cs.viewToClipMatrix, frame.view_to_clip, sizeof(cs.viewToClipMatrix));
    std::memcpy(cs.viewToClipMatrixPrev, frame.view_to_clip_prev, sizeof(cs.viewToClipMatrixPrev));
    std::memcpy(cs.worldToViewMatrix, frame.world_to_view, sizeof(cs.worldToViewMatrix));
    std::memcpy(cs.worldToViewMatrixPrev, frame.world_to_view_prev, sizeof(cs.worldToViewMatrixPrev));
    cs.motionVectorScale[0] = 1.0f;
    cs.motionVectorScale[1] = 1.0f;
    cs.motionVectorScale[2] = 0.0f;
    const bool shadow = m.kind == Kind::Shadow;
    const uint32_t rw = shadow && frame.rect_width != 0 ? std::min(frame.rect_width, m.width) : m.width;
    const uint32_t rh = shadow && frame.rect_height != 0 ? std::min(frame.rect_height, m.height) : m.height;
    cs.resourceSize[0] = cs.resourceSizePrev[0] = uint16_t(m.width);
    cs.resourceSize[1] = cs.resourceSizePrev[1] = uint16_t(m.height);
    cs.rectSize[0] = cs.rectSizePrev[0] = uint16_t(rw);
    cs.rectSize[1] = cs.rectSizePrev[1] = uint16_t(rh);
    cs.denoisingRange = kRange;
    cs.frameIndex = m.frame_index++;
    cs.accumulationMode = !m.started ? nrd::AccumulationMode::CLEAR_AND_RESTART
                          : frame.reset ? nrd::AccumulationMode::RESTART
                                        : nrd::AccumulationMode::CONTINUE;
    m.started = true;
    nrd::ReblurSettings rs{};
    rs.hitDistanceParameters.A = kHitDistanceA;
    rs.hitDistanceParameters.B = kHitDistanceB;
    rs.hitDistanceParameters.C = kHitDistanceC;
    // No stabilisation (history): one instance serves every light's rectangle in turn.
    nrd::SigmaSettings ss{};
    ss.maxStabilizedFrameNum = 0;
    const void* settings = shadow ? static_cast<const void*>(&ss) : static_cast<const void*>(&rs);
    const nrd::DispatchDesc* dispatches = nullptr;
    uint32_t count = 0;
    if (nrd::SetCommonSettings(*m.instance, cs) != nrd::Result::SUCCESS ||
        nrd::SetDenoiserSettings(*m.instance, kId, settings) != nrd::Result::SUCCESS ||
        nrd::GetComputeDispatches(*m.instance, &kId, 1, dispatches, count) != nrd::Result::SUCCESS)
    {
        LOG_RT(ERROR, "NRD: settings refused; the denoiser is off");
        m.failed = true;
        return nullptr;
    }
    Rhi::ScopedMarker marker(m.device, m.kind == Kind::Shadow            ? "NRD SIGMA: shadow"
                                       : m.kind == Kind::DiffuseSpecular ? "NRD ReBLUR: diffuse and specular"
                                                                         : "NRD ReBLUR: diffuse");
    std::vector<Rhi::Texture*> textures, storage;
    for (uint32_t i = 0; i < count; i++)
    {
        const nrd::DispatchDesc& d = dispatches[i];
        if (d.pipelineIndex >= m.pipelines.size())
        {
            LOG_RT(ERROR, "NRD: dispatch %u names pipeline %u of %zu; the denoiser is off", i, unsigned(d.pipelineIndex), m.pipelines.size());
            m.failed = true;
            return nullptr;
        }
        textures.clear();
        storage.clear();
        for (uint32_t r = 0; r < d.resourcesNum; r++)
        {
            const nrd::ResourceDesc& rd = d.resources[r];
            Rhi::Texture* t = nullptr;
            switch (rd.type)
            {
            case nrd::ResourceType::IN_MV: t = m.motion.get(); break;
            case nrd::ResourceType::IN_NORMAL_ROUGHNESS: t = m.normal_roughness.get(); break;
            case nrd::ResourceType::IN_VIEWZ: t = m.view_z.get(); break;
            case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST: t = m.radiance.get(); break;
            case nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST: t = m.specular.get(); break;
            case nrd::ResourceType::IN_PENUMBRA: t = m.penumbra.get(); break;
            case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST: t = m.out_diffuse.get(); break;
            case nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST: t = m.out_specular.get(); break;
            case nrd::ResourceType::OUT_SHADOW_TRANSLUCENCY: t = m.out_shadow.get(); break;
            case nrd::ResourceType::TRANSIENT_POOL:
                t = rd.indexInPool < m.transient.size() ? m.transient[rd.indexInPool].get() : nullptr;
                break;
            case nrd::ResourceType::PERMANENT_POOL:
                t = rd.indexInPool < m.permanent.size() ? m.permanent[rd.indexInPool].get() : nullptr;
                break;
            default: break;
            }
            if (t == nullptr)
            {
                LOG_RT(ERROR, "NRD: dispatch %s needs resource %s, which is not provided; the denoiser is off",
                       d.name != nullptr ? d.name : "?", nrd::GetResourceTypeString(rd.type));
                m.failed = true;
                return nullptr;
            }
            (rd.descriptorType == nrd::DescriptorType::TEXTURE ? textures : storage).push_back(t);
        }
        if (textures.size() != m.pipeline_textures[d.pipelineIndex])
        {
            LOG_RT(ERROR, "NRD: dispatch %s binds %zu textures for %u; the denoiser is off", d.name != nullptr ? d.name : "?",
                   textures.size(), m.pipeline_textures[d.pipelineIndex]);
            m.failed = true;
            return nullptr;
        }
        if (!d.constantBufferDataMatchesPreviousDispatch && d.constantBufferDataSize != 0)
            m.constants.assign(d.constantBufferData, d.constantBufferData + d.constantBufferDataSize);
        Rhi::FixedComputeBindings b;
        b.constants = m.constants.empty() ? nullptr : m.constants.data();
        b.constants_size = d.constantBufferDataSize != 0 ? uint32_t(m.constants.size()) : 0;
        b.textures = textures.data();
        b.texture_count = uint32_t(textures.size());
        b.storage = storage.data();
        b.storage_count = uint32_t(storage.size());
        Rhi::ScopedMarker pass(m.device, d.name != nullptr ? d.name : "NRD pass");
        m.device.DispatchFixed(*m.pipelines[d.pipelineIndex], b, d.gridWidth, d.gridHeight, 1);
    }
    return &m.outputs;
}

#else // no NRD in this build

struct NrdDenoiser::Impl
{
    Inputs inputs;
};

std::unique_ptr<NrdDenoiser> NrdDenoiser::Create(Rhi::Device& device, Kind kind, uint32_t width, uint32_t height, std::string& error)
{
    (void)device, (void)kind, (void)width, (void)height;
    error = "this build has no NRD (py tools/fetch_sdks.py, then configure again)";
    return nullptr;
}

const NrdDenoiser::Outputs* NrdDenoiser::Denoise(const Frame& frame)
{
    (void)frame;
    return nullptr; // VERIFIED_NOOP: never reached (Create fails without NRD)
}

#endif

NrdDenoiser::NrdDenoiser(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}
NrdDenoiser::~NrdDenoiser() = default;

NrdDenoiser::Kind NrdDenoiser::GetKind() const
{
#if DOWNPOUR_HAS_NRD
    return m_impl->kind;
#else
    return Kind::Diffuse;
#endif
}

uint32_t NrdDenoiser::Width() const
{
#if DOWNPOUR_HAS_NRD
    return m_impl->width;
#else
    return 0;
#endif
}

uint32_t NrdDenoiser::Height() const
{
#if DOWNPOUR_HAS_NRD
    return m_impl->height;
#else
    return 0;
#endif
}

const NrdDenoiser::Inputs& NrdDenoiser::GetInputs() const
{
    return m_impl->inputs;
}

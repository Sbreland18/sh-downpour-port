#include "screen_steps.h"

#include <algorithm>

namespace Native::Scene
{
    ScreenSteps::ScreenSteps(Rhi::Device& device, ShaderCache shaders) : m_device(device), m_cache(std::move(shaders)), m_shaders(device)
    {
        const float corners[3][6] = { { -1, 1, 0, 1, 0, 0 }, { 3, 1, 0, 1, 2, 0 }, { -1, -3, 0, 1, 0, 2 } }; // one triangle over all of it: place, and place on the picture
        m_corners = device.CreateBuffer(sizeof(corners), "Whole picture");
        if (m_corners)
            device.UploadBuffer(*m_corners, 0, corners, sizeof(corners));
    }

    ScreenStep* ScreenSteps::Of(const std::string& corners, const std::string& pixels, std::string& error, Rhi::Format format, Mix mix)
    {
        ScreenStep& step = m_steps[pixels];
        if (step.pipeline)
            return &step;
        if (!m_corners)
            return error = "no memory for the corners of a picture", nullptr;
        const auto find = [&](const std::string& kind) { return std::ranges::find_if(m_cache.shaders, [&](const auto& one) { return one.second.kind == kind; }); };
        const auto first = find(corners), second = find(pixels);
        if (first == m_cache.shaders.end() || second == m_cache.shaders.end())
            return error = "no shader " + (first == m_cache.shaders.end() ? corners : pixels), nullptr;
        step.pair = &m_shaders.Of(m_cache, first->first, m_cache, second->first), step.corners = &first->second, step.pixels = &second->second;
        if (!step.pair->error.empty())
            return error = pixels + ": " + step.pair->error, nullptr;
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &step.pair->corners, desc.pixel_shader = &step.pair->pixels, desc.color_format = format;
        if (mix == Mix::WeighedByAlpha)
            desc.blend = true, desc.src = Rhi::BlendFactor::One, desc.dst = Rhi::BlendFactor::SrcAlpha, desc.src_alpha = Rhi::BlendFactor::Zero, desc.dst_alpha = Rhi::BlendFactor::One;
        for (const ShaderPair::Input& input : step.pair->inputs)
        {
            const bool place = input.what == CornerValue::Place;
            desc.elements.push_back({ input.semantic, place ? Rhi::Format::R32G32B32A32_FLOAT : Rhi::Format::R32G32_FLOAT, 0, place ? 0u : 16u });
        }
        step.pipeline = m_device.CreatePipeline(desc);
        return step.pipeline ? &step : (error = pixels + ": no pipeline", nullptr);
    }

    void ScreenSteps::Draw(ScreenStep& step, std::initializer_list<std::pair<const char*, Rhi::Texture*>> from, Rhi::Texture& to, Constants& corner_values, Constants& values, bool soft)
    {
        values.values[kPixelColorScale] = { 1, 1, 1, 1 };
        for (const auto& [to_fill, code] : { std::pair(&corner_values, &step.pair->corner_code), std::pair(&values, &step.pair->pixel_code) })
        {
            for (const ShaderCode::Fixed& one : code->fixed)
                to_fill->values[one.place] = one.value;
        }
        Shared shared;
        Rhi::SamplerDesc edge;
        edge.u = edge.v = Rhi::AddressMode::Clamp;
        if (!soft)
            edge.min = edge.mag = edge.mip = Rhi::Filter::Point;
        std::ranges::fill(shared.flat, m_device.TextureIndex(*from.begin()->second, {}));
        std::ranges::fill(shared.samplers, m_device.SamplerIndex(edge));
        for (const auto& [name, picture] : from)
        {
            if (const ShaderPlace* const place = step.pixels->Find(name); place && place->extra < std::size(shared.flat))
                shared.flat[place->extra] = m_device.TextureIndex(*picture, {});
        }
        for (const ShaderCode* const code : { &step.pair->corner_code, &step.pair->pixel_code })
        {
            for (const ShaderCode::Loop& one : code->loops)
                shared.loops[one.place] = one.value;
        }
        m_device.SetRenderTarget(to);
        m_device.SetViewport(0, 0, float(to.Width()), float(to.Height()));
        m_device.SetScissor(0, 0, int32_t(to.Width()), int32_t(to.Height()));
        m_device.SetPipeline(*step.pipeline);
        m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Pixel, values.values.data(), sizeof(values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
        m_device.SetVertexBuffer(0, *m_corners, 0, m_corners->Size(), 24);
        m_device.Draw(3);
    }

    bool DrawFinish(Rhi::Device& device, ScreenSteps& steps, Rhi::Texture& scene, Rhi::Texture& between, Rhi::Texture& picture, const Finish& how, std::string& error)
    {
        ScreenStep* const mix = steps.Of("FOurUberPostProcessVertexShader", how.ShaderKind(), error);
        ScreenStep* const smooth = mix && how.smooth ? steps.Of("FFXAA3VertexShader", "FFXAA3PixelShader", error) : nullptr;
        if (!mix || (how.smooth && !smooth))
            return false;
        device.PushMarker("Tones");
        Constants corners, values;
        how.Fill(*mix->pixels, values);
        steps.Draw(*mix, { { "SceneColorTexture", &scene } }, smooth ? between : picture, corners, values);
        device.PopMarker();
        if (smooth)
        {
            device.PushMarker("Smooth edges");
            Constants more_corners, sizes;
            const float size[4] = { float(picture.Width()), float(picture.Height()), 0, 0 };
            sizes.Put(smooth->pixels->Find("BBRes"), size, sizeof(size));
            steps.Draw(*smooth, { { "SceneColorTexture", &between } }, picture, more_corners, sizes);
            device.PopMarker();
        }
        return true;
    }
}

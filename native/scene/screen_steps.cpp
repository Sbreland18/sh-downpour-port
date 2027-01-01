#include "screen_steps.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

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
        step = Shaders(corners, pixels, error);
        if (!step.pair)
            return nullptr;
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

    ScreenStep ScreenSteps::Shaders(const std::string& corners, const std::string& pixels, std::string& error)
    {
        const auto find = [&](const std::string& kind) { return std::ranges::find_if(m_cache.shaders, [&](const auto& one) { return one.second.kind == kind; }); };
        const auto first = find(corners), second = find(pixels);
        if (first == m_cache.shaders.end() || second == m_cache.shaders.end())
            return error = "no shader " + (first == m_cache.shaders.end() ? corners : pixels), ScreenStep{};
        ScreenStep step;
        step.pair = &m_shaders.Of(m_cache, first->first, m_cache, second->first), step.corners = &first->second, step.pixels = &second->second;
        if (!step.pair->error.empty())
            return error = pixels + ": " + step.pair->error, ScreenStep{};
        return step;
    }

    void ScreenSteps::Draw(ScreenStep& step, std::initializer_list<std::pair<const char*, Rhi::Texture*>> from, Rhi::Texture& to, Constants& corner_values, Constants& values, bool soft, const Rhi::Rect* within, const char* by_dots)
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
        Rhi::SamplerDesc dots = edge;
        dots.min = dots.mag = dots.mip = Rhi::Filter::Point;
        if (!soft)
            edge = dots;
        std::ranges::fill(shared.flat, m_device.TextureIndex(*from.begin()->second, {}));
        std::ranges::fill(shared.samplers, m_device.SamplerIndex(edge));
        for (const auto& [name, picture] : from)
        {
            if (const ShaderPlace* const place = step.pixels->Find(name); place && place->extra < std::size(shared.flat))
                (picture == m_tones.get() ? shared.deep : shared.flat)[place->extra] = m_device.TextureIndex(*picture, {});
            if (by_dots && !std::strcmp(name, by_dots))
            {
                if (const ShaderPlace* const place = step.pixels->Find(name); place && place->extra < std::size(shared.samplers))
                    shared.samplers[place->extra] = m_device.SamplerIndex(dots);
            }
        }
        for (const ShaderCode* const code : { &step.pair->corner_code, &step.pair->pixel_code })
        {
            for (const ShaderCode::Loop& one : code->loops)
                shared.loops[one.place] = one.value;
        }
        m_device.SetRenderTarget(to);
        m_device.SetViewport(0, 0, float(to.Width()), float(to.Height()));
        if (within)
            m_device.SetScissor(within->left, within->top, within->right, within->bottom);
        else
            m_device.SetScissor(0, 0, int32_t(to.Width()), int32_t(to.Height()));
        m_device.SetPipeline(*step.pipeline);
        m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Pixel, values.values.data(), sizeof(values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
        m_device.SetVertexBuffer(0, *m_corners, 0, m_corners->Size(), 24);
        m_device.Draw(3);
    }

    Rhi::Texture* ScreenSteps::Between(const char* name, uint32_t width, uint32_t height, Rhi::Format format, float empty)
    {
        std::unique_ptr<Rhi::Texture>& one = m_between[name];
        if (!one || one->Width() != width || one->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = format, desc.name = name;
            std::ranges::fill(desc.clear_color, empty);
            one = m_device.CreateTexture(desc);
        }
        return one.get();
    }

    bool ScreenSteps::Blur(Rhi::Texture& picture, Rhi::Texture& other, Rhi::Format format, const std::vector<BlurTap>& taps, const Color& inside, std::string& error)
    {
        const std::string count = "<" + std::to_string(taps.size()) + ">";
        ScreenStep* const step = Of("TFilterVertexShader" + count, "TFilterPixelShader" + count, error, format);
        if (!step)
            return false;
        for (const bool down : { false, true })
        {
            std::vector<std::pair<float, float>> places;
            std::vector<Color> weights;
            for (const BlurTap& tap : taps)
            {
                places.emplace_back(down ? 0.0f : tap.along / float(picture.Width()), down ? tap.along / float(picture.Height()) : 0.0f);
                weights.push_back({ tap.weight, tap.weight, tap.weight, tap.weight });
            }
            const std::vector<Color> offsets = TapPlaces(places);
            Constants corners, values;
            corners.Put(step->corners->Find("SampleOffsets"), offsets.data(), offsets.size() * sizeof(Color));
            values.Put(step->pixels->Find("SampleWeights"), weights.data(), weights.size() * sizeof(Color));
            values.Put(step->pixels->Find("SampleMaskRect"), inside.data(), sizeof(inside));
            Draw(*step, { { "FilterTexture", down ? &other : &picture } }, down ? picture : other, corners, values);
        }
        return true;
    }

    Rhi::Texture* ScreenSteps::Tones(const std::vector<uint32_t>& colors)
    {
        if (!m_tones)
        {
            Rhi::TextureDesc desc;
            desc.width = desc.height = desc.depth = 16, desc.kind = Rhi::TextureKind::Texture3D, desc.name = "Colors of film";
            m_tones = m_device.CreateTexture(desc), m_tone_colors.clear();
        }
        if (m_tones && m_tone_colors != colors)
        {
            m_tone_colors = colors;
            for (uint32_t slice = 0; slice < 16; slice++)
                m_device.UploadTexture(*m_tones, colors.data() + slice * 256, 16 * 4, slice);
        }
        return m_tones.get();
    }

    namespace
    {
        struct Soft // what the mixing of tones wants: null if nothing is blurred that way
        {
            Rhi::Texture *blur = nullptr, *bloom = nullptr;
        };

        // 82A242D0 and its likes: a picture of half the size with the depth beside its colors, from which one of a quarter is gathered for each and blurred
        class Softener
        {
        public:
            Softener(Rhi::Device& device, ScreenSteps& steps, Rhi::Texture& scene, const Seen& seen, const Softness& how, std::string& error)
                : m_device(device), m_steps(steps), m_scene(scene), m_seen(seen), m_how(how), m_error(error), m_width(scene.Width()), m_height(scene.Height())
            {
            }

            bool Draw(bool blur, bool bloom, Soft& out)
            {
                m_half = m_steps.Between("Half of the scene", m_width / 2, m_height / 2, Rhi::Format::R16G16B16A16_FLOAT);
                ScreenStep* const less = m_steps.Of("TFilterVertexShader<4>", "TFilterPixelShaderDepthInAlpha<4>", m_error, Rhi::Format::R16G16B16A16_FLOAT);
                if (!less || !m_half || !m_seen.depth)
                    return m_error = m_error.empty() ? "no half of the scene" : m_error, false;
                m_device.PushMarker("Half of the scene");
                Constants corners, values;
                values.values[kPixelDepthRange] = m_seen.depth_range;
                Around(*less, corners, m_width, m_height);
                const std::array<Color, 4> even{ { { 0.25f, 0.25f, 0.25f, 0.25f }, { 0.25f, 0.25f, 0.25f, 0.25f }, { 0.25f, 0.25f, 0.25f, 0.25f }, { 0.25f, 0.25f, 0.25f, 0.25f } } };
                values.Put(less->pixels->Find("SampleWeights"), even.data(), sizeof(even));
                m_steps.Draw(*less, { { "FilterTexture", &m_scene }, { "SceneDepthTexture", m_seen.depth } }, *m_half, corners, values);
                m_device.PopMarker();
                if (blur)
                {
                    m_device.PushMarker("Out of focus");
                    out.blur = Gather("TDOFGatherPixelShader<NumFPFilterSamples>", "Out of focus");
                    if (!out.blur || !Blur(*out.blur, m_how.size, 1))
                        return false;
                    m_device.PopMarker();
                }
                if (bloom)
                {
                    m_device.PushMarker("Shine");
                    out.bloom = Gather("TBloomGatherPixelShader<NumFPFilterSamples>", "Shine");
                    if (!out.bloom)
                        return false;
                    for (const auto& [size, scale] : BloomPasses(m_how.bloom_size))
                    {
                        if (!Blur(*out.bloom, size, scale))
                            return false;
                    }
                    m_device.PopMarker();
                }
                return true;
            }

        private:
            static void Around(const ScreenStep& step, Constants& corners, uint32_t width, uint32_t height) // the four dots around a corner of dots
            {
                const float x = 0.5f / float(width), y = 0.5f / float(height);
                const std::vector<Color> places = TapPlaces({ { -x, -y }, { x, -y }, { -x, y }, { x, y } });
                corners.Put(step.corners->Find("SampleOffsets"), places.data(), places.size() * sizeof(Color));
            }

            Rhi::Texture* Gather(const char* kind, const char* name) // 823D6680
            {
                Rhi::Texture* const to = m_steps.Between(name, m_width / 4, m_height / 4, kQuarter);
                ScreenStep* const step = m_steps.Of("TDOFAndBloomGatherVertexShader<NumFPFilterSamples>", kind, m_error, kQuarter);
                if (!to || !step)
                    return m_error = m_error.empty() ? "no quarter of the scene" : m_error, nullptr;
                Constants corners, values;
                Around(*step, corners, m_width / 2, m_height / 2);
                const auto [away, radius] = m_how.Focus(m_seen.eye, m_seen.ahead);
                const auto put = [&](const char* what, const Color& value) { values.Put(step->pixels->Find(what), value.data(), sizeof(value)); };
                put("PackedParameters", { away, 1 / radius, m_how.falloff, 0 });
                put("MinMaxBlurClamp", { m_how.near_most, m_how.far_most, 1 / float(m_width), 1 / float(m_height) });
                put("BloomScaleAndThreshold", { 1, m_how.bloom_threshold, 0, 0 });
                m_steps.Draw(*step, { { "SmallSceneColorTexture", m_half } }, *to, corners, values);
                return to;
            }

            bool Blur(Rhi::Texture& picture, float size, float scale) // 82837CA8
            {
                Rhi::Texture* const other = m_steps.Between("Blurred along lines", picture.Width(), picture.Height(), kQuarter);
                const Color inside{ 0, 0, float(m_width - 1) / float(m_width), float(m_height - 1) / float(m_height) };
                return other ? m_steps.Blur(picture, *other, kQuarter, BlurTaps(BlurRadius(size, m_width), scale), inside, m_error) : (m_error = "no picture to blur", false);
            }

            static constexpr Rhi::Format kQuarter = Rhi::Format::R16G16B16A16_SNORM; // nothing brighter than 1 fits in: the original writes 32 times as much into numbers up to 32
            Rhi::Device& m_device;
            ScreenSteps& m_steps;
            Rhi::Texture& m_scene;
            const Seen& m_seen;
            const Softness& m_how;
            std::string& m_error;
            uint32_t m_width, m_height;
            Rhi::Texture* m_half = nullptr;
        };
    }

    bool DrawFinish(Rhi::Device& device, ScreenSteps& steps, Rhi::Texture& scene, const Seen& seen, Rhi::Texture& between, Rhi::Texture& picture, const Finish& how, std::string& error)
    {
        ScreenStep* const mix = steps.Of("FOurUberPostProcessVertexShader", how.ShaderKind(), error);
        ScreenStep* const smooth = mix && how.smooth ? steps.Of("FFXAA3VertexShader", "FFXAA3PixelShader", error) : nullptr;
        if (!mix || (how.smooth && !smooth))
            return false;
        Rhi::Texture* const film = how.film_tones ? steps.Tones(how.FilmTones()) : &scene;
        if (!film)
            return error = "no colors of film", false;
        Soft soft;
        if ((how.blur || how.bloom) && !Softener(device, steps, scene, seen, how.soft, error).Draw(how.blur, how.bloom, soft))
            return false;
        device.PushMarker("Tones");
        Constants corners, values;
        values.values[kPixelDepthRange] = seen.depth_range;
        how.Fill(*mix->pixels, values, scene.Width(), scene.Height());
        Rhi::Texture* const depth = seen.depth ? seen.depth : &scene;
        steps.Draw(*mix, { { "SceneColorTexture", &scene }, { "SceneDepthTexture", depth }, { "ColorGradingLUT", film }, { "LowResSceneBuffer", soft.blur ? soft.blur : &scene }, { "BlurredImageSeperateBloom", soft.bloom ? soft.bloom : &scene } },
            smooth ? between : picture, corners, values);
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

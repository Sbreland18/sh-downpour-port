#include "loading_picture.h"

#include "drawn_films.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <variant>

namespace Native::Show
{
    namespace
    {
        constexpr Rhi::Format kFormat = Rhi::Format::R8G8B8A8_UNORM; // of the picture

        // FXboxVideoPlayerPixelShader, for one picture (not one for each eye). Its numbers c249 to c253, on texture values from 0 to 1:
        //   red 1.164 y + 1.596 v - 0.87075, green 1.164 y - 0.391 u - 0.813 v + 0.52925, blue 1.164 y + 2.018 u - 1.08175; at last to a power
        constexpr char kCorners[] = R"HLSL(
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V main(uint id : SV_VertexID)
{
    V o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
)HLSL";
        constexpr char kPixels[] = R"HLSL(
cbuffer Constants : register(b2, space4)
{
    uint g_Y, g_U, g_V, g_Sampler;
    float g_Power;
    float3 g_Unused;
};
Texture2D<float4> g_Textures[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space3);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(V i) : SV_Target
{
    const float y = 1.164 * g_Textures[g_Y].SampleLevel(g_Samplers[g_Sampler], i.uv, 0).r - 0.07275;
    const float u = g_Textures[g_U].SampleLevel(g_Samplers[g_Sampler], i.uv, 0).r - 0.5, v = g_Textures[g_V].SampleLevel(g_Samplers[g_Sampler], i.uv, 0).r - 0.5;
    const float3 color = float3(y + 1.596 * v, y - 0.391 * u - 0.813 * v, y + 2.018 * u);
    return float4(pow(max(abs(color), 1e-6), g_Power), 1);
}
)HLSL";
    }

    bool LoadingPicture::PrepareVideos()
    {
        if (m_pipeline)
            return true;
        if (!m_device.CompileShader(kCorners, false, m_corners, m_error) || !m_device.CompileShader(kPixels, true, m_pixels, m_error))
            return false;
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &m_corners, desc.pixel_shader = &m_pixels, desc.color_format = kFormat;
        if (!(m_pipeline = m_device.CreatePipeline(desc)))
            return m_error = "the pipeline for videos could not be made", false;
        return true;
    }

    bool LoadingPicture::DrawVideo(const FilmVideo::Picture& picture, float power)
    {
        struct
        {
            uint32_t planes[3]{}, sampler = 0;
            float power = 1, unused[3]{};
        } constants;
        for (size_t i = 0; i < m_planes.size(); i++)
        {
            const uint32_t width = i == 0 ? picture.width : (picture.width + 1) / 2, height = i == 0 ? picture.height : (picture.height + 1) / 2;
            std::unique_ptr<Rhi::Texture>& plane = m_planes[i];
            const bool is_new = !plane || plane->Width() != width || plane->Height() != height;
            if (is_new)
            {
                Rhi::TextureDesc desc;
                desc.width = width, desc.height = height, desc.format = Rhi::Format::R8_UNORM, desc.name = "Picture of a video";
                if (!(plane = m_device.CreateTexture(desc)))
                    return m_error = "no memory for a video", false;
            }
            if (is_new || picture.number != m_number)
                m_device.UploadTexture(*plane, picture.planes[i], picture.strides[i]);
            constants.planes[i] = m_device.TextureIndex(*plane, {});
        }
        m_number = picture.number;
        constants.sampler = m_device.SamplerIndex({}), constants.power = power;
        if (!PrepareVideos())
            return false;
        // 82A0D4D0: as wide as the screen, as high as its shape wants, in the middle
        const float width = float(m_picture->Width()), height = float(m_picture->Height()), wide = std::min(width, height * 16 / 9), high = wide * float(picture.height) / float(picture.width);
        m_device.SetRenderTarget(*m_picture, nullptr);
        m_device.SetViewport((width - wide) * 0.5f, (height - high) * 0.5f, wide, high);
        m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        m_device.SetPipeline(*m_pipeline);
        for (const Rhi::ConstantBlock block : { Rhi::ConstantBlock::Vertex, Rhi::ConstantBlock::Pixel, Rhi::ConstantBlock::Shared })
            m_device.SetConstants(block, &constants, sizeof(constants));
        m_device.Draw(3);
        return true;
    }

    LoadingPicture::LoadingPicture(Rhi::Device& device, FullScreenFilms& films, const std::function<FilmRenderer::Found(const std::u16string& path)>& find)
        : m_device(device), m_films(films), m_renderer(device, [this](const Flash::Movie& movie, const Flash::Picture& picture) {
              const auto known = m_found.find({ &movie, picture.file });
              return known == m_found.end() ? FilmRenderer::Found{} : known->second;
          })
    {
        for (const FullScreenFilms::Known& one : films.Movies())
        {
            const auto keep = [&](const Flash::Picture& picture) {
                if (!picture.file.empty())
                    if (const auto [it, is_new] = m_found.try_emplace({ one.movie.get(), picture.file }); is_new)
                        it->second = find(Scene::PathOfFilmPicture(one.path, picture.file));
            };
            for (const auto& [id, character] : one.movie->characters)
                if (const auto* const picture = std::get_if<Flash::Picture>(&character))
                    keep(*picture);
            for (const auto& [id, sheet] : one.movie->sheets)
                keep(sheet);
        }
        PrepareVideos(); // it takes long; if it fails, a video tries again and says so
    }

    Rhi::Texture* LoadingPicture::Draw(uint32_t width, uint32_t height)
    {
        m_error.clear();
        if (!m_films.Shows())
            return nullptr;
        if (!m_picture || m_picture->Width() != width || m_picture->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = kFormat, desc.name = "Picture while loading";
            if (!(m_picture = m_device.CreateTexture(desc)))
                return m_error = "no memory for a picture", nullptr;
        }
        constexpr float kBlack[4] = { 0, 0, 0, 1 };
        m_device.ClearTexture(*m_picture, kBlack);
        bool drawn = true;
        // The original's pictures are for a screen of 16:9, which lies in the middle of any other
        const int32_t wide = int32_t(std::min(width, height * 16 / 9)), high = int32_t(std::min(height, width * 9 / 16)), left = (int32_t(width) - wide) / 2, top = (int32_t(height) - high) / 2;
        const Rhi::Rect middle{ left, top, left + wide, top + high };
        if (m_films.Video([&](const FilmVideo::Picture& picture, float power, const std::vector<Flash::Command>& words) {
                drawn = DrawVideo(picture, power);
                if (drawn && !words.empty() && !m_renderer.Draw(*m_picture, middle, words, VideoWords::kWidth, VideoWords::kHeight))
                    m_error = m_renderer.Error(), drawn = false;
            }))
            return drawn ? m_picture.get() : nullptr;
        std::array<float, 2> size{};
        const std::vector<Flash::Command> commands = m_films.Picture(size);
        if (size[0] > 0 && size[1] > 0 && !m_renderer.Draw(*m_picture, middle, commands, size[0], size[1], true))
            return m_error = m_renderer.Error(), nullptr;
        return m_picture.get();
    }

    Helper::Helper() : m_thread([this] { Work(); }) {}
    Helper::~Helper()
    {
        {
            const std::lock_guard lock(m_lock);
            m_over = true;
        }
        m_change.notify_all();
        m_thread.join();
    }

    void Helper::Begin(std::function<void()> what)
    {
        {
            const std::lock_guard lock(m_lock);
            m_what = std::move(what), m_busy = true;
        }
        m_change.notify_all();
    }

    bool Helper::Done(float seconds)
    {
        std::exception_ptr trouble;
        {
            std::unique_lock lock(m_lock);
            if (!m_change.wait_for(lock, std::chrono::duration<float>(seconds), [this] { return !m_busy; }))
                return false;
            trouble = std::exchange(m_trouble, nullptr);
        }
        if (trouble)
            std::rethrow_exception(trouble);
        return true;
    }

    void Helper::Settle()
    {
        std::unique_lock lock(m_lock);
        m_change.wait(lock, [this] { return !m_busy; });
        m_trouble = nullptr;
    }

    void Helper::Work()
    {
        for (;;)
        {
            std::function<void()> what;
            {
                std::unique_lock lock(m_lock);
                m_change.wait(lock, [this] { return m_what || m_over; });
                if (!m_what)
                    return;
                what = std::exchange(m_what, nullptr);
            }
            std::exception_ptr trouble;
            try
            {
                what();
            }
            catch (...)
            {
                trouble = std::current_exception();
            }
            {
                const std::lock_guard lock(m_lock);
                m_trouble = trouble, m_busy = false;
            }
            m_change.notify_all();
        }
    }
}

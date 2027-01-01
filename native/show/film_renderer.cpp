#include "film_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <utility>

namespace Native::Show
{
    using namespace Flash;

    namespace
    {
        constexpr uint8_t kCounted = 0x0F, kBits = 0xF0; // of the stencil
        constexpr size_t kStops = 16;                    // a file has no more than 15
        constexpr float kMostTaps = 128;                 // each way from the middle of a blur
        constexpr Rhi::Format kWork = Rhi::Format::R8G8B8A8_UNORM;

        // Colors in surfaces are already times their alpha
        constexpr float kLoadingPower = 2.2f;
        constexpr char kCommon[] = R"HLSL(
cbuffer Constants : register(b2, space4)
{
    float4 g_By, g_Plus, g_Color, g_Part;
    float2 g_Scale, g_Step; // what a corner is times to be from 0 to 2; a blur's way
    uint g_Kind, g_Texture, g_Sampler, g_Spread;
    uint g_Blend, g_Behind, g_Stops, g_Flags;
    int2 g_Origin; int g_Samples; float g_Focus;
    float2 g_Offset; float g_Half, g_Strength;
    float4 g_At[4];
    float4 g_StopColors[16];
};
Texture2D<float4> g_Textures[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space3);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
// As the console's chip makes colors linear that are stored with a gamma: four straight lines, of which the highest counts
float3 Linear(float3 c)
{
    return max(max(c * 0.25, c * 0.5 - 0.0625), max(c - 0.25, c * 2 - 1));
}
)HLSL";
        constexpr char kCornerVertex[] = R"HLSL(
V main(float4 corner : TEXCOORD0)
{
    V o;
    o.pos = float4(corner.x * g_Scale.x - 1, 1 - corner.y * g_Scale.y, 0, 1);
    o.uv = corner.zw;
    return o;
}
)HLSL";
        constexpr char kWholeVertex[] = R"HLSL(
V main(uint id : SV_VertexID)
{
    V o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
)HLSL";
        constexpr char kTrianglePixel[] = R"HLSL(
float Along(float t)
{
    if (g_Spread == 1) // there and back
        return 1 - abs(frac(t * 0.5) * 2 - 1);
    return g_Spread == 2 ? frac(t) : saturate(t);
}
float4 Gradient(float t)
{
    t = Along(t) * 255;
    float4 color = g_StopColors[0];
    for (uint k = 1; k < g_Stops; k++)
    {
        const float from = g_At[(k - 1) >> 2][(k - 1) & 3], to = g_At[k >> 2][k & 3];
        color = lerp(color, g_StopColors[k], to > from ? saturate((t - from) / (to - from)) : step(to, t));
    }
    return color;
}
float4 Fill(float2 uv)
{
    if (g_Kind == 0x00)
        return g_Color;
    if (g_Kind == 0x10)
        return Gradient(uv.x);
    if (g_Kind == 0x12)
        return Gradient(length(uv));
    if (g_Kind == 0x13) // how far from the focus to the edge, that way
    {
        const float2 d = uv - float2(g_Focus, 0);
        const float a = dot(d, d), b = g_Focus * d.x, c = 1 - g_Focus * g_Focus;
        return Gradient(a > 0 ? a / max(sqrt(max(b * b + a * c, 0)) - b, 1e-6) : 0);
    }
    const float2 size = g_Part.zw - g_Part.xy, dx = ddx(uv) * size, dy = ddy(uv) * size;
    uint width, height;
    g_Textures[g_Texture].GetDimensions(width, height);
    const float2 half_texel = min(0.5 / float2(width, height), abs(size) * 0.5);
    float2 at = g_Kind == 0x40 || g_Kind == 0x42 ? frac(uv) : saturate(uv);
    at = g_Part.xy + at * size;
    if (any(size != 1) || g_Kind == 0x41 || g_Kind == 0x43) // nothing of what is beside the part
        at = clamp(at, min(g_Part.xy, g_Part.zw) + half_texel, max(g_Part.xy, g_Part.zw) - half_texel);
    const float4 color = g_Textures[g_Texture].SampleGrad(g_Samplers[g_Sampler], at, dx, dy);
    return g_Flags ? float4(Linear(color.rgb), color.a) : color;
}
float3 Blended(float3 under, float3 over)
{
    switch (g_Blend)
    {
    case 3: return under * over;
    case 4: return under + over - under * over;
    case 5: return max(under, over);
    case 6: return min(under, over);
    case 7: return abs(under - over);
    case 9: return max(under - over, 0);
    case 10: return 1 - under;
    case 13: return lerp(2 * under * over, 1 - 2 * (1 - under) * (1 - over), step(0.5, under));
    case 14: return lerp(2 * under * over, 1 - 2 * (1 - under) * (1 - over), step(0.5, over));
    default: return over;
    }
}
float4 main(V i) : SV_Target
{
    float4 color = saturate(Fill(i.uv) * g_By + g_Plus);
    if (g_Strength != 0)
        color.rgb = pow(max(color.rgb, 1e-6), g_Strength);
    if (g_Behind == 0)
        return float4(color.rgb * color.a, color.a);
    const float4 under = g_Textures[g_Behind].Load(int3(i.pos.xy, 0));
    const float3 plain = under.a > 0 ? under.rgb / under.a : 0;
    return float4(color.rgb * color.a * (1 - under.a) + under.rgb * (1 - color.a) + color.a * under.a * Blended(plain, color.rgb),
                  color.a + under.a * (1 - color.a));
}
)HLSL";
        constexpr char kEnlargePixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    const float4 there = g_Textures[g_Texture].Load(int3(int2(i.pos.xy) / g_Samples + g_Origin, 0));
    return g_Flags == 1 ? float4(0, 0, 0, 1) : g_Flags == 2 ? there : float4(there.rgb, 1); // 1: of a loading film, 2: with its alpha
}
)HLSL";
        constexpr char kReducePixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    const int2 from = (int2(i.pos.xy) - g_Origin) * g_Samples;
    float4 sum = 0;
    for (int y = 0; y < g_Samples; y++)
        for (int x = 0; x < g_Samples; x++)
            sum += g_Textures[g_Texture].Load(int3(from + int2(x, y), 0));
    sum /= g_Samples * g_Samples;
    if (g_Strength != 0)
        sum.rgb = pow(max(Linear(sum.rgb), 1e-6), g_Strength);
    return sum;
}
)HLSL";
        // What is 2 * g_Half + 1 wide around each place, all alike; the two at the ends as much as they are in it
        constexpr char kBlurPixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    const int2 at = int2(i.pos.xy);
    float4 sum = g_Textures[g_Texture].Load(int3(at, 0));
    for (int k = 1; k <= int(ceil(g_Half)); k++)
        sum += (g_Textures[g_Texture].Load(int3(at + k * int2(g_Step), 0)) + g_Textures[g_Texture].Load(int3(at - k * int2(g_Step), 0))) * min(g_Half - k + 1, 1);
    return sum / (2 * g_Half + 1);
}
)HLSL";
        // A shadow or a glow from what is blurred, with what throws it. Flags as in a file: 80 inside of it, 40 it is cut out, 20 it is seen too
        constexpr char kShadePixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    const float4 self = g_Textures[g_Texture].Load(int3(i.pos.xy, 0));
    uint width, height;
    g_Textures[g_Behind].GetDimensions(width, height);
    const float near_by = g_Textures[g_Behind].SampleLevel(g_Samplers[g_Sampler], (i.pos.xy - g_Offset) / float2(width, height), 0).a;
    const bool inner = (g_Flags & 0x80) != 0, cut = (g_Flags & 0x40) != 0, seen = (g_Flags & 0x20) != 0;
    const float shade = saturate((inner ? 1 - near_by : near_by) * g_Strength) * g_Color.a;
    const float4 color = float4(g_Color.rgb * shade, shade);
    if (inner)
        return cut || !seen ? color * self.a : float4(color.rgb * self.a + self.rgb * (1 - shade), self.a);
    if (cut)
        return color * (1 - self.a);
    return seen ? self + color * (1 - self.a) : color;
}
)HLSL";
        constexpr char kLayPixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    return g_Textures[g_Texture].Load(int3(i.pos.xy, 0));
}
)HLSL";
        bool IsEmpty(const Rhi::Rect& r) { return r.left >= r.right || r.top >= r.bottom; }
        // Those that a color alone, added to what is there, cannot show
        bool NeedsBehind(uint8_t blend) { return (blend >= 3 && blend <= 7) || blend == 9 || blend == 10 || blend == 13 || blend == 14; }
    }

    struct FilmRenderer::Constants
    {
        float by[4] = { 1, 1, 1, 1 }, plus[4] = {}, color[4] = {}, part[4] = { 0, 0, 1, 1 };
        float scale[2] = {}, step[2] = {};
        uint32_t kind = 0, texture = 0, sampler = 0, spread = 0;
        uint32_t blend = 0, behind = 0, stops = 0, flags = 0;
        int32_t origin[2] = {}, samples = 1;
        float focus = 0;
        float offset[2] = {}, half = 0, strength = 0;
        float at[kStops] = {};
        float stop_colors[kStops][4] = {};
    };

    FilmRenderer::FilmRenderer(Rhi::Device& device, FindPicture find) : m_device(device), m_find(std::move(find)) {}
    FilmRenderer::~FilmRenderer() = default;

    // ---- Surfaces and pipelines ----

    Rhi::Texture* FilmRenderer::Take(bool stencil)
    {
        std::vector<Surface>& all = stencil ? m_stencils : m_colors;
        for (Surface& one : all)
            if (!one.used)
                return one.used = true, one.texture.get();
        Rhi::TextureDesc desc;
        desc.width = m_width, desc.height = m_height;
        desc.format = stencil ? Rhi::Format::D32_FLOAT_S8 : kWork;
        desc.render_target = !stencil, desc.depth_stencil = stencil;
        desc.name = stencil ? "Film masks" : "Film";
        std::unique_ptr<Rhi::Texture> made = m_device.CreateTexture(desc);
        if (!made)
            return m_error = "no memory for a film's picture", nullptr;
        all.push_back({ std::move(made), true });
        return all.back().texture.get();
    }
    void FilmRenderer::Give(const Rhi::Texture* texture)
    {
        for (std::vector<Surface>* const all : { &m_colors, &m_stencils })
            for (Surface& one : *all)
                if (one.texture.get() == texture)
                    one.used = false;
    }

    Rhi::Pipeline* FilmRenderer::PipelineFor(Shape shape, const How& how, Mix mix, Rhi::Format format, bool stencil)
    {
        std::unique_ptr<Rhi::Pipeline>& made = m_pipelines[{ shape, how.mask, how.read, how.write, mix, format, stencil }];
        if (made)
            return made.get();
        auto& [vertex, pixel] = m_shaders[shape];
        if (vertex.empty() || pixel.empty())
        {
            const char* const pixels[] = { kTrianglePixel, kEnlargePixel, kReducePixel, kBlurPixel, kShadePixel, kLayPixel };
            const std::string common = kCommon;
            if (!m_device.CompileShader(common + (shape == Shape::Triangles ? kCornerVertex : kWholeVertex), false, vertex, m_error) || !m_device.CompileShader(common + pixels[size_t(shape)], true, pixel, m_error))
                return vertex.clear(), pixel.clear(), nullptr;
        }
        using enum Rhi::BlendFactor;
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &vertex, desc.pixel_shader = &pixel;
        if (shape == Shape::Triangles)
            desc.elements = { { 0, Rhi::Format::R32G32B32A32_FLOAT, 0, 0 } };
        desc.color_format = format;
        const auto blend = [&](Rhi::BlendFactor src, Rhi::BlendFactor dst) { desc.blend = true, desc.src = desc.src_alpha = src, desc.dst = desc.dst_alpha = dst; };
        switch (mix)
        {
        case Mix::Replace: break;
        case Mix::ReplaceColor: desc.write_mask = 7; break;
        case Mix::Over: blend(One, InvSrcAlpha); break;
        case Mix::Add: blend(One, One); break;
        case Mix::Keep: blend(Zero, SrcAlpha); break;
        case Mix::Erase: blend(Zero, InvSrcAlpha); break;
        case Mix::Nothing: desc.write_mask = 0; break;
        }
        if (stencil)
            desc.depth_format = Rhi::Format::D32_FLOAT_S8;
        if (how.mask != Mask::None)
        {
            desc.stencil_test = true, desc.stencil_read_mask = how.read, desc.stencil_write_mask = how.write;
            desc.front.func = how.mask == Mask::Drop ? Rhi::CompareFunc::Less : Rhi::CompareFunc::Equal;
            desc.front.pass = how.mask == Mask::Inside ? Rhi::StencilOp::Keep : how.mask == Mask::Build ? Rhi::StencilOp::IncrementClamp : Rhi::StencilOp::Replace;
            desc.back = desc.front;
        }
        made = m_device.CreatePipeline(desc);
        if (!made)
            m_error = "a pipeline for films could not be made";
        return made.get();
    }

    void FilmRenderer::Set(const Constants& constants)
    {
        static_assert(sizeof(Constants) == 16 * (4 + 1 + 1 + 1 + 1 + 1 + 4 + 16));
        for (const Rhi::ConstantBlock block : { Rhi::ConstantBlock::Vertex, Rhi::ConstantBlock::Pixel, Rhi::ConstantBlock::Shared })
            m_device.SetConstants(block, &constants, sizeof(constants));
    }

    // Everything in the area goes through a shader
    bool FilmRenderer::Pass(Shape shape, Rhi::Texture& to, const Rhi::Rect& area, const Constants& constants, Mix mix, Rhi::Texture* stencil, const How& how)
    {
        Rhi::Pipeline* const pipeline = PipelineFor(shape, how, mix, to.GetFormat(), stencil);
        if (!pipeline)
            return false;
        m_device.SetRenderTarget(to, stencil);
        m_device.SetViewport(0, 0, float(to.Width()), float(to.Height()));
        m_device.SetScissor(area.left, area.top, area.right, area.bottom);
        m_device.SetPipeline(*pipeline);
        m_device.SetStencilRef(how.ref);
        Set(constants);
        m_device.Draw(3);
        return true;
    }

    // ---- What is drawn ----

    // That a layer needs: what is in it, and how far its filters reach from there
    Rhi::Rect FilmRenderer::AreaOf(const std::vector<Command>& commands, size_t begin) const
    {
        float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
        float reach_x = 0, reach_y = 0;
        std::vector<std::pair<float, float>> within;
        for (size_t i = begin, depth = 0; i < commands.size(); i++)
        {
            const Command& one = commands[i];
            if (one.kind == Command::LayerBegins)
            {
                depth++;
                float x = 0, y = 0;
                for (const Filter& f : one.filters)
                {
                    const float times = float(std::max(1, f.kind == 1 ? f.flags >> 3 : f.flags & 31)), far = std::abs(f.distance);
                    x += (f.blur_x * times / 2 + far) * one.scale * m_scale_x + times, y += (f.blur_y * times / 2 + far) * one.scale * m_scale_y + times;
                }
                within.push_back({ x, y }), reach_x += x, reach_y += y;
            }
            else if (one.kind == Command::LayerEnds)
            {
                reach_x -= within.back().first, reach_y -= within.back().second, within.pop_back();
                if (--depth == 0)
                    break;
            }
            else
                for (const Corner& c : one.corners)
                {
                    left = std::min(left, c.x * m_scale_x - reach_x), right = std::max(right, c.x * m_scale_x + reach_x);
                    top = std::min(top, c.y * m_scale_y - reach_y), bottom = std::max(bottom, c.y * m_scale_y + reach_y);
                }
        }
        const auto in = [](float v, uint32_t size) { return int32_t(std::clamp(v, 0.0f, float(size))); };
        return { in(std::floor(left) - 1, m_width), in(std::floor(top) - 1, m_height), in(std::ceil(right) + 1, m_width), in(std::ceil(bottom) + 1, m_height) };
    }

    FilmRenderer::How FilmRenderer::HowOf(const Layer& layer)
    {
        if (!layer.stencil)
            return {};
        uint8_t bits = 0;
        const OpenMask* building = nullptr;
        for (const OpenMask& one : layer.open)
        {
            if (one.inside)
                bits |= one.bit;
            else
                building = &one;
        }
        if (!building)
            return { Mask::Inside, uint8_t(layer.masks | bits), uint8_t(kCounted | bits), 0 };
        if (building->bit)
            return { Mask::BuildBit, uint8_t(building->bit | bits), bits, building->bit };
        return { Mask::Build, uint8_t(layer.masks | bits), uint8_t(kCounted | bits), kCounted };
    }

    bool FilmRenderer::Triangles(const Command& command, Layer& layer)
    {
        if (command.triangles.empty())
            return true;
        const How how = HowOf(layer);
        const bool shows = how.mask == Mask::None || how.mask == Mask::Inside;
        Constants c;
        c.scale[0] = 2 * m_scale_x / float(m_width), c.scale[1] = 2 * m_scale_y / float(m_height);
        const Paint& paint = command.paint;
        const auto put = [](float (&to)[4], const Color& color) { to[0] = float(color.r) / 255, to[1] = float(color.g) / 255, to[2] = float(color.b) / 255, to[3] = float(color.a) / 255; };
        Mix mix = Mix::Nothing;
        if (shows)
        {
            for (size_t i = 0; i < 4; i++)
                c.by[i] = command.tint.by[i], c.plus[i] = command.tint.plus[i] / 255;
            c.kind = paint.kind, c.spread = paint.spread, c.focus = std::clamp(paint.focus, -0.999f, 0.999f);
            c.strength = m_loading && (paint.kind != Fill::Solid || paint.letters) ? kLoadingPower : 0;
            put(c.color, paint.color);
            if (paint.kind >= Fill::Tiled)
            {
                const Found picture = paint.picture && paint.movie && m_find ? m_find(*paint.movie, *paint.picture) : Found();
                if (!picture.texture)
                    return true;
                c.texture = m_device.TextureIndex(*picture.texture, {}), c.flags = picture.gamma;
                Rhi::SamplerDesc sampler;
                sampler.min = sampler.mag = sampler.mip = paint.kind == Fill::TiledHard || paint.kind == Fill::ClippedHard ? Rhi::Filter::Point : Rhi::Filter::Linear;
                sampler.u = sampler.v = paint.Repeats() ? Rhi::AddressMode::Wrap : Rhi::AddressMode::Clamp;
                c.sampler = m_device.SamplerIndex(sampler);
                c.part[0] = paint.part.left, c.part[1] = paint.part.top, c.part[2] = paint.part.right, c.part[3] = paint.part.bottom;
            }
            else if (paint.kind != Fill::Solid)
            {
                if (paint.stops.empty())
                    return true;
                c.stops = uint32_t(std::min(paint.stops.size(), kStops));
                for (size_t i = 0; i < c.stops; i++)
                    c.at[i] = paint.stops[i].at, put(c.stop_colors[i], paint.stops[i].color);
            }
            mix = command.blend == 8 ? Mix::Add : command.blend == 11 ? Mix::Keep : command.blend == 12 ? Mix::Erase : Mix::Over;
        }
        Rhi::Texture* behind = nullptr;
        if (shows && NeedsBehind(command.blend))
        {
            if (!(behind = Take(false)))
                return false;
            float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
            for (const Corner& corner : command.corners)
                left = std::min(left, corner.x), right = std::max(right, corner.x), top = std::min(top, corner.y), bottom = std::max(bottom, corner.y);
            const auto in = [](float v, int32_t low, int32_t high) { return int32_t(std::clamp(v, float(low), float(std::max(low, high)))); };
            const Rhi::Rect area{ in(std::floor(left * m_scale_x), layer.area.left, layer.area.right), in(std::floor(top * m_scale_y), layer.area.top, layer.area.bottom), in(std::ceil(right * m_scale_x), layer.area.left, layer.area.right), in(std::ceil(bottom * m_scale_y), layer.area.top, layer.area.bottom) };
            if (IsEmpty(area))
                return Give(behind), true;
            m_device.CopyTexture(*behind, uint32_t(area.left), uint32_t(area.top), *layer.color, uint32_t(area.left), uint32_t(area.top), uint32_t(area.right - area.left), uint32_t(area.bottom - area.top));
            c.behind = m_device.TextureIndex(*behind, {}), c.blend = command.blend, mix = Mix::Replace;
        }
        Rhi::Pipeline* const pipeline = PipelineFor(Shape::Triangles, how, mix, layer.color->GetFormat(), layer.stencil);
        if (pipeline)
        {
            m_device.SetRenderTarget(*layer.color, layer.stencil);
            m_device.SetViewport(0, 0, float(m_width), float(m_height));
            m_device.SetScissor(layer.area.left, layer.area.top, layer.area.right, layer.area.bottom);
            m_device.SetPipeline(*pipeline);
            m_device.SetStencilRef(how.ref);
            Set(c);
            m_device.SetVertexBuffer(0, command.corners.data(), uint32_t(command.corners.size() * sizeof(Corner)), sizeof(Corner));
            m_device.SetIndexBuffer(command.triangles.data(), uint32_t(command.triangles.size() * sizeof(uint32_t)), true);
            m_device.DrawIndexed(uint32_t(command.triangles.size()));
        }
        if (behind)
            Give(behind);
        return pipeline != nullptr;
    }

    // Its filters, one after the other, and then it goes where it belongs
    bool FilmRenderer::EndLayer(Layer& done, Layer& under)
    {
        const Rhi::Rect& area = done.area;
        Rhi::Texture* now = done.color;
        bool good = true;
        for (const Filter& filter : done.begin->filters)
        {
            if (!good || filter.kind > 2)
                continue;
            const int32_t times = std::max(1, filter.kind == 1 ? filter.flags >> 3 : filter.flags & 31);
            Rhi::Texture* blurred = now;
            for (int32_t i = 0; good && i < times * 2; i++)
            {
                const bool down = i % 2;
                Constants c;
                c.half = std::min((down ? filter.blur_y * m_scale_y : filter.blur_x * m_scale_x) * done.begin->scale / 2 - 0.5f, kMostTaps);
                if (!(c.half > 0))
                    continue;
                Rhi::Texture* const to = Take(false);
                if (!to)
                {
                    good = false;
                    break;
                }
                c.texture = m_device.TextureIndex(*blurred, {}), c.step[down] = 1;
                m_device.ClearTexture(*to, std::array<float, 4>{}.data());
                good = Pass(Shape::Blur, *to, area, c, Mix::Replace);
                if (blurred != now)
                    Give(blurred);
                blurred = to;
            }
            if (good && filter.kind != 1)
            {
                Rhi::Texture* const to = Take(false);
                good = to != nullptr;
                if (to)
                {
                    Constants c;
                    c.texture = m_device.TextureIndex(*now, {}), c.behind = m_device.TextureIndex(*blurred, {}), c.sampler = m_device.SamplerIndex({});
                    c.flags = filter.flags, c.strength = filter.strength;
                    c.color[0] = float(filter.color.r) / 255, c.color[1] = float(filter.color.g) / 255, c.color[2] = float(filter.color.b) / 255, c.color[3] = float(filter.color.a) / 255;
                    if (filter.kind == 0)
                        c.offset[0] = std::cos(filter.angle) * filter.distance * done.begin->scale * m_scale_x, c.offset[1] = std::sin(filter.angle) * filter.distance * done.begin->scale * m_scale_y;
                    m_device.ClearTexture(*to, std::array<float, 4>{}.data());
                    good = Pass(Shape::Shade, *to, area, c, Mix::Replace);
                    if (blurred != now)
                        Give(blurred);
                    blurred = to;
                }
            }
            if (blurred != now)
                Give(now), now = blurred;
        }
        if (good)
        {
            const How how = HowOf(under);
            Constants c;
            c.texture = m_device.TextureIndex(*now, {});
            good = Pass(Shape::Lay, *under.color, area, c, how.mask == Mask::None || how.mask == Mask::Inside ? Mix::Over : Mix::Nothing, under.stencil, how);
        }
        Give(now);
        if (done.stencil)
            Give(done.stencil);
        return good;
    }

    bool FilmRenderer::Commands(const std::vector<Command>& commands, Rhi::Texture& work)
    {
        std::vector<Layer> layers(1);
        layers[0].color = &work, layers[0].area = { 0, 0, int32_t(m_width), int32_t(m_height) };
        for (size_t i = 0; i < commands.size(); i++)
        {
            const Command& one = commands[i];
            Layer& layer = layers.back();
            switch (one.kind)
            {
            case Command::Triangles:
                if (!IsEmpty(layer.area) && !Triangles(one, layer))
                    return false;
                break;
            case Command::MaskBegins:
            {
                if (!layer.stencil)
                {
                    if (!(layer.stencil = Take(true)))
                        return false;
                    m_device.ClearDepth(*layer.stencil, 1, 0);
                }
                OpenMask open;
                if (std::any_of(layer.open.begin(), layer.open.end(), [](const OpenMask& o) { return !o.inside; }))
                {
                    uint8_t used = 0;
                    for (const OpenMask& o : layer.open)
                        used |= o.bit;
                    for (open.bit = 0x80; open.bit & used; open.bit >>= 1)
                        ;
                    if (!(open.bit & kBits))
                        return m_error = "more masks in the shapes of masks than can be told apart", false;
                }
                else if (layer.masks == kCounted)
                    return m_error = "more masks in each other than can be counted", false;
                layer.open.push_back(open);
                break;
            }
            case Command::MaskInside:
                if (layer.open.empty() || layer.open.back().inside)
                    return m_error = "a mask that never began", false;
                layer.open.back().inside = true;
                layer.masks += layer.open.back().bit == 0;
                break;
            case Command::MaskEnds:
            {
                if (layer.open.empty() || !layer.open.back().inside)
                    return m_error = "a mask that never began", false;
                const uint8_t bit = layer.open.back().bit;
                layer.open.pop_back();
                layer.masks -= bit == 0;
                // Where the stencil is more than it was becomes as it was
                const How how = bit ? How{ Mask::Drop, 0, bit, bit } : How{ Mask::Drop, layer.masks, kCounted, kCounted };
                if (!IsEmpty(layer.area) && !Pass(Shape::Lay, *layer.color, layer.area, {}, Mix::Nothing, layer.stencil, how))
                    return false;
                break;
            }
            case Command::LayerBegins:
            {
                Layer next;
                next.begin = &one, next.area = AreaOf(commands, i);
                if (!(next.color = Take(false)))
                    return false;
                m_device.ClearTexture(*next.color, std::array<float, 4>{}.data());
                layers.push_back(std::move(next));
                break;
            }
            case Command::LayerEnds:
            {
                if (layers.size() < 2)
                    return m_error = "a layer that never began", false;
                Layer done = std::move(layers.back());
                layers.pop_back();
                if (IsEmpty(done.area))
                {
                    Give(done.color);
                    if (done.stencil)
                        Give(done.stencil);
                }
                else if (!EndLayer(done, layers.back()))
                    return false;
                break;
            }
            }
        }
        return true;
    }

    bool FilmRenderer::Draw(Rhi::Texture& target, const Rhi::Rect& place, const std::vector<Command>& commands, float width, float height, bool loading, uint32_t samples, bool with_alpha)
    {
        m_error.clear();
        if (commands.empty() || IsEmpty(place) || !(width > 0) || !(height > 0))
            return true;
        const Rhi::ScopedMarker marker(m_device, "Film of the interface");
        samples = std::max(samples, 1u);
        const uint32_t w = uint32_t(place.right - place.left) * samples, h = uint32_t(place.bottom - place.top) * samples;
        if (w != m_width || h != m_height)
            m_colors.clear(), m_stencils.clear(), m_width = w, m_height = h;
        for (std::vector<Surface>* const all : { &m_colors, &m_stencils })
            for (Surface& one : *all)
                one.used = false;
        m_loading = loading, m_scale_x = float(w) / width, m_scale_y = float(h) / height;
        Rhi::Texture* const work = Take(false);
        if (!work)
            return false;
        Constants c;
        c.samples = int32_t(samples), c.origin[0] = place.left, c.origin[1] = place.top;
        c.texture = m_device.TextureIndex(target, {}), c.flags = loading ? 1 : with_alpha ? 2 : 0;
        if (!Pass(Shape::Enlarge, *work, { 0, 0, int32_t(w), int32_t(h) }, c, Mix::Replace) || !Commands(commands, *work))
            return false;
        c.texture = m_device.TextureIndex(*work, {}), c.strength = loading ? 1 / kLoadingPower : 0;
        return Pass(Shape::Reduce, target, place, c, with_alpha ? Mix::Replace : Mix::ReplaceColor);
    }
}

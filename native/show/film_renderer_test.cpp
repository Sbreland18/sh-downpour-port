// What films look like once the graphics layer has drawn them, read back and compared with what the colors should be. No picture of the game is needed.
// "d3d12" or "vulkan"; 77 (skipped) where that is not there.
#include "film_renderer.h"
#include "test_device.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace Native::Flash;
using Native::Show::FilmRenderer;

namespace
{
    int g_failures = 0;
    void Expect(bool good, const char* what)
    {
        if (!good)
            g_failures++, std::printf("not so: %s\n", what);
    }

    constexpr uint32_t kWidth = 200, kHeight = 100; // two pixels to one of the view
    Command Rectangle(Box at, Color color, Box over = { 0, 0, 1, 1 })
    {
        Command one;
        one.paint.color = color;
        one.corners = { { at.left, at.top, over.left, over.top }, { at.right, at.top, over.right, over.top }, { at.right, at.bottom, over.right, over.bottom }, { at.left, at.bottom, over.left, over.bottom } };
        one.triangles = { 0, 1, 2, 0, 2, 3 };
        return one;
    }
    Command Mark(Command::Kind kind)
    {
        Command one;
        one.kind = kind;
        return one;
    }
    constexpr Color kRed{ 255, 0, 0, 255 }, kGreen{ 0, 255, 0, 255 }, kBlue{ 0, 0, 255, 255 }, kWhite{ 255, 255, 255, 255 };

    struct Canvas
    {
        Rhi::Device& device;
        std::unique_ptr<Rhi::Texture> target, picture;
        FilmRenderer films;
        std::vector<uint8_t> seen;
        std::string error; // of the last drawing

        explicit Canvas(Rhi::Device& d) : device(d), films(d, [this](const Movie&, const Picture& which) { return which.name == u"missing" ? FilmRenderer::Found() : FilmRenderer::Found{ picture.get(), which.name == u"gamma" }; })
        {
            Rhi::TextureDesc desc;
            desc.width = kWidth, desc.height = kHeight, desc.render_target = true, desc.name = "Test picture";
            desc.clear_color[0] = desc.clear_color[1] = desc.clear_color[2] = 0.2f, desc.clear_color[3] = 0.4f;
            target = device.CreateTexture(desc);
            desc.render_target = false, desc.width = 4, desc.height = 2;
            picture = device.CreateTexture(desc);
            const uint8_t red[4] = { 255, 0, 0, 255 }, green[4] = { 0, 255, 0, 255 }, blue[4] = { 0, 0, 255, 255 }, clear[4] = { 255, 255, 255, 0 };
            uint8_t texels[2][4][4];
            for (int x = 0; x < 4; x++)
                std::memcpy(texels[0][x], x < 2 ? red : green, 4), std::memcpy(texels[1][x], x < 2 ? blue : clear, 4);
            device.UploadTexture(*picture, texels, 16);
        }
        // Over a gray of 51 with an alpha of 102
        bool Draw(const std::vector<Command>& commands, Rhi::Rect place = { 0, 0, int32_t(kWidth), int32_t(kHeight) }, uint32_t samples = 2, bool loading = false)
        {
            const float gray[4] = { 0.2f, 0.2f, 0.2f, 0.4f };
            device.ClearTexture(*target, gray);
            const bool good = films.Draw(*target, place, commands, 100, 50, loading, samples);
            error = films.Error();
            return device.EndFrame(nullptr, 0) && device.ReadTexture(*target, seen) && good;
        }
        const uint8_t* At(float x, float y) const { return &seen[(size_t(y * 2) * kWidth + size_t(x * 2)) * 4]; }
        bool Is(float x, float y, int r, int g, int b, int near_enough = 1) const
        {
            const uint8_t* const p = At(x, y);
            const bool good = std::abs(p[0] - r) <= near_enough && std::abs(p[1] - g) <= near_enough && std::abs(p[2] - b) <= near_enough && p[3] == 102;
            if (!good)
                std::printf("at %.1f %.1f: %d %d %d %d, not %d %d %d\n", x, y, p[0], p[1], p[2], p[3], r, g, b);
            return good;
        }
    };

    void Fills(Canvas& c)
    {
        Command half = Rectangle({ 10, 10, 30, 30 }, { 255, 0, 0, 128 }), tinted = Rectangle({ 40, 10, 60, 30 }, kWhite);
        tinted.tint.by = { 0.5f, 0, 1, 1 }, tinted.tint.plus = { 0, 51, -51, 0 };
        Expect(c.Draw({ half, tinted }), "colors are drawn");
        if (!c.error.empty())
            std::printf("%s\n", c.error.c_str());
        Expect(c.Is(5, 5, 51, 51, 51) && c.Is(9, 20, 51, 51, 51) && c.Is(31, 20, 51, 51, 51), "beside them all is as it was");
        Expect(c.Is(20, 20, 153, 25, 25) && c.Is(10, 10, 153, 25, 25) && c.Is(29.5f, 29.5f, 153, 25, 25), "one that is half there");
        Expect(c.Is(50, 20, 128, 51, 204), "one with a tint");

        Command slope = Rectangle({ 0, 0, 100, 20 }, {});
        slope.paint.kind = Fill::Linear, slope.paint.stops = { { 0, kRed }, { 51, kGreen }, { 255, kBlue } };
        Command round = Rectangle({ 0, 20, 40, 50 }, {}, { -1, -1, 1, 1 });
        round.paint.kind = Fill::Radial, round.paint.stops = { { 0, kWhite }, { 128, kWhite }, { 128, kRed }, { 255, kRed } };
        Command there = Rectangle({ 50, 20, 100, 30 }, {}, { 0, 0, 4, 1 }), focal = Rectangle({ 50, 30, 90, 50 }, {}, { -1, -1, 1, 1 });
        there.paint.kind = Fill::Linear, there.paint.spread = 2, there.paint.stops = { { 0, kRed }, { 255, kBlue } };
        focal.paint.kind = Fill::Focal, focal.paint.focus = 0.5f, focal.paint.stops = { { 0, kWhite }, { 255, { 0, 0, 0, 255 } } };
        Expect(c.Draw({ slope, round, there, focal }), "slopes are drawn");
        Expect(c.Is(10, 5, 127, 128, 0, 3) && c.Is(20, 5, 0, 254, 0, 3) && c.Is(60, 5, 0, 127, 128, 3), "from one color to the next");
        Expect(c.Is(20, 35, 255, 255, 255) && c.Is(3, 35, 255, 0, 0) && c.Is(0, 20, 255, 0, 0), "around a place, with an edge");
        Expect(c.Is(50 + 6.25f, 25, 127, 0, 128, 3) && c.Is(50 + 18.75f, 25, 127, 0, 128, 3), "again and again");
        Expect(c.Is(80, 40, 250, 250, 250, 8) && c.Is(85, 40, 127, 127, 127, 8) && c.Is(60, 40, 85, 85, 85, 8), "from a place beside the middle");
        there.paint.spread = 1;
        Command letters = Rectangle({ 0, 0, 20, 20 }, { 128, 255, 0, 255 }), plain = Rectangle({ 20, 0, 40, 20 }, { 128, 255, 0, 255 });
        letters.paint.letters = true;
        Expect(c.Draw({ letters, plain }, { 0, 0, int32_t(kWidth), int32_t(kHeight) }, 2, true) && c.Is(10, 10, 68, 255, 0) && c.Is(30, 10, 136, 255, 0) && c.Is(70, 40, 0, 0, 0), "as a loading film, on black");
        Expect(c.Draw({ there }) && c.Is(50 + 12, 25, 10, 0, 245, 6) && c.Is(50 + 24.5f, 25, 250, 0, 5, 6), "there and back");
    }

    void Pictures(Canvas& c)
    {
        const auto movie = std::make_shared<Movie>();
        const Picture there{ u"there", u"", 0, 4, 2 }, missing{ u"missing", u"", 0, 4, 2 };
        const auto of = [&](Command one, Fill::Kind kind, const Picture& picture, Box part) { return one.paint.kind = kind, one.paint.movie = movie, one.paint.picture = &picture, one.paint.part = part, one; };
        Expect(c.Draw({ of(Rectangle({ 0, 0, 40, 40 }, {}), Fill::ClippedHard, there, { 0, 0, 1, 1 }), of(Rectangle({ 60, 0, 100, 40 }, {}, { 0, 0, 2, 2 }), Fill::TiledHard, there, { 0, 0, 1, 1 }), of(Rectangle({ 0, 40, 100, 50 }, {}), Fill::Clipped, missing, { 0, 0, 1, 1 }) }), "pictures are drawn");
        Expect(c.Is(5, 5, 255, 0, 0) && c.Is(35, 5, 0, 255, 0) && c.Is(5, 35, 0, 0, 255) && c.Is(35, 35, 51, 51, 51), "a picture, with a hole");
        Expect(c.Is(65, 5, 255, 0, 0) && c.Is(85, 5, 255, 0, 0) && c.Is(95, 25, 0, 255, 0) && c.Is(85, 35, 0, 0, 255), "a picture again and again");
        Expect(c.Is(50, 45, 51, 51, 51), "one that is not there");
        // One whose colors are stored with a gamma, half way from a red texel to a green one: each is 127 there
        const Picture gamma{ u"gamma", u"", 0, 4, 2 };
        Expect(c.Draw({ of(Rectangle({ 0, 0, 100, 40 }, {}), Fill::Clipped, gamma, { 0, 0, 1, 0.5f }) }, { 0, 0, int32_t(kWidth), int32_t(kHeight) }, 1) && c.Is(50, 20, 62, 65, 0, 4) && c.Is(5, 20, 255, 0, 0), "one with a gamma");
        // Smooth, but with nothing of what is beside its part
        Expect(c.Draw({ of(Rectangle({ 0, 0, 40, 40 }, {}), Fill::Clipped, there, { 0.5f, 0, 1, 0.5f }), of(Rectangle({ 50, 0, 90, 40 }, {}), Fill::Clipped, there, { 0, 0, 1, 0.5f }) }), "parts of pictures are drawn");
        Expect(c.Is(0, 0, 0, 255, 0) && c.Is(39, 39, 0, 255, 0) && c.Is(0, 39, 0, 255, 0), "only the part");
        Expect(c.Is(70, 20, 127, 128, 0, 8) && c.Is(52, 20, 255, 0, 0), "from one texel to the next");
    }

    void Masks(Canvas& c)
    {
        const auto begins = Mark(Command::MaskBegins), inside = Mark(Command::MaskInside), ends = Mark(Command::MaskEnds);
        const Command all = Rectangle({ 0, 0, 100, 50 }, kRed), over = Rectangle({ 0, 0, 100, 50 }, kGreen);
        Expect(c.Draw({ begins, Rectangle({ 10, 10, 50, 40 }, kWhite), Rectangle({ 20, 10, 60, 40 }, kWhite), inside, all, begins, Rectangle({ 30, 0, 100, 20 }, kWhite), inside, over, ends, ends, Rectangle({ 0, 45, 100, 50 }, kBlue) }), "masks are drawn");
        Expect(c.Is(5, 5, 51, 51, 51) && c.Is(65, 15, 51, 51, 51) && c.Is(40, 5, 51, 51, 51), "nothing outside of a mask, nor the mask itself");
        Expect(c.Is(15, 30, 255, 0, 0) && c.Is(30, 30, 255, 0, 0) && c.Is(55, 30, 255, 0, 0), "in one, also where its shapes lie over each other");
        Expect(c.Is(40, 15, 0, 255, 0) && c.Is(25, 15, 255, 0, 0), "in two");
        Expect(c.Is(50, 47, 0, 0, 255), "after them");
        // The second begins with nothing of the first
        Expect(c.Draw({ begins, Rectangle({ 0, 0, 20, 50 }, kWhite), inside, all, ends, begins, Rectangle({ 80, 0, 100, 50 }, kWhite), inside, over, ends }) && c.Is(10, 20, 255, 0, 0) && c.Is(90, 20, 0, 255, 0) && c.Is(50, 20, 51, 51, 51), "one after the other");
        // What masks is masked itself, in parts
        Expect(c.Draw({ begins, begins, Rectangle({ 0, 0, 40, 50 }, kWhite), inside, Rectangle({ 20, 0, 100, 25 }, kWhite), ends, Rectangle({ 80, 0, 100, 50 }, kWhite), inside, all, ends, Rectangle({ 0, 40, 10, 50 }, kBlue) }), "a mask in the shape of one is drawn");
        Expect(c.Is(30, 10, 255, 0, 0) && c.Is(10, 10, 51, 51, 51) && c.Is(60, 10, 51, 51, 51) && c.Is(30, 40, 51, 51, 51) && c.Is(90, 40, 255, 0, 0) && c.Is(5, 45, 0, 0, 255), "a mask in the shape of one");
        Expect(!c.Draw({ ends }) && !c.error.empty() && !c.Draw({ inside }), "a mask that never began");
    }

    void Blends(Canvas& c)
    {
        const auto with = [](Box at, Color color, uint8_t blend) { Command one = Rectangle(at, color); return one.blend = blend, one; };
        const Color other{ 102, 204, 0, 255 };
        std::vector<Command> all;
        const uint8_t kinds[] = { 1, 3, 4, 5, 6, 7, 8, 9, 10, 13, 14 };
        const int expected[][3] = { { 102, 204, 0 }, { 20, 41, 0 }, { 133, 214, 51 }, { 102, 204, 51 }, { 51, 51, 0 }, { 51, 153, 51 }, { 153, 255, 51 }, { 0, 0, 51 }, { 204, 204, 204 }, { 41, 82, 0 }, { 41, 173, 0 } };
        for (size_t i = 0; i < std::size(kinds); i++)
            all.push_back(with({ float(i) * 9, 0, float(i) * 9 + 8, 20 }, other, kinds[i]));
        Color half = other;
        half.a = 128;
        all.push_back(with({ 0, 30, 20, 50 }, half, 3));
        Expect(c.Draw(all), "blends are drawn");
        for (size_t i = 0; i < std::size(kinds); i++)
            if (!c.Is(float(i) * 9 + 4, 10, expected[i][0], expected[i][1], expected[i][2]))
                Expect(false, ("blend " + std::to_string(kinds[i])).c_str());
        Expect(c.Is(8.5f, 10, 51, 51, 51) && c.Is(10, 40, 36, 46, 25), "between them, and one that is half there");
    }

    void Layers(Canvas& c)
    {
        const auto layer = [](std::vector<Filter> filters) { Command one = Mark(Command::LayerBegins); return one.filters = std::move(filters), one; };
        const Command box = Rectangle({ 40, 20, 60, 30 }, kRed);
        const auto end = Mark(Command::LayerEnds);
        Filter shadow;
        shadow.color = kBlue, shadow.distance = 10, shadow.angle = 0, shadow.strength = 1, shadow.flags = 0x21;
        Expect(c.Draw({ layer({ shadow }), box, end }) && c.Is(50, 25, 255, 0, 0) && c.Is(65, 25, 0, 0, 255) && c.Is(75, 25, 51, 51, 51) && c.Is(35, 25, 51, 51, 51), "a shadow to the right");
        shadow.flags = 0x01;
        Expect(c.Draw({ layer({ shadow }), box, end }) && c.Is(45, 25, 51, 51, 51) && c.Is(65, 25, 0, 0, 255), "only the shadow");
        shadow.flags = 0x61;
        Expect(c.Draw({ layer({ shadow }), box, end }) && c.Is(55, 25, 51, 51, 51) && c.Is(65, 25, 0, 0, 255), "a shadow with a hole");
        shadow.flags = 0xA1;
        Expect(c.Draw({ layer({ shadow }), box, end }) && c.Is(45, 25, 0, 0, 255) && c.Is(55, 25, 255, 0, 0) && c.Is(65, 25, 51, 51, 51), "a shadow inside");
        Filter blur;
        blur.kind = 1, blur.blur_x = 10, blur.blur_y = 0, blur.flags = 1 << 3;
        Expect(c.Draw({ layer({ blur }), box, end }) && c.Is(50, 25, 255, 0, 0) && c.Is(40, 25, 156, 24, 24, 6) && c.Is(33, 25, 51, 51, 51) && c.Is(50, 19, 51, 51, 51), "a blur to both sides");
        Filter glow;
        glow.kind = 2, glow.color = kGreen, glow.blur_x = glow.blur_y = 6, glow.strength = 2, glow.flags = 0x21;
        Expect(c.Draw({ layer({ glow }), box, end }) && c.Is(50, 25, 255, 0, 0) && c.At(50, 31)[1] > 150 && c.Is(50, 40, 51, 51, 51), "a glow around");
        // In a layer: a mask of its own, and a mask around the layer
        const auto begins = Mark(Command::MaskBegins), inside = Mark(Command::MaskInside), ends = Mark(Command::MaskEnds);
        shadow.flags = 0x21;
        Expect(c.Draw({ begins, Rectangle({ 0, 0, 65, 50 }, kWhite), inside, layer({ shadow }), begins, Rectangle({ 0, 0, 55, 50 }, kWhite), inside, box, ends, end, ends }) && c.Is(50, 25, 255, 0, 0) && c.Is(60, 25, 0, 0, 255) && c.Is(65.5f, 25, 51, 51, 51), "with masks");
        Command half = Rectangle({ 0, 0, 100, 50 }, { 0, 0, 0, 128 });
        half.blend = 12;
        Command light = box;
        light.blend = 3;
        Expect(c.Draw({ layer({ blur }), light, half, end }) && c.Is(50, 25, 153, 25, 25, 2), "nothing is behind in a layer, and an eraser");
        half.blend = 11;
        Expect(c.Draw({ layer({ blur }), box, half, end }) && c.Is(50, 25, 153, 25, 25, 2), "what is there is as much as this");
        Expect(!c.Draw({ end }), "a layer that never began");
        shadow.distance = 0;
        Expect(c.Draw({ layer({ shadow }), Rectangle({ 200, 200, 300, 300 }, kRed), end }) && c.Is(99, 49, 51, 51, 51), "a layer beside the view");
    }

    void Edges(Canvas& c)
    {
        Command slope;
        slope.paint.color = kWhite, slope.corners = { { 0, 0, 0, 0 }, { 50, 50, 0, 0 }, { 0, 50, 0, 0 } }, slope.triangles = { 0, 1, 2 };
        Expect(c.Draw({ slope }), "a slope is drawn");
        const int one = c.At(25, 25)[0], next = c.At(25.5f, 25)[0], before = c.At(24.5f, 25)[0];
        Expect(one > 100 && one < 230 && next == 51 && before == 255, "its edge is between both colors");
        Expect(c.Draw({ slope }, { 0, 0, int32_t(kWidth), int32_t(kHeight) }, 1) && (c.At(25, 25)[0] == 255 || c.At(25, 25)[0] == 51), "but not with one sample");
        Expect(c.Draw({ Rectangle({ 0, 0, 100, 50 }, kRed) }, { 20, 10, 60, 30 }) && c.Is(9.5f, 10, 51, 51, 51) && c.Is(10, 5, 255, 0, 0) && c.Is(29.5f, 14.5f, 255, 0, 0) && c.Is(30, 10, 51, 51, 51) && c.Is(20, 15, 51, 51, 51), "in a part of the picture");
        Expect(c.Draw({}) && c.Is(20, 15, 51, 51, 51), "nothing");

        // On a picture that something else shows: what is covered becomes solid there, and the rest stays as clear as it was
        const float clear[4] = {};
        c.device.ClearTexture(*c.target, clear);
        const bool good = c.films.Draw(*c.target, { 0, 0, int32_t(kWidth), int32_t(kHeight) }, { Rectangle({ 0, 0, 40, 50 }, kRed), Rectangle({ 50, 0, 80, 50 }, { 0, 255, 0, 128 }) }, 100, 50, false, 2, true);
        Expect(good && c.device.EndFrame(nullptr, 0) && c.device.ReadTexture(*c.target, c.seen), "a film on a clear picture");
        const auto is = [&](float x, int r, int g, int alpha) { const uint8_t* const p = c.At(x, 25); return std::abs(p[0] - r) <= 1 && std::abs(p[1] - g) <= 1 && p[2] == 0 && std::abs(p[3] - alpha) <= 1; };
        Expect(is(20, 255, 0, 255) && is(60, 0, 128, 128) && is(90, 0, 0, 0), "with how much it covers");
    }

    // How many pixels of a draw can be seen (Rhi::Device::CountPixels), which the glow of lamps asks for
    void Counts(Rhi::Device& device)
    {
        Rhi::TextureDesc desc;
        desc.width = desc.height = 100, desc.render_target = true, desc.name = "Test picture";
        const std::unique_ptr<Rhi::Texture> color = device.CreateTexture(desc);
        desc.render_target = false, desc.depth_stencil = true, desc.format = Rhi::Format::D32_FLOAT_S8, desc.name = "Test depth";
        const std::unique_ptr<Rhi::Texture> depth = device.CreateTexture(desc);
        std::vector<uint8_t> corners, pixels;
        std::string error;
        if (!device.CompileShader("float4 main(float4 place : TEXCOORD0) : SV_Position { return place; }", false, corners, error) ||
            !device.CompileShader("float4 main() : SV_Target0 { return 0; }", true, pixels, error))
            return Expect(false, error.c_str());
        Rhi::PipelineDesc how;
        how.vertex_shader = &corners, how.pixel_shader = &pixels, how.write_mask = 0;
        how.elements = { { 0, Rhi::Format::R32G32B32A32_FLOAT, 0, 0 } };
        how.depth_format = Rhi::Format::D32_FLOAT_S8, how.depth_test = true, how.depth_func = Rhi::CompareFunc::LessEqual;
        const std::unique_ptr<Rhi::Pipeline> pipeline = device.CreatePipeline(how);
        if (!pipeline)
            return Expect(false, "a pipeline that counts");

        const auto begin = [&] { // with something near in the 20 columns on the left
            const float black[4] = {};
            const Rhi::Rect covered{ 0, 0, 20, 100 };
            device.ClearTexture(*color, black), device.ClearDepth(*depth, 1, 0), device.ClearDepth(*depth, 0, 0, &covered);
            device.SetRenderTarget(*color, depth.get()), device.SetViewport(0, 0, 100, 100), device.SetScissor(0, 0, 100, 100), device.SetPipeline(*pipeline);
        };
        const auto draw = [&](float left, float top, float right, float bottom) {
            const float l = left / 50 - 1, t = 1 - top / 50, r = right / 50 - 1, b = 1 - bottom / 50;
            const float places[6][4] = { { l, t, 0.5f, 1 }, { r, t, 0.5f, 1 }, { r, b, 0.5f, 1 }, { l, t, 0.5f, 1 }, { r, b, 0.5f, 1 }, { l, b, 0.5f, 1 } };
            device.SetVertexBuffer(0, places, sizeof(places), sizeof(places[0])), device.Draw(6);
        };
        for (int i = 0; i < 6; i++) // the answer comes a few pictures later
        {
            begin();
            device.CountPixels(1), draw(40, 40, 80, 80);
            device.CountPixels(2), draw(10, 0, 30, 10);
            device.CountPixels(3), draw(0, 0, 20, 100);
            device.SetScissor(0, 0, 0, 0), device.CountPixels(4), draw(0, 0, 100, 100); // is not drawn at all
            device.SetScissor(0, 0, 100, 100), draw(40, 40, 80, 80);
            Expect(device.EndFrame(nullptr, 0), "a picture with counts");
        }
        begin();
        const auto counted = [&](uint64_t tag) { uint64_t n = 0; return device.PixelsCounted(tag, n) ? int64_t(n) : -1; };
        Expect(counted(1) == 1600 && counted(2) == 100 && counted(3) == 0, "what can be seen of one in the open, one half behind something, and one behind it");
        Expect(counted(4) <= 0, "one that is not drawn does not count the next");
        Expect(device.EndFrame(nullptr, 0), "the last picture");
    }
}

int main(int count, char** words)
{
    const bool vulkan = count > 1 && std::strcmp(words[1], "vulkan") == 0;
    TestDevice test(vulkan ? Rhi::Backend::Vulkan : Rhi::Backend::D3D12);
    if (!test.device)
        return std::printf("skipped: no %s here\n", vulkan ? "Vulkan" : "Direct3D 12"), 77;
    std::printf("%s\n", test.device->AdapterName().c_str());
    {
        Canvas c(*test.device);
        for (const auto part : { Fills, Pictures, Masks, Blends, Layers, Edges })
            part(c);
    }
    Counts(*test.device);
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

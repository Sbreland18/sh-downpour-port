// Outlines that become triangles, and the list of what a Flash movie looks like: shapes, lines, pictures, letters, masks, and clips that are stretched in nine
// parts. On movies put together here (no game data).

#include "drawing.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>
#include <vector>

namespace
{
    using namespace Native::Flash;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(double a, double b, double by = 0.01) { return std::fabs(a - b) <= by * std::max(1.0, std::fabs(b)); }

    Edge Straight(Point from, Point to, int32_t left, int32_t right, int32_t line = 0)
    {
        Edge edge;
        edge.from = from, edge.to = to, edge.by = { (from.x + to.x) / 2, (from.y + to.y) / 2 }, edge.left = left, edge.right = right, edge.line = line;
        return edge;
    }
    void AddWay(Outline& out, const std::vector<Point>& corners, int32_t left, int32_t right, int32_t line = 0)
    {
        for (size_t i = 0; i < corners.size(); i++)
            out.edges.push_back(Straight(corners[i], corners[(i + 1) % corners.size()], left, right, line));
    }
    std::vector<Point> Square(float x, float y, float size) { return { { x, y }, { x + size, y }, { x + size, y + size }, { x, y + size } }; }
    Shape Filled(const Box& box, Fill fill)
    {
        Shape shape;
        shape.bounds = box, shape.outline.fills.push_back(std::move(fill)), shape.outline.layers.push_back(0);
        AddWay(shape.outline, { { box.left, box.top }, { box.right, box.top }, { box.right, box.bottom }, { box.left, box.bottom } }, 0, 1);
        return shape;
    }
    Fill Plain(uint8_t r, uint8_t g, uint8_t b)
    {
        Fill fill;
        fill.color = { r, g, b, 255 };
        return fill;
    }
    Place Put(uint16_t depth, uint16_t character, Placing at = {})
    {
        Place place;
        place.depth = depth, place.character = character, place.placing = at;
        return place;
    }
    Box Around(const Command& command)
    {
        Box box{ 1e9f, 1e9f, -1e9f, -1e9f };
        for (const Corner& c : command.corners)
            box = { std::min(box.left, c.x), std::min(box.top, c.y), std::max(box.right, c.x), std::max(box.bottom, c.y) };
        return box;
    }
    bool Is(const Box& a, const Box& b) { return Near(a.left, b.left) && Near(a.top, b.top) && Near(a.right, b.right) && Near(a.bottom, b.bottom); }
    std::vector<int> Kinds(const std::vector<Command>& list)
    {
        std::vector<int> out;
        for (const Command& one : list)
            out.push_back(one.kind);
        return out;
    }
}

int main()
{
    try
    {
        // ---- Triangles ----
        {
            Outline ring;
            AddWay(ring, Square(0, 0, 100), 0, 1), AddWay(ring, Square(25, 25, 50), 0, 1);
            Expect(Near(AreaOf(FillOf(ring, 1, 0.1f)), 7500), "a square with a hole");
            Outline two;
            AddWay(two, Square(0, 0, 100), 0, 1), AddWay(two, Square(25, 25, 50), 1, 2);
            Expect(Near(AreaOf(FillOf(two, 1, 0.1f)), 7500) && Near(AreaOf(FillOf(two, 2, 0.1f)), 2500), "one color within another");
            Outline within;
            AddWay(within, Square(0, 0, 100), 0, 1), within.edges.push_back(Straight({ 0, 50 }, { 100, 50 }, 1, 1, 1));
            Expect(Near(AreaOf(FillOf(within, 1, 0.1f)), 10000), "a line with the same on both sides is no border");
            Outline tie;
            AddWay(tie, { { 0, 0 }, { 100, 100 }, { 100, 0 }, { 0, 100 } }, 0, 1);
            Expect(Near(AreaOf(FillOf(tie, 1, 0.1f)), 5000), "borders that cross");
            Outline round;
            Point at{ 100, 0 };
            for (int32_t i = 1; i <= 8; i++)
            {
                const double a = i * std::numbers::pi / 4, half = a - std::numbers::pi / 8;
                Edge edge;
                edge.curved = true, edge.from = at, edge.right = 1;
                edge.to = i == 8 ? Point{ 100, 0 } : Point{ 100 * float(std::cos(a)), 100 * float(std::sin(a)) }, edge.by = { 100 * float(std::cos(half) / std::cos(std::numbers::pi / 8)), 100 * float(std::sin(half) / std::cos(std::numbers::pi / 8)) };
                at = edge.to, round.edges.push_back(edge);
            }
            Expect(Near(AreaOf(FillOf(round, 1, 0.01f)), std::numbers::pi * 10000, 0.01) && FillOf(round, 1, 0.01f).triangles.size() > FillOf(round, 1, 5).triangles.size(), "a circle, as fine as asked");

            Outline lines;
            lines.lines.resize(4);
            for (Line& one : lines.lines)
                one.width = 10, one.color = { 0, 0, 0, 255 };
            lines.lines[0].start = lines.lines[0].end = 1, lines.lines[1].start = lines.lines[1].end = 2;
            lines.lines[2].join = 2, lines.lines[2].start = lines.lines[2].end = 1, lines.lines[3].join = 1;
            lines.edges.push_back(Straight({ 0, 0 }, { 100, 0 }, 0, 0, 1)), lines.edges.push_back(Straight({ 0, 50 }, { 100, 50 }, 0, 0, 2));
            AddWay(lines, Square(200, 0, 100), 0, 0, 3), AddWay(lines, Square(400, 0, 100), 0, 0, 4);
            Expect(Near(AreaOf(LineOf(lines, 1, 0.1f, 0)), 1000) && Near(AreaOf(LineOf(lines, 2, 0.1f, 0)), 1100), "a line that ends where it ends, and one that goes on by half its width");
            Expect(Near(AreaOf(LineOf(lines, 3, 0.1f, 0)), 110 * 110 - 90 * 90) && Near(AreaOf(LineOf(lines, 4, 0.1f, 0)), 110 * 110 - 90 * 90 - 4 * 12.5), "sharp corners, and corners cut off; nothing is covered twice");
            Expect(Near(AreaOf(LineOf(lines, 1, 0.1f, 40)), 4000), "a line is never thinner than asked");
            lines.lines[0].start = lines.lines[0].end = 0;
            Expect(Near(AreaOf(LineOf(lines, 1, 0.001f, 0)), 1000 + std::numbers::pi * 25), "round ends");

            Mesh square = FillOf(ring, 1, 0.1f), half = square;
            Cut(square, 40, true), Cut(square, 60, false);
            bool apart = true;
            for (size_t i = 0; i + 2 < square.triangles.size(); i += 3)
            {
                const float x[3] = { square.points[square.triangles[i]].x, square.points[square.triangles[i + 1]].x, square.points[square.triangles[i + 2]].x };
                apart &= *std::max_element(x, x + 3) <= 40.001f || *std::min_element(x, x + 3) >= 39.999f;
            }
            Expect(apart && Near(AreaOf(square), 7500), "cut apart, nothing is lost");
            Keep(half, { 0, 0, 50, 200 });
            Expect(Near(AreaOf(half), 3750), "what is in a box stays");
        }

        // ---- The list ----
        {
            const auto movie = std::make_shared<Movie>();
            movie->bounds = { 0, 0, 12800, 7200 };
            movie->characters.emplace(uint16_t(1), Filled({ 0, 0, 2000, 2000 }, Plain(255, 0, 0)));
            // 2: a part of a picture. The sheet is 256 by 128, the part 64 by 32
            Picture sheet;
            sheet.name = u"sheet", sheet.width = 256, sheet.height = 128, movie->sheets[5] = sheet;
            PictureCrop crop;
            crop.picture = 5, crop.part = { 64, 32, 128, 64 }, movie->characters.emplace(uint16_t(2), crop);
            Fill picture;
            picture.kind = Fill::Clipped, picture.picture = 2, picture.placing = { 20, 0, 0, 20, 0, 0 };
            movie->characters.emplace(uint16_t(3), Filled({ 0, 0, 1280, 640 }, picture));
            // 4: a clip that is stretched in nine parts
            Sprite nine;
            nine.timeline.frames = { { Put(1, 1) } }, nine.grid = Box{ 200, 200, 1800, 1800 };
            movie->characters.emplace(uint16_t(4), nine);
            Fill gradient;
            gradient.kind = Fill::Linear, gradient.placing = { 2000.0f / 32768, 0, 0, 1, 1000, 0 }, gradient.stops = { { 0, { 0, 0, 0, 255 } }, { 255, { 255, 255, 255, 255 } } };
            movie->characters.emplace(uint16_t(6), Filled({ 0, 0, 2000, 2000 }, gradient));
            FieldText field;
            field.bounds = { 0, 0, 1000, 500 }, field.font = 7, field.height = 400, field.text = u"iii", field.outlines = true, field.color = { 1, 2, 3, 255 };
            movie->characters.emplace(uint16_t(8), field);
            Font font;
            font.name = u"boxes", font.has_layout = true, font.units = 20480, font.ascent = 16384, font.descent = 4096, font.codes = { u'i' }, font.advances = { 10240 };
            Outline box;
            AddWay(box, { { 0, -10240 }, { 5120, -10240 }, { 5120, 0 }, { 0, 0 } }, 0, 1), font.glyphs.push_back(box);
            movie->characters.emplace(uint16_t(7), font);

            Place dark = Put(3, 1, { 1, 0, 0, 1, 4000, 0 });
            Tint tint;
            tint.by = { 0.5f, 0.5f, 0.5f, 0.5f }, dark.tint = tint;
            Place mask = Put(10, 1, { 1, 0, 0, 1, 0, 3000 });
            mask.clip_depth = 12;
            Place shadow = Put(20, 8, { 1, 0, 0, 1, 6000, 3000 });
            shadow.filters = std::vector<Filter>{ Filter{} };
            Place unseen = Put(30, 1);
            tint.by[3] = 0, unseen.tint = tint;
            movie->timeline.frames = { { Put(1, 1), Put(2, 3, { 1, 0, 0, 1, 2000, 0 }), dark, Put(4, 4, { 3, 0, 0, 1, 6400, 0 }), Put(5, 6, { 1, 0, 0, 1, 0, 5000 }), mask, Put(11, 1, { 1, 0, 0, 1, 1000, 3000 }), Put(13, 1, { 1, 0, 0, 1, 3000, 3000 }), shadow, unseen } };

            Playback play(movie, Host());
            play.SetView(1280, 720);
            Drawer drawer;
            const std::vector<Command> list = drawer.Draw(play);
            using enum Command::Kind;
            Expect(Kinds(list) == std::vector<int>{ Triangles, Triangles, Triangles, Triangles, Triangles, MaskBegins, Triangles, MaskInside, Triangles, MaskEnds, Triangles, LayerBegins, Triangles, LayerEnds }, "what lies over what, a mask, a layer, and nothing of what is not seen");
            if (list.size() == 14)
            {
                Expect(Is(Around(list[0]), { 0, 0, 200, 200 }) && list[0].paint.color == Color{ 255, 0, 0, 255 }, "a shape, twice as large on the screen");
                Expect(Is(Around(list[1]), { 200, 0, 328, 64 }) && list[1].paint.picture && list[1].paint.picture->name == u"sheet" && list[1].paint.part == Box{ 0.25f, 0.25f, 0.5f, 0.5f } && !list[1].paint.Repeats(), "a part of a picture");
                bool right = true;
                for (const Corner& c : list[1].corners)
                    right &= Near(c.u, (c.x - 200) / 128) && Near(c.v, c.y / 64);
                Expect(right, "where the picture lies on it");
                Expect(list[2].tint.by[0] == 0.5f && list[2].tint.by[3] == 0.5f, "a shape in another tint");
                // From 640 on, three times as wide: the outer parts stay 20 pixels wide
                bool left = false, right_part = false;
                for (const Corner& c : list[3].corners)
                    left |= Near(c.x, 660, 0.0001), right_part |= Near(c.x, 1220, 0.0001);
                Expect(Is(Around(list[3]), { 640, 0, 1240, 200 }) && left && right_part, "a clip that is stretched in nine parts");
                right = list[4].paint.stops.size() == 2;
                for (const Corner& c : list[4].corners)
                    right &= Near(c.u, c.x / 200);
                Expect(right, "colors that become others");
                Expect(Is(Around(list[6]), { 0, 300, 200, 500 }) && Is(Around(list[8]), { 100, 300, 300, 500 }) && Is(Around(list[10]), { 300, 300, 500, 500 }), "the mask, what it hides, and what is above");
                const Box text = Around(list[12]);
                // 20 pixels large, twice that on the screen: letters 10 by 20 pixels, 20 apart, over a line that is 2 + 16 pixels down
                Expect(Is(text, { 604, 316, 654, 336 }) && list[12].paint.color == Color{ 1, 2, 3, 255 } && list[12].triangles.size() == 18 && list[11].filters.size() == 1 && Near(list[11].scale, 2), "letters, in a layer with a shadow");
            }
            Expect(Kinds(drawer.Draw(play)) == Kinds(list), "and the same again");
            play.SetVariable(u"_root._alpha", 0);
            Expect(drawer.Draw(play).empty(), "nothing, once all of it is clear");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

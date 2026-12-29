#include "drawing.h"

#include <algorithm>
#include <cmath>

namespace Native::Flash
{
    namespace
    {
        constexpr float kFine = 0.2f;        // pixels between a curve and what stands for it
        constexpr float kGradient = 16384.0f; // half of the square that a gradient is given in

        float ScaleOf(const Placing& p) { return std::sqrt(std::fabs(p.a * p.d - p.b * p.c)); }
        int32_t LevelOf(float scale) { return std::clamp(int32_t(std::ceil(std::log2(std::max(scale, 1e-9f)))), -20, 8); }
        bool IsSeen(const Tint& tint) { return tint.by[3] * 255 + tint.plus[3] >= 0.5f; }

        Mesh BoxMesh(const Box& box) { return { { { box.left, box.top }, { box.right, box.top }, { box.right, box.bottom }, { box.left, box.bottom } }, { 0, 1, 2, 0, 2, 3 } }; }
        Paint Plain(Color color)
        {
            Paint paint;
            paint.color = color;
            return paint;
        }
        Paint Letters(Color color)
        {
            Paint paint = Plain(color);
            paint.letters = true;
            return paint;
        }
        Color Mixed(Color a, Color b, float part)
        {
            const auto mix = [&](uint8_t x, uint8_t y) { return uint8_t(std::lround(float(x) + (float(y) - float(x)) * part)); };
            return { mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a) };
        }
        // What a shape that changes looks like on its way
        Outline Between(const Morph& morph, float part)
        {
            Outline out = morph.from;
            const auto mix = [&](float a, float b) { return a + (b - a) * part; };
            const auto point = [&](Point a, Point b) { return Point{ mix(a.x, b.x), mix(a.y, b.y) }; };
            const auto placing = [&](const Placing& a, const Placing& b) { return Placing{ mix(a.a, b.a), mix(a.b, b.b), mix(a.c, b.c), mix(a.d, b.d), mix(a.tx, b.tx), mix(a.ty, b.ty) }; };
            for (size_t i = 0; i < std::min(out.edges.size(), morph.to.edges.size()); i++)
            {
                Edge& one = out.edges[i];
                const Edge& to = morph.to.edges[i];
                one.from = point(one.from, to.from), one.by = point(one.by, to.by), one.to = point(one.to, to.to), one.curved |= to.curved;
            }
            for (size_t i = 0; i < std::min(out.fills.size(), morph.to.fills.size()); i++)
            {
                Fill& one = out.fills[i];
                const Fill& to = morph.to.fills[i];
                one.color = Mixed(one.color, to.color, part), one.placing = placing(one.placing, to.placing);
                for (size_t k = 0; k < std::min(one.stops.size(), to.stops.size()); k++)
                    one.stops[k] = { uint8_t(std::lround(mix(one.stops[k].at, to.stops[k].at))), Mixed(one.stops[k].color, to.stops[k].color, part) };
            }
            for (size_t i = 0; i < std::min(out.lines.size(), morph.to.lines.size()); i++)
                out.lines[i].width = uint16_t(std::lround(mix(out.lines[i].width, morph.to.lines[i].width))), out.lines[i].color = Mixed(out.lines[i].color, morph.to.lines[i].color, part);
            return out;
        }
    }

    Tint Combined(const Tint& outer, const Tint& inner)
    {
        Tint out;
        for (size_t i = 0; i < 4; i++)
            out.by[i] = outer.by[i] * inner.by[i], out.plus[i] = inner.plus[i] * outer.by[i] + outer.plus[i];
        return out;
    }

    // ---- What a shape is made of ----

    Paint Drawer::PaintOf(const Fill& fill, const std::shared_ptr<const Movie>& movie, Placing& place) const
    {
        Paint paint;
        paint.kind = fill.kind;
        if (fill.kind == Fill::Solid)
            return paint.color = fill.color, paint;
        const Placing back = Inverse(fill.placing).value_or(Placing{ 0, 0, 0, 0, 0, 0 });
        if (fill.kind == Fill::Linear || fill.kind == Fill::Radial || fill.kind == Fill::Focal)
        {
            paint.stops = fill.stops, paint.spread = fill.spread, paint.focus = fill.focus;
            place = (fill.kind == Fill::Linear ? Placing{ 0.5f / kGradient, 0, 0, 0.5f / kGradient, 0.5f, 0.5f } : Placing{ 1 / kGradient, 0, 0, 1 / kGradient, 0, 0 }) * back;
            return paint;
        }
        const Origin origin = m_play->Resolve(movie, fill.picture);
        const Character* const what = origin.Get();
        paint.movie = origin.movie, paint.part = { 0, 0, 1, 1 };
        float width = 0, height = 0;
        if (const Picture* const picture = what ? std::get_if<Picture>(what) : nullptr)
            paint.picture = picture, width = picture->width, height = picture->height;
        else if (const PictureCrop* const crop = what ? std::get_if<PictureCrop>(what) : nullptr)
            if (const auto sheet = origin.movie->sheets.find(crop->picture); sheet != origin.movie->sheets.end() && sheet->second.width && sheet->second.height)
            {
                const float w = sheet->second.width, h = sheet->second.height;
                paint.picture = &sheet->second, width = crop->part.right - crop->part.left, height = crop->part.bottom - crop->part.top;
                paint.part = { crop->part.left / w, crop->part.top / h, crop->part.right / w, crop->part.bottom / h };
            }
        if (width > 0 && height > 0)
            place = Placing{ 1 / width, 0, 0, 1 / height, 0, 0 } * back;
        return paint;
    }

    std::vector<Drawer::Part> Drawer::Take(const Outline& outline, const std::shared_ptr<const Movie>& movie, float scale) const
    {
        std::vector<Part> out;
        const float fine = kFine / scale, least = 1 / scale;
        const size_t layers = std::max<size_t>(outline.layers.size(), 1);
        for (size_t layer = 0; layer < layers; layer++)
        {
            const size_t first = outline.layers.empty() ? 0 : outline.layers[layer], last = layer + 1 < outline.layers.size() ? outline.layers[layer + 1] : outline.edges.size();
            std::vector<bool> fills(outline.fills.size() + 1), lines(outline.lines.size() + 1);
            for (size_t i = first; i < last; i++)
            {
                const Edge& edge = outline.edges[i];
                for (const int32_t one : { edge.left, edge.right })
                    if (one > 0 && size_t(one) < fills.size())
                        fills[size_t(one)] = true;
                if (edge.line > 0 && size_t(edge.line) < lines.size())
                    lines[size_t(edge.line)] = true;
            }
            for (size_t i = 1; i < fills.size(); i++)
                if (fills[i])
                {
                    Part part;
                    part.mesh = FillOf(outline, int32_t(i), fine, first, last), part.paint = PaintOf(outline.fills[i - 1], movie, part.paint_place);
                    if (!part.mesh.triangles.empty())
                        out.push_back(std::move(part));
                }
            for (size_t i = 1; i < lines.size(); i++)
                if (lines[i])
                {
                    Part part;
                    const Line& line = outline.lines[i - 1];
                    part.mesh = LineOf(outline, int32_t(i), fine, least, first, last), part.paint = line.fill ? PaintOf(*line.fill, movie, part.paint_place) : Plain(line.color);
                    if (!part.mesh.triangles.empty())
                        out.push_back(std::move(part));
                }
        }
        return out;
    }

    const std::vector<Drawer::Part>& Drawer::PartsOf(const Origin& origin, uint16_t ratio, float scale)
    {
        const Character* const what = origin.Get();
        const int32_t level = LevelOf(scale);
        const Morph* const morph = std::get_if<Morph>(what);
        const auto [at, is_new] = m_parts.try_emplace(Key{ what, morph ? ratio : 0u, level });
        if (!is_new)
            return at->second;
        const float as_large = std::exp2(float(level));
        if (morph)
            at->second = Take(Between(*morph, float(ratio) / 65535.0f), origin.movie, as_large);
        else if (const Shape* const shape = std::get_if<Shape>(what))
            at->second = Take(shape->outline, origin.movie, as_large);
        else
        {
            // A picture by itself, a pixel of it to each of the stage
            Fill fill;
            fill.kind = Fill::Clipped, fill.picture = origin.id, fill.placing = { kTwips, 0, 0, kTwips, 0, 0 };
            Part part;
            part.paint = PaintOf(fill, origin.movie, part.paint_place);
            if (part.paint.picture)
            {
                const Point size = Inverse(part.paint_place).value_or(Placing())({ 1, 1 });
                part.mesh = BoxMesh({ 0, 0, size.x, size.y }), at->second.push_back(std::move(part));
            }
        }
        return at->second;
    }

    const Mesh& Drawer::Glyph(const Font& font, int32_t glyph, float scale)
    {
        const int32_t level = LevelOf(scale);
        const auto [at, is_new] = m_glyphs.try_emplace(Key{ &font, uint32_t(glyph), level });
        if (is_new)
            at->second = FillOf(font.glyphs[size_t(glyph)], 1, kFine / std::exp2(float(level)));
        return at->second;
    }

    // ---- The list ----

    void Drawer::Tell(Command::Kind kind)
    {
        m_out.emplace_back();
        m_out.back().kind = kind;
    }

    void Drawer::Add(const Mesh& mesh, const Paint& paint, const Placing& paint_place, const Placing& place, const State& in)
    {
        if (mesh.triangles.empty())
            return;
        Command one;
        one.paint = paint, one.tint = in.as_mask ? Tint() : in.tint, one.blend = in.blend;
        const auto corner = [&](Point at, Point on) {
            const Point to = in.place(at), uv = paint_place(on);
            one.corners.push_back({ to.x, to.y, uv.x, uv.y });
        };
        if (in.grid)
        {
            // In the clip, cut where its nine parts meet; the outer ones keep their size
            const Box &g = *in.grid, &b = in.grid_bounds;
            Mesh cut = mesh;
            for (Point& p : cut.points)
                p = place(p);
            Cut(cut, g.left, true), Cut(cut, g.right, true), Cut(cut, g.top, false), Cut(cut, g.bottom, false);
            const Placing back = Inverse(place).value_or(Placing());
            const auto map = [](float v, float low, float from, float to, float high, float scale) {
                float first = (from - low) / scale, last = (high - to) / scale;
                if (first + last > high - low)
                {
                    const float less = (high - low) / (first + last);
                    first *= less, last *= less;
                }
                const float a = low + first, z = high - last;
                return v < from ? (from > low ? low + (v - low) * (a - low) / (from - low) : v) : v > to ? (high > to ? high - (high - v) * (high - z) / (high - to) : v) : to > from ? a + (v - from) * (z - a) / (to - from) : a;
            };
            for (const Point& p : cut.points)
                corner({ map(p.x, b.left, g.left, g.right, b.right, in.grid_x), map(p.y, b.top, g.top, g.bottom, b.bottom, in.grid_y) }, back(p));
            one.triangles = std::move(cut.triangles);
        }
        else
        {
            for (const Point& p : mesh.points)
                corner(place(p), p);
            one.triangles = mesh.triangles;
        }
        // What is filled alike, one after the other, is one list
        if (paint.kind == Fill::Solid && !m_out.empty() && m_out.back().kind == Command::Triangles && m_out.back().paint.kind == Fill::Solid && m_out.back().paint.color == paint.color && m_out.back().paint.letters == paint.letters && m_out.back().tint == one.tint && m_out.back().blend == one.blend)
        {
            Command& before = m_out.back();
            const uint32_t from = uint32_t(before.corners.size());
            before.corners.insert(before.corners.end(), one.corners.begin(), one.corners.end());
            for (const uint32_t i : one.triangles)
                before.triangles.push_back(from + i);
            return;
        }
        m_out.push_back(std::move(one));
    }

    void Drawer::DrawParts(const std::vector<Part>& parts, const Placing& place, const State& in)
    {
        for (const Part& part : parts)
            Add(part.mesh, part.paint, part.paint_place, place, in);
    }

    void Drawer::DrawFixed(const Origin& origin, const FixedText& text, const State& in)
    {
        const Placing place = text.placing;
        for (const FixedText::Run& run : text.runs)
        {
            const Origin from = m_play->Resolve(origin.movie, run.font);
            const Character* const what = from.Get();
            const Font* const font = what ? std::get_if<Font>(what) : nullptr;
            if (!font)
                continue;
            const float size = run.height / font->units;
            float x = run.x;
            for (const FixedText::Letter& letter : run.letters)
            {
                if (letter.glyph < font->glyphs.size())
                {
                    const Placing at = place * Placing{ size, 0, 0, size, x, run.y };
                    Add(Glyph(*font, int32_t(letter.glyph), ScaleOf(in.place * at)), Letters(run.color), {}, at, in);
                }
                x += letter.advance;
            }
        }
    }

    void Drawer::DrawField(Field& field, const State& in)
    {
        field.Lay();
        const Box& box = field.box;
        if (field.filled)
            Add(BoxMesh(box), Plain(field.fill_color), {}, {}, in);
        const size_t top = field.lines.empty() ? 0 : std::min(size_t(std::max(field.scroll, 1)) - 1, field.lines.size() - 1);
        const float up = field.lines.empty() ? 0 : field.lines[top].y - field.lines[0].y, across = float(field.scroll_across);
        const auto put = [&](const Mesh& mesh, const Paint& paint, const Placing& paint_place, const Placing& at) {
            // What is beyond the field is not seen
            const auto beyond = [&](Point p) { return p = at(p), p.x < box.left || p.x > box.right || p.y < box.top || p.y > box.bottom; };
            if (std::none_of(mesh.points.begin(), mesh.points.end(), beyond))
                return Add(mesh, paint, paint_place, at, in);
            Mesh kept = mesh;
            for (Point& p : kept.points)
                p = at(p);
            Keep(kept, box);
            Add(kept, paint, paint_place * Inverse(at).value_or(Placing()), {}, in);
        };
        for (size_t i = top; i < field.lines.size(); i++)
        {
            const TextLine& line = field.lines[i];
            if (box.top + (line.y - up) * kTwips > box.bottom)
                break;
            for (size_t k = line.letters_from; k < line.letters_to; k++)
            {
                const PlacedLetter& letter = field.letters[k];
                const float x = box.left + (letter.x - across) * kTwips, y = box.top + (letter.y - up) * kTwips;
                if (!letter.picture.empty())
                {
                    const Origin what = m_play->Exported(field.origin.movie, letter.picture);
                    if (!what.Get() || !(std::holds_alternative<Picture>(*what.Get()) || std::holds_alternative<PictureCrop>(*what.Get())))
                        continue;
                    for (const Part& part : PartsOf(what, 0, ScaleOf(in.place)))
                    {
                        const Point size = part.mesh.points[2];
                        if (size.x > 0 && size.y > 0)
                            put(part.mesh, part.paint, part.paint_place, { letter.width * kTwips / size.x, 0, 0, letter.height * kTwips / size.y, x, y - letter.height * kTwips });
                    }
                }
                else if (letter.font.font && letter.glyph >= 0 && size_t(letter.glyph) < letter.font.font->glyphs.size())
                {
                    const float size = letter.size * kTwips / letter.font.font->units;
                    const Placing at{ size, 0, 0, size, x, y };
                    put(Glyph(*letter.font.font, letter.glyph, ScaleOf(in.place * at)), Letters(letter.color), {}, at);
                }
            }
        }
        if (field.border)
        {
            const float wide = 1 / std::max(ScaleOf(in.place), 1e-6f);
            for (const Box& side : { Box{ box.left, box.top, box.right, box.top + wide }, Box{ box.left, box.bottom - wide, box.right, box.bottom }, Box{ box.left, box.top + wide, box.left + wide, box.bottom - wide }, Box{ box.right - wide, box.top + wide, box.right, box.bottom - wide } })
                Add(BoxMesh(side), Plain(field.border_color), {}, {}, in);
        }
    }

    // `in` is that of the clip that the item is in; its grid is that clip's
    void Drawer::DrawItem(Item& item, const State& in)
    {
        State now = in;
        now.tint = Combined(in.tint, item.tint);
        if (item.blend > 1)
            now.blend = item.blend;
        if (!in.as_mask && !IsSeen(now.tint))
            return;
        const auto as_layer = [&](const auto& draw) {
            // Of these only what changes how it looks; the rest stay without
            std::vector<Filter> filters;
            for (const Filter& one : item.filters)
                if (one.kind <= 2)
                    filters.push_back(one);
            if (in.as_mask || filters.empty())
                return draw();
            const size_t before = m_out.size();
            Tell(Command::LayerBegins), m_out.back().filters = std::move(filters), m_out.back().scale = ScaleOf(in.place) * kTwips;
            draw();
            if (m_out.size() == before + 1)
                m_out.pop_back();
            else
                Tell(Command::LayerEnds);
        };
        if (dynamic_cast<Drawing*>(&item))
        {
            const Character* const what = item.origin.Get();
            if (!what)
                return;
            if (in.grid)
                return DrawParts(PartsOf(item.origin, item.ratio, ScaleOf(in.place * item.placing)), item.placing, now);
            now.place = in.place * item.placing;
            if (const FixedText* const text = std::get_if<FixedText>(what))
                return as_layer([&] { DrawFixed(item.origin, *text, now); });
            return DrawParts(PartsOf(item.origin, item.ratio, ScaleOf(now.place)), {}, now);
        }
        now.place = in.place * item.placing, now.grid = nullptr;
        if (Field* const field = dynamic_cast<Field*>(&item))
            return as_layer([&] { DrawField(*field, now); });
        Clip& clip = static_cast<Clip&>(item);
        if (clip.grid && item.placing.b == 0 && item.placing.c == 0 && item.placing.a > 0 && item.placing.d > 0)
            now.grid = &*clip.grid, now.grid_bounds = clip.Bounds(), now.grid_x = item.placing.a, now.grid_y = item.placing.d;
        if (clip.mask && clip.mask->within && !in.as_mask)
        {
            State mask;
            mask.place = m_play->ToView() * clip.mask->within->ToStage(), mask.as_mask = true;
            Tell(Command::MaskBegins), DrawItem(*clip.mask, mask), Tell(Command::MaskInside);
            as_layer([&] { DrawInside(clip, now); });
            return Tell(Command::MaskEnds);
        }
        as_layer([&] { DrawInside(clip, now); });
    }

    void Drawer::DrawInside(Clip& clip, const State& in)
    {
        if (clip.sketch)
            DrawParts(Take(clip.sketch->outline, clip.movie ? clip.movie : m_play->Main(), std::max(ScaleOf(in.place), 1e-6f)), {}, in);
        std::vector<int32_t> masks; // up to which depths
        for (Item* const one : clip.items)
        {
            while (!masks.empty() && one->depth > masks.back())
                masks.pop_back(), Tell(Command::MaskEnds);
            if (one->clip_depth && !in.as_mask)
            {
                State mask = in;
                mask.as_mask = true;
                Tell(Command::MaskBegins), DrawItem(*one, mask), Tell(Command::MaskInside), masks.push_back(one->clip_depth);
                continue;
            }
            const Clip* const inner = dynamic_cast<const Clip*>(one);
            if (one->visible && !(inner && inner->mask_of))
                DrawItem(*one, in);
        }
        for (; !masks.empty(); masks.pop_back())
            Tell(Command::MaskEnds);
    }

    std::vector<Command> Drawer::Draw(Playback& play)
    {
        m_play = &play, m_out.clear();
        State all;
        all.place = play.ToView();
        if (play.Root().visible)
            DrawItem(play.Root(), all);
        return std::move(m_out);
    }
}

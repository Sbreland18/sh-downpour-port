#include "movie.h"

#include "byte_reader.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        // Little-endian values, and numbers of any count of bits from the highest down
        class Reader
        {
        public:
            Reader(std::span<const uint8_t> bytes, size_t at, size_t end) : m_bytes(bytes), m_at(at), m_end(end)
            {
                if (end > bytes.size() || at > end)
                    throw FormatError("a part of a movie that is longer than it");
            }
            size_t At() const { return m_at; }
            size_t End() const { return m_end; }
            size_t Left() const { return m_end - m_at; }
            void MoveTo(size_t at)
            {
                if (at > m_end)
                    throw FormatError("a place outside of a movie");
                m_at = at, m_bit = 0;
            }
            std::span<const uint8_t> Take(size_t count)
            {
                Align();
                if (count > Left())
                    throw FormatError("a movie ends early at " + std::to_string(m_at));
                m_at += count;
                return m_bytes.subspan(m_at - count, count);
            }
            Reader Part(size_t count)
            {
                const size_t from = (Align(), m_at);
                Take(count);
                return { m_bytes, from, from + count };
            }
            uint8_t U8() { return Take(1)[0]; }
            uint16_t U16()
            {
                const auto b = Take(2);
                return uint16_t(b[0] | b[1] << 8);
            }
            int16_t S16() { return int16_t(U16()); }
            uint32_t U32()
            {
                const uint32_t low = U16();
                return low | uint32_t(U16()) << 16;
            }
            float Fixed() { return float(int32_t(U32())) / 65536.0f; }
            float Fixed8() { return float(S16()) / 256.0f; }
            float F32() { return std::bit_cast<float>(U32()); }

            void Align()
            {
                if (m_bit)
                    m_bit = 0, m_at++;
            }
            bool Bit() { return Bits(1); }
            uint32_t Bits(uint32_t count)
            {
                uint32_t v = 0;
                for (; count; count--)
                {
                    if (m_at >= m_end)
                        throw FormatError("a movie ends early at " + std::to_string(m_at));
                    v = v << 1 | (m_bytes[m_at] >> (7 - m_bit) & 1);
                    if (++m_bit == 8)
                        m_bit = 0, m_at++;
                }
                return v;
            }
            int32_t SignedBits(uint32_t count)
            {
                const uint32_t v = Bits(count);
                return count && count < 32 && v >> (count - 1) ? int32_t(v | ~0u << count) : int32_t(v);
            }

            // UTF-8 until a zero
            std::u16string Text()
            {
                Align();
                size_t end = m_at;
                while (end < m_end && m_bytes[end])
                    end++;
                if (end == m_end)
                    throw FormatError("a text without an end in a movie");
                const std::u16string text = Decode(m_bytes.subspan(m_at, end - m_at));
                m_at = end + 1;
                return text;
            }
            std::u16string CountedText() { return Decode(Take(U8())); }

            static std::u16string Decode(std::span<const uint8_t> in)
            {
                std::u16string out;
                for (size_t i = 0; i < in.size();)
                {
                    const uint8_t c = in[i++];
                    const int more = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
                    uint32_t v = more ? c & (0x3F >> more) : c;
                    if (i + size_t(more) > in.size())
                        break;
                    for (int k = 0; k < more; k++)
                        v = v << 6 | (in[i++] & 0x3F);
                    if (v > 0xFFFF)
                        out.push_back(char16_t(0xD7C0 + (v >> 10))), out.push_back(char16_t(0xDC00 | (v & 0x3FF)));
                    else
                        out.push_back(char16_t(v));
                }
                return out;
            }

            Box Bounds()
            {
                Align();
                const uint32_t n = Bits(5);
                Box box;
                box.left = float(SignedBits(n)), box.right = float(SignedBits(n)), box.top = float(SignedBits(n)), box.bottom = float(SignedBits(n));
                Align();
                return box;
            }
            Placing Matrix()
            {
                Align();
                Placing p;
                if (Bit())
                {
                    const uint32_t n = Bits(5);
                    p.a = float(SignedBits(n)) / 65536.0f, p.d = float(SignedBits(n)) / 65536.0f;
                }
                if (Bit())
                {
                    const uint32_t n = Bits(5);
                    p.b = float(SignedBits(n)) / 65536.0f, p.c = float(SignedBits(n)) / 65536.0f;
                }
                const uint32_t n = Bits(5);
                p.tx = float(SignedBits(n)), p.ty = float(SignedBits(n));
                Align();
                return p;
            }
            Tint Colors(bool alpha)
            {
                Align();
                Tint tint;
                const bool plus = Bit(), by = Bit();
                const uint32_t n = Bits(4), count = alpha ? 4 : 3;
                for (uint32_t i = 0; by && i < count; i++)
                    tint.by[i] = float(SignedBits(n)) / 256.0f;
                for (uint32_t i = 0; plus && i < count; i++)
                    tint.plus[i] = float(SignedBits(n));
                Align();
                return tint;
            }
            Color Rgb(bool alpha)
            {
                const auto b = Take(alpha ? 4 : 3);
                return { b[0], b[1], b[2], alpha ? b[3] : uint8_t(255) };
            }

        private:
            std::span<const uint8_t> m_bytes;
            size_t m_at, m_end;
            uint32_t m_bit = 0;
        };

        // ---- Shapes ----

        constexpr int kMorph = 5; // in the place of the number of a DefineShape

        void ReadStops(Reader& r, bool alpha, Fill& fill, Fill* second)
        {
            const uint8_t head = r.U8();
            fill.spread = head >> 6, fill.blend = head >> 4 & 3;
            for (int32_t n = head & 15; n > 0; n--)
            {
                GradientStop one;
                one.at = r.U8(), one.color = r.Rgb(alpha), fill.stops.push_back(one);
                if (second)
                    one.at = r.U8(), one.color = r.Rgb(alpha), second->stops.push_back(one);
            }
            if (fill.kind == Fill::Focal)
                fill.focus = r.Fixed8();
        }

        // `second` is what a shape that changes becomes
        Fill ReadFill(Reader& r, int kind, Fill* second = nullptr)
        {
            const bool alpha = kind >= 3;
            Fill fill;
            fill.kind = Fill::Kind(r.U8());
            if (second)
                second->kind = fill.kind;
            switch (fill.kind)
            {
            case Fill::Solid:
                fill.color = r.Rgb(alpha);
                if (second)
                    second->color = r.Rgb(alpha);
                break;
            case Fill::Linear:
            case Fill::Radial:
            case Fill::Focal:
                fill.placing = r.Matrix();
                if (second)
                    second->placing = r.Matrix();
                ReadStops(r, alpha, fill, second);
                break;
            case Fill::Tiled:
            case Fill::Clipped:
            case Fill::TiledHard:
            case Fill::ClippedHard:
                fill.picture = r.U16();
                fill.placing = r.Matrix();
                if (second)
                    second->picture = fill.picture, second->placing = r.Matrix();
                break;
            default: throw FormatError("a shape is filled in an unknown way: " + std::to_string(fill.kind));
            }
            return fill;
        }

        uint32_t ReadCount(Reader& r)
        {
            const uint32_t n = r.U8();
            return n == 0xFF ? r.U16() : n;
        }

        Line ReadLine(Reader& r, int kind)
        {
            Line line;
            line.width = r.U16();
            if (kind < 4)
            {
                line.color = r.Rgb(kind >= 3);
                return line;
            }
            line.start = uint8_t(r.Bits(2)), line.join = uint8_t(r.Bits(2));
            const bool filled = r.Bit();
            line.keeps_width_x = r.Bit(), line.keeps_width_y = r.Bit(), r.Bit(), r.Bits(5), line.open = r.Bit(), line.end = uint8_t(r.Bits(2));
            if (line.join == 2)
                line.miter = float(r.U16()) / 256.0f;
            if (filled)
                line.fill = ReadFill(r, kind);
            else
                line.color = r.Rgb(true);
            return line;
        }

        void ReadStyles(Reader& r, int kind, Outline& out)
        {
            for (uint32_t n = ReadCount(r); n; n--)
                out.fills.push_back(ReadFill(r, kind));
            for (uint32_t n = ReadCount(r); n; n--)
                out.lines.push_back(ReadLine(r, kind));
        }

        // The edges, each from where the one before it ended. `kind` 0: a letter, which has no styles of its own
        void ReadEdges(Reader& r, int kind, Outline& out)
        {
            r.Align();
            uint32_t fill_bits = r.Bits(4), line_bits = r.Bits(4);
            int32_t fills = 0, lines = 0, left = 0, right = 0, line = 0; // the styles of a new layer come behind those before
            Point at;
            out.layers.push_back(out.edges.size());
            while (true)
            {
                if (r.Bit())
                {
                    Edge edge;
                    edge.from = at, edge.left = left, edge.right = right, edge.line = line;
                    const bool straight = r.Bit();
                    const uint32_t n = r.Bits(4) + 2;
                    if (straight)
                    {
                        Point to = at;
                        if (r.Bit())
                            to.x += float(r.SignedBits(n)), to.y += float(r.SignedBits(n));
                        else if (r.Bit())
                            to.y += float(r.SignedBits(n));
                        else
                            to.x += float(r.SignedBits(n));
                        edge.by = { (at.x + to.x) * 0.5f, (at.y + to.y) * 0.5f }, edge.to = to;
                    }
                    else
                    {
                        edge.curved = true;
                        edge.by.x = at.x + float(r.SignedBits(n)), edge.by.y = at.y + float(r.SignedBits(n));
                        edge.to.x = edge.by.x + float(r.SignedBits(n)), edge.to.y = edge.by.y + float(r.SignedBits(n));
                    }
                    at = edge.to;
                    out.edges.push_back(edge);
                    continue;
                }
                const uint32_t what = r.Bits(5);
                if (!what)
                    break;
                if (what & 1)
                {
                    const uint32_t n = r.Bits(5);
                    at.x = float(r.SignedBits(n)), at.y = float(r.SignedBits(n));
                }
                const auto style = [&](uint32_t bits, int32_t before) { const int32_t v = int32_t(r.Bits(bits)); return v ? v + before : 0; };
                if (what & 2)
                    left = style(fill_bits, fills);
                if (what & 4)
                    right = style(fill_bits, fills);
                if (what & 8)
                    line = style(line_bits, lines);
                if (what & 16)
                {
                    if (kind < 2 || kind == kMorph)
                        throw FormatError("new styles within a shape that cannot have any");
                    fills = int32_t(out.fills.size()), lines = int32_t(out.lines.size()), left = right = line = 0;
                    out.layers.push_back(out.edges.size());
                    r.Align();
                    ReadStyles(r, kind, out);
                    fill_bits = r.Bits(4), line_bits = r.Bits(4);
                }
            }
            r.Align();
            if (kind == 0 || kind == kMorph)
                return;
            for (const Edge& edge : out.edges)
                if (size_t(std::max(edge.left, edge.right)) > out.fills.size() || size_t(edge.line) > out.lines.size())
                    throw FormatError("a shape without a style that it uses");
        }

        Shape ReadShape(Reader& r, int kind)
        {
            Shape shape;
            shape.bounds = r.Bounds();
            if (kind == 4)
                r.Bounds(), shape.by_winding = r.U8() & 4;
            ReadStyles(r, kind, shape.outline);
            ReadEdges(r, kind, shape.outline);
            return shape;
        }

        Morph ReadMorph(Reader& r)
        {
            Morph morph;
            morph.from_bounds = r.Bounds(), morph.to_bounds = r.Bounds();
            const uint32_t length = r.U32();
            const size_t second = r.At() + length;
            for (uint32_t n = ReadCount(r); n; n--)
            {
                Fill to;
                morph.from.fills.push_back(ReadFill(r, kMorph, &to)), morph.to.fills.push_back(to);
            }
            for (uint32_t n = ReadCount(r); n; n--)
            {
                Line from, to;
                from.width = r.U16(), to.width = r.U16(), from.color = r.Rgb(true), to.color = r.Rgb(true);
                morph.from.lines.push_back(from), morph.to.lines.push_back(to);
            }
            ReadEdges(r, kMorph, morph.from), r.MoveTo(second), ReadEdges(r, kMorph, morph.to);
            if (morph.from.edges.size() != morph.to.edges.size())
                throw FormatError("a shape that becomes one with other edges");
            for (size_t i = 0; i < morph.from.edges.size(); i++) // only the first has the styles
            {
                const Edge& edge = morph.from.edges[i];
                if (size_t(std::max(edge.left, edge.right)) > morph.from.fills.size() || size_t(edge.line) > morph.from.lines.size())
                    throw FormatError("a shape without a style that it uses");
                morph.to.edges[i].left = edge.left, morph.to.edges[i].right = edge.right, morph.to.edges[i].line = edge.line;
            }
            return morph;
        }

        // ---- Letters ----

        Font ReadFont(Reader& r)
        {
            Font font;
            const uint8_t flags = r.U8();
            r.U8(); // the language
            font.has_layout = flags & 0x80, font.italic = flags & 2, font.bold = flags & 1;
            const bool wide_places = flags & 8, wide_codes = flags & 4;
            font.name = r.CountedText();
            while (!font.name.empty() && !font.name.back())
                font.name.pop_back();
            const uint32_t count = r.U16();
            const size_t table = r.At();
            std::vector<size_t> places;
            for (uint32_t i = 0; count && i <= count; i++) // the last is where the codes are
                places.push_back(table + (wide_places ? r.U32() : r.U16()));
            for (uint32_t i = 0; i < count; i++)
                r.MoveTo(places[i]), ReadEdges(r, 0, font.glyphs.emplace_back());
            if (count)
                r.MoveTo(places[count]);
            for (uint32_t i = 0; i < count; i++)
                font.codes.push_back(wide_codes ? char16_t(r.U16()) : char16_t(r.U8()));
            if (!font.has_layout)
                return font;
            font.ascent = float(r.U16()), font.descent = float(r.U16()), font.leading = float(r.S16());
            for (uint32_t i = 0; i < count; i++)
                font.advances.push_back(float(r.S16()));
            for (uint32_t i = 0; i < count; i++)
                r.Bounds();
            for (uint32_t n = r.U16(); n; n--)
            {
                const char16_t a = wide_codes ? r.U16() : r.U8(), b = wide_codes ? r.U16() : r.U8();
                font.kerning[{ a, b }] = float(r.S16());
            }
            return font;
        }

        FixedText ReadFixedText(Reader& r, bool alpha)
        {
            FixedText text;
            text.bounds = r.Bounds(), text.placing = r.Matrix();
            const uint32_t glyph_bits = r.U8(), advance_bits = r.U8();
            FixedText::Run run;
            while (const uint8_t head = r.U8())
            {
                run.letters.clear();
                if (head & 8)
                    run.font = r.U16();
                if (head & 4)
                    run.color = r.Rgb(alpha);
                if (head & 1)
                    run.x = float(r.S16());
                if (head & 2)
                    run.y = float(r.S16());
                if (head & 8)
                    run.height = float(r.U16());
                for (uint32_t n = r.U8(); n; n--)
                {
                    const uint32_t glyph = r.Bits(glyph_bits);
                    run.letters.push_back({ glyph, float(r.SignedBits(advance_bits)) });
                }
                r.Align();
                text.runs.push_back(run);
                for (const FixedText::Letter& one : run.letters)
                    run.x += one.advance;
            }
            return text;
        }

        FieldText ReadField(Reader& r)
        {
            FieldText field;
            field.bounds = r.Bounds();
            const bool has_text = r.Bit();
            field.wraps = r.Bit(), field.multiline = r.Bit(), field.password = r.Bit(), field.read_only = r.Bit();
            const bool has_color = r.Bit(), has_most = r.Bit(), has_font = r.Bit(), has_class = r.Bit();
            field.auto_size = r.Bit();
            const bool has_layout = r.Bit();
            field.selectable = !r.Bit(), field.border = r.Bit(), r.Bit(), field.html = r.Bit(), field.outlines = r.Bit();
            if (has_font)
                field.font = r.U16();
            if (has_class)
                field.font_class = r.Text();
            if (has_font || has_class)
                field.height = float(r.U16());
            if (has_color)
                field.color = r.Rgb(true);
            if (has_most)
                field.most = r.U16();
            if (has_layout)
                field.align = r.U8(), field.left = float(r.U16()), field.right = float(r.U16()), field.indent = float(r.S16()), field.leading = float(r.S16()), field.spaced = true;
            field.variable = r.Text();
            if (has_text)
                field.text = r.Text();
            return field;
        }

        // ---- Frames ----

        std::vector<Filter> ReadFilters(Reader& r)
        {
            enum { kShadow, kBlur, kGlow, kBevel, kGradientGlow, kConvolution, kColors, kGradientBevel };
            std::vector<Filter> all;
            for (uint32_t n = r.U8(); n; n--)
            {
                Filter& one = all.emplace_back();
                one.kind = r.U8();
                const auto blur = [&] { one.blur_x = r.Fixed(), one.blur_y = r.Fixed(); };
                const auto way = [&] { one.angle = r.Fixed(), one.distance = r.Fixed(); };
                switch (one.kind)
                {
                case kShadow: one.color = r.Rgb(true), blur(), way(), one.strength = r.Fixed8(), one.flags = r.U8(); break;
                case kBlur: blur(), one.flags = r.U8(); break;
                case kGlow: one.color = r.Rgb(true), blur(), one.strength = r.Fixed8(), one.flags = r.U8(); break;
                case kBevel: one.color = r.Rgb(true), r.Rgb(true), blur(), way(), one.strength = r.Fixed8(), one.flags = r.U8(); break;
                case kGradientGlow:
                case kGradientBevel: r.Take(size_t(r.U8()) * 5), blur(), way(), one.strength = r.Fixed8(), one.flags = r.U8(); break;
                case kColors:
                    for (float& v : one.colors)
                        v = r.F32();
                    break;
                default: throw FormatError("an unknown filter: " + std::to_string(one.kind));
                }
            }
            return all;
        }

        void ReadEvents(Reader& r, uint8_t version, std::vector<KeyCode>& out)
        {
            constexpr uint32_t kKeyPress = 0x20000;
            const auto flags = [&] { return version >= 6 ? r.U32() : r.U16(); };
            r.U16(), flags();
            while (const uint32_t events = flags())
            {
                Reader part = r.Part(r.U32());
                KeyCode one;
                one.events = events;
                if (events & kKeyPress)
                    one.key = part.U8();
                one.code = part.Take(part.Left());
                out.push_back(one);
            }
        }

        Place ReadPlace(Reader& r, uint8_t version, bool more)
        {
            Place place;
            const uint8_t flags = r.U8(), others = more ? r.U8() : 0;
            place.depth = r.U16(), place.moves = flags & 1;
            if (others & 8 || (others & 16 && flags & 2))
                r.Text(); // the name of a class of ActionScript 3
            if (flags & 2)
                place.character = r.U16();
            if (flags & 4)
                place.placing = r.Matrix();
            if (flags & 8)
                place.tint = r.Colors(true);
            if (flags & 16)
                place.ratio = r.U16();
            if (flags & 32)
                place.name = r.Text();
            if (flags & 64)
                place.clip_depth = r.U16();
            if (others & 1)
                place.filters = ReadFilters(r);
            if (others & 2)
                place.blend = r.U8();
            if (others & 4)
                r.U8();
            if (flags & 128)
                ReadEvents(r, version, place.events);
            return place;
        }

        enum Tag : uint16_t
        {
            kEnd = 0, kShowFrame = 1, kShape = 2, kBack = 9, kText = 11, kAction = 12, kShape2 = 22, kPlace2 = 26, kRemove2 = 28, kShape3 = 32, kText2 = 33, kField = 37, kSprite = 39, kLabel = 43, kMorphShape = 46,
            kExport = 56, kInitAction = 59, kAttributes = 69, kPlace3 = 70, kImport2 = 71, kSmooth = 74, kFont3 = 75, kMetadata = 77, kGrid = 78, kShape4 = 83,
            kExporter = 1000, kPicture = 1001, kGradientPicture = 1003, kCrop = 1008, kPicture2 = 1009,
        };

        class MovieReader
        {
        public:
            explicit MovieReader(Movie& movie) : m_movie(movie) {}

            void Tags(Reader& r, Timeline& timeline, bool of_sprite)
            {
                std::vector<Step> steps;
                while (true)
                {
                    const uint16_t head = r.U16(), tag = head >> 6;
                    const uint32_t short_length = head & 63, length = short_length == 63 ? r.U32() : short_length;
                    Reader part = r.Part(length);
                    if (tag == kEnd)
                        break;
                    if (of_sprite && tag != kShowFrame && tag != kPlace2 && tag != kPlace3 && tag != kRemove2 && tag != kAction && tag != kInitAction && tag != kLabel)
                        throw FormatError("a sprite with a part that it cannot have: " + std::to_string(tag));
                    switch (tag)
                    {
                    case kShowFrame: timeline.frames.push_back(std::move(steps)), steps.clear(); break;
                    case kPlace2:
                    case kPlace3: steps.push_back(ReadPlace(part, m_movie.version, tag == kPlace3)); break;
                    case kRemove2: steps.push_back(Remove{ part.U16() }); break;
                    case kAction: steps.push_back(Script{ part.Take(part.Left()) }); break;
                    case kInitAction:
                    {
                        const uint16_t sprite = part.U16();
                        steps.push_back(BeginScript{ sprite, part.Take(part.Left()) });
                        break;
                    }
                    case kLabel: timeline.labels.insert({ part.Text(), uint16_t(timeline.frames.size()) }); break;
                    default: Definition(tag, part); break;
                    }
                }
                if (!steps.empty()) // it was never shown
                    timeline.frames.push_back(std::move(steps));
            }

        private:
            void Definition(uint16_t tag, Reader& r)
            {
                const auto add = [&](uint16_t id, Character&& what) {
                    if (!m_movie.characters.insert({ id, std::move(what) }).second)
                        throw FormatError("two things with the number " + std::to_string(id) + " in a movie");
                };
                switch (tag)
                {
                case kShape:
                case kShape2:
                case kShape3:
                case kShape4:
                {
                    const uint16_t id = r.U16();
                    add(id, ReadShape(r, tag == kShape ? 1 : tag == kShape2 ? 2 : tag == kShape3 ? 3 : 4));
                    break;
                }
                case kMorphShape:
                {
                    const uint16_t id = r.U16();
                    add(id, ReadMorph(r));
                    break;
                }
                case kText:
                case kText2:
                {
                    const uint16_t id = r.U16();
                    add(id, ReadFixedText(r, tag == kText2));
                    break;
                }
                case kField:
                {
                    const uint16_t id = r.U16();
                    add(id, ReadField(r));
                    break;
                }
                case kFont3:
                {
                    const uint16_t id = r.U16();
                    add(id, ReadFont(r));
                    break;
                }
                case kSprite:
                {
                    const uint16_t id = r.U16();
                    r.U16(); // how many frames; those that follow count
                    Sprite sprite;
                    Tags(r, sprite.timeline, true);
                    add(id, std::move(sprite));
                    break;
                }
                case kBack: m_movie.back = r.Rgb(false); break;
                case kGrid:
                {
                    const uint16_t id = r.U16();
                    const Box grid = r.Bounds();
                    m_movie.grids[id] = grid;
                    if (const auto one = m_movie.characters.find(id); one != m_movie.characters.end())
                        if (Sprite* const sprite = std::get_if<Sprite>(&one->second))
                            sprite->grid = grid;
                    break;
                }
                case kExport:
                    for (uint32_t n = r.U16(); n; n--)
                    {
                        const uint16_t id = r.U16();
                        m_movie.exports[r.Text()] = id;
                    }
                    break;
                case kImport2:
                {
                    const std::u16string file = r.Text();
                    r.U8(), r.U8();
                    for (uint32_t n = r.U16(); n; n--)
                    {
                        const uint16_t id = r.U16();
                        m_movie.imports.push_back({ file, r.Text(), id });
                    }
                    break;
                }
                case kAttributes:
                    if (r.U32() & 8)
                        throw FormatError("a movie with ActionScript 3");
                    break;
                case kExporter:
                {
                    const uint16_t version = r.U16();
                    if (version >= 0x10A)
                        r.U32();
                    r.U16(), r.CountedText(), m_movie.name = r.CountedText();
                    break;
                }
                case kPicture:
                case kPicture2:
                {
                    // A number of 32 bits in the newer kind; its upper half is a sort of number: 9 for pictures that others are cut from
                    const uint32_t id = tag == kPicture2 ? r.U32() : r.U16();
                    Picture one;
                    one.format = r.U16(), one.width = r.U16(), one.height = r.U16(), one.name = r.CountedText(), one.file = r.CountedText();
                    if (tag == kPicture2 && id >> 16)
                        m_movie.sheets[uint16_t(id)] = one;
                    else
                        add(uint16_t(id), std::move(one));
                    break;
                }
                case kCrop:
                {
                    const uint16_t id = r.U16();
                    PictureCrop one;
                    one.picture = r.U16();
                    one.part.left = r.U16(), one.part.top = r.U16(), one.part.right = r.U16(), one.part.bottom = r.U16();
                    add(id, std::move(one));
                    break;
                }
                case kGradientPicture:
                {
                    r.U16();
                    Picture one;
                    one.format = r.U16(), one.width = r.U16(), one.height = 1, one.file = r.CountedText();
                    m_movie.gradients.push_back(one);
                    break;
                }
                case kSmooth:
                case kMetadata: break;
                default: throw FormatError("a movie with a part of an unknown kind: " + std::to_string(tag));
                }
            }

            Movie& m_movie;
        };
    }

    int32_t Font::GlyphOf(char16_t code) const
    {
        const auto one = std::find(codes.begin(), codes.end(), code);
        return one == codes.end() ? -1 : int32_t(one - codes.begin());
    }

    const Character* Movie::Find(uint16_t id) const
    {
        const auto one = characters.find(id);
        return one == characters.end() ? nullptr : &one->second;
    }

    std::shared_ptr<const Movie> ReadMovie(std::span<const uint8_t> bytes)
    {
        const auto movie = std::make_shared<Movie>();
        movie->bytes.assign(bytes.begin(), bytes.end());
        Reader r(movie->bytes, 0, movie->bytes.size());
        const auto kind = r.Take(3);
        const std::string word(kind.begin(), kind.end());
        if (word != "GFX" && word != "FWS")
            throw FormatError("this is no Flash movie");
        movie->version = r.U8();
        const uint32_t size = r.U32();
        if (size > bytes.size())
            throw FormatError("a movie that is longer than its file");
        r = Reader(movie->bytes, r.At(), size);
        movie->bounds = r.Bounds();
        movie->rate = float(r.U16()) / 256.0f;
        r.U16(); // how many frames
        MovieReader reader(*movie);
        reader.Tags(r, movie->timeline, false);
        return movie;
    }
}

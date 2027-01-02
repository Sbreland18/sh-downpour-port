// Text fields: their HTML, the looks of their letters, and where each letter stands; TextField and TextFormat for scripts.

#include "playback.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        constexpr float kGutter = 2; // pixels around the text
        constexpr double kNoNumber = std::numeric_limits<double>::quiet_NaN();

        float Twips(float v) { return std::floor(v * kTwips + 0.01f) / kTwips; } // the original measures in whole ones
        bool IsSpace(char16_t c) { return c == u' ' || c == u'\t' || c == u'\n' || c == u'\r'; }
        std::u16string Lower(std::u16string s)
        {
            for (char16_t& c : s)
                if (c >= u'A' && c <= u'Z')
                    c = char16_t(c + 32);
            return s;
        }
        const char16_t* const kAligns[] = { u"left", u"right", u"center", u"justify" };
        const char16_t* const kSizes[] = { u"none", u"left", u"right", u"center" };
        const char16_t* const kVerticals[] = { u"top", u"center", u"bottom" };
        const char16_t* const kVerticalSizes[] = { u"none", u"top", u"center", u"bottom" };
        const char16_t* const kFits[] = { u"none", u"shrink", u"fit" };
        template <size_t N>
        int32_t OneOf(const char16_t* const (&names)[N], const std::u16string& name)
        {
            const std::u16string word = Lower(name);
            for (size_t i = 0; i < N; i++)
                if (word == names[i])
                    return int32_t(i);
            return -1;
        }

        Color ParseColor(const std::u16string& s, Color otherwise)
        {
            const double v = s.empty() ? kNoNumber : Machine::ParseNumber(s[0] == u'#' ? u"0x" + s.substr(1) : s);
            if (std::isnan(v))
                return otherwise;
            const uint32_t c = uint32_t(int64_t(v));
            return { uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c), otherwise.a };
        }
        std::u16string ColorText(const Color& c)
        {
            std::u16string s = u"#";
            for (const uint8_t v : { c.r, c.g, c.b })
                s += { u"0123456789ABCDEF"[v >> 4], u"0123456789ABCDEF"[v & 15] };
            return s;
        }
        double ColorNumber(const Color& c) { return double(uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | c.b); }

        void Add(Paragraph& to, char16_t c, const TextLook& look)
        {
            if (to.runs.empty() || !(to.runs.back().look == look))
                to.runs.push_back({ {}, look });
            to.runs.back().text.push_back(c);
        }

        // One tag of HTML: <font face="x" size='3'>
        struct Tag
        {
            std::u16string name;
            bool closes = false, alone = false;
            std::map<std::u16string, std::u16string> with;
        };
        Tag ReadTag(const std::u16string& s, size_t& i)
        {
            Tag tag;
            i++;
            if (i < s.size() && s[i] == u'/')
                tag.closes = true, i++;
            const auto word = [&] {
                std::u16string w;
                while (i < s.size() && !IsSpace(s[i]) && s[i] != u'>' && s[i] != u'=' && s[i] != u'/')
                    w.push_back(s[i++]);
                return Lower(w);
            };
            const auto spaces = [&] { while (i < s.size() && IsSpace(s[i])) i++; };
            tag.name = word();
            while (i < s.size() && s[i] != u'>')
            {
                spaces();
                if (i < s.size() && s[i] == u'/')
                {
                    tag.alone = true, i++;
                    continue;
                }
                const std::u16string name = word();
                spaces();
                if (i >= s.size() || s[i] == u'>')
                    break;
                if (s[i] != u'=')
                {
                    if (name.empty())
                        i++;
                    continue;
                }
                i++, spaces();
                std::u16string value;
                if (i < s.size() && (s[i] == u'"' || s[i] == u'\''))
                {
                    const char16_t end = s[i++];
                    while (i < s.size() && s[i] != end)
                        value.push_back(s[i++]);
                    i += i < s.size();
                }
                else
                    while (i < s.size() && !IsSpace(s[i]) && s[i] != u'>')
                        value.push_back(s[i++]);
                tag.with[name] = value;
            }
            i += i < s.size();
            return tag;
        }
        char16_t ReadEntity(const std::u16string& s, size_t& i)
        {
            const size_t end = s.find(u';', i);
            if (end == std::u16string::npos || end - i > 8)
                return s[i++];
            const std::u16string name = s.substr(i + 1, end - i - 1);
            char16_t c = 0;
            if (name.size() > 1 && name[0] == u'#')
                c = char16_t(Machine::ParseNumber(name[1] == u'x' ? u"0" + name.substr(1) : name.substr(1)));
            else
                for (const auto& [word, letter] : { std::pair{ u"amp", u'&' }, { u"lt", u'<' }, { u"gt", u'>' }, { u"quot", u'"' }, { u"apos", u'\'' }, { u"nbsp", char16_t(0xA0) } })
                    if (name == word)
                        c = letter;
            if (!c)
                return s[i++];
            return i = end + 1, c;
        }
        std::u16string Escaped(const std::u16string& s)
        {
            std::u16string out;
            for (const char16_t c : s)
                switch (c)
                {
                case u'&': out += u"&amp;"; break;
                case u'<': out += u"&lt;"; break;
                case u'>': out += u"&gt;"; break;
                case u'"': out += u"&quot;"; break;
                default: out.push_back(c);
                }
            return out;
        }
    }

    // ---- What it says ----

    void Field::Mark(Marker& marker) { Item::Mark(marker); }

    std::u16string Field::Text() const
    {
        std::u16string all;
        for (size_t i = 0; i < paragraphs.size(); i++)
        {
            if (i)
                all.push_back(u'\r');
            for (const TextRun& run : paragraphs[i].runs)
                all += run.text;
        }
        if (closed)
            all.push_back(u'\r');
        return all;
    }
    size_t Field::Length() const
    {
        size_t count = paragraphs.size() - 1 + closed;
        for (const Paragraph& one : paragraphs)
            for (const TextRun& run : one.runs)
                count += run.text.size();
        return count;
    }
    void Field::SetText(const std::u16string& given)
    {
        std::u16string text;
        if (!translates || given.empty() || given[0] != u'$' || !play.Outside().translate || !play.Outside().translate(given, text))
            text = given;
        else if (html)
            return SetHtml(text);
        paragraphs.assign(1, { {}, usual_paragraph }), closed = false;
        for (size_t i = 0; i < text.size(); i++)
        {
            const char16_t c = text[i];
            if (c == u'\r' || c == u'\n')
            {
                paragraphs.push_back({ {}, usual_paragraph });
            }
            else
                Add(paragraphs.back(), c, usual);
        }
        Changed();
    }
    void Field::SetHtml(const std::u16string& given)
    {
        std::u16string text;
        if (!translates || given.empty() || given[0] != u'$' || !play.Outside().translate || !play.Outside().translate(given, text))
            text = given;
        struct Open
        {
            std::u16string name;
            TextLook look;
            ParagraphLook paragraph;
        };
        std::vector<Open> open;
        TextLook look = usual;
        ParagraphLook paragraph = usual_paragraph;
        paragraphs.assign(1, { {}, paragraph });
        bool ended = false; // a paragraph is over; the next letter begins another
        const auto begin = [&] {
            if (ended)
                paragraphs.push_back({ {}, paragraph }), ended = false;
        };
        for (size_t i = 0; i < text.size();)
        {
            if (text[i] != u'<')
            {
                const bool raw = text[i] != u'&';
                char16_t c = raw ? text[i++] : ReadEntity(text, i);
                if (raw && condenses && IsSpace(c)) // all of them together are one space, and none between two paragraphs
                {
                    while (i < text.size() && IsSpace(text[i]))
                        i++;
                    if (ended)
                        continue;
                    c = u' ';
                }
                if (c == u'\r' || c == u'\n')
                {
                    begin(), paragraphs.back().blank = look, paragraphs.push_back({ {}, paragraph }); // both for the two of \r\n, as in the original
                    continue;
                }
                begin(), Add(paragraphs.back(), c, look);
                continue;
            }
            const Tag tag = ReadTag(text, i);
            const auto number = [&](const char16_t* name, float now) {
                const auto one = tag.with.find(name);
                if (one == tag.with.end() || one->second.empty())
                    return now;
                const double v = Machine::ParseNumber(one->second);
                return std::isnan(v) || (v <= 0 && std::u16string_view(name) == u"size") ? now : float(v); // "+3" is 3, and not 3 more
            };
            if (tag.closes)
            {
                const auto one = std::find_if(open.rbegin(), open.rend(), [&](const Open& o) { return o.name == tag.name; });
                if (one == open.rend())
                    continue;
                look = one->look, paragraph = one->paragraph, open.erase(std::prev(one.base()), open.end());
                if (tag.name == u"p" || tag.name == u"li")
                    begin(), ended = true;
                continue;
            }
            if (tag.name == u"br" || tag.name == u"sbr")
            {
                begin(), paragraphs.back().blank = look, paragraphs.push_back({ {}, paragraph });
                continue;
            }
            if (tag.name == u"img")
            {
                begin();
                TextLook picture = look;
                const auto source = tag.with.find(u"src");
                // 82F93CE8: whole numbers, with nothing behind them. Sizes below zero are none
                const auto whole = [&](const char16_t* name, bool below) {
                    const auto one = tag.with.find(name);
                    if (one == tag.with.end() || one->second.empty())
                        return 0.0f;
                    const std::u16string& digits = one->second;
                    const bool minus = digits[0] == u'-';
                    int32_t v = 0;
                    for (size_t k = minus || digits[0] == u'+'; k < digits.size(); k++)
                    {
                        if (digits[k] < u'0' || digits[k] > u'9')
                            return 0.0f;
                        v = int32_t(uint32_t(v) * 10 + (digits[k] - u'0'));
                    }
                    return !minus ? float(v) : below ? -float(v) : 0.0f;
                };
                picture.picture = source == tag.with.end() ? u"" : source->second, picture.picture_width = whole(u"width", false), picture.picture_height = whole(u"height", false), picture.picture_up = whole(u"vspace", true);
                Add(paragraphs.back(), u'\xFFFC', picture);
                continue;
            }
            if (!tag.alone)
                open.push_back({ tag.name, look, paragraph });
            if (tag.name == u"p" || tag.name == u"li")
            {
                begin();
                const bool goes_on = !paragraphs.back().runs.empty(), begins = goes_on && (tag.name == u"li" || std::any_of(open.begin(), open.end() - !tag.alone, [](const Open& o) { return o.name == u"p"; }));
                if (begins) // <p> itself begins one only within another <p>
                    paragraphs.push_back({ {}, paragraph });
                if (const auto align = tag.with.find(u"align"); align != tag.with.end())
                    paragraph.align = uint8_t(std::max(OneOf(kAligns, align->second), 0));
                paragraph.bullet = tag.name == u"li";
                if (!goes_on || begins)
                    paragraphs.back().look = paragraph;
            }
            else if (tag.name == u"font")
            {
                if (const auto face = tag.with.find(u"face"); face != tag.with.end())
                    look.font = face->second;
                look.size = number(u"size", look.size), look.spacing = number(u"letterspacing", look.spacing), look.kerning = number(u"kerning", look.kerning) != 0;
                if (const auto color = tag.with.find(u"color"); color != tag.with.end())
                    look.color = ParseColor(color->second, look.color);
                if (const auto alpha = tag.with.find(u"alpha"); alpha != tag.with.end())
                    look.color.a = ParseColor(alpha->second, { 0, 0, look.color.a, 255 }).b;
            }
            else if (tag.name == u"b")
                look.bold = true;
            else if (tag.name == u"i")
                look.italic = true;
            else if (tag.name == u"u")
                look.underlined = true;
            else if (tag.name == u"a")
                look.url = tag.with.contains(u"href") ? tag.with.at(u"href") : u"";
            else if (tag.name == u"textformat")
            {
                paragraph.left = number(u"leftmargin", paragraph.left), paragraph.right = number(u"rightmargin", paragraph.right), paragraph.indent = number(u"indent", paragraph.indent);
                paragraph.block_indent = number(u"blockindent", paragraph.block_indent), paragraph.leading = number(u"leading", paragraph.leading), paragraph.spaced |= tag.with.contains(u"leading");
                for (int32_t bit = 1; const char16_t* const name : { u"leftmargin", u"rightmargin", u"indent", u"blockindent" })
                    paragraph.given |= tag.with.contains(name) ? uint8_t(bit) : uint8_t(0), bit *= 2;
                if (paragraphs.back().runs.empty())
                    paragraphs.back().look = paragraph;
            }
        }
        closed = ended;
        Changed();
    }
    static std::u16string SixPlaces(float v)
    {
        char text[64];
        return std::u16string(text, text + std::snprintf(text, sizeof text, "%f", double(v)));
    }
    std::u16string Field::Html() const
    {
        if (!html)
            return Text();
        std::u16string out;
        const auto number = [](float v) { return Machine::NumberText(double(v)); };
        for (const Paragraph& one : paragraphs)
        {
            const ParagraphLook& p = one.look;
            if (one.runs.empty() && &one == &paragraphs.back() && !closed) // nothing follows the last end of a line
                break;
            out += u"<TEXTFORMAT";
            for (const auto& [name, v] : { std::pair{ u"INDENT", p.indent }, { u"BLOCKINDENT", p.block_indent }, { u"LEFTMARGIN", p.left }, { u"RIGHTMARGIN", p.right }, { u"LEADING", p.leading } })
                if (v != 0)
                    out += std::u16string(u" ") + name + u"=\"" + number(v) + u"\"";
            out += u">";
            const std::u16string tag = p.bullet ? u"LI" : u"P";
            const char16_t* const kNames[] = { u"LEFT", u"RIGHT", u"CENTER", u"JUSTIFY" };
            out += u"<" + tag + u" ALIGN=\"" + kNames[p.align & 3] + u"\">";
            const std::vector<TextRun> nothing{ { u"", one.blank.value_or(usual) } }, &runs = one.runs.empty() ? nothing : one.runs;
            for (size_t i = 0; i < runs.size(); i++)
            {
                const TextRun& run = runs[i];
                const TextLook& look = run.look;
                const auto same = [&](size_t k) { // letters beside these that are in the same mark for the font
                    if (k >= runs.size())
                        return false;
                    const TextLook& other = runs[k].look;
                    return look.font == other.font && look.size == other.size && look.color == other.color && look.spacing == other.spacing && look.kerning == other.kerning;
                };
                if (!same(i - 1))
                    out += u"<FONT FACE=\"" + look.font + u"\" SIZE=\"" + number(std::trunc(look.size)) + u"\" COLOR=\"" + ColorText(look.color) + (look.spacing != 0 ? u"\" LETTERSPACING=\"" + SixPlaces(look.spacing) : u"") + (look.color.a != 255 ? u"\" ALPHA=\"" + ColorText({ 0, 0, look.color.a, 255 }).erase(1, 4) : u"") + u"\" KERNING=\"" + (look.kerning ? u"1" : u"0") + u"\">";
                if (!look.url.empty())
                    out += u"<A HREF=\"" + look.url + u"\">";
                out += look.bold ? u"<B>" : u"", out += look.italic ? u"<I>" : u"", out += look.underlined ? u"<U>" : u"";
                out += look.picture.empty() ? Escaped(run.text) : u"<IMG SRC=\"" + look.picture + u"\">";
                out += look.underlined ? u"</U>" : u"", out += look.italic ? u"</I>" : u"", out += look.bold ? u"</B>" : u"";
                if (!look.url.empty())
                    out += u"</A>";
                if (!same(i + 1))
                    out += u"</FONT>";
            }
            out += u"</" + tag + u"></TEXTFORMAT>";
        }
        return out;
    }

    const TextLook& Field::LookAt(size_t at) const
    {
        for (const Paragraph& one : paragraphs)
        {
            for (const TextRun& run : one.runs)
            {
                if (at < run.text.size())
                    return run.look;
                at -= run.text.size();
            }
            if (!at)
                return one.runs.empty() ? usual : one.runs.back().look;
            at--;
        }
        return usual;
    }
    const ParagraphLook& Field::ParagraphAt(size_t at) const
    {
        for (const Paragraph& one : paragraphs)
        {
            size_t count = 0;
            for (const TextRun& run : one.runs)
                count += run.text.size();
            if (at <= count)
                return one.look;
            at -= count + 1;
        }
        return paragraphs.back().look;
    }
    void Field::Replace(size_t from, size_t to, const std::u16string& text)
    {
        const std::vector<Paragraph> before = std::exchange(paragraphs, { { {}, paragraphs.front().look } });
        const auto put = [&](const TextLook& look, const ParagraphLook& p) {
            for (const char16_t c : text)
                c == u'\r' || c == u'\n' ? paragraphs.push_back({ {}, p }) : Add(paragraphs.back(), c, look);
        };
        size_t at = 0;
        bool done = false;
        for (const Paragraph& one : before)
        {
            if (&one != &before.front() && !(at > from && at <= to)) // the end of the line before is still there
                paragraphs.push_back({ {}, one.look });
            for (const TextRun& run : one.runs)
                for (const char16_t c : run.text)
                {
                    if (at == from && !done)
                        put(run.look, one.look), done = true;
                    if (at < from || at >= to)
                        Add(paragraphs.back(), c, run.look);
                    at++;
                }
            if (at == from && !done)
                put(one.runs.empty() ? usual : one.runs.back().look, one.look), done = true;
            at++;
        }
        if (!done)
            put(usual, usual_paragraph);
        Changed();
    }
    void Field::Change(size_t from, size_t to, const std::function<void(TextLook&)>& look, const std::function<void(ParagraphLook&)>& paragraph)
    {
        size_t at = 0;
        for (Paragraph& one : paragraphs)
        {
            const size_t begin = at;
            Paragraph changed{ {}, one.look };
            for (const TextRun& run : one.runs)
                for (const char16_t c : run.text)
                {
                    TextLook now = run.look;
                    if (at >= from && at < to)
                        look(now);
                    Add(changed, c, now), at++;
                }
            if (begin < to && at >= from)
                paragraph(changed.look);
            one = std::move(changed), at++;
        }
        Changed();
    }

    // ---- Where the letters stand ----

    void Field::Lay()
    {
        if (is_laid)
            return;
        is_laid = true;
        struct Piece // a letter on its way to a line
        {
            FontUse font;
            int32_t glyph;
            float advance, size;
            const TextLook* look;
            char16_t code;
            float high, down; // of a picture
        };
        std::vector<std::pair<uint8_t, float>> taken; // by each line: to which side, and how wide
        const auto lay = [&](float shrink) {
            letters.clear(), lines.clear(), taken.clear(), text_width = 0;
            const float width = std::max((box.right - box.left) / kTwips - 2 * kGutter, 0.0f);
            float y = kGutter;
            size_t first = 0; // of the text
            const TextLook* before = &usual; // a line without letters is as high as one with those before it
            for (const Paragraph& one : paragraphs)
            {
                const ParagraphLook& p = one.look;
                std::vector<Piece> all;
                for (const TextRun& run : one.runs)
                {
                    const FontUse font = play.FindFont(origin.movie, run.look.font, run.look.bold, run.look.italic);
                    const float size = run.look.size * shrink;
                    // 82F28790 and 82F8D7D0: as large as the text says, or else as it is. A dot of the picture lies below the line, and less of it if the text lifts the line
                    float wide = run.look.picture_width, high = run.look.picture_height, down = 0;
                    if (!run.look.picture.empty())
                        if (const Character* const what = play.PictureNamed(origin.movie, run.look.picture).Get())
                        {
                            const Picture* const whole = std::get_if<Picture>(what);
                            const Box part = whole ? Box{ 0, 0, float(whole->width), float(whole->height) } : std::get<PictureCrop>(*what).part;
                            const float tall = part.bottom - part.top;
                            wide = wide ? wide : part.right - part.left, high = high ? high : tall;
                            down = tall > 0 ? (1 - run.look.picture_up) * (high / tall) : 0;
                        }
                    for (const char16_t c : run.text)
                    {
                        Piece piece{ font, -1, 0, size, &run.look, c, high, down };
                        if (!run.look.picture.empty())
                            piece.advance = wide;
                        else if (font.font)
                        {
                            piece.glyph = font.font->GlyphOf(password ? u'*' : c);
                            if (piece.glyph < 0 && c == u'\xA0') // the space that keeps words together
                                piece.glyph = font.font->GlyphOf(u' ');
                            if (piece.glyph >= 0 && size_t(piece.glyph) < font.font->advances.size())
                                piece.advance = font.font->advances[size_t(piece.glyph)] / font.font->units * size;
                            piece.advance += run.look.spacing * shrink;
                            if (run.look.kerning && !all.empty() && all.back().font.font == font.font)
                                if (const auto pair = font.font->kerning.find({ all.back().code, c }); pair != font.font->kerning.end())
                                    all.back().advance += pair->second / font.font->units * size;
                        }
                        piece.advance = std::round(piece.advance * kTwips) / kTwips;
                        all.push_back(piece);
                    }
                }
                if (!one.runs.empty())
                    before = &one.runs.back().look;
                const FontUse plain = one.runs.empty() ? play.FindFont(origin.movie, before->font, before->bold, before->italic) : FontUse{};
                const float left = p.left + p.block_indent + (p.bullet ? 36.0f : 0.0f);
                size_t i = 0;
                bool begins = true;
                do
                {
                    const float indent = left + (begins ? p.indent : 0), room = width - indent - p.right;
                    begins = false;
                    size_t end = i, last_space = std::u16string::npos;
                    float x = 0;
                    while (end < all.size())
                    {
                        const bool space = IsSpace(all[end].code);
                        if (wraps && !space && x + all[end].advance > room && end > i)
                            break;
                        x += all[end].advance;
                        if (space)
                            last_space = end;
                        end++;
                    }
                    if (end < all.size() && last_space != std::u16string::npos && last_space + 1 > i)
                        end = last_space + 1;
                    size_t shown = end; // without the spaces at its end
                    if (end < all.size())
                        while (shown > i && IsSpace(all[shown - 1].code))
                            shown--;
                    TextLine line;
                    line.first = first + i, line.count = end - i, line.y = y, line.letters_from = letters.size();
                    const auto measure = [&](const FontUse& font, float size) {
                        if (font.font && font.font->has_layout)
                            line.ascent = std::max(line.ascent, font.font->ascent / font.font->units * size), line.descent = std::max(line.descent, font.font->descent / font.font->units * size), line.leading = std::max(line.leading, font.font->leading / font.font->units * size);
                        else
                            line.ascent = std::max(line.ascent, size);
                    };
                    float wide = 0;
                    for (size_t k = i; k < end; k++)
                    {
                        if (all[k].look->picture.empty())
                            measure(all[k].font, all[k].size);
                        else
                            line.ascent = std::max(line.ascent, all[k].high - all[k].down), line.descent = std::max(line.descent, all[k].down);
                        if (k < shown)
                            wide += all[k].advance;
                    }
                    if (i == end)
                        measure(all.empty() ? plain : all.back().font, (all.empty() ? before->size : all.back().look->size) * shrink);
                    for (float* const one : { &line.ascent, &line.descent, &line.leading })
                        *one = Twips(*one);
                    line.width = wide, line.height = line.ascent + line.descent + (p.spaced ? p.leading : line.leading);
                    const float over = wraps || !auto_size ? std::max(room - wide, 0.0f) : 0;
                    size_t gaps = 0;
                    for (size_t k = i; k < shown; k++)
                        gaps += IsSpace(all[k].code);
                    const float more = p.align == 3 && end < all.size() && gaps ? over / float(gaps) : 0;
                    line.x = kGutter + indent + (p.align == 1 ? over : p.align == 2 ? over / 2 : 0);
                    x = line.x;
                    for (size_t k = i; k < end; k++)
                    {
                        const Piece& piece = all[k];
                        PlacedLetter letter;
                        letter.font = piece.font, letter.glyph = piece.glyph, letter.x = x, letter.y = y + line.ascent, letter.size = piece.size, letter.color = piece.look->color, letter.picture = piece.look->picture;
                        letter.width = piece.advance, letter.height = piece.high, letter.down = piece.down;
                        letters.push_back(std::move(letter));
                        x += piece.advance + (IsSpace(piece.code) ? more : 0);
                    }
                    line.letters_to = letters.size(), text_width = std::max(text_width, wide + indent + p.right);
                    y += line.height;
                    lines.push_back(line), taken.push_back({ p.align, wide + indent + p.right }), i = end;
                } while (i < all.size());
                first += all.size() + 1;
            }
            // Without what is between the last line and one that would follow, without a last one that has no letters, and nothing without letters at all
            if (closed)
            {
                TextLine after = lines.back();
                after.first = first, after.count = 0, after.y = y, after.width = 0, after.letters_from = after.letters_to = letters.size();
                lines.push_back(after);
            }
            const TextLine& last = lines.size() > 1 && !lines.back().count ? lines[lines.size() - 2] : lines.back();
            text_height = letters.empty() ? 0 : last.y + last.ascent + last.descent - kGutter, text_width = Twips(text_width);
        };
        lay(1);
        const bool as_wide = auto_size && !wraps; // as its text; and that is asked before the letters get smaller to fit the height
        const float full_width = text_width;
        if (fits && !(as_wide && (auto_height || vertical_size)))
        {
            const float width = (box.right - box.left) / kTwips - 2 * kGutter, height = (box.bottom - box.top) / kTwips - 2 * kGutter;
            const auto inside = [&] { return (as_wide || text_width <= width + 0.01f) && text_height <= height + 0.01f; };
            float good = 0, bad = 1;
            if (fits == 2 && inside())
            {
                while (inside() && bad < 64)
                    good = bad, bad *= 2, lay(bad);
            }
            if (!inside())
            {
                for (int32_t i = 0; i < 12; i++)
                {
                    const float middle = (good + bad) / 2;
                    lay(middle), (inside() ? good : bad) = middle;
                }
                lay(good);
            }
        }
        if (as_wide) // the field is as wide as its widest line was before the letters got smaller
            for (size_t i = 0; i < taken.size(); i++)
                if (const auto [side, used] = taken[i]; side == 1 || side == 2)
                {
                    const float over = std::max(full_width - used, 0.0f) / (side == 2 ? 2 : 1);
                    lines[i].x += over;
                    for (size_t k = lines[i].letters_from; k < lines[i].letters_to; k++)
                        letters[k].x += over;
                }
        const float wide = (full_width + 2 * kGutter) * kTwips, high = (text_height + 2 * kGutter) * kTwips;
        const Box before = box;
        if (auto_size)
        {
            if (!wraps)
            {
                const float change = wide - (box.right - box.left);
                if (auto_size == 1)
                    box.right += change;
                else if (auto_size == 2)
                    box.left -= change;
                else
                    box.left -= change / 2, box.right += change / 2;
            }
            if (auto_height && !vertical_size)
            {
                // Where the letters stand in it stays
                const float change = high - (box.bottom - box.top), up = vertical == 0 ? 0 : vertical == 1 ? change / 2 : change;
                box.top -= up, box.bottom += change - up;
            }
        }
        if (vertical_size)
        {
            const float change = high - (box.bottom - box.top);
            if (vertical_size == 1)
                box.bottom += change;
            else if (vertical_size == 3)
                box.top -= change;
            else
                box.top -= change / 2, box.bottom += change / 2;
        }
        if (box != before)
            known.reset();
        const float room = (box.bottom - box.top) / kTwips - 2 * kGutter - text_height;
        if (vertical && room > 0)
        {
            const float down = vertical == 1 ? room / 2 : room;
            for (PlacedLetter& one : letters)
                one.y += down;
            for (TextLine& one : lines)
                one.y += down;
        }
    }

    int32_t Field::Lines()
    {
        Lay();
        const float room = (box.bottom - box.top) / kTwips - 2 * kGutter;
        float high = 0;
        int32_t count = 0;
        for (size_t i = size_t(std::max(scroll, 1)) - 1; i < lines.size(); i++, count++)
            if ((high += lines[i].height) > room + 0.01f && count)
                break;
        return count;
    }
    int32_t Field::MostScroll()
    {
        Lay();
        const float room = (box.bottom - box.top) / kTwips - 2 * kGutter;
        float high = 0;
        size_t first = lines.size() - (lines.size() > 1 && !lines.back().count); // a last one without letters doesn't have to be seen
        while (first > 0 && high + lines[first - 1].height <= room + 0.01f)
            high += lines[--first].height;
        return int32_t(std::min(first, lines.empty() ? 0 : lines.size() - 1)) + 1;
    }

    // ---- For scripts ----

    bool Field::GetSpecial(Machine&, const std::u16string& what, Value& out)
    {
        const auto is = [&](const char16_t* name) { return what == name; };
        const auto give = [&](Value v) { return out = std::move(v), true; };
        if (!what.empty() && what[0] == u'_')
        {
            static const char16_t* const kNames[] = { u"_x", u"_y", u"_xscale", u"_yscale", u"_currentframe", u"_totalframes", u"_alpha", u"_visible", u"_width", u"_height", u"_rotation", u"_target", u"_framesloaded", u"_name",
                u"_droptarget", u"_url", u"_highquality", u"_focusrect", u"_soundbuftime", u"_quality", u"_xmouse", u"_ymouse" };
            for (int32_t i = 0; i < 22; i++)
                if (is(kNames[i]) && i != 4 && i != 5 && i != 12 && i != 17)
                {
                    if (i == 0 || i == 1 || i == 8 || i == 9)
                        Lay(); // its size may follow the text
                    return give(play.GetProperty(this, i));
                }
            if (is(u"_parent"))
                return give(within);
            return false;
        }
        if (is(u"text"))
            return give(Text());
        if (is(u"htmlText"))
            return give(Html());
        if (is(u"length"))
            return give(double(Length()));
        if (is(u"textWidth"))
            return Lay(), give(std::floor(text_width));
        if (is(u"textHeight"))
            return Lay(), give(std::floor(text_height));
        if (is(u"textColor"))
            return give(ColorNumber(usual.color));
        if (is(u"autoSize"))
            return give(kSizes[auto_size]);
        // What nobody has set yet. Once it is set it is a member like others; that of verticalAlign, for example, is then whatever was given
        for (const auto& [name, v] : std::initializer_list<std::pair<const char16_t*, Value>>{ { u"restrict", Value::Nothing() }, { u"mouseWheelEnabled", true }, { u"tabIndex", 0 }, { u"antiAliasType", u"advanced" } })
            if (is(name) && !Own(what))
                return give(v);
        if (is(u"type"))
            return give(input ? u"input" : u"dynamic");
        if (is(u"maxChars"))
            return give(most ? Value(most) : Value::Nothing());
        if (is(u"scroll"))
            return give(scroll);
        if (is(u"maxscroll"))
            return give(MostScroll());
        if (is(u"bottomScroll"))
            return give(scroll + std::max(Lines(), 1) - 1);
        if (is(u"hscroll"))
            return give(scroll_across);
        if (is(u"maxhscroll"))
            return Lay(), give(std::max(0.0f, text_width - ((box.right - box.left) / kTwips - 2 * kGutter)));
        if (is(u"borderColor"))
            return give(ColorNumber(border_color));
        if (is(u"backgroundColor"))
            return give(ColorNumber(fill_color));
        if (is(u"variable"))
            return give(variable.empty() ? Value::Nothing() : Value(variable));
        for (const auto& [name, v] : { std::pair{ u"html", html }, { u"wordWrap", wraps }, { u"multiline", multiline }, { u"password", password }, { u"selectable", selectable }, { u"embedFonts", embedded }, { u"border", border }, { u"background", filled }, { u"condenseWhite", condenses } })
            if (is(name))
                return give(v);
        return false;
    }

    bool Field::SetSpecial(Machine& m, const std::u16string& what, const Value& v)
    {
        const auto is = [&](const char16_t* name) { return what == name; };
        const auto word = [&](uint8_t& to, const auto& names) { if (const int32_t i = OneOf(names, m.ToText(v)); i >= 0) to = uint8_t(i); return Changed(), true; };
        if (!what.empty() && what[0] == u'_')
        {
            static const std::pair<const char16_t*, int32_t> kNames[] = { { u"_x", 0 }, { u"_y", 1 }, { u"_xscale", 2 }, { u"_yscale", 3 }, { u"_alpha", 6 }, { u"_visible", 7 }, { u"_width", 8 }, { u"_height", 9 }, { u"_rotation", 10 }, { u"_name", 13 } };
            for (const auto& [name, i] : kNames)
                if (is(name))
                    return play.SetProperty(this, i, v), true;
            return false;
        }
        if (is(u"text"))
            return SetText(m.ToText(v)), true;
        if (is(u"htmlText"))
            return html ? SetHtml(m.ToText(v)) : SetText(m.ToText(v)), true;
        if (is(u"textColor"))
        {
            const uint32_t c = uint32_t(m.ToInt(v));
            const auto set = [&](TextLook& look) { look.color = { uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c), look.color.a }; };
            return set(usual), Change(0, std::u16string::npos, set, [](ParagraphLook&) {}), true;
        }
        if (is(u"autoSize"))
        {
            if (v.kind == Value::Bool)
                auto_size = v.number != 0;
            else
                word(auto_size, kSizes);
            return auto_height = auto_size != 0, Changed(), true;
        }
        if (is(u"verticalAlign"))
            return m.ToText(v) == u"none" ? (vertical = 0, Changed(), false) : !word(vertical, kVerticals); // false: and it is kept as it was given
        if (is(u"verticalAutoSize"))
            return auto_height = false, !word(vertical_size, kVerticalSizes);
        if (is(u"textAutoSize"))
            return !word(fits, kFits);
        if (is(u"type"))
        {
            const std::u16string kind = Lower(m.ToText(v));
            return input = kind == u"input" || (input && kind != u"dynamic"), true;
        }
        if (is(u"antiAliasType"))
            return m.ToText(v) != u"normal" && m.ToText(v) != u"advanced";
        if (is(u"maxChars"))
            return most = m.ToNumber(v) >= 0 ? m.ToInt(v) : most, true;
        if (is(u"scroll"))
            return scroll = std::clamp(m.ToInt(v), 1, MostScroll()), true;
        if (is(u"hscroll"))
            return Lay(), scroll_across = std::clamp(m.ToInt(v), 0, int32_t(std::max(0.0f, text_width - ((box.right - box.left) / kTwips - 2 * kGutter)))), true;
        if (is(u"borderColor") || is(u"backgroundColor"))
            if (std::isnan(m.ToNumber(v)))
                return true;
        if (is(u"borderColor"))
            return border_color = ParseColor(m.ToText(double(uint32_t(m.ToInt(v)))), border_color), true;
        if (is(u"backgroundColor"))
            return fill_color = ParseColor(m.ToText(double(uint32_t(m.ToInt(v)))), fill_color), true;
        if (is(u"variable"))
        {
            variable = v.IsEmpty() ? u"" : m.ToText(v);
            if (!variable.empty())
                play.Warn("a text that follows a variable, which no film of the game has");
            return true;
        }
        if (is(u"noTranslate"))
            return translates = !m.ToBool(v), false;
        for (const auto& [name, flag] : { std::pair{ u"html", &html }, { u"wordWrap", &wraps }, { u"multiline", &multiline }, { u"password", &password }, { u"selectable", &selectable }, { u"embedFonts", &embedded }, { u"border", &border }, { u"background", &filled }, { u"condenseWhite", &condenses } })
            if (is(name))
                return *flag = m.ToBool(v), Changed(), true;
        return false;
    }

    std::u16string Playback::FontName(const std::shared_ptr<const Movie>& movie, uint16_t id)
    {
        if (!movie)
            return {};
        for (const Import& one : movie->imports) // "$autist": what the library exports it as
            if (one.as == id)
                return one.name;
        const Font* const font = movie->As<Font>(id);
        return font ? font->name : std::u16string();
    }

    FontUse Playback::FindFont(const std::shared_ptr<const Movie>& movie, const std::u16string& given, bool bold, bool italic)
    {
        std::u16string name = given;
        const auto in = [&](const std::shared_ptr<const Movie>& one, bool exact) -> FontUse {
            if (!one)
                return {};
            const auto fits = [&](const Font& font, const std::u16string& called) { return !font.glyphs.empty() && Lower(called) == Lower(name) && (!exact || (font.bold == bold && font.italic == italic)); };
            for (const auto& [id, what] : one->characters)
                if (const Font* const font = std::get_if<Font>(&what); font && fits(*font, font->name))
                    return { one, font };
            for (const auto& [called, id] : one->exports)
            {
                const Origin origin = Resolve(one, id);
                if (const Font* const font = origin.Get() ? std::get_if<Font>(origin.Get()) : nullptr; font && fits(*font, called))
                    return { origin.movie, font };
            }
            for (const Import& import : one->imports)
                if (Lower(import.name) == Lower(name))
                {
                    const Origin origin = Resolve(one, import.as);
                    if (const Font* const font = origin.Get() ? std::get_if<Font>(origin.Get()) : nullptr; font && fits(*font, import.name))
                        return { origin.movie, font };
                }
            return {};
        };
        for (const bool again : { false, true })
        {
            if (again)
            {
                if (!m_host.font || (name = m_host.font(given, bold, italic)).empty())
                    break;
            }
            for (const bool exact : { true, false })
            {
                if (const FontUse one = in(movie, exact); one.font)
                    return one;
                if (const FontUse one = in(m_movie, exact); one.font)
                    return one;
                for (const auto& other : m_host.fonts)
                    if (const FontUse one = in(other, exact); one.font)
                        return one;
                for (const auto& [file, other] : m_loaded)
                    if (const FontUse one = in(other, exact); one.font)
                        return one;
            }
        }
        return {};
    }

    void Playback::MakeTextClasses()
    {
        Machine& m = m_machine;
        const char16_t* const kFormat[] = { u"font", u"size", u"color", u"bold", u"italic", u"underline", u"url", u"target", u"align", u"leftMargin", u"rightMargin", u"indent", u"leading" };
        m.MakeClass(m.global, u"TextFormat", [names = std::vector<const char16_t*>(std::begin(kFormat), std::end(kFormat))](Call& c) -> Value {
            for (const char16_t* const name : { u"font", u"bold", u"url", u"bullet", u"target", u"kerning", u"leftMargin", u"align", u"size", u"rightMargin", u"italic", u"blockIndent", u"color", u"indent", u"letterSpacing", u"underline", u"tabStops", u"leading" })
                c.self.object->Put(name, Value::Nothing()); // in the order in which the original makes them
            for (size_t i = 0; i < names.size(); i++)
                if (!c[i].IsUndefined())
                    c.self.object->Put(names[i], c[i]);
            return {};
        });
        const auto format = [](Machine& machine, const TextLook& look, const ParagraphLook& p) {
            const auto real = [](float v) { return v != 0 ? Value(v) : Value::Nothing(); }; // nothing where nobody has given it
            const auto has = [&p](uint8_t bit, float v) { return p.given & bit ? Value(v) : Value::Nothing(); };
            const Value values[] = { look.font, look.size, ColorNumber(look.color), look.bold, look.italic, look.underlined, look.url.empty() ? Value::Nothing() : Value(look.url), Value::Nothing(), kAligns[p.align & 3], has(1, p.left), has(2, p.right), has(4, p.indent), p.spaced ? Value(p.leading) : Value::Nothing() };
            const Value one = machine.New(machine.Get(machine.global, u"TextFormat"), values);
            for (const auto& [name, v] : std::initializer_list<std::pair<const char16_t*, Value>>{ { u"blockIndent", has(8, p.block_indent) }, { u"bullet", p.bullet ? Value(true) : Value::Nothing() }, { u"letterSpacing", real(look.spacing) }, { u"kerning", look.kerning } })
                machine.Set(one, name, v);
            return one;
        };
        // What of a format is given changes a look
        const auto take = [](Machine& machine, const Value& of) {
            const auto given = [&machine, of](const char16_t* name, auto use) { if (const Value v = machine.Get(of, name); !v.IsEmpty()) use(v); };
            return std::pair{ std::function<void(TextLook&)>([&machine, given](TextLook& look) {
                                 given(u"font", [&](const Value& v) { look.font = machine.ToText(v); });
                                 given(u"size", [&](const Value& v) { look.size = float(machine.ToNumber(v)); });
                                 given(u"color", [&](const Value& v) { const uint32_t c = uint32_t(machine.ToInt(v)); look.color = { uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c), look.color.a }; });
                                 given(u"alpha", [&](const Value& v) { look.color.a = uint8_t(std::clamp(machine.ToNumber(v), 0.0, 100.0) * 2.55); });
                                 given(u"bold", [&](const Value& v) { look.bold = machine.ToBool(v); });
                                 given(u"italic", [&](const Value& v) { look.italic = machine.ToBool(v); });
                                 given(u"underline", [&](const Value& v) { look.underlined = machine.ToBool(v); });
                                 given(u"url", [&](const Value& v) { look.url = machine.ToText(v); });
                                 given(u"letterSpacing", [&](const Value& v) { look.spacing = float(machine.ToNumber(v)); });
                                 given(u"kerning", [&](const Value& v) { look.kerning = machine.ToBool(v); });
                             }),
                std::function<void(ParagraphLook&)>([&machine, given](ParagraphLook& p) {
                    given(u"align", [&](const Value& v) { p.align = uint8_t(std::max(OneOf(kAligns, machine.ToText(v)), 0)); });
                    const std::tuple<const char16_t*, float ParagraphLook::*, uint8_t> kReals[] = { { u"leftMargin", &ParagraphLook::left, uint8_t(1) }, { u"rightMargin", &ParagraphLook::right, uint8_t(2) }, { u"indent", &ParagraphLook::indent, uint8_t(4) }, { u"leading", &ParagraphLook::leading, uint8_t(0) }, { u"blockIndent", &ParagraphLook::block_indent, uint8_t(8) } };
                    for (const auto& [name, to, bit] : kReals)
                        given(name, [&, to = to, bit = bit](const Value& v) { p.*to = float(machine.ToNumber(v)), p.given |= bit, p.spaced |= to == &ParagraphLook::leading; });
                    given(u"bullet", [&](const Value& v) { p.bullet = machine.ToBool(v); });
                }) };
        };

        Function* const cls = m.MakeClass(m.global, u"TextField", [](Call&) -> Value { return {}; });
        field_prototype = m.Get(cls, u"prototype").AsObject();
        const auto method = [&](const char16_t* name, auto code) {
            m.Method(field_prototype, name, [code](Call& c) -> Value {
                Field* const field = dynamic_cast<Field*>(c.self.AsObject());
                return field && !field->gone ? code(*field, c) : Value();
            });
        };
        method(u"getTextFormat", [format](Field& f, Call& c) -> Value {
            const size_t length = f.Length(), from = c.Count() ? size_t(std::max(c.machine.ToInt(c[0]), 0)) : 0;
            const size_t to = std::min(c.Count() > 1 ? size_t(std::max(c.machine.ToInt(c[1]), 0)) : c.Count() ? from + 1 : length, length);
            if (from >= to)
                return c.machine.New(c.machine.Get(c.machine.global, u"TextFormat"), {});
            const Value one = format(c.machine, f.LookAt(from), f.ParagraphAt(from));
            for (size_t i = from + 1; i < to; i++) // only what is the same for all of them
                if (const TextLook& look = f.LookAt(i); !(look == f.LookAt(i - 1)) || !(f.ParagraphAt(i) == f.ParagraphAt(i - 1)))
                {
                    const Value other = format(c.machine, look, f.ParagraphAt(i));
                    for (const std::u16string& name : c.machine.Names(one.object))
                        if (!Machine::AreSame(c.machine.Get(one, name), c.machine.Get(other, name)))
                            c.machine.Set(one, name, Value::Nothing());
                }
            return one;
        });
        method(u"getNewTextFormat", [format](Field& f, Call& c) -> Value { return format(c.machine, f.usual, f.usual_paragraph); });
        method(u"setTextFormat", [take](Field& f, Call& c) -> Value {
            if (!c.Count())
                return {};
            const auto [look, paragraph] = take(c.machine, c[c.Count() - 1]);
            const size_t from = c.Count() > 1 ? size_t(std::max(c.machine.ToInt(c[0]), 0)) : 0, to = c.Count() > 2 ? size_t(std::max(c.machine.ToInt(c[1]), 0)) : c.Count() > 1 ? from + 1 : std::u16string::npos;
            return f.Change(from, to, look, paragraph), Value();
        });
        method(u"setNewTextFormat", [take](Field& f, Call& c) -> Value {
            const auto [look, paragraph] = take(c.machine, c[0]);
            look(f.usual), paragraph(f.usual_paragraph);
            if (!f.Length())
                f.paragraphs.assign(1, { {}, f.usual_paragraph }), f.Changed();
            return {};
        });
        method(u"replaceText", [](Field& f, Call& c) -> Value {
            const size_t from = size_t(std::max(c.machine.ToInt(c[0]), 0)), to = size_t(std::max(c.machine.ToInt(c[1]), 0));
            return from <= to ? f.Replace(from, to, c.machine.ToText(c[2])) : void(), Value();
        });
        method(u"replaceSel", [](Field& f, Call& c) -> Value {
            const size_t from = std::min(f.caret, f.selected_from), to = std::max(f.caret, f.selected_from);
            const std::u16string text = c.machine.ToText(c[0]);
            return f.Replace(from, to, text), f.caret = f.selected_from = from + text.size(), Value();
        });
        method(u"appendText", [](Field& f, Call& c) -> Value { return f.Replace(f.Length(), f.Length(), c.machine.ToText(c[0])), Value(); });
        method(u"appendHtml", [](Field& f, Call& c) -> Value {
            const std::vector<Paragraph> before = f.paragraphs;
            const bool ended = f.closed;
            f.SetHtml(c.machine.ToText(c[0]));
            std::vector<Paragraph> more = std::exchange(f.paragraphs, before); // what is new goes on in the last line, unless that is over
            if (ended)
                f.paragraphs.push_back({ {}, more.front().look, more.front().blank });
            for (const TextRun& run : more.front().runs)
                for (const char16_t letter : run.text)
                    Add(f.paragraphs.back(), letter, run.look);
            return f.paragraphs.insert(f.paragraphs.end(), more.begin() + 1, more.end()), f.Changed(), Value();
        });
        method(u"toString", [](Field& f, Call&) -> Value { return f.play.PathOf(&f); });
        method(u"getDepth", [](Field& f, Call&) -> Value { return f.depth; });
        method(u"removeTextField", [](Field& f, Call&) -> Value { return f.depth >= 0 ? f.play.Remove(f) : void(), Value(); });
        method(u"getLineIndexAtPoint", [](Field& f, Call& c) -> Value {
            f.Lay();
            const float y = float(c.machine.ToNumber(c[1]));
            for (size_t i = 0; i < f.lines.size(); i++)
                if (y >= f.lines[i].y && y < f.lines[i].y + f.lines[i].height)
                    return double(i);
            return -1;
        });
        method(u"getLineText", [](Field& f, Call& c) -> Value {
            f.Lay();
            const int32_t i = c.machine.ToInt(c[0]);
            return i >= 0 && size_t(i) < f.lines.size() ? Value(f.Text().substr(f.lines[size_t(i)].first, f.lines[size_t(i)].count)) : Value();
        });
        method(u"getLineOffset", [](Field& f, Call& c) -> Value {
            f.Lay();
            const int32_t i = c.machine.ToInt(c[0]);
            return i >= 0 && size_t(i) < f.lines.size() ? double(f.lines[size_t(i)].first) : -1.0;
        });
    }
}

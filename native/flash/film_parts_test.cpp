// What lies in a film's file besides clips and scripts: letters, texts, pictures, changing shapes, filters and other films; clearing up what scripts leave
// behind; and what scripts do with places, masks, lists of names and the focus. On small films made here (no game data).

#include "byte_reader.h"
#include "film_words.h"
#include "playback.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace Native::Flash;
    using namespace TestFilm;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    Bytes S(uint16_t v)
    {
        Bytes out;
        return Two(out, v), out;
    }
    Bytes L(uint32_t v)
    {
        Bytes out;
        return Four(out, v), out;
    }
    Bytes T(const char* text)
    {
        Bytes out;
        return Word(out, text), out;
    }
    Bytes Counted(const char* text) { return Bytes{ uint8_t(std::strlen(text)) } + Bytes(text, text + std::strlen(text)); }
    Bytes BoxOf(int32_t l, int32_t t, int32_t r, int32_t b)
    {
        Bits bits;
        return bits.PutBox(l, t, r, b), bits.out;
    }
    const Bytes kNowhere = { 0 }; // a matrix that changes nothing
    // Edges with one bit for each style: a triangle, whose corner in the middle may be a curve
    Bytes Edges(int32_t size, bool curved, int32_t style = 1, Bytes later = {})
    {
        Bits bits;
        bits.Put(1, 4), bits.Put(1, 4), bits.Put(0, 1);
        bits.Put(style ? 0x02 | 0x08 | 0x01 : 0x01, 5), bits.Put(1, 5), bits.Put(0, 1), bits.Put(0, 1);
        if (style)
            bits.Put(style, 1), bits.Put(style, 1);
        bits.Put(3, 2), bits.Put(13, 4), bits.Put(0, 1), bits.Put(0, 1), bits.Put(size, 15); // along
        if (curved)
            bits.Put(2, 2), bits.Put(13, 4), bits.Put(0, 15), bits.Put(size, 15), bits.Put(-size, 15), bits.Put(0, 15);
        else
            bits.Put(3, 2), bits.Put(13, 4), bits.Put(1, 1), bits.Put(-size, 15), bits.Put(size, 15);
        bits.Put(3, 2), bits.Put(13, 4), bits.Put(0, 1), bits.Put(1, 1), bits.Put(-size, 15); // up
        if (!later.empty()) // a layer of its own over that
        {
            bits.Put(0, 1), bits.Put(0x10, 5), bits.left = 0, bits.out = bits.out + later;
            bits.Put(1, 4), bits.Put(0, 4), bits.Put(0, 1), bits.Put(0x04, 5), bits.Put(1, 1), bits.Put(3, 2), bits.Put(13, 4), bits.Put(0, 1), bits.Put(0, 1), bits.Put(20, 15);
        }
        return bits.Put(0, 6), bits.out;
    }
    // Two letters, A and B, 1024 by 20 to an em; between A and B there is less room
    Bytes LettersTag(uint16_t id, const char* name)
    {
        const Bytes a = Edges(10240, false, 0), b = Edges(5120, true, 0);
        const uint16_t head = 3 * 2;
        return Tag(75, S(id) + Bytes{ 0x80 | 4 | 1, 0 } + Counted(name) + S(2) + S(head) + S(uint16_t(head + a.size())) + S(uint16_t(head + a.size() + b.size())) + a + b + S('A') + S('B') +
                           S(16384) + S(4096) + S(2048) + S(10240) + S(20480) + BoxOf(0, 0, 1, 1) + BoxOf(0, 0, 1, 1) + S(1) + S('A') + S('B') + S(uint16_t(-2048)));
    }
    Bytes PlaceMore(uint16_t depth, uint16_t character, const char* name, int32_t x, int32_t y, const Bytes& filters, uint8_t blend)
    {
        return Tag(70, Bytes{ 0x26, 7 } + S(depth) + S(character) + At(x, y) + T(name) + filters + Bytes{ blend, 1 });
    }

    template <typename T> const T* Get(const Movie& movie, uint16_t id) { return movie.As<T>(id); }
    Value Of(Playback& play, const char16_t* way) { return play.GetVariable(way); }
    double Number(Playback& play, const char16_t* way) { return play.Scripts().ToNumber(Of(play, way)); }
    std::u16string Words(Playback& play, const char16_t* way) { return play.Scripts().ToText(Of(play, way)); }
    bool Yes(Playback& play, const char16_t* way) { return play.Scripts().ToBool(Of(play, way)); }
    bool Near(double a, double b, double by = 0.06) { return std::fabs(a - b) <= by; }
    bool Refused(const std::function<void()>& what)
    {
        try
        {
            what();
        }
        catch (const FormatError&)
        {
            return true;
        }
        return false;
    }
}

int main()
{
    try
    {
        // ---- Shapes and pictures ----
        {
            const Bytes stops = Bytes{ 0x42 } + Bytes{ 0, 1, 2, 3, 4 } + Bytes{ 255, 5, 6, 7, 8 }, two_stops = Bytes{ 1, 0, 1, 2, 3, 4, 255, 5, 6, 7, 8 };
            const Bytes fills = Bytes{ 5, 0x00, 1, 2, 3, 4, 0x10 } + kNowhere + stops + Bytes{ 0x13 } + kNowhere + stops + S(0x80) + Bytes{ 0x41 } + S(9) + kNowhere + Bytes{ 0x12 } + kNowhere + Bytes{ 0 };
            const Bytes line = S(40) + Bytes{ 0x68, 0x05 } + S(0x180) + Bytes{ 0x00, 9, 8, 7, 6 };
            const Bytes shape = Tag(83, S(1) + BoxOf(0, 0, 2000, 2000) + BoxOf(0, 0, 2000, 2000) + Bytes{ 4 } + fills + Bytes{ 1 } + line + Edges(2000, true, 1, Bytes{ 1, 0x00, 7, 7, 7, 7, 0 }));
            const Bytes changes = Bytes{ 2, 0x00, 1, 1, 1, 1, 2, 2, 2, 2, 0x10 } + kNowhere + kNowhere + two_stops + Bytes{ 1 } + S(20) + S(60) + Bytes{ 1, 1, 1, 1, 2, 2, 2, 2 } + Edges(1000, false);
            const Bytes morph = Tag(46, S(2) + BoxOf(0, 0, 1000, 1000) + BoxOf(0, 0, 3000, 3000) + L(uint32_t(changes.size())) + changes + Edges(3000, false, 0));
            const Bytes pictures = Tag(1001, S(3) + S(14) + S(64) + S(32) + Counted("lamp") + Counted("lamp.dds")) + Tag(1009, L(0x90004) + S(14) + S(512) + S(256) + Counted("all") + Counted("all.dds")) + Tag(1008, S(5) + S(4) + S(10) + S(20) + S(30) + S(40)) +
                                   Tag(1003, S(0) + S(14) + S(256) + Counted("ramp.dds"));
            const auto movie = ReadMovie(File(Tag(1000, S(0x10A) + L(0) + S(14) + Counted("") + Counted("parts")) + Tag(69, L(0)) + Tag(9, { 10, 20, 30 }) + shape + morph + pictures + Tag(74, { 1, 2 }) + Tag(78, S(6) + BoxOf(1, 2, 3, 4)) + PlaceNew(1, 1, "a", 0, 0)));
            const Shape* const one = Get<Shape>(*movie, 1);
            Expect(one && one->by_winding && one->outline.fills.size() == 6 && one->outline.fills[1].stops.size() == 2 && one->outline.fills[1].stops[1].color == Color{ 5, 6, 7, 8 } && one->outline.fills[1].spread == 1 && one->outline.fills[2].focus == 0.5f && one->outline.fills[3].picture == 9, "a shape with many ways to be filled");
            Expect(one->outline.lines.size() == 1 && one->outline.lines[0].join == 2 && one->outline.lines[0].miter == 1.5f && one->outline.lines[0].fill && one->outline.lines[0].fill->color == Color{ 9, 8, 7, 6 } && one->outline.lines[0].open && one->outline.lines[0].end == 1 && one->outline.lines[0].start == 1, "a line with ends and corners");
            Expect(one->outline.edges.size() == 4 && one->outline.edges[1].curved && one->outline.edges[1].by == Point{ 2000, 2000 } && one->outline.edges[1].to == Point{ 0, 2000 } && one->outline.layers == std::vector<size_t>{ 0, 3 } && one->outline.edges[3].right == 6, "curves, and a layer over the first");
            const Morph* const change = Get<Morph>(*movie, 2);
            Expect(change && change->from.edges.size() == 3 && change->to.edges[0].to == Point{ 3000, 0 } && change->to.edges[0].left == 1 && change->to.fills[0].color == Color{ 2, 2, 2, 2 } && change->to.fills[1].stops[0].at == 255 && change->to.lines[0].width == 60, "a shape that becomes another");
            const Picture* const picture = Get<Picture>(*movie, 3);
            const PictureCrop* const part = Get<PictureCrop>(*movie, 5);
            Expect(picture && picture->width == 64 && picture->file == u"lamp.dds" && movie->sheets.at(4).name == u"all" && part && part->picture == 4 && part->part == Box{ 10, 20, 30, 40 } && movie->gradients.size() == 1 && movie->gradients[0].width == 256, "pictures, and parts of pictures");
            Expect(movie->name == u"parts" && movie->back == Color{ 10, 20, 30, 255 } && movie->grids.at(6) == Box{ 1, 2, 3, 4 } && movie->timeline.frames.size() == 1, "a film's name and color, and a frame that is never shown");
            Playback p(ReadMovie(File(morph + Tag(26, Bytes{ 0x06 | 0x10 | 0x20 } + S(1) + S(2) + At(0, 0) + S(32768) + T("half")) + kShow + Tag(26, Bytes{ 0x11 } + S(1) + S(65535)) + kShow)), {});
            const Box half = p.Root().Bounds();
            p.Advance(0.11);
            const Box whole = p.Root().Bounds();
            Expect(half.right > 1900 && half.right < 2100 && whole.right > 2900, "halfway it is as large as between the two");

            const auto refuse = [&](const Bytes& tags, const char* what) { Expect(Refused([&] { ReadMovie(File(tags)); }), what); };
            refuse(Tag(2, S(1) + BoxOf(0, 0, 9, 9) + Bytes{ 1, 0x77 }), "an unknown fill is refused"), refuse(Tag(2, S(1) + BoxOf(0, 0, 9, 9) + Bytes{ 0, 0 } + Edges(9, false)), "a style that isn't there");
            refuse(Tag(2, S(1) + BoxOf(0, 0, 9, 9) + Bytes{ 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1 } + Edges(9, false, 1, { 0, 0 })), "a layer in an old shape"), refuse(Tag(46, S(2) + BoxOf(0, 0, 1, 1) + BoxOf(0, 0, 1, 1) + L(uint32_t(2 + Edges(9, false).size())) + Bytes{ 0, 0 } + Edges(9, false) + Edges(9, false, 0)), "a change without its styles");
            refuse(Tag(46, S(2) + BoxOf(0, 0, 1, 1) + BoxOf(0, 0, 1, 1) + L(4) + Bytes{ 0, 0, 0, 0 } + Edges(9, false, 0)), "a change into other edges"), refuse(Triangle(1) + Triangle(1), "two of one number");
            refuse(Tag(69, L(8)), "another language"), refuse(Tag(500, {}), "a part of an unknown kind"), refuse(ClipOf(1, 1, Triangle(2)), "a shape within a clip"), refuse(Tag(43, { 'a', 'b' }), "a text without an end");
            refuse(Tag(70, Bytes{ 0x02, 1 } + S(1) + S(1) + Bytes{ 1, 5 }), "a filter that nothing uses"), Expect(Refused([] { Bytes f = File({}); f[4] = 200, ReadMovie(f); }), "a film that is cut off");
        }

        // ---- Letters and texts ----
        {
            const Bytes fixed = Tag(33, S(3) + BoxOf(0, 0, 1000, 400) + At(20, 40) + Bytes{ 2, 12 } + Bytes{ 0x8F } + S(1) + Bytes{ 1, 2, 3, 4 } + S(100) + S(200) + S(400) + [] { Bits b; b.out = { 2 }, b.Put(0, 2), b.Put(200, 12), b.Put(1, 2), b.Put(-50, 12); return b.out; }() + Bytes{ 0x81 } + S(500) + Bytes{ 0 } + Bytes{ 0 });
            Bits head;
            head.PutBox(0, 0, 4080, 1080);
            for (const int v : { 1, 1, 1, 0, 1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0 }) // text, wraps, many lines; read only; color, most, font; layout, not to be chosen
                head.Put(v, 1);
            const Bytes field = Tag(37, S(4) + head.out + S(1) + S(400) + Bytes{ 1, 2, 3, 255 } + S(9) + Bytes{ 2 } + S(40) + S(60) + S(20) + S(80) + T("said") + T("AB BA"));
            const auto movie = ReadMovie(File(LettersTag(1, "plain") + fixed + field + PlaceNew(1, 3, nullptr, 0, 0) + PlaceNew(2, 4, "text", 200, 400) + kShow));
            const Font* const font = Get<Font>(*movie, 1);
            Expect(font && font->name == u"plain" && font->bold && !font->italic && font->glyphs.size() == 2 && font->glyphs[1].edges.size() == 3 && font->GlyphOf(u'B') == 1 && font->GlyphOf(u'C') == -1, "letters in a file");
            Expect(font->ascent == 16384 && font->leading == 2048 && font->advances == std::vector<float>{ 10240, 20480 } && font->kerning.at({ u'A', u'B' }) == -2048, "how wide they are, and what stands closer");
            const FixedText* const text = Get<FixedText>(*movie, 3);
            Expect(text && text->placing.tx == 20 && text->runs.size() == 2 && text->runs[0].height == 400 && text->runs[0].color == Color{ 1, 2, 3, 4 } && text->runs[0].letters.size() == 2 && text->runs[0].letters[1].glyph == 1 && text->runs[0].letters[1].advance == -50 && text->runs[1].x == 500 && text->runs[1].y == 200 && text->runs[1].font == 1, "a text that stays");
            const FieldText* const changes = Get<FieldText>(*movie, 4);
            Expect(changes && changes->wraps && changes->multiline && changes->read_only && !changes->password && !changes->selectable && changes->height == 400 && changes->most == 9 && changes->align == 2 && changes->left == 40 && changes->right == 60 && changes->indent == 20 && changes->leading == 80 && changes->text == u"AB BA" && changes->variable == u"said", "and one that may change");
            Host host;
            host.fonts.push_back(movie);
            Playback p(movie, host);
            Field* const shown = dynamic_cast<Field*>(p.Target(&p.Root(), u"text"));
            Expect(shown && Words(p, u"_root.text.text") == u"AB BA" && Number(p, u"_root.text.maxChars") == 9 && Words(p, u"_root.text.type") == u"dynamic", "it is on the stage");
            const auto all_lines = [&] { return shown->Lay(), int32_t(shown->lines.size()); };
            const auto& says = [&](const char16_t* what, std::initializer_list<Value> values) { return p.Scripts().RunMethod(Of(p, u"_root.text"), what, std::vector<Value>(values)); };
            Expect(p.Scripts().ToText(says(u"getLineText", { 0 })).starts_with(u"AB BA") && all_lines() == 1, "in one line");

            Object* const look = p.Scripts().New(Of(p, u"_global.TextFormat"), {}).AsObject();
            const auto set = [&](const char16_t* name, const Value& v) { p.Scripts().Set(look, name, v); };
            set(u"bold", true), set(u"italic", true), set(u"underline", true), set(u"url", u"a&b"), set(u"letterSpacing", 2), set(u"kerning", true), set(u"leftMargin", 3), set(u"rightMargin", 4), set(u"indent", 5), set(u"blockIndent", 6), set(u"leading", 7), set(u"align", u"center"), set(u"color", 0xFF0000);
            says(u"setTextFormat", { 0, 2, look });
            shown->html = true;
            const std::u16string marks = shown->Html();
            Expect(marks.find(u"<TEXTFORMAT INDENT=\"5\" BLOCKINDENT=\"6\" LEFTMARGIN=\"3\" RIGHTMARGIN=\"4\" LEADING=\"7\"><P ALIGN=\"CENTER\">") == 0 && marks.find(u"<B><I><U>AB</U></I></B></A></FONT>") != marks.npos && marks.find(u"<A HREF=\"") != marks.npos && marks.find(u"COLOR=\"#FF0000\"") != marks.npos, "its looks are written as marks");
            shown->html = false;
            Expect(shown->Html() == u"AB BA" && shown->LookAt(1).underlined && !shown->LookAt(3).underlined && shown->LookAt(99).size == shown->usual.size && shown->ParagraphAt(2).left == 3 && shown->ParagraphAt(99).left == 3, "a letter's look and a paragraph's");
            const Value got = says(u"getTextFormat", { 0, 1 });
            Expect(p.Scripts().ToBool(p.Scripts().Get(got, u"bold")) && p.Scripts().ToText(p.Scripts().Get(got, u"align")) == u"center" && p.Scripts().ToNumber(p.Scripts().Get(got, u"leftMargin")) == 3, "scripts get it too");
            p.SetVariable(u"_root.text.text", u"A\nB\nA\nB\nA\nB"), p.SetVariable(u"_root.text.maxChars", 0), p.SetVariable(u"_root.text._height", 54);
            const int32_t lines = shown->Lines(), most = shown->MostScroll();
            Expect(all_lines() == 6 && lines >= 1 && lines < 6 && most > 1 && most <= 6 && Number(p, u"_root.text.maxscroll") == most && Number(p, u"_root.text.bottomScroll") == lines, "more lines than there is room for");
            p.SetVariable(u"_root.text.scroll", 99);
            Expect(Number(p, u"_root.text.scroll") == most, "it is scrolled as far as that goes");
            says(u"replaceText", { 0, 1, u"BB" }), says(u"appendText", { u"!" });
            Expect(Words(p, u"_root.text.text").starts_with(u"BB\r") && Words(p, u"_root.text.text").ends_with(u"!"), "parts of it are changed");
            Expect(Words(p, u"_root.text.variable") == u"said", "it has a variable's name");
            says(u"removeTextField", {});
        }

        // ---- Filters, code for events, and other films ----
        {
            const Bytes blur = L(0x20000) + L(0x30000), way = L(0x8000) + L(0x40000);
            Bytes colors = { 6 };
            for (int i = 0; i < 20; i++)
                colors = colors + L(i == 19 ? 0x3F800000 : 0);
            const Bytes filters = Bytes{ 7, 0, 1, 2, 3, 4 } + blur + way + S(0x180) + Bytes{ 7, 1 } + blur + Bytes{ 8, 2, 4, 3, 2, 1 } + blur + S(0x100) + Bytes{ 1, 3, 1, 1, 1, 1, 2, 2, 2, 2 } + blur + way + S(0x100) + Bytes{ 1, 4, 1, 0, 0, 0, 0, 0 } + blur + way + S(0x100) + Bytes{ 1, 7, 1, 0, 0, 0, 0, 0 } + blur + way + S(0x100) + Bytes{ 1 } + colors;
            const Bytes enters = SetM(V("_root"), "entered", K(1)) + Op(0), pressed = SetM(V("_root"), "pressed", CallM(V("Key"), "getCode")) + Op(0);
            const Bytes events = S(0) + L(0x20042) + L(0x00002) + L(uint32_t(enters.size())) + enters + L(0x20000) + L(uint32_t(pressed.size() + 1)) + Bytes{ 13 } + pressed + L(0x40) + L(uint32_t(pressed.size())) + pressed + L(0);
            const auto file = File(Triangle(1) + ClipOf(2, 1, PlaceNew(1, 1, nullptr, 0, 0) + kShow) + PlaceMore(1, 2, "soft", 0, 0, filters, 8) + Tag(26, Bytes{ 0xA6 } + S(2) + S(2) + At(2000, 0) + T("hears") + events) + kShow + kShow);
            const auto movie = ReadMovie(file);
            const Place* const place = std::get_if<Place>(&movie->timeline.frames[0][0]);
            Expect(place && place->filters && place->filters->size() == 7 && place->blend == 8, "filters of all kinds");
            const auto& all = *place->filters;
            Expect(all[0].color == Color{ 1, 2, 3, 4 } && all[0].blur_y == 3 && all[0].distance == 4 && all[0].strength == 1.5f && all[1].flags == 8 && all[2].blur_x == 2 && all[3].angle == 0.5f && all[5].kind == 7 && all[6].colors[19] == 1, "with all that belongs to them");
            Playback p(movie, {});
            p.Advance(0.11), p.KeyChanged(13, 0, true);
            Expect(Number(p, u"_root.entered") == 1 && Number(p, u"_root.pressed") == 13 && dynamic_cast<Clip*>(p.Target(&p.Root(), u"hears"))->events[1].key == 13, "a clip's code for frames and for a key");

            // What one film has for others
            const auto library = ReadMovie(File(Triangle(1) + ClipOf(2, 2, PlaceNew(1, 1, "inner", 0, 0) + kShow + kShow) + Export(2, "Lamp") + LettersTag(5, "of the library") + Export(5, "$words") + Begins(2, SetV("_global.ran", Add(V("_global.ran"), K("x")))) + kShow));
            Host host;
            host.fonts.push_back(library);
            std::vector<std::string> loaded;
            host.load = [&](const std::u16string& name, const std::shared_ptr<const Movie>&) -> std::shared_ptr<const Movie> { return loaded.push_back(std::string(name.begin(), name.end())), name == u"library.swf" || name == u"other.swf" ? library : nullptr; };
            Bits head;
            head.PutBox(0, 0, 2000, 400), head.Put(0, 7), head.Put(1, 1), head.Put(0, 8);
            Playback q(ReadMovie(File(Tag(71, T("library.swf") + Bytes{ 1, 0 } + S(2) + S(7) + T("Lamp") + S(8) + T("$words")) + Tag(37, S(9) + head.out + S(8) + S(400) + T("")) + PlaceNew(1, 7, "lamp", 0, 0) + PlaceNew(2, 9, "text", 0, 0) +
                Runs(Do(CallM(V("this"), "createEmptyMovieClip", { K("empty"), K(10) })) + Do(CallM(V("this"), "createEmptyMovieClip", { K("wrong"), K(11) })) + SetV("loader", New("MovieClipLoader")) + SetV("heard", K("")) +
                     SetM(V("loader"), "onLoadInit", Function1("", { "who" }, SetM(V("_root"), "heard", Add(Dot(V("_root"), "heard"), Dot(V("who"), "_name"))))) + SetM(V("loader"), "onLoadError", Function1("", { "who", "why" }, SetM(V("_root"), "heard", Add(Dot(V("_root"), "heard"), V("why"))))) +
                     Do(CallM(V("loader"), "loadClip", { K("other.swf"), V("empty") })) + Do(CallM(V("loader"), "loadClip", { K("none.swf"), V("wrong") })) + SetV("nobody", CallM(V("loader"), "loadClip", { K("other.swf"), K("nobody") }))) +
                kShow + kShow)), host);
            q.Advance(0.11);
            Expect(Number(q, u"_root.lamp._totalframes") == 2 && Near(Number(q, u"_root.lamp._width"), 100), "a clip from another film");
            const Field* const text = dynamic_cast<Field*>(q.Target(&q.Root(), u"text"));
            Expect(text && text->usual.font == u"$words" && q.FontName(nullptr, 1).empty() && q.FontName(library, 5) == u"of the library" && q.FontName(library, 1).empty(), "letters by the name that the other film gives them");
            Expect(Words(q, u"_root.heard").find(u"empty") != std::u16string::npos && Words(q, u"_root.heard").find(u"URLNotFound") != std::u16string::npos && !Yes(q, u"_root.nobody") && loaded.size() == 3, "films that are loaded, or not found");
            Object* const loader = Of(q, u"_root.loader").AsObject();
            const std::array<Value, 1> empty{ Of(q, u"_root.empty") };
            const double size = q.Scripts().ToNumber(q.Scripts().Get(q.Scripts().RunMethod(loader, u"getProgress", empty), u"bytesTotal"));
            Expect(size == double(library->bytes.size()) && q.Scripts().ToBool(q.Scripts().RunMethod(loader, u"unloadClip", empty)) && (q.Advance(0.1), true) && q.Scripts().ToNumber(q.Scripts().Get(q.Scripts().RunMethod(loader, u"getProgress", empty), u"bytesTotal")) == 0, "how much of one there is");
        }

        // ---- When a film is loaded, and pictures from elsewhere ----
        {
            const auto picture = std::make_shared<Movie>();
            Picture one;
            one.name = one.file = u"img://A/Disc", one.width = 40, one.height = 30;
            picture->characters.emplace(uint16_t(1), one), picture->exports.emplace(one.name, uint16_t(1)), picture->timeline.frames.emplace_back();
            Host host;
            host.load = [&](const std::u16string& name, const std::shared_ptr<const Movie>&) -> std::shared_ptr<const Movie> { return name == u"img://A/Disc" ? picture : nullptr; };
            Bytes hears = SetV("heard", K("")) + Do(CallM(V("this"), "createEmptyMovieClip", { K("empty"), K(10) })) + SetV("loader", New("MovieClipLoader"));
            for (const char* event : { "onLoadStart", "onLoadProgress", "onLoadComplete", "onLoadInit" })
                hears = hears + SetM(V("loader"), event, Function1("", { "who" }, SetM(V("_root"), "heard", Add(Add(Dot(V("_root"), "heard"), K(event)), K(" ")))));
            Playback p(ReadMovie(File(Runs(hears + Do(CallM(V("loader"), "loadClip", { K("img://A/Disc"), V("empty") })) + SetV("at_once", V("heard")) +
                                          Do(CallM(V("this"), "createTextField", { K("field"), K(1), K(0), K(0), K(204), K(154) })) + SetM(V("field"), "html", K(1))) + kShow)), host);
            p.Advance(0);
            Expect(Words(p, u"_root.at_once").empty() && Words(p, u"_root.heard") == u"onLoadStart onLoadProgress onLoadComplete onLoadInit ", "a film is loaded after the scripts of the frame, and told of");
            p.SetVariable(u"_root.heard", u""), p.Load(*dynamic_cast<Clip*>(p.Target(&p.Root(), u"empty")), u"img://A/Disc", Of(p, u"_root.loader").AsObject()), p.Remove(*dynamic_cast<Item*>(p.Target(&p.Root(), u"empty"))), p.Advance(0);
            Expect(Words(p, u"_root.heard").empty(), "but not into a clip that is gone");

            Field& field = *dynamic_cast<Field*>(p.Target(&p.Root(), u"field"));
            const auto shown = [&](const char16_t* text) { return p.SetVariable(u"_root.field.htmlText", text), field.Lay(), field.letters.empty() ? PlacedLetter{} : field.letters[0]; };
            const PlacedLetter own = shown(u"<img src='IMG://A/Disc' width='2.000000em' height='2em' vspace='-0.650000em'>");
            Expect(own.width == 0, "addresses are exact"); // the host above knows only one
            const PlacedLetter usual = shown(u"<img src='img://A/Disc' width='2.000000em' height='-4' vspace='-0.650000em'>");
            Expect(usual.width == 40 && usual.height == 30 && usual.down == 1, "a picture without a size that can be read is as large as it is");
            const PlacedLetter half = shown(u"<img src='img://A/Disc' width='+20' height='15' vspace='-3'>");
            Expect(half.width == 20 && half.height == 15 && half.down == 2, "or as large as the text says, and as far below its line");
            const PlacedLetter none = shown(u"<img src='img://B/Disc' width='20' height='15'>");
            Expect(none.width == 20 && none.height == 15 && !p.PictureNamed(p.Root().movie, u"img://B/Disc").Get() && !p.PictureNamed(p.Root().movie, u"Disc").Get(), "one that is not there leaves its room");
        }

        // ---- What scripts do with places ----
        {
            const Bytes point = SetV("point", ObjectOf({ { "x", K(3) }, { "y", K(4) } }));
            const auto geom = [](const char* cls, std::initializer_list<Bytes> values) { return Arguments(values) + Dot(V("flash"), "geom") + K(cls) + Op(0x53); };
            Playback p(ReadMovie(File(Triangle(1) + ClipOf(2, 1, PlaceNew(1, 1, nullptr, 0, 0) + kShow) + PlaceNew(1, 2, "a", 200, 400) + PlaceNew(3, 2, "b", 3000, 400) + PlaceNew(5, 2, "c", 200, 4000) + PlaceNew(7, 2, "d", 3000, 4000) +
                Runs(point + Do(CallM(V("a"), "localToGlobal", { V("point") })) + SetV("back", ObjectOf({ { "x", K(13) }, { "y", K(24) } })) + Do(CallM(V("a"), "globalToLocal", { V("back") })) +
                     SetV("bounds", CallM(V("a"), "getBounds", { V("_root") })) + SetV("own", CallM(V("a"), "getRect")) + SetV("nothing", CallM(CallM(V("this"), "createEmptyMovieClip", { K("e"), K(50) }), "getBounds")) +
                     SetV("hit", CallM(V("a"), "hitTest", { K(15), K(25) })) + SetV("miss", CallM(V("a"), "hitTest", { K(5), K(25) })) + SetV("inside", CallM(V("a"), "hitTest", { K(15), K(25), K(1) })) + SetV("outside", CallM(V("e"), "hitTest", { K(15), K(25), K(1) })) +
                     SetV("touch", CallM(V("a"), "hitTest", { V("b") })) + SetV("self", CallM(V("a"), "hitTest", { V("a") })) + SetV("wrong", CallM(V("a"), "hitTest", { V("point") })) +
                     SetV("masked", CallM(V("a"), "setMask", { V("b") })) + SetV("again", CallM(V("a"), "setMask", { V("c") })) + SetV("free", CallM(V("a"), "setMask", { V("missing") })) +
                     SetV("box", Dot(Dot(V("a"), "transform"), "pixelBounds")) + SetV("matrix", Dot(Dot(V("a"), "transform"), "concatenatedMatrix")) + SetV("tint", Dot(Dot(V("a"), "transform"), "colorTransform")) + SetM(V("tint"), "redOffset", K(100)) + SetM(V("tint"), "alphaMultiplier", K(0.5)) +
                     SetM(Dot(V("b"), "transform"), "colorTransform", V("tint")) + SetV("moved", geom("Matrix", {})) + Do(CallM(V("moved"), "scale", { K(2), K(3) })) + Do(CallM(V("moved"), "translate", { K(7), K(8) })) + SetM(Dot(V("d"), "transform"), "matrix", V("moved")) +
                     Do(CallM(V("c"), "startDrag", { K(1), K(0), K(0), K(100), K(90) })) +
                     // Something drawn by a script
                     Do(CallM(V("e"), "lineStyle", { K(2), K(255), K(50) })) + Do(CallM(V("e"), "beginFill", { K(0xFF00) })) + Do(CallM(V("e"), "moveTo", { K(10), K(10) })) + Do(CallM(V("e"), "lineTo", { K(50), K(10) })) + Do(CallM(V("e"), "curveTo", { K(50), K(50), K(10), K(50) })) + Do(CallM(V("e"), "endFill")) + Do(CallM(V("e"), "lineStyle")) + SetV("drawn", Dot(V("e"), "_width"))) +
                kShow)), {});
            Expect(Number(p, u"_root.point.x") == 13 && Number(p, u"_root.point.y") == 24 && Near(Number(p, u"_root.back.x"), 3) && Near(Number(p, u"_root.back.y"), 4), "from a clip's own place to the stage's, and back");
            Expect(Near(Number(p, u"_root.bounds.xMin"), 10) && Near(Number(p, u"_root.bounds.yMax"), 120) && Near(Number(p, u"_root.own.xMin"), 0) && Near(Number(p, u"_root.nothing.xMin"), 6710886.35), "how large it is, for others and for itself");
            Expect(Yes(p, u"_root.hit") && !Yes(p, u"_root.miss") && Yes(p, u"_root.inside") && !Yes(p, u"_root.outside") && !Yes(p, u"_root.touch") && Yes(p, u"_root.self") && !Yes(p, u"_root.wrong"), "what is at a place, and what touches");
            Expect(Yes(p, u"_root.masked") && Yes(p, u"_root.again") && !Yes(p, u"_root.free"), "masks");
            Expect(Near(Number(p, u"_root.box.x"), 10) && Near(Number(p, u"_root.box.width"), 100) && Number(p, u"_root.matrix.tx") == 10 && Number(p, u"_root.matrix.a") == 1, "a clip's transform");
            const Item* const b = dynamic_cast<Item*>(p.Target(&p.Root(), u"b"));
            Expect(b && b->tint.plus[0] == 100 && b->tint.by[3] == 0.5f && Number(p, u"_root.d._x") == 7 && Number(p, u"_root.d._y") == 8 && Near(Number(p, u"_root.d._width"), 200) && Near(Number(p, u"_root.d._height"), 300), "another color and place");
            p.MouseChanged(MouseEvent::Move, 60, 70);
            Expect(Near(Number(p, u"_root.c._x"), 60) && Near(Number(p, u"_root.c._y"), 70), "a clip follows the mouse"), p.MouseChanged(MouseEvent::Move, 300, 300);
            Expect(Near(Number(p, u"_root.c._x"), 100) && Near(Number(p, u"_root.c._y"), 90), "as far as it may"), p.Scripts().RunMethod(Of(p, u"_root.c"), u"stopDrag"), p.MouseChanged(MouseEvent::Move, 20, 20);
            Expect(Near(Number(p, u"_root.c._x"), 100) && Number(p, u"_root.drawn") >= 40 && Number(p, u"_root.drawn") <= 44, "until it is let go"), p.Scripts().RunMethod(Of(p, u"_root.e"), u"clear");
            Expect(Number(p, u"_root.e._width") == 0, "a drawing is wiped away");
        }

        // ---- Who gets the focus next ----
        {
            const auto button = [](const char* name) { return SetM(V(name), "onRelease", Function1("", {}, {})) + SetM(V(name), "focusEnabled", K(1)) + SetM(V(name), "tabEnabled", K(1)); };
            Playback p(ReadMovie(File(Triangle(1) + ClipOf(2, 1, PlaceNew(1, 1, nullptr, 0, 0) + kShow) + PlaceNew(1, 2, "a", 0, 0) + PlaceNew(3, 2, "b", 4000, 0) + PlaceNew(5, 2, "c", 0, 4000) + Runs(button("a") + button("b") + button("c")) + kShow)), {});
            const auto next = [&](const char16_t* way, const char16_t* from, bool around) {
                const std::array<Value, 4> v{ Value(way), Value(&p.Root()), Value(around), Of(p, from) };
                return p.Scripts().ToText(p.Scripts().RunMethod(p.selection, u"findFocus", v));
            };
            Expect(next(u"right", u"_root.a", false) == u"_level0.b" && next(u"down", u"_root.a", false) == u"_level0.c" && next(u"left", u"_root.b", false) == u"_level0.a" && next(u"up", u"_root.c", false) == u"_level0.a", "the next in a direction");
            Expect(next(u"left", u"_root.a", false) == u"null" && next(u"left", u"_root.a", true) == u"_level0.b", "or around the edge");
            Expect(next(u"tab", u"_root.a", false) == u"_level0.b" && next(u"tab", u"_root.b", false) == u"_level0.c" && next(u"tab", u"_root.c", false) == u"null" && next(u"tab", u"_root.c", true) == u"_level0.a" && next(u"shifttab", u"_root.a", true) == u"_level0.c", "one after the other");
        }

        // ---- The language's rarer words ----
        {
            const Bytes object = ObjectOf({ { "one", K(1) }, { "two", K(2) }, { "three", K(3) } });
            Playback p(ReadMovie(File(Runs(SetV("o", object) + Do(CallF("ASSetPropFlags", { V("o"), K("one,two"), K(1) })) + Do(CallF("ASSetPropFlags", { V("o"), K("two"), K(0), K(1) })) + Do(CallF("ASSetPropFlags", { V("o"), ListOf({ K("three") }), K(1) })) +
                SetV("all", CallM(ObjectOf({ { "a", K(1) } }), "isPropertyEnumerable", { K("a") })) + SetV("hidden", CallM(V("o"), "isPropertyEnumerable", { K("one") })) + SetV("seen", CallM(V("o"), "isPropertyEnumerable", { K("two") })) + SetV("third", CallM(V("o"), "isPropertyEnumerable", { K("three") })) +
                Do(CallF("ASSetPropFlags", { V("o"), V("missing"), K(0), K(1) })) + SetV("shown", CallM(V("o"), "isPropertyEnumerable", { K("one") })) + Do(CallF("ASSetPropFlags", { K(1), K("x"), K(1) })) +
                SetV("f1", CallF("parseFloat", { K(" -1.5e2x") })) + SetV("f2", CallF("parseFloat", { K("3.e") })) + SetV("f3", CallF("parseFloat", { K("x") })) + SetV("f4", CallF("parseFloat", { K("  ") })) + SetV("f5", CallF("parseFloat", { K("+.5e+1") })) +
                SetV("and", Two(0x60, K(12), K(10))) + SetV("or", Two(0x61, K(12), K(10))) + SetV("xor", Two(0x62, K(12), K(10))) + SetV("greater", Two(0x67, K(3), K(2))) + SetV("made", New("List?")) +
                SetV("cast", V("Object") + V("o") + Op(0x2B)) + SetV("not", V("Array") + V("o") + Op(0x2B)) + SetV("prop", V("this") + K(0) + Op(0x22)) + V("this") + K(0) + K(5) + Op(0x23) + K("said") + Op(0x26) +
                SetV("gone", K(1)) + SetV("deleted", K("gone") + Op(0x3B)) + SetV("less", V("o") + K("two") + Op(0x3A)) + K("mine") + K(7) + Op(0x3C) + SetV("time", Op(0x34)) + SetV("class", Arguments({ K(3) }) + V("_global") + K("Array") + Op(0x53)) + SetV("class2", Arguments({}) + V("Array") + K("") + Op(0x53)) +
                Function1("own", {}, K("local") + K(9) + Op(0x3C) + SetV("local", Add(V("local"), K(1))) + SetV("was", K("local") + Op(0x3B)) + Return(V("local"))) + SetV("local", K("outer")) + SetV("result", CallF("own"))) + kShow)), {});
            Expect(Yes(p, u"_root.all") && !Yes(p, u"_root.hidden") && Yes(p, u"_root.seen") && !Yes(p, u"_root.third") && Yes(p, u"_root.shown"), "names that are hidden from a list");
            Expect(Number(p, u"_root.f1") == -150 && Number(p, u"_root.f2") == 3 && std::isnan(Number(p, u"_root.f3")) && std::isnan(Number(p, u"_root.f4")) && Number(p, u"_root.f5") == 5, "a number at the beginning of a text");
            Expect(Number(p, u"_root.and") == 8 && Number(p, u"_root.or") == 14 && Number(p, u"_root.xor") == 6 && Yes(p, u"_root.greater"), "bits");
            Expect(Of(p, u"_root.cast").AsObject() == Of(p, u"_root.o").AsObject() && Of(p, u"_root.not").IsEmpty() && Of(p, u"_root.made").IsEmpty() && p.Scripts().unknown.size() == 1, "of a class, or not");
            Expect(Number(p, u"_root.prop") == 0 && Number(p, u"_root._x") == 5 && Yes(p, u"_root.deleted") && Of(p, u"_root.gone").IsUndefined() && Yes(p, u"_root.less") && Of(p, u"_root.o.two").IsUndefined() && Number(p, u"_root.mine") == 7 && Of(p, u"_root.time").IsNumber(), "what older films write");
            Expect(Number(p, u"_root.class.length") == 3 && Number(p, u"_root.class2.length") == 0 && Yes(p, u"_root.was") && Words(p, u"_root.result") == u"outer" && Words(p, u"_root.local") == u"outer", "a function's own variables");
        }

        // ---- Clearing up ----
        {
            Playback p(ReadMovie(File(Runs(Function1("counter", { "from" }, Return(Function1("", {}, SetV("from", Add(V("from"), K(1))) + Return(V("from"))))) + SetV("next", CallF("counter", { K(10) })) + SetV("kept", ListOf({ K(1), ObjectOf({ { "v", K(5) } }) })) +
                Function1("Base", {}, {}) + Function1("Kind", {}, Do(CallM(V("super"), "", {}))) + V("Kind") + V("Base") + Op(0x69) + SetV("one", New("Kind")) + Function1("waste", {}, SetV("i", K(0)) + While(Two(0x48, V("i"), K(50)), Do(ObjectOf({ { "self", ListOf({ K(1) }) } })) + SetV("i", V("i") + Op(0x50))))) + kShow)), {});
            Object* const outside = p.Scripts().MakeObject();
            outside->Put(u"v", 8);
            p.in_use = [&](Marker& marker) { marker(outside); };
            const size_t before = p.Scripts().Count();
            p.Invoke(u"waste", {});
            const size_t after = p.Scripts().Count();
            p.Scripts().Clean();
            Expect(after >= before + 100 && p.Scripts().Count() <= before, "what nobody has is cleared away");
            Expect(p.Scripts().ToNumber(p.Invoke(u"next", {})) == 11 && Number(p, u"_root.kept.1.v") == 5 && p.Scripts().ToNumber(p.Scripts().Get(outside, u"v")) == 8 && p.Scripts().IsA(Of(p, u"_root.one"), Of(p, u"_root.Base")), "and the rest stays");
            Expect(p.Invoke(u"_root.none.at.all", {}).IsUndefined() && !p.SetVariable(u"_root.none.at", 1) && Of(p, u"_global.Array").AsObject() != nullptr && Of(p, u"_root.none.at").IsUndefined(), "asking for what isn't there");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

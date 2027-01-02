// The player of Flash movies: its reader, the language of the scripts, clips and their frames, text fields, keys and the mouse. On small movies made here (no
// game data). The comparison with the original's player is native/parity/films_parity.inl.

#include "byte_reader.h"
#include "film_words.h"
#include "playback.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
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

    Value Of(Playback& play, const char16_t* way) { return play.GetVariable(way); }
    double Number(Playback& play, const char16_t* way) { return play.Scripts().ToNumber(Of(play, way)); }
    std::u16string Words(Playback& play, const char16_t* way) { return play.Scripts().ToText(Of(play, way)); }
    bool Near(double a, double b, double by = 0.06) { return std::fabs(a - b) <= by; }

    // Letters that are all half an em wide, 0.8 of one high above their line and 0.2 below, with 0.1 between lines
    std::shared_ptr<const Movie> Letters()
    {
        auto movie = std::make_shared<Movie>();
        Font font;
        font.name = u"plain", font.has_layout = true, font.units = 20480, font.ascent = 16384, font.descent = 4096, font.leading = 2048;
        for (char16_t c = u' '; c < 127; c++)
            font.codes.push_back(c), font.glyphs.emplace_back(), font.advances.push_back(10240);
        movie->characters.emplace(uint16_t(1), std::move(font));
        return movie;
    }
}

int main()
{
    try
    {
        std::vector<std::string> told;
        Host host;
        host.fonts.push_back(Letters());
        host.random = [] { return 0.5; };
        host.font = [](const std::u16string& name, bool, bool) { return name == u"$words" ? std::u16string(u"plain") : std::u16string(); };
        host.translate = [](const std::u16string& key, std::u16string& out) { return key == u"$yes" && (out = u"Yes", true); };
        host.call = [&](Playback& play, const std::u16string& name, std::span<const Value> values) -> Value {
            std::u16string all = name;
            for (const Value& v : values)
                all += u" " + play.Scripts().ToText(v);
            told.emplace_back();
            for (const char16_t c : all)
                told.back().push_back(char(c));
            return name == u"double" ? Value(play.Scripts().ToNumber(values[0]) * 2) : Value();
        };
        const auto frames = [](Playback& p, int32_t count) {
            for (int32_t i = 0; i < count; i++)
                p.Advance(1.0 / 10);
        };

        // ---- The language ----
        {
            const Bytes i = V("i"), total = V("total");
            Playback p(ReadMovie(File(Runs(
                SetV("sum", Add(K(2), K(3.5))) + SetV("joined", Add(K("a"), K(1))) + SetV("less", Two(0x48, K("10"), K("9"))) + SetV("less2", Two(0x48, K("10"), K(9))) + SetV("same", Two(0x49, K("1"), K(1))) +
                SetV("strict", Two(0x66, K("1"), K(1))) + SetV("bits", Two(0x63, K(3), K(4))) + SetV("minus", Two(0x64, K(-8), K(1))) + SetV("minus2", Two(0x65, K(-8), K(28))) + SetV("odd", Two(0x3F, K(-7), K(3))) +
                SetV("total", K(0)) + SetV("i", K(1)) + While(Two(0x48, i, K(5)), SetV("total", Add(total, i)) + SetV("i", i + Op(0x50))) +
                // A function that keeps what it was made with
                Function1("counter", { "from" }, Return(Function1("", {}, SetV("from", Add(V("from"), K(1))) + Return(V("from"))))) + SetV("next", CallF("counter", { K(10) })) + Do(CallF("next")) + SetV("counted", CallF("next")) +
                // A class and one that goes on from it
                Function1("Animal", { "name" }, SetM(V("this"), "name", V("name"))) + SetM(Dot(V("Animal"), "prototype"), "speak", Function1("", {}, Return(Add(Dot(V("this"), "name"), K(" speaks"))))) +
                Function1("Dog", { "name" }, Do(CallM(V("super"), "", { V("name") }))) + V("Dog") + V("Animal") + Op(0x69) +
                SetM(Dot(V("Dog"), "prototype"), "speak", Function1("", {}, Return(Add(CallM(V("super"), "speak"), K(" loudly"))))) + SetV("dog", New("Dog", { K("Rex") })) + SetV("spoken", CallM(V("dog"), "speak")) +
                SetV("is", Two(0x54, V("dog"), V("Animal"))) + SetV("isn't", Two(0x54, V("dog"), V("Array"))) +
                // Lists
                SetV("list", ListOf({ K(10), K(9), K(1) })) + SetV("as text", CallM(CallM(V("list"), "sort"), "join", { K("-") })) + SetV("as numbers", CallM(CallM(V("list"), "sort", { K(16) }), "toString")) +
                Do(CallM(V("list"), "push", { K(4) })) + SetV("length", Dot(V("list"), "length")) + SetV("cut", CallM(CallM(V("list"), "splice", { K(1), K(2) }), "toString")) +
                // Texts
                SetV("part", CallM(K("abcdef"), "substr", { K(-3), K(2) })) + SetV("found", CallM(K("abcabc"), "lastIndexOf", { K("bc") })) + SetV("parts", Dot(CallM(K("a,b,c"), "split", { K(",") }), "length")) +
                SetV("number", CallF("Number", { K("0x1F") })) + SetV("none", CallF("Number", { K("12px") })) + SetV("whole", CallF("parseInt", { K("12px") })) +
                // Properties with functions
                Do(CallM(V("dog"), "addProperty", { K("age"), Function1("", {}, Return(K(7))), Function1("", { "v" }, SetV("asked", V("v"))) })) + SetV("age", Dot(V("dog"), "age")) + SetM(V("dog"), "age", K(9)) +
                SetV("missing", Dot(Dot(V("nothing"), "at"), "all")) + SetV("chosen", K(0)) + If(V("missing"), SetV("chosen", K(1)), SetV("chosen", K(2))) +
                SetV("with", Function2("v", Return(Add(Register(2), Dot(Register(1), "_name"))))) + SetV("fixed", CallM(V("this"), "with", { K("at ") })) + SetV("doubled", CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "call", { K("double"), K(21) }))) +
                kShow)), host);
            Expect(Number(p, u"_root.sum") == 5.5 && Words(p, u"_root.joined") == u"a1" && p.Scripts().ToBool(Of(p, u"_root.less")) && !p.Scripts().ToBool(Of(p, u"_root.less2")), "reckoning, and comparing texts as texts");
            Expect(p.Scripts().ToBool(Of(p, u"_root.same")) && !p.Scripts().ToBool(Of(p, u"_root.strict")) && Number(p, u"_root.bits") == 48 && Number(p, u"_root.minus") == -4 && Number(p, u"_root.minus2") == 15 && Number(p, u"_root.odd") == -1, "what is the same, and bits");
            Expect(Number(p, u"_root.total") == 10 && Number(p, u"_root.counted") == 12 && Number(p, u"_root.chosen") == 2, "a loop, a branch, and a function that keeps what it was made with");
            Expect(Words(p, u"_root.spoken") == u"Rex speaks loudly" && p.Scripts().ToBool(Of(p, u"_root.is")) && !p.Scripts().ToBool(Of(p, u"_root.isn't")), "classes");
            Expect(Words(p, u"_root.as text") == u"1-10-9" && Words(p, u"_root.as numbers") == u"1,9,10" && Number(p, u"_root.length") == 4 && Words(p, u"_root.cut") == u"9,10" && Words(p, u"_root.list") == u"1,4", "lists");
            Expect(Words(p, u"_root.part") == u"de" && Number(p, u"_root.found") == 4 && Number(p, u"_root.parts") == 3 && Number(p, u"_root.number") == 31 && std::isnan(Number(p, u"_root.none")) && Number(p, u"_root.whole") == 12, "texts and numbers");
            Expect(Number(p, u"_root.age") == 7 && Number(p, u"_root.asked") == 9 && Of(p, u"_root.missing").IsUndefined(), "properties with functions, and what isn't there");
            Expect(Words(p, u"_root.fixed") == u"at _level0" && Number(p, u"_root.doubled") == 42, "registers, and asking the game");
        }

        // ---- Frames ----
        {
            // 1: a drawing. 2: three frames, the last of which stops. 3: a clip whose class is registered by a script that runs once
            const Bytes three = ClipOf(2, 3, PlaceNew(1, 1, nullptr, 0, 0) + kShow + Label("middle") + PlaceNew(2, 1, nullptr, 200, 0) + kShow + TakeAway(2) + Move(1, 400, 0) + Runs(Op(0x07)) + kShow);
            const Bytes round = ClipOf(4, 2, Runs(SetM(V("_root"), "rounds", Add(Dot(V("_root"), "rounds"), K(1)))) + PlaceNew(1, 2, "within", 0, 0) + kShow + kShow);
            Playback p(ReadMovie(File(Triangle(1) + three + round + ClipOf(3, 1, Runs(SetV("ready", K("yes"))) + kShow) + Export(3, "Thing") +
                Begins(3, Function1("Thing", {}, SetM(V("this"), "made", Dot(V("this"), "given")) + SetM(V("this"), "early", Dot(V("this"), "ready"))) + SetM(V("Thing"), "prototype", New("MovieClip")) +
                    SetM(Dot(V("Thing"), "prototype"), "onLoad", Function1("", {}, SetM(V("this"), "late", Dot(V("this"), "ready")))) + Do(CallM(V("Object"), "registerClass", { K("Thing"), V("Thing") }))) +
                Runs(SetV("rounds", K(0))) + PlaceNew(1, 2, "one", 100, 200) + PlaceNew(3, 3, "thing", 0, 0) + PlaceNew(5, 4, "round", 0, 0) + PlaceNew(7, 4, nullptr, 0, 0) +
                Runs(SetV("other", Arguments({ K("Thing"), K("second"), K(7), ObjectOf({ { "given", K(5) } }) }) + V("this") + K("attachMovie") + Op(0x52))) + kShow)), host);
            Expect(Number(p, u"_root.one._x") == 5 && Number(p, u"_root.one._y") == 10 && Number(p, u"_root.one._totalframes") == 3, "a clip at its place");
            Expect(Number(p, u"_root.second.made") == 5 && Words(p, u"_root.other") == u"_level0.second" && Number(p, u"_root.second._currentframe") == 1, "one that a script adds, of a class, with what it is given");
            Expect(Of(p, u"_root.thing.early").IsUndefined() && Words(p, u"_root.thing.late") == u"yes", "a class begins before the first frame's scripts, and what is loaded hears it after them");
            const double at_first = Number(p, u"_root.one._currentframe");
            frames(p, 1);
            const double wide = Number(p, u"_root.one._width"), then = Number(p, u"_root.one._currentframe");
            frames(p, 4);
            Expect(at_first == 1 && then == 2 && Near(wide, 110) && Number(p, u"_root.one._currentframe") == 3 && Near(Number(p, u"_root.one._width"), 100), "it goes on until it stops");
            Expect(Number(p, u"_root.rounds") == 6, "the two that don't stop begin again");
            p.Go(p.Target(&p.Root(), u"one"), u"middle", false);
            frames(p, 2);
            Expect(Number(p, u"_root.one._currentframe") == 2 && Near(Number(p, u"_root.one._width"), 110), "to a frame by its name");
            Expect(p.SetVariable(u"_root.one._rotation", 45) && Near(Number(p, u"_root.one._width"), 0.70710678 * 210) && Near(Number(p, u"_root.one._height"), 0.70710678 * 110), "turned, it is as wide as its lines are and not as its box would be");
            p.SetVariable(u"_root.one._rotation", 0), p.SetVariable(u"_root.one._width", 220), p.SetVariable(u"_root.one._alpha", 50), p.SetVariable(u"_root.one._visible", false);
            Expect(Near(Number(p, u"_root.one._xscale"), 200) && Near(Number(p, u"_root.one._yscale"), 100) && Near(Number(p, u"_root.one._alpha"), 50) && !p.Scripts().ToBool(Of(p, u"_root.one._visible")), "what scripts change");
            p.SetVariable(u"_root.one._xscale", 50), p.SetVariable(u"_root.one._yscale", 300);
            Expect(Near(Number(p, u"_root.one._width"), 55) && Near(Number(p, u"_root.one._height"), 300) && Near(Number(p, u"_root.one._yscale"), 300), "how large it is, in percent");
            p.SetVariable(u"_root.one._xscale", 0), p.SetVariable(u"_root.one._xscale", 100);
            Expect(Near(Number(p, u"_root.one._xscale"), 100), "from nothing, too");
            p.Scripts().RunMethod(Of(p, u"_root.second"), u"removeMovieClip");
            Expect(Of(p, u"_root.second").IsUndefined(), "a clip that is removed");
        }

        // ---- Texts ----
        {
            Playback p(ReadMovie(File(
                Runs(Do(CallM(V("this"), "createTextField", { K("field"), K(1), K(10), K(20), K(204), K(54) })) + SetV("format", New("TextFormat", { K("$words"), K(20) })) + Do(CallM(V("field"), "setNewTextFormat", { V("format") })) + SetM(V("field"), "text", K("ten chars!"))) +
                kShow)), host);
            Expect(Number(p, u"_root.field.textWidth") == 100 && Number(p, u"_root.field.textHeight") == 20 && Number(p, u"_root.field._width") == 204, "how wide a text is");
            p.SetVariable(u"_root.field.text", u"");
            Expect(Number(p, u"_root.field.textWidth") == 0 && Number(p, u"_root.field.textHeight") == 0, "nothing has no size");
            p.SetVariable(u"_root.field.wordWrap", true), p.SetVariable(u"_root.field.multiline", true), p.SetVariable(u"_root.field.text", u"eighteen of these, and more");
            Expect(Number(p, u"_root.field.textHeight") == 42 && Number(p, u"_root.field.textWidth") == 180, "words go to the next line");
            p.SetVariable(u"_root.field.wordWrap", false), p.SetVariable(u"_root.field.text", u"wide"), p.SetVariable(u"_root.field.autoSize", u"right");
            Expect(Number(p, u"_root.field._width") == 44 && Number(p, u"_root.field._x") == 170 && Number(p, u"_root.field._height") == 24, "a field as large as its text, which keeps its right side");
            p.SetVariable(u"_root.field.autoSize", u"none"), p.SetVariable(u"_root.field._width", 44), p.SetVariable(u"_root.field.textAutoSize", u"shrink"), p.SetVariable(u"_root.field.text", u"twice as");
            Expect(Near(Number(p, u"_root.field.textWidth"), 40, 1) && Near(Number(p, u"_root.field.textHeight"), 10, 1), "letters that get smaller to fit");
            {
                // As wide as the text was before it got smaller, which is then in the middle of it
                Field& field = *dynamic_cast<Field*>(p.Target(&p.Root(), u"field"));
                const Box before = field.box;
                p.SetVariable(u"_root.field.html", true), p.SetVariable(u"_root.field.htmlText", u"<p align='center'>twice as</p>"), p.SetVariable(u"_root.field._height", 14);
                p.SetVariable(u"_root.field.autoSize", u"center"), p.SetVariable(u"_root.field.verticalAutoSize", u"none"), field.Lay();
                const float wide = (field.box.right - field.box.left) / 20;
                Expect(Near(wide, 84, 0.1) && field.text_width < 45 && field.letters.size() >= 8 && Near(field.letters[0].x + field.text_width / 2, wide / 2, 0.1) && Near(field.lines[0].x, field.letters[0].x, 0.01), "smaller letters in the middle of a field that is as wide as they were");
                p.SetVariable(u"_root.field.autoSize", u"none"), field.box = before, field.Changed();
            }
            p.SetVariable(u"_root.field.textAutoSize", u"none"), p.SetVariable(u"_root.field.html", true), p.SetVariable(u"_root.field.htmlText", u"<p>a<b>b</b> &lt;<font size='40'>c</font></p>");
            Expect(Words(p, u"_root.field.text") == u"ab <c\r" && Number(p, u"_root.field.textWidth") == 60 && Number(p, u"_root.field.textHeight") == 40, "marks within a text");
            p.SetVariable(u"_root.field.text", u"$yes");
            Expect(p.Target(&p.Root(), u"field") && dynamic_cast<Field*>(p.Target(&p.Root(), u"field"))->text_width > 0, "a text that has a translation");
        }

        // ---- How lines stand below each other ----
        {
            // A line of letters of size 20 is 20 high, with 2 more below it that the letters ask for
            Playback p(ReadMovie(File(
                Runs(Do(CallM(V("this"), "createTextField", { K("field"), K(1), K(0), K(0), K(204), K(54) })) + Do(CallM(V("field"), "setNewTextFormat", { New("TextFormat", { K("$words"), K(20) }) })) + SetM(V("field"), "html", K(1)) + SetM(V("field"), "multiline", K(1))) +
                kShow)), host);
            const auto shows = [&](const char16_t* text) { p.SetVariable(u"_root.field.htmlText", text); };
            const auto high = [&] { return Number(p, u"_root.field.textHeight"); };
            const auto lines = [&] { Field* const field = dynamic_cast<Field*>(p.Target(&p.Root(), u"field")); return field->Lay(), int32_t(field->lines.size()); };
            const auto most = [&] { return Number(p, u"_root.field.maxscroll"); };
            shows(u"a<br>b");
            Expect(lines() == 2 && high() == 42, "the letters say how far lines are apart");
            shows(u"<textformat leading='5'>a<br>b</textformat>");
            Expect(lines() == 2 && high() == 45, "or the paragraph does, in place of them");
            shows(u"<textformat leading='0'>a<br>b</textformat>");
            Expect(lines() == 2 && high() == 40, "also when it wants nothing between them");
            shows(u"<p>a</p><p>b</p>");
            Expect(lines() == 3 && high() == 42 && most() == 1, "a paragraph that ends begins a line, which has no height and need not be seen");
            shows(u"<p>a</p><p>b</p><p>a</p>");
            Expect(lines() == 4 && high() == 64 && most() == 2, "one line more than there is room for");
            shows(u"<font size='10'>a</font><br><br>b");
            Expect(lines() == 3 && Near(high(), 11 + 11 + 20), "an empty line is as high as the letters before it");
        }

        // ---- Keys, the mouse, time ----
        {
            told.clear();
            Playback p(ReadMovie(File(Triangle(1) + ClipOf(2, 1, PlaceNew(1, 1, nullptr, 0, 0) + kShow) + PlaceNew(1, 2, "button", 2000, 2000) +
                Runs(SetM(V("button"), "onRollOver", Function1("", {}, Tell({ K("over") }))) + SetM(V("button"), "onRollOut", Function1("", {}, Tell({ K("out") }))) + SetM(V("button"), "onPress", Function1("", {}, Tell({ K("press") }))) +
                    SetM(V("button"), "onRelease", Function1("", {}, Tell({ K("release") }))) + SetM(V("button"), "onSetFocus", Function1("", { "from" }, Tell({ K("focus"), V("from") }))) +
                    SetV("hears", ObjectOf({ { "onKeyDown", Function1("", {}, Tell({ K("key"), CallM(V("Key"), "getCode") })) } })) + Do(CallM(V("Key"), "addListener", { V("hears") })) +
                    Function1("tick", { "what" }, Tell({ K("tick"), V("what") })) + SetV("timer", CallF("setInterval", { V("tick"), K(250), K("a") }))) +
                kShow)), host);
            p.KeyChanged(40, 0, true);
            Expect(told == std::vector<std::string>{ "key 40" }, "a key is heard");
            told.clear(), p.MouseChanged(MouseEvent::Move, 110, 110), p.MouseChanged(MouseEvent::Down, 110, 110), p.MouseChanged(MouseEvent::Up, 110, 110), p.MouseChanged(MouseEvent::Move, 10, 10);
            Expect(told == std::vector<std::string>{ "over", "press", "release", "out" }, "the mouse over a clip");
            told.clear(), p.SetFocus(dynamic_cast<Item*>(p.Target(&p.Root(), u"button")));
            Expect(told.size() == 1 && told[0].starts_with("focus") && p.Focus() == p.Target(&p.Root(), u"button"), "a clip that gets the focus");
            told.clear(), frames(p, 11);
            Expect(told == std::vector<std::string>{ "tick a", "tick a", "tick a", "tick a" }, "a function again and again");
        }

        // ---- What is no movie ----
        for (const auto& [bytes, what] : { std::pair<Bytes, const char*>{ { 'F', 'W', 'S' }, "a file that is too short" }, { { 'P', 'N', 'G', 8, 0, 0, 0, 0, 0, 0 }, "a file of another kind" }, { File(Tag(39, { 1, 0 })), "a clip that ends too early" } })
        {
            bool refused = false;
            try
            {
                ReadMovie(bytes);
            }
            catch (const FormatError&)
            {
                refused = true;
            }
            Expect(refused, what);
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

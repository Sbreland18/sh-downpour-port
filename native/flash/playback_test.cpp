// The player of Flash movies: its reader, the language of the scripts, clips and their frames, text fields, keys and the mouse. On small movies made here (no
// game data). The comparison with the original's player is native/parity/films_parity.inl.

#include "byte_reader.h"
#include "playback.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace Native::Flash;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    // ---- The code of a script, put together as a compiler would ----

    using Bytes = std::vector<uint8_t>;
    Bytes operator+(Bytes a, const Bytes& b) { return a.insert(a.end(), b.begin(), b.end()), a; }
    void Two(Bytes& to, uint32_t v) { to.push_back(uint8_t(v)), to.push_back(uint8_t(v >> 8)); }
    void Four(Bytes& to, uint32_t v) { Two(to, v), Two(to, v >> 16); }
    void Word(Bytes& to, const std::string& text) { to.insert(to.end(), text.begin(), text.end()), to.push_back(0); }
    Bytes Op(uint8_t code) { return { code }; }
    Bytes Long(uint8_t code, const Bytes& what)
    {
        Bytes out{ code };
        return Two(out, uint32_t(what.size())), out + what;
    }
    Bytes K(const char* text)
    {
        Bytes out{ 0 };
        return Word(out, text), Long(0x96, out);
    }
    Bytes K(int32_t v)
    {
        Bytes out{ 7 };
        return Four(out, uint32_t(v)), Long(0x96, out);
    }
    Bytes K(double v)
    {
        uint64_t bits;
        std::memcpy(&bits, &v, 8);
        Bytes out{ 6 }; // the upper half first
        return Four(out, uint32_t(bits >> 32)), Four(out, uint32_t(bits)), Long(0x96, out);
    }
    Bytes K(bool v) { return Long(0x96, { 5, uint8_t(v) }); }
    Bytes Undefined() { return Long(0x96, { 3 }); }
    Bytes Register(uint8_t i) { return Long(0x96, { 4, i }); }
    Bytes V(const char* name) { return K(name) + Op(0x1C); }
    Bytes SetV(const char* name, const Bytes& v) { return K(name) + v + Op(0x1D); }
    Bytes Dot(const Bytes& of, const char* name) { return of + K(name) + Op(0x4E); }
    Bytes SetM(const Bytes& of, const char* name, const Bytes& v) { return of + K(name) + v + Op(0x4F); }
    Bytes Two(uint8_t op, const Bytes& a, const Bytes& b) { return a + b + Op(op); }
    Bytes Add(const Bytes& a, const Bytes& b) { return Two(0x47, a, b); }
    Bytes Arguments(std::initializer_list<Bytes> values)
    {
        Bytes out;
        for (auto one = values.end(); one != values.begin();)
            out = out + *--one;
        return out + K(int32_t(values.size()));
    }
    Bytes CallF(const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + K(name) + Op(0x3D); }
    Bytes CallM(const Bytes& of, const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + of + K(name) + Op(0x52); }
    Bytes New(const char* name, std::initializer_list<Bytes> values = {}) { return Arguments(values) + K(name) + Op(0x40); }
    Bytes ListOf(std::initializer_list<Bytes> values) { return Arguments(values) + Op(0x42); }
    Bytes ObjectOf(std::initializer_list<std::pair<const char*, Bytes>> values)
    {
        Bytes out;
        for (const auto& [name, v] : values)
            out = out + K(name) + v;
        return out + K(int32_t(values.size())) + Op(0x43);
    }
    Bytes Do(const Bytes& what) { return what + Op(0x17); }
    Bytes Return(const Bytes& v) { return v + Op(0x3E); }
    Bytes Function1(const char* name, std::initializer_list<const char*> parameters, const Bytes& body)
    {
        Bytes head;
        Word(head, name), Two(head, uint32_t(parameters.size()));
        for (const char* const one : parameters)
            Word(head, one);
        return Two(head, uint32_t(body.size())), Long(0x9B, head) + body;
    }
    // With `this` in register 1 and the first parameter in register 2
    Bytes Function2(const char* parameter, const Bytes& body)
    {
        Bytes head;
        Word(head, ""), Two(head, 1), head.push_back(3), Two(head, 0x0001), head.push_back(2), Word(head, parameter), Two(head, uint32_t(body.size()));
        return Long(0x8E, head) + body;
    }
    Bytes Skip(uint8_t op, int32_t by)
    {
        Bytes out;
        return Two(out, uint32_t(by)), Long(op, out);
    }
    Bytes If(const Bytes& when, const Bytes& then, const Bytes& other = {})
    {
        return when + Op(0x12) + Skip(0x9D, int32_t(then.size()) + (other.empty() ? 0 : 5)) + then + (other.empty() ? Bytes() : Skip(0x99, int32_t(other.size())) + other);
    }
    Bytes While(const Bytes& when, const Bytes& body)
    {
        const Bytes test = when + Op(0x12) + Skip(0x9D, int32_t(body.size()) + 5);
        return test + body + Skip(0x99, -int32_t(test.size() + body.size() + 5));
    }
    Bytes Tell(std::initializer_list<Bytes> values) // the game, by ExternalInterface.call
    {
        return Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "call", values));
    }

    // ---- A movie's file ----

    struct Bits
    {
        Bytes out;
        uint32_t left = 0;
        void Put(int32_t v, uint32_t count)
        {
            while (count-- > 0)
            {
                if (!left)
                    out.push_back(0), left = 8;
                out.back() |= uint8_t((uint32_t(v) >> count & 1) << --left);
            }
        }
        void PutBox(int32_t l, int32_t t, int32_t r, int32_t b) { left = 0, Put(16, 5), Put(l, 16), Put(r, 16), Put(t, 16), Put(b, 16), left = 0; }
    };
    Bytes Tag(uint32_t kind, const Bytes& what)
    {
        Bytes out;
        if (what.size() < 63)
            return Two(out, kind << 6 | uint32_t(what.size())), out + what;
        return Two(out, kind << 6 | 63), Four(out, uint32_t(what.size())), out + what;
    }
    const Bytes kShow = Tag(1, {});
    Bytes Runs(const Bytes& code) { return Tag(12, code + Op(0)); }
    Bytes At(int32_t x, int32_t y) // only a place, in twips
    {
        Bits bits;
        bits.Put(0, 2), bits.Put(16, 5), bits.Put(x, 16), bits.Put(y, 16);
        return bits.out;
    }
    Bytes PlaceNew(uint16_t depth, uint16_t character, const char* name, int32_t x, int32_t y)
    {
        Bytes out{ uint8_t(0x06 | (name ? 0x20 : 0)) };
        Two(out, depth), Two(out, character), out = out + At(x, y);
        if (name)
            Word(out, name);
        return Tag(26, out);
    }
    Bytes Move(uint16_t depth, int32_t x, int32_t y)
    {
        Bytes out{ 0x05 };
        return Two(out, depth), Tag(26, out + At(x, y));
    }
    Bytes TakeAway(uint16_t depth)
    {
        Bytes out;
        return Two(out, depth), Tag(28, out);
    }
    Bytes ClipOf(uint16_t id, uint16_t frames, const Bytes& steps)
    {
        Bytes out;
        return Two(out, id), Two(out, frames), Tag(39, out + steps + Tag(0, {}));
    }
    Bytes Label(const char* name)
    {
        Bytes out;
        return Word(out, name), Tag(43, out);
    }
    Bytes Export(uint16_t id, const char* name)
    {
        Bytes out;
        return Two(out, 1), Two(out, id), Word(out, name), Tag(56, out);
    }
    Bytes Begins(uint16_t sprite, const Bytes& code)
    {
        Bytes out;
        return Two(out, sprite), Tag(59, out + code + Op(0));
    }
    // A triangle of 100 by 100 pixels: (0,0), (100,0), (0,100)
    Bytes Triangle(uint16_t id)
    {
        Bytes out;
        Two(out, id);
        Bits bits;
        bits.PutBox(0, 0, 2000, 2000);
        bits.out = bits.out + Bytes{ 1, 0x00, 255, 0, 0, 0, 0x10 }; // one fill, no line; one bit for a fill
        bits.Put(0, 1), bits.Put(0x02 | 0x01, 5), bits.Put(1, 5), bits.Put(0, 1), bits.Put(0, 1), bits.Put(1, 1); // to (0, 0), fill 0
        const auto edge = [&](int32_t x, int32_t y) { bits.Put(3, 2), bits.Put(13, 4), bits.Put(1, 1), bits.Put(x, 15), bits.Put(y, 15); };
        edge(2000, 0), edge(-2000, 2000), edge(0, -2000), bits.Put(0, 6);
        return Tag(2, out + bits.out);
    }
    Bytes File(const Bytes& tags)
    {
        Bits box;
        box.PutBox(0, 0, 12800, 7200);
        Bytes body = box.out + Bytes{ 0, 10, 1, 0 } + tags + Tag(0, {}), out{ 'F', 'W', 'S', 8 };
        return Four(out, uint32_t(body.size() + 8)), out + body;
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
            p.SetVariable(u"_root.field.textAutoSize", u"none"), p.SetVariable(u"_root.field.html", true), p.SetVariable(u"_root.field.htmlText", u"<p>a<b>b</b> &lt;<font size='40'>c</font></p>");
            Expect(Words(p, u"_root.field.text") == u"ab <c\r" && Number(p, u"_root.field.textWidth") == 60 && Number(p, u"_root.field.textHeight") == 40, "marks within a text");
            p.SetVariable(u"_root.field.text", u"$yes");
            Expect(p.Target(&p.Root(), u"field") && dynamic_cast<Field*>(p.Target(&p.Root(), u"field"))->text_width > 0, "a text that has a translation");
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

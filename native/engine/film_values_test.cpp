// What scripts read, set and call in a film, and what a film calls in the scripts. On small packages and a film made here (no game data). The comparison with
// the original is native/parity/script_test.cpp.

#include "engine.h"
#include "film_words.h"
#include "interface_films.h"
#include "playback.h"
#include "sequences.h"
#include "test_words.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    // Calls a function by its name, be it a script's or in C++, with values for all its parameters
    template <typename R, typename... T> R Ask(ScriptMachine& m, ScriptObject& object, const char16_t* name, const T&... values)
    {
        const ScriptFunction& f = *m.FindFunction(object, m.NameFrom(name));
        alignas(16) std::byte block[256], result[64];
        for (const ObjectVariable* const v : f.parameters)
            ConstructValue(*v, block + v->offset);
        size_t i = 0;
        ((*reinterpret_cast<T*>(block + f.parameters.at(i++)->offset) = values), ...);
        R out{};
        if (f.result)
            ConstructValue(*f.result, result);
        m.Call(object, f, block, f.result ? result : nullptr, 0);
        if constexpr (!std::is_same_v<R, int>)
            out = *reinterpret_cast<R*>(result);
        if (f.result)
            DestroyValue(*f.result, result);
        for (const ObjectVariable* const v : f.parameters)
            DestroyValue(*v, block + v->offset);
        return out;
    }

    std::vector<uint8_t> Classes(bool films)
    {
        Maker m;
        Builder build{ m };
        if (!films)
        {
            const int32_t root = m.Add("Class", "Object", 0);
            Types t{ m, build, root };
            Words words{ t, {} };
            t.Class("Object", 0, words("one: Outer name: Name"), root);
            t.Class("GameEngine", root, words("things: GamePlayers"));
            return m.Finish();
        }
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        t.Class("SwfMovie", t.anything, words("bytes: RawData"));

        // A script function that is a function of the film: `return Native("name")`
        const auto asks = [](const char* native, const char* name) {
            return [=](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Text(name).Do(Op::EndOfParameters); };
        };
        const auto tells = [](const char* native, const char* name) {
            return [=](Code& c, const std::vector<Member>&) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Text(name).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); };
        };
        const auto gives = [](size_t which) { return [=](Code& c, const std::vector<Member>& given) { c.Do(Op::Return).Variable(Op::LocalVariable, given[which].object); }; };
        std::vector<Task> speaks{ { "ActionScriptVoid", "text: Method", "" }, { "ActionScriptFloat", "text: Method", "real: ReturnValue" }, { "ActionScriptString", "text: Method", "text: ReturnValue" }, { "ActionScriptObject", "text: Method", "one: ReturnValue" } };
        for (Task& one : speaks)
            one.typed = true; // its text is not given back
        std::vector<Task> own = speaks;
        own.insert(own.end(), { { "GetVariableBool", "text: Path", "flag: ReturnValue" }, { "GetVariableNumber", "text: Path", "real: ReturnValue" }, { "GetVariableString", "text: Path", "text: ReturnValue" }, { "GetVariableObject", "text: Path one: Type", "one: ReturnValue" },
                                { "SetVariableBool", "text: Path flag: V", "" }, { "SetVariableNumber", "text: Path real: V", "" }, { "SetVariableString", "text: Path text: V", "" }, { "SetVariableObject", "text: Path one: V", "" }, { "CreateObject", "text: Kind one: Type", "one: ReturnValue" },
                                { "Twice", "real: A", "real: ReturnValue", false, asks("ActionScriptFloat", "_root.twice"), false }, { "NoSuch", "real: A", "real: ReturnValue", false, asks("ActionScriptFloat", "_root.nosuch"), false },
                                { "Echo", "whole: A text: B", "text: ReturnValue", false, gives(1), false }, { "Third", "Rotator: A", "Rotator: ReturnValue", false, gives(0), false } });
        With(m, build, words, "GFxMoviePlayer", t.anything, "one: MovieInfo ExternalInterface things: ExternalTextures ObjectValues", own);
        std::vector<Task> of_thing = speaks;
        of_thing.insert(of_thing.end(), { { "ActionScriptSetFunction", "text: Member", "", true, nullptr, false, true }, { "ActionScriptSetFunctionOn", "one: Target text: Member", "", true, nullptr, false, true }, { "GotoAndPlay", "text: Frame", "" } });
        const int32_t thing = With(m, build, words, "GFxObject", t.anything, "", of_thing);
        t.Class("Other", t.anything, {});
        Types of_things{ m, build, thing }; // only such objects mean something in a film
        Words in_film{ of_things, words.structures };
        With(m, build, in_film, "Widget", thing, "",
             { { "Keep", "whole: A text: B texts: C Rotator: D one: E", "", false, tells("ActionScriptVoid", "keep"), false },
               { "Twice", "real: A", "real: ReturnValue", false, asks("ActionScriptFloat", "twice"), false },
               { "Join", "text: A B", "text: ReturnValue", false, asks("ActionScriptString", "join"), false },
               { "Sum", "whole: A B", "text: ReturnValue", false, asks("ActionScriptString", "join"), false },
               { "Itself", "one: A", "one: ReturnValue", false, asks("ActionScriptObject", "itself"), false },
               { "Wrong", "real: A", "text: ReturnValue", false, asks("ActionScriptFloat", "twice"), false },
               { "Listen", "one: On text: Member delegate: What", "", false,
                 [](Code& c, const std::vector<Member>& given) {
                     c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, "ActionScriptSetFunctionOn"), c.Variable(Op::LocalVariable, given[0].object).Variable(Op::LocalVariable, given[1].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
                 },
                 false },
               { "ListenHere", "delegate: What", "", false, tells("ActionScriptSetFunction", "here"), false }, { "ListenToNone", "whole: What", "", false, tells("ActionScriptSetFunction", "none"), false } });
        return m.Finish();
    }

    std::vector<uint8_t> Film()
    {
        using namespace TestFilm;
        const auto clip = ClipOf(5, 3, kShow + Label("later") + kShow + kShow);
        const auto code = Function1("twice", { "a" }, Return(Add(V("a"), V("a")))) + Function1("join", { "a", "b" }, Return(Add(V("a"), V("b")))) + Function1("itself", { "a" }, Return(V("a"))) +
            Function1("keep", { "a", "b", "c", "d", "e" }, SetV("ka", V("a")) + SetV("kb", V("b")) + SetV("kc", Dot(V("c"), "length")) + SetV("kd", Dot(V("d"), "Yaw")) + SetV("ke", V("e"))) +
            Function1("callHere", {}, SetV("said", CallF("here", { K(7), K("word") })) + SetV("turned", Dot(CallF("there", { ObjectOf({ { "Pitch", K(3) }, { "Yaw", K(4) } }) }), "Yaw")));
        return File(clip + PlaceNew(1, 5, "clip", 0, 0) + Runs(code) + kShow);
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const bool films : { false, true })
    {
        auto package = Package::Parse(Classes(films), error);
        if (!package || !program.Add(films ? u"GFxUI" : u"Engine", std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine m(program, world);
        EngineState state;
        RegisterFilmValues(m, state);
        ScriptObject &engine = *world.Create(program.Find(u"Engine.GameEngine"), u"Engine_0"), &file = *world.Create(program.Find(u"GFxUI.SwfMovie"), u"File"), &player = *world.Create(program.Find(u"GFxUI.GFxMoviePlayer"), u"Player");
        state.engine = &engine;
        const std::vector<uint8_t> bytes = Film();
        ScriptArray& raw = Field<ScriptArray>(m, file, u"RawData");
        InsertInArray(ElementOf(m, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
        Field<ScriptObject*>(m, player, u"MovieInfo") = &file;

        using Text = std::u16string;
        const auto get = [&](const char16_t* way) { return Ask<Text>(m, player, u"GetVariableString", Text(way)); };
        const auto number = [&](const char16_t* way) { return Ask<float>(m, player, u"GetVariableNumber", Text(way)); };
        const auto thing = [&](const char16_t* way, ScriptObject* kind = nullptr) { return Ask<ScriptObject*>(m, player, u"GetVariableObject", Text(way), kind); };
        const auto put = [&](const char16_t* way, ScriptObject* what) { Ask<int>(m, player, u"SetVariableObject", Text(way), what); };
        ScriptObject* const none = nullptr;
        Ask<int>(m, player, u"SetVariableNumber", Text(u"a"), 2.0f);
        Expect(!number(u"a") && get(u"a").empty() && !thing(u"a") && !Ask<bool>(m, player, u"GetVariableBool", Text(u"a")) && !Ask<ScriptObject*>(m, player, u"CreateObject", Text(u"Object"), none) && !Ask<float>(m, player, u"Twice", 4.0f), "a player whose film is not open has nothing");

        const auto film = std::make_shared<InterfaceFilm>();
        film->owner = &player, film->info = &file;
        FilmsOf(state).by_player[&player] = film;
        Flash::Playback& play = PlaybackOf(m, state, film);
        play.Advance(0);

        // Variables
        Ask<int>(m, player, u"SetVariableNumber", Text(u"a"), 2.5f), Ask<int>(m, player, u"SetVariableString", Text(u"_root.b"), Text(u"12")), Ask<int>(m, player, u"SetVariableBool", Text(u"_global.c"), true);
        Expect(number(u"a") == 2.5f && get(u"_root.a") == u"2.5" && get(u"/a") == u"2.5" && Ask<bool>(m, player, u"GetVariableBool", Text(u"a")), "a number, and what it is as a text or as yes or no");
        Expect(number(u"b") == 12 && number(u"b.length") == 2 && get(u"c") == u"true" && get(u"_root.c").empty(), "a text and its length, and what is there for all");
        Expect(!number(u"nowhere") && !number(u"a.b.c") && get(u"./").empty() && get(u"nowhere/x").empty() && get(u"/") == u"_level0", "ways that lead nowhere");
        put(u"u", nullptr);
        Expect(std::isnan(number(u"u")) && get(u"u") == u"undefined" && thing(u"u"), "one that is there without a value");
        for (const auto& [v, text] : { std::pair{ 0.3333333f, u"0.33333331346512" }, { 1e14f, u"1.0000000037683e+014" }, { 1e20f, u"1.0000000200409e+020" }, { 0.0f, u"0" } })
            Ask<int>(m, player, u"SetVariableNumber", Text(u"n"), v), Expect(get(u"n") == text, "a number as the original writes it");

        // Things
        ScriptObject *const widget = world.Find(u"GFxUI.Widget"), *const root = thing(u"_root", widget), *const plain = Ask<ScriptObject*>(m, player, u"CreateObject", Text(u"Object"), none);
        Expect(root && root->type->id == program.Find(u"GFxUI.Widget") && plain && plain->type->id == program.Find(u"GFxUI.GFxObject") && Field<ScriptArray>(m, player, u"ObjectValues").count == 3, "things of the kind that is asked for, which the player keeps");
        put(u"p", plain), Ask<int>(m, player, u"SetVariableNumber", Text(u"p.x"), 5.0f), put(u"q", Ask<ScriptObject*>(m, player, u"CreateObject", Text(u"flash.geom.Point"), none));
        Expect(number(u"p.x") == 5 && get(u"q") == u"(x=0, y=0)" && get(u"p") == u"[object Object]", "a new thing in a variable");
        put(u"l", Ask<ScriptObject*>(m, player, u"CreateObject", Text(u"Array"), none)), put(u"w", Ask<ScriptObject*>(m, player, u"CreateObject", Text(u"Nothing"), none));
        Expect(get(u"l.0") == u"undefined" && get(u"w") == u"undefined", "a list has all its places, and a class that there is not makes nothing");

        // Functions of the film
        Expect(Ask<float>(m, player, u"Twice", 4.0f) == 8 && Ask<float>(m, player, u"NoSuch", 4.0f) == 0 && Ask<float>(m, *root, u"Twice", 1.5f) == 3, "a function of a film gets what the script's was given, and its answer is the script's");
        Expect(Ask<Text>(m, *root, u"Join", Text(u"to"), Text(u"day")) == u"today" && Ask<Text>(m, *root, u"Sum", 3, 4) == u"7", "a number that is wanted as a text");
        ScriptObject* const same = Ask<ScriptObject*>(m, *root, u"Itself", plain);
        Expect(same && same != plain && film->things.at(same).AsObject() == film->things.at(plain).AsObject(), "a thing comes back as another object for the same");
        const ScriptFunction& keep = *m.FindFunction(*root, m.NameFrom(u"Keep"));
        m.Event(*root, keep, [&](std::byte* block) {
            const auto at = [&](size_t i) { return block + keep.parameters[i]->offset; };
            *reinterpret_cast<int32_t*>(at(0)) = 6, *reinterpret_cast<Text*>(at(1)) = u"six";
            ResizeArray(*keep.parameters[2]->element, *reinterpret_cast<ScriptArray*>(at(2)), 3);
            reinterpret_cast<int32_t*>(at(3))[1] = 90, *reinterpret_cast<ScriptObject**>(at(4)) = plain;
        });
        Expect(number(u"ka") == 6 && get(u"kb") == u"six" && number(u"kc") == 3 && number(u"kd") == 90 && number(u"ke.x") == 5, "every kind of value that a script gives");
        const auto fails = [&](const std::function<void()>& act) {
            try
            {
                act();
            }
            catch (const std::exception&)
            {
                return true;
            }
            return false;
        };
        Expect(fails([&] { Ask<Text>(m, *root, u"Wrong", 1.0f); }), "an answer of another kind is not known");
        Expect(fails([&] { Ask<float>(m, *thing(u"u", widget), u"Twice", 1.0f); }), "nothing has no functions");

        // Functions of the scripts
        const ScriptFunction &listen = *m.FindFunction(*root, m.NameFrom(u"Listen")), &here = *m.FindFunction(*root, m.NameFrom(u"ListenHere"));
        const auto on = [&](ScriptObject* of, const char16_t* member, ScriptObject* object, const char16_t* function) {
            m.Event(*root, listen, [&](std::byte* block) {
                *reinterpret_cast<ScriptObject**>(block + listen.parameters[0]->offset) = of, *reinterpret_cast<Text*>(block + listen.parameters[1]->offset) = member;
                *reinterpret_cast<ScriptDelegate*>(block + listen.parameters[2]->offset) = { object, function ? m.NameFrom(function) : ScriptName{} };
            });
        };
        m.Event(*root, here, [&](std::byte* block) { *reinterpret_cast<ScriptDelegate*>(block + here.parameters[0]->offset) = { &player, m.NameFrom(u"Echo") }; });
        on(root, u"there", nullptr, u"Third");
        play.Invoke(u"callHere", {});
        Expect(get(u"said") == u"word" && number(u"turned") == 4, "a film calls the scripts, whose answer it gets; of no object it is the player's");
        on(root, u"empty", &player, nullptr), on(nullptr, u"lost", &player, u"Echo"), on(root, u"wrong", &player, u"NoSuchFunction"), Ask<int>(m, *root, u"ListenToNone", 1);
        Expect(get(u"empty").empty() && get(u"none").empty() && play.Invoke(u"wrong", {}).IsUndefined() && !get(u"wrong").empty(), "nothing to call");
        player.pending_kill = true;
        Expect(play.Invoke(u"here", {}).IsUndefined(), "a player that goes hears nothing"), player.pending_kill = false;

        // Frames
        ScriptObject* const clip = thing(u"clip");
        Ask<int>(m, *clip, u"GotoAndPlay", Text(u"later"));
        Expect(number(u"clip._currentframe") == 2, "a clip goes to a frame by its name"), Ask<int>(m, *clip, u"GotoAndPlay", Text(u"nowhere")), Ask<int>(m, *plain, u"GotoAndPlay", Text(u"later"));
        Expect(number(u"clip._currentframe") == 2, "or stays"), play.Advance(0.11);
        Expect(number(u"clip._currentframe") == 3, "and plays on");
        FilmsOf(state).by_player.clear();
        Expect(Ask<float>(m, *root, u"Twice", 1.5f) == 0, "a thing of a film that is gone");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

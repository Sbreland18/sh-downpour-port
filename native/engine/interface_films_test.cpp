// Opening and closing the films of the interface, which lies over which, who gets the keys, and what films and scripts say to each other. On small packages
// and films made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "interface_films.h"

#include "engine.h"
#include "film_words.h"
#include "playback.h"
#include "sequences.h"
#include "test_words.h"

#include <algorithm>
#include <array>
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
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("Two", "real: X Y");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds"), cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player");
        cls("LocalPlayer", root, "one: Actor Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers"), cls("TextureRenderTarget2D", root, "whole: SizeX SizeY");
        cls("MaterialInstanceConstant", root, "one: Parent");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler name: HandlerName whole: PlayerIndex");
        cls("SeqVar_Object", cls("SequenceVariable", root, ""), "one: ObjValue"), cls("SeqVar_ObjectList", root, "things: ObjList");
        return m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        t.Class("SwfMovie", t.anything, words("bytes: RawData")), t.Class("GFxObject", t.anything, {});
        // An event in script code, that calls what is written in C++
        const auto says = [](const char* native) { return [native](Code& c, const std::vector<Member>&) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }; };
        const int32_t player = With(m, build, words, "GFxMoviePlayer", t.anything,
                                    "one: MovieInfo ExternalInterface RenderTexture DataStoreSubscriber byte: Priority RenderTextureMode TimingMode whole: LocalPlayerOwnerIndex things: ExternalTextures DataStoreBindings SoundThemes WidgetBindings ObjectValues names: CaptureKeys FocusIgnoreKeys "
                                    "flag: bAllowInput bAllowFocus bCaptureInput bMovieIsOpen bOnlyOwnerFocusable bCloseOnLevelChange bBlurLesserMovies bHideLesserMovies bWidgetsInitializedThisFrame bEnableGammaCorrection bDisplayWithHudOff bClearBeforeRendering delegate: __OnPostAdvance__Delegate",
                                    { { "Start", "flag: StartPaused", "flag: ReturnValue" }, { "Close", "flag: Unload", "" }, { "SetPause", "flag: Pause", "" }, { "Advance", "real: Time", "" }, { "SetTimingMode", "byte: Mode", "" },
                                      { "SetMovieCanReceiveFocus", "flag: V", "" }, { "SetMovieCanReceiveInput", "flag: V", "" }, { "AddCaptureKey", "name: Key", "" }, { "AddFocusIgnoreKey", "name: Key", "" }, { "ClearCaptureKeys", "", "" }, { "ClearFocusIgnoreKeys", "", "" },
                                      { "GetVisibleFrameRect", "real: A B C D", "" }, { "SetViewScaleMode", "byte: Mode", "" }, { "SetAlignment", "byte: Mode", "" },
                                      { "OnClose", "", "", false, says("HeardOnClose") }, { "HeardOnClose", "", "" }, { "OnCleanup", "", "", false, says("HeardOnCleanup") }, { "HeardOnCleanup", "", "" }, { "ConditionalClearPause", "", "", false, says("HeardConditionalClearPause") }, { "HeardConditionalClearPause", "", "" }, { "PostWidgetInit", "", "", false, says("HeardPostWidgetInit") }, { "HeardPostWidgetInit", "", "" }, { "OnFocusLost", "whole: Which", "" }, { "OnFocusGained", "whole: Which", "" }, { "ApplyPriorityEffect", "flag: Blur Hide", "" },
                                      { "WidgetInitialized", "name: Name Path one: Widget", "flag: ReturnValue" }, { "WidgetUnloaded", "name: Name Path one: Widget", "flag: ReturnValue" }, { "Advanced", "real: Seconds", "" } });
        With(m, build, words, "GFxFSCmdHandler", t.anything, "", { { "FSCommand", "one: Film Event text: Command Values", "flag: ReturnValue" } }), t.Class("GFxEvent_FSCommand", t.anything, words("one: Movie"));
        With(m, build, words, "GFxMovie", player, "one: FSCmdHandler byte: ScaleMode Align DepthPriorityGroup", { { "Start", "flag: StartPaused", "flag: ReturnValue" }, { "SetPriority", "byte: Priority", "" }, { "SetVisible", "flag: V", "" }, { "IsVisible", "", "flag: ReturnValue" }, { "IsLoaded", "", "flag: ReturnValue" }, { "HasFocus", "", "flag: ReturnValue" } });
        const int32_t step = m.Import("Engine", "SequenceOp");
        t.Class("GFxAction_OpenMovie", step, words("one: Movie MoviePlayerClass MoviePlayer RenderTexture byte: RenderTextureMode flag: bTakeFocus bCaptureInput bStartPaused bEnableGammaCorrection bDisplayWithHudOff bClearBeforeRendering names: CaptureKeys FocusIgnoreKeys"));
        t.Class("GFxAction_CloseMovie", step, words("one: Movie flag: bUnload"));
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        With(m, build, words, "OurGFxMovie", m.Import("GFxUI", "GFxMovie"), "flag: bFilterKeys bClearPressedKeys names: KeysToFilter", { { "Start", "flag: StartPaused", "flag: ReturnValue" }, { "FilterKeys", "", "flag: ReturnValue" }, { "IsFilteredKey", "name: Key", "flag: ReturnValue" }, { "ClearPressedKeys", "", "flag: ReturnValue" } });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("Two", "real: X Y");
        const int32_t movie = With(m, build, words, "SHMovie", m.Import("OurGameGFx", "OurGFxMovie"), "", { { "CreateCloud", "real: Left Top Right Bottom Alpha Speed", "" }, { "UpdateCloud", "real: Left Top Right Bottom Alpha Speed", "" }, { "ReleaseCloud", "", "" } });
        t.Class("SHModalDialog", movie, words("flag: bCloseAsync")), t.Class("SHDeathScreen", movie, words("real: MaxDelay SlomoTarget SlomoBlendTime FadeOutTarget FadeOutBlendTime PromptDelay StartTime CurrentFade flag: bPlaySounds one: PlayerDeath GhostVoices RootObject BlackObject"));
        t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), words("one: OnScreenTextManager"));
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight"), words.Structure("CloudData", "Vector: Position Scale real: Intensity Interp TTime");
        t.Class("CloudManager", t.anything, words("list-CloudInfo: Clouds things: CloudComponents real: DefaultTransitionTime DefaultIntensity"));
        const int32_t cloud = t.Class("CloudComponent", t.anything, words("flag: bVisible bFirstInit real: PlaneSizeCoefficient TransitionTime StartTime LastUpdateTime CloudData: DesiredState CurrentState ActualData Vector: MoveVector LastMoveVector ActScale LastScale one: CloudMatInst UniqueCloudMat"));
        t.Class("PreUICloudComponent", cloud, {});
        // What a film may ask. `Everything` has a parameter of each kind.
        const int32_t listener = m.Add("Class", "Listener", 0);
        std::vector<Member> all = words("flag: Flag byte: Small whole: Whole real: Real text: Text reals: List Vector: Place");
        all.push_back(One("Part", m.Import("GFxUI", "GFxObject")));
        std::vector<Member> given = all;
        for (Member& v : given)
            v.flags |= kParameter;
        const auto returns = [&](const char* name, std::vector<Member> parameters, Member result) {
            for (Member& v : parameters)
                v.flags |= kParameter;
            result.flags |= kParameter | kResult, parameters.push_back(result);
            return std::pair{ name, build.Add(listener, name, 0, kDefined | kNative, parameters, nullptr).object };
        };
        std::vector<std::pair<const char*, int32_t>> functions{ { "Everything", build.Add(listener, "Everything", 0, kDefined | kNative, given, nullptr).object } };
        functions.push_back(returns("GivesFlag", {}, words("flag: ReturnValue")[0])), functions.push_back(returns("GivesByte", {}, words("byte: ReturnValue")[0])), functions.push_back(returns("GivesWhole", {}, words("whole: ReturnValue")[0]));
        functions.push_back(returns("GivesReal", {}, words("real: ReturnValue")[0])), functions.push_back(returns("GivesText", {}, words("text: ReturnValue")[0])), functions.push_back(returns("GivesList", {}, words("reals: ReturnValue")[0]));
        functions.push_back(returns("GivesPlace", {}, words("Vector: ReturnValue")[0])), functions.push_back(returns("GivesPart", {}, One("ReturnValue", m.Import("GFxUI", "GFxObject")))), functions.push_back(returns("GivesOther", {}, words("one: ReturnValue")[0]));
        std::vector<Member> variables;
        m.PutName(m.Data(build.AddClass("Listener", t.anything, variables, functions, 0, "None", listener).defaults), "None");
        return m.Finish();
    }

    // A film that asks for everything, and keeps the answers in variables of its own
    std::vector<uint8_t> TheFilm()
    {
        using namespace TestFilm;
        using TestFilm::Bytes;
        const auto ask = [](std::initializer_list<Bytes> values) { return CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "call", values); };
        const auto place = ObjectOf({ { "X", K(1) }, { "Y", K(2) }, { "z", K(3) } });
        const Bytes yes = Two(0x49, K(1), K(1)); // 1 == 1
        return File(Runs(SetV("begun", K(1)) + Do(ask({ K("Everything"), yes, K(7), K(-3), K(0.5), K("words"), ListOf({ K(4), K(5) }), place, V("_root") })) + SetV("flag", ask({ K("GivesFlag") })) + SetV("small", ask({ K("GivesByte") })) + SetV("whole", ask({ K("GivesWhole") })) + SetV("real", ask({ K("GivesReal") })) +
                         SetV("text", ask({ K("GivesText") })) + SetV("list", ask({ K("GivesList") })) + SetV("place", ask({ K("GivesPlace") })) + SetV("part", ask({ K("GivesPart") })) + SetV("other", ask({ K("GivesOther") })) + SetV("nothing", ask({ K("NoSuch") })) + SetV("data", ask({ K("_data") })) +
                         Function1("again", {}, Do(ask({ K("Everything"), K(1), K("9"), K("12"), K("2.5"), K(3), K(1), K(1), K(1) })))) +
                    Triangle(1) + PlaceNew(1, 1, "shape", 0, 0) + kShow);
    }
    std::vector<uint8_t> OtherFilm() // tells of a part of its own when asked to
    {
        using namespace TestFilm;
        using TestFilm::Bytes;
        const auto tells = [](const char* name, const char* which) { return Function1(name, {}, Do(CallM(V("_global"), which, { K("lamp"), K("room.lamp"), V("_root") }))); };
        return File(Runs(SetV("begun", K(1)) + tells("comes", "CLIK_loadCallback") + tells("goes", "CLIK_unloadCallback") + Function1("sounds", {}, Do(CallM(V("_global"), "gfxProcessSound", { V("_root"), K("theme"), K("click") })))) + kShow);
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"GFxUI", Films() }, std::pair{ u"OurGameGFx", Ours() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        RegisterInterfaceFilms(machine, state);
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"Thing" + std::u16string(number.begin(), number.end()) + u"x");
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto name = [&](const char16_t* text) { return machine.NameFrom(text); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        };
        const auto add_name = [&](ScriptObject& o, const char16_t* n, const char16_t* text) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<ScriptName*>(all.data)[all.count - 1] = name(text);
        };
        const auto throws = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                return std::string(e.what()).find(text) != std::string::npos;
            }
            return false;
        };
        // Calls a function with one simple value, and gives back what it answers if that is yes or no
        const auto call = [&](ScriptObject& o, const char16_t* function, auto value) {
            alignas(16) std::byte block[64]{}, answer[16]{};
            std::memcpy(block, &value, sizeof(value));
            machine.Call(o, *machine.FindFunction(o, name(function)), block, answer);
            return *reinterpret_cast<bool*>(answer);
        };
        const auto edges = [&](ScriptObject& o, const char16_t* function, std::array<float, 6> values, uint64_t left_out = 0) {
            alignas(16) std::array<float, 8> block{};
            std::copy(values.begin(), values.end(), block.begin());
            machine.Call(o, *machine.FindFunction(o, name(function)), reinterpret_cast<std::byte*>(block.data()), nullptr, left_out);
            return block;
        };

        // What the players hear
        std::vector<std::pair<const ScriptObject*, std::string>> told;
        const auto heard = [&](const ScriptObject& who, const char* what) {
            const auto n = std::count(told.begin(), told.end(), std::pair{ &who, std::string(what) });
            return n;
        };
        const auto hears = [&](const char* event, std::function<std::string(NativeCall&)> more = {}, bool by_script = false) {
            machine.Register((by_script ? u"GFxUI.GFxMoviePlayer.Heard" : u"GFxUI.GFxMoviePlayer.") + std::u16string(event, event + std::strlen(event)), [&told, event, more](NativeCall& c) {
                told.push_back({ c.self, event + (more ? " " + more(c) : std::string()) });
                if (c.function.result)
                    c.Return(false);
            });
        };
        for (const char* event : { "OnClose", "OnCleanup", "ConditionalClearPause", "PostWidgetInit" })
            hears(event, {}, true);
        for (const char* event : { "WidgetInitialized", "WidgetUnloaded" })
            hears(event);
        for (const char* event : { "OnFocusLost", "OnFocusGained" })
            hears(event, [](NativeCall& c) { return std::to_string(c.Get<int32_t>(0)); });
        hears("ApplyPriorityEffect", [](NativeCall& c) { return std::string(c.Get<bool>(0) ? "blur" : "-") + (c.Get<bool>(1) ? " hide" : " -"); });
        hears("Advanced", [](NativeCall& c) { return std::to_string(c.Get<float>(0)).substr(0, 4); });

        ScriptObject &info = make(u"Engine.WorldInfo"), &engine = make(u"Engine.GameEngine"), &window = make(u"Engine.Object"), &local = make(u"Engine.LocalPlayer"), &person = make(u"SHGame.SHPlayerController"), &clouds = make(u"SHGame.CloudManager");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.engine = &engine;
        Steps::Append(machine, engine, u"GamePlayers", &local), in(local, u"Actor") = &person, in(info, u"ControllerList") = &person, in(person, u"Player") = &local, in(person, u"OnScreenTextManager") = &clouds;
        Field<std::array<float, 2>>(machine, local, u"Origin") = { 0.0f, 0.5f }, Field<std::array<float, 2>>(machine, local, u"Size") = { 1.0f, 0.5f };
        const auto film_file = [&](const std::vector<uint8_t>& bytes) -> ScriptObject& {
            ScriptObject& file = make(u"GFxUI.SwfMovie");
            ScriptArray& data = list(file, u"RawData");
            InsertInArray(ElementOf(machine, file, u"RawData"), data, 0, int32_t(bytes.size()));
            std::memcpy(data.data, bytes.data(), bytes.size());
            return file;
        };
        ScriptObject &first_file = film_file(TheFilm()), &file = film_file(OtherFilm());
        const auto player = [&](const char16_t* kind, ScriptObject& what, uint8_t priority) -> ScriptObject& {
            ScriptObject& one = make(kind);
            in(one, u"MovieInfo") = &what, byte(one, u"Priority") = priority, yes(one, u"bAllowInput") = yes(one, u"bAllowFocus") = true;
            if (Steps::Is(machine, one, u"GFxUI.GFxMovie"))
                byte(one, u"ScaleMode") = 1, byte(one, u"DepthPriorityGroup") = 2;
            return one;
        };
        InterfaceFilms& all = FilmsOf(state);
        double wall = 100;
        all.clock = [&] { return wall; };
        {
            all.change = [](std::span<const uint8_t> bytes) { return bytes.size() == 3 ? std::optional(TheFilm()) : std::nullopt; };
            ScriptObject& changed = film_file({ 1, 2, 3 });
            Expect(FilmFile(machine, state, &changed) && FilmFile(machine, state, &changed) == FilmFile(machine, state, &changed), "whoever shows the game puts another film in a film's place");
            all.change = nullptr, all.movies.clear();
        }
        const auto film = [&](ScriptObject& one) { return all.Of(&one); };
        const auto variable = [&](ScriptObject& one, const char16_t* way) { return PlaybackOf(machine, state, film(one)).GetVariable(way); };

        // One film: what it says to the scripts, and what they answer
        {
            ScriptObject &one = player(u"GFxUI.GFxMoviePlayer", first_file, 5), &listener = make(u"SHGame.Listener"), *part = nullptr;
            in(one, u"ExternalInterface") = &listener;
            int asked = 0;
            bool right = false, second = false;
            machine.Register(u"SHGame.Listener.Everything", [&](NativeCall& c) {
                const ScriptArray& numbers = c.Get<ScriptArray>(5);
                const Vector place = c.Get<Vector>(6);
                if (!asked++)
                    right = c.Get<bool>(0) && c.Get<uint8_t>(1) == 7 && c.Get<int32_t>(2) == -3 && c.Get<float>(3) == 0.5f && c.Get<std::u16string>(4) == u"words" && numbers.count == 2 && reinterpret_cast<const float*>(numbers.data)[1] == 5 && place.x == 1 && place.y == 2 && place.z == 0, part = c.Get<ScriptObject*>(7);
                else
                    second = c.Get<bool>(0) && c.Get<uint8_t>(1) == 0 && c.Get<int32_t>(2) == 12 && c.Get<float>(3) == 2.5f && c.Get<std::u16string>(4).empty() && !numbers.count && place.x == 0;
            });
            machine.Register(u"SHGame.Listener.GivesFlag", [](NativeCall& c) { c.Return(true); }), machine.Register(u"SHGame.Listener.GivesByte", [](NativeCall& c) { c.Return(uint8_t(200)); });
            machine.Register(u"SHGame.Listener.GivesWhole", [](NativeCall& c) { c.Return(int32_t(-70000)); }), machine.Register(u"SHGame.Listener.GivesReal", [](NativeCall& c) { c.Return(0.25f); });
            machine.Register(u"SHGame.Listener.GivesText", [](NativeCall& c) { c.Return(std::u16string(u"an answer")); }), machine.Register(u"SHGame.Listener.GivesPlace", [](NativeCall& c) { c.Return(Vector{ 6, 7, 8 }); });
            machine.Register(u"SHGame.Listener.GivesList", [](NativeCall& c) {
                ScriptArray& numbers = *reinterpret_cast<ScriptArray*>(c.Result());
                ResizeArray(*c.function.result->element, numbers, 2), reinterpret_cast<float*>(numbers.data)[1] = 9;
            });
            machine.Register(u"SHGame.Listener.GivesPart", [&](NativeCall& c) { c.Return(part); }), machine.Register(u"SHGame.Listener.GivesOther", [&](NativeCall& c) { c.Return(&listener); });
            Expect(call(one, u"Start", false) && yes(one, u"bMovieIsOpen") && all.open.size() == 1 && all.loaded == all.open && all.layers[2] == all.open && all.focused == all.open, "a film is opened, and gets the keys");
            Expect(!asked, "its scripts wait until it moves on"), AdvanceFilm(machine, state, one, 0.0f);
            Expect(asked == 1 && right, "it asks the scripts, who get what they expect");
            Expect(part && Steps::Is(machine, *part, u"GFxUI.GFxObject") && list(one, u"ObjectValues").count == 1 && film(one)->things.contains(part), "a part of the film is an object for them");
            const auto number = [&](const char16_t* way) { return PlaybackOf(machine, state, film(one)).Scripts().ToNumber(variable(one, way)); };
            Expect(number(u"flag") == 1 && number(u"small") == 200 && number(u"whole") == -70000 && number(u"real") == 0.25 && number(u"list.1") == 9 && number(u"place.Y") == 7, "it gets their numbers, lists and structures");
            Expect(variable(one, u"text").IsText() && *variable(one, u"text").text == u"an answer" && variable(one, u"part").AsObject() == variable(one, u"_root").AsObject() && variable(one, u"other").IsEmpty() && variable(one, u"nothing").IsEmpty() && variable(one, u"data").IsEmpty(), "and text and parts, but nothing else");
            PlaybackOf(machine, state, film(one)).Invoke(u"again", {});
            Expect(asked == 2 && second, "text becomes a number, and other things nothing");
            PlaybackOf(machine, state, film(one)).Scripts().Clean();
            Expect(film(one)->things.at(part).AsObject() == variable(one, u"_root").AsObject(), "what the scripts have stays");
            Expect(heard(one, "OnFocusGained 0") == 1 && call(one, u"Start", false) && all.open.size() == 1, "to open it twice changes nothing");
            call(one, u"Close", false);
            Expect(heard(one, "OnClose") == 1 && heard(one, "OnCleanup") == 1 && heard(one, "ConditionalClearPause") == 1 && heard(one, "OnFocusLost 0") == 1 && all.open.empty() && all.loaded.size() == 1 && film(one) && !yes(one, u"bMovieIsOpen"), "a film is closed, but stays loaded");
            Expect(call(one, u"Start", true) && !film(one)->plays && all.open.size() == 1 && asked == 2, "it comes back as it was, and waits if that is wanted");
            call(one, u"Close", true);
            Expect(!film(one) && all.loaded.empty() && all.closed.size() == 1 && one.pending_kill && !list(one, u"ObjectValues").count && !all.closed[0]->owner, "or it goes for good");
            TickFilms(machine, state), CloseMovie(machine, state, one, true);
            Expect(all.closed.empty() && heard(one, "OnClose") == 2, "with the next frame");
        }

        // What a film asks for by a name
        {
            ScriptObject &one = player(u"GFxUI.GFxMovie", file, 5), &hears = make(u"GFxUI.GFxFSCmdHandler");
            std::u16string asked;
            machine.Register(u"GFxUI.GFxFSCmdHandler.FSCommand", [&](NativeCall& c) { asked = (c.Get<ScriptObject*>(0) == &one ? u"" : u"?") + c.Get<std::u16string>(2) + u"=" + c.Get<std::u16string>(3), c.Return(true); });
            call(one, u"Start", false);
            auto& plays = PlaybackOf(machine, state, film(one));
            plays.GetUrl(u"FSCommand:lost", u"1"), in(one, u"FSCmdHandler") = &hears, plays.GetUrl(u"http:page", u""), plays.GetUrl(u"fscommand:Use", u"7");
            Expect(asked == u"Use=7", "its screen hears what a film asks for, if it has one");
            in(one, u"FSCmdHandler") = nullptr, in(make(u"GFxUI.GFxEvent_FSCommand"), u"Movie") = &first_file, plays.GetUrl(u"fscommand:Use", u"7");
            in(make(u"GFxUI.GFxEvent_FSCommand"), u"Movie") = &file;
            Expect(throws([&] { plays.GetUrl(u"fscommand:Use", u"7"); }, "level's script"), "the script of a level can't yet, and it says so"), CloseMovie(machine, state, one, true);
        }

        // Several: which lies over which
        {
            ScriptObject &low = player(u"GFxUI.GFxMovie", file, 1), &high = player(u"GFxUI.GFxMovie", file, 9), &middle = player(u"GFxUI.GFxMovie", file, 5);
            yes(high, u"bBlurLesserMovies") = true, yes(middle, u"bHideLesserMovies") = true, byte(middle, u"DepthPriorityGroup") = 1;
            call(high, u"Start", false), call(low, u"Start", false), told.clear(), call(middle, u"Start", false);
            const auto order = [&](const InterfaceFilms::Films& films) {
                std::vector<ScriptObject*> found;
                for (const auto& one : films)
                    found.push_back(one->owner);
                return found;
            };
            using Order = std::vector<ScriptObject*>;
            Expect(order(all.open) == Order{ &low, &middle, &high } && order(all.layers[2]) == Order{ &low, &high } && order(all.layers[1]) == Order{ &middle }, "they lie by their priorities, each in its layer");
            Expect(call(high, u"HasFocus", 0) && !call(middle, u"HasFocus", 0) && call(low, u"IsLoaded", 0), "the one on top gets the keys");
            Expect(told.back() == std::pair{ static_cast<const ScriptObject*>(&low), std::string("ApplyPriorityEffect blur hide") } && heard(middle, "ApplyPriorityEffect blur -") > 0 && heard(high, "ApplyPriorityEffect - -") > 0, "and may blur or hide the others");
            call(low, u"SetPriority", uint8_t(20));
            Expect(order(all.open) == Order{ &middle, &high, &low } && FocusedPlayer(state, 0) == &low && heard(high, "OnFocusLost 0") == 1 && !FocusedPlayer(state, 1), "another priority changes that");
            call(low, u"SetMovieCanReceiveFocus", false), call(high, u"SetMovieCanReceiveInput", false), FocusFilms(machine, state);
            Expect(FocusedPlayer(state, 0) == &high && !call(high, u"HasFocus", 0), "a film may do without the keys");
            call(low, u"SetVisible", false);
            Expect(!call(low, u"IsVisible", 0) && call(high, u"IsVisible", 0), "one can be made invisible");
            whole(middle, u"LocalPlayerOwnerIndex") = 3;
            Expect(throws([&] { FocusFilms(machine, state); }, "no player"), "each belongs to a player that there is");
            whole(middle, u"LocalPlayerOwnerIndex") = 0, yes(middle, u"bOnlyOwnerFocusable") = true, call(middle, u"SetMovieCanReceiveFocus", true), CloseMovie(machine, state, high, true);
            Expect(FocusedPlayer(state, 0) == &middle, "one that only its player may use gets that one's keys");
            CloseMovie(machine, state, middle, true), CloseMovie(machine, state, low, true);
            Expect(all.open.empty() && all.layers[1].empty() && !all.focused[0], "until all are closed");
            byte(low, u"DepthPriorityGroup") = 7, low.pending_kill = false;
            Expect(throws([&] { call(low, u"Start", false); }, "in a layer"), "there are five layers"), CloseMovie(machine, state, low, true);
        }

        // Time
        {
            ScriptObject& one = player(u"SHGame.SHMovie", file, 5);
            Field<ScriptDelegate>(machine, one, u"__OnPostAdvance__Delegate") = { nullptr, name(u"Advanced") };
            real(info, u"TimeSeconds") = 10, call(one, u"Start", false);
            Expect(yes(one, u"bClearPressedKeys") && call(one, u"ClearPressedKeys", 0) && !call(one, u"ClearPressedKeys", 0), "keys that were pressed before count no more");
            real(info, u"TimeSeconds") = 10.5f, yes(one, u"bWidgetsInitializedThisFrame") = true, told.clear(), TickFilms(machine, state);
            Expect(told.size() == 2 && told[0].second == "Advanced 0.50" && told[1].second == "PostWidgetInit" && !yes(one, u"bWidgetsInitializedThisFrame"), "a film goes on with the world, and its player hears so");
            call(one, u"SetTimingMode", uint8_t(1)), wall += 2, TickFilms(machine, state);
            Expect(told.back().second == "Advanced 2.00", "or with the clock on the wall");
            call(one, u"SetPause", true), wall += 1, told.clear(), TickFilms(machine, state), call(one, u"SetPause", false), wall += 1, TickFilms(machine, state);
            Expect(told.size() == 1 && told[0].second == "Advanced 1.00", "a pause is not made up for");
            call(one, u"Advance", 0.75f);
            Expect(told.back().second == "Advanced 0.75", "scripts can lead it on");
            PlaybackOf(machine, state, film(one)).Invoke(u"comes", {});
            Expect(told.back().second == "WidgetInitialized" && yes(one, u"bWidgetsInitializedThisFrame"), "a part of it that is there says so"), PlaybackOf(machine, state, film(one)).Invoke(u"goes", {}), PlaybackOf(machine, state, film(one)).Invoke(u"sounds", {});
            Expect(told.back().second == "WidgetUnloaded" && list(one, u"ObjectValues").count == 2, "and when it goes");
            CloseMovie(machine, state, one, true);
            ScriptObject &dialog = player(u"SHGame.SHModalDialog", file, 5), &dead = player(u"SHGame.SHDeathScreen", file, 5);
            call(dialog, u"Start", false), TickFilms(machine, state), yes(dialog, u"bCloseAsync") = true, TickFilms(machine, state);
            Expect(!film(dialog), "a question closes when it is answered"), call(dead, u"Start", false);
            const auto amount = [&](const char16_t* name) -> float& { return Field<float>(machine, dead, name); };
            Expect(amount(u"StartTime") == float(wall) && amount(u"SlomoTarget") == 0.01f && amount(u"CurrentFade") == 1, "the one after the player's death begins with all of its light");
            amount(u"PromptDelay") = 3, amount(u"FadeOutTarget") = 0.5f, amount(u"FadeOutBlendTime") = 2, wall += 1, TickFilms(machine, state);
            const bool waits = !in(dead, u"RootObject");
            wall += 3, TickFilms(machine, state);
            Expect(waits && in(dead, u"RootObject") && amount(u"StartTime") > 0, "and asks after a while"), CloseMovie(machine, state, dead, true);
        }

        // How it lies in the picture, and the clouds behind it
        {
            ScriptObject& one = player(u"SHGame.SHMovie", file, 5);
            all.screen = { 1600.0f, 1200.0f }, in(engine, u"GameViewport") = &window; // the film is 640 by 360
            call(one, u"Start", false);
            const auto seen = [&] { return edges(one, u"GetVisibleFrameRect", {}); };
            Expect(seen()[0] == 0 && seen()[1] == -60 && seen()[2] == 640 && seen()[3] == 420, "all of a film is seen, and more above and below");
            call(one, u"SetViewScaleMode", uint8_t(2));
            Expect(seen()[1] == 0 && seen()[3] == 360, "or it is stretched");
            call(one, u"SetViewScaleMode", uint8_t(3));
            Expect(seen()[0] == 80 && seen()[1] == 0 && seen()[2] == 560 && seen()[3] == 360, "or parts are left out");
            call(one, u"SetViewScaleMode", uint8_t(0));
            Expect(seen()[0] == -480 && seen()[1] == -420 && seen()[2] == 1120, "or it is as large as it was made");
            call(one, u"SetAlignment", uint8_t(5));
            Expect(seen()[0] == 0 && seen()[1] == 0, "in a corner"), call(one, u"SetAlignment", uint8_t(8));
            Expect(seen()[0] == -960 && seen()[1] == -840, "or the other"), call(one, u"SetViewScaleMode", uint8_t(1));
            const auto safe = PlaybackOf(machine, state, film(one)).safe;
            Expect(safe && std::abs(safe->left - 64) < 0.01f && std::abs(safe->right - 576) < 0.01f && std::abs(safe->top - 112) < 0.01f && std::abs(safe->bottom - 368) < 0.01f, "some of it every television shows");

            real(clouds, u"DefaultTransitionTime") = 2, real(clouds, u"DefaultIntensity") = 0.5f;
            const auto about = [&](int32_t i) { return InList(machine, clouds, u"Clouds", list(clouds, u"Clouds"), i); };
            using Place = std::array<float, 2>;
            edges(one, u"CreateCloud", { 320, 180, 0, 0 }, 0x30);
            Expect(list(clouds, u"Clouds").count == 1 && about(0).Get<ScriptName>(u"Name") == name(u"SHMovie") && about(0).Get<Place>(u"TopLeft") == Place{ 0, 0 } && about(0).Get<Place>(u"BottomRight")[0] == 0.5f && std::abs(about(0).Get<Place>(u"BottomRight")[1] - 0.375f) < 0.0001f, "a cloud behind it lies where it says");
            ScriptObject* const cloud = Steps::At(list(clouds, u"CloudComponents"), 0);
            Expect(cloud && Steps::Is(machine, *cloud, u"SHGame.PreUICloudComponent") && in(*cloud, u"UniqueCloudMat") && state.drawn_before_interface == std::vector<ScriptObject*>{ cloud }, "and is drawn before the film");
            edges(one, u"CreateCloud", { 0, 0, 320, 180, 0.75f, 3 });
            Expect(about(0).Get<float>(u"Intensity") == 0.75f && about(0).Get<float>(u"TransitionTime") == 3 && about(0).Get<uint8_t>(u"State") == 1, "with a strength it only changes");
            edges(one, u"UpdateCloud", { 0, 0, 640, 360, -1, -1 });
            Expect(about(0).Get<float>(u"Intensity") == 0.5f && about(0).Get<float>(u"TransitionTime") == 2, "there are usual ones"), about(0).Get<uint8_t>(u"State") = 2;
            call(one, u"SetVisible", false);
            Expect(!about(0).Get<bool>(u"bVisible") && about(0).Get<uint8_t>(u"State") == 1 && about(0).Get<float>(u"TransitionTime") == 0.3f, "it goes with the film"), call(one, u"SetVisible", true);
            Expect(about(0).Get<bool>(u"bVisible"), "and comes with it"), call(one, u"ReleaseCloud", 0);
            Expect(about(0).Get<uint8_t>(u"State") == 3 && about(0).Get<float>(u"UpdateTime") == 2, "or leaves"), call(one, u"SetVisible", false);
            Expect(about(0).Get<uint8_t>(u"State") == 3, "for good"), edges(one, u"UpdateCloud", { 0, 0, 640, 360, 1, 1 });
            Expect(list(clouds, u"Clouds").count == 1 && Steps::At(list(clouds, u"CloudComponents"), 0) == cloud && about(0).Get<float>(u"Intensity") == 1 && state.drawn_before_interface.size() == 1, "a new one takes its place");
            in(person, u"OnScreenTextManager") = nullptr;
            Expect(throws([&] { call(one, u"ReleaseCloud", 0); }, "without clouds"), "somebody has them"), in(person, u"OnScreenTextManager") = &clouds;
            CloseMovie(machine, state, one, true), one.pending_kill = false, yes(one, u"bOnlyOwnerFocusable") = true, call(one, u"Start", false);
            Expect(film(one)->place == std::array{ 0.0f, 600.0f, 1600.0f, 600.0f }, "a player has a part of the screen"), CloseMovie(machine, state, one, true);
        }

        // On a thing in the world, and keys
        {
            ScriptObject &one = player(u"OurGameGFx.OurGFxMovie", file, 5), &picture = make(u"Engine.TextureRenderTarget2D");
            whole(picture, u"SizeX") = 256, whole(picture, u"SizeY") = 128, in(one, u"RenderTexture") = &picture;
            add_name(one, u"CaptureKeys", u"Escape"), add_name(one, u"FocusIgnoreKeys", u"F9"), add_name(one, u"KeysToFilter", u"Tab"), yes(one, u"bFilterKeys") = true;
            call(one, u"Start", false);
            Expect(all.open.empty() && all.on_textures.size() == 1 && film(one)->texture == &picture && film(one)->place[2] == 256 && FocusedPlayer(state, 0) == &one, "a film can lie on something in the world");
            Expect(all.captured[&one].contains(name(u"Escape")) && all.ignored[&one].contains(name(u"F9")) && call(one, u"FilterKeys", 0) && call(one, u"IsFilteredKey", name(u"Tab")) && !call(one, u"IsFilteredKey", name(u"F9")), "and has keys of its own");
            call(one, u"AddCaptureKey", name(u"Enter")), call(one, u"AddFocusIgnoreKey", name(u"Enter"));
            Expect(all.captured[&one].size() == 2 && all.ignored[&one].size() == 2, "it may get more"), call(one, u"ClearCaptureKeys", 0), call(one, u"ClearFocusIgnoreKeys", 0);
            Expect(!all.captured.contains(&one) && !all.ignored.contains(&one), "or none"), SetFilmPriority(machine, state, one, 8), TickFilms(machine, state), CloseMovie(machine, state, one, true);
            Expect(all.on_textures.empty(), "it is closed like others");

            // The end of a level closes the films that say so, wherever they are
            one.pending_kill = false, yes(one, u"bCloseOnLevelChange") = false, call(one, u"Start", false), TickFilms(machine, state), EndFilms(machine, state);
            const bool stays = film(one) && all.on_textures.size() == 1 && all.closed.empty();
            yes(one, u"bCloseOnLevelChange") = true, EndFilms(machine, state);
            Expect(stays && !film(one) && all.on_textures.empty() && one.pending_kill && all.closed.empty(), "at the end of a level films go that say so");
            in(one, u"RenderTexture") = nullptr, one.pending_kill = false, TickFilms(machine, state), call(one, u"Start", false), call(one, u"Close", false);
            const bool waits = all.open.empty() && all.loaded.size() == 1;
            EndFilms(machine, state);
            Expect(waits && all.loaded.empty() && !film(one), "also those that are only loaded"), TickFilms(machine, state);
            one.pending_kill = false, call(one, u"Start", false), film(one)->owner = nullptr, all.by_player.erase(&one), EndFilms(machine, state);
            Expect(all.open.empty() && all.closed.empty(), "and those that nobody has any more"), all.loaded.clear(), TickFilms(machine, state);

            // A player that is cleared away takes its film with it, and says nothing
            one.pending_kill = false, call(one, u"Start", false), call(one, u"AddCaptureKey", name(u"Enter"));
            const int closes = heard(one, "OnClose");
            ForgetMovie(machine, state, one);
            Expect(!film(one) && all.open.empty() && all.loaded.empty() && all.captured.empty() && heard(one, "OnClose") == closes && all.closed.size() == 1, "a player that goes takes its film with it");
            ForgetMovie(machine, state, one), TickFilms(machine, state);
            EngineState none;
            ForgetMovie(machine, none, one), in(one, u"RenderTexture") = &picture, yes(one, u"bCloseOnLevelChange") = false;
            // One of which only the lists are known begins without a word
            const auto known = std::make_shared<InterfaceFilm>();
            known->owner = &one, known->info = &file;
            Expect(PlaybackOf(machine, state, known).Scripts().ToNumber(PlaybackOf(machine, state, known).GetVariable(u"begun")) == 1 && known->speaks, "a film that was open before is played when it is needed");
            known->info = &picture;
            known->playback.reset();
            Expect(throws([&] { PlaybackOf(machine, state, known); }, "without a file"), "if there is one");
            in(one, u"MovieInfo") = nullptr, one.pending_kill = false;
            Expect(!call(one, u"Start", false), "without a file there is no film"), in(one, u"MovieInfo") = &file;
            for (const auto& [what, why] : { std::pair{ u"DataStoreBindings", "data of the game" }, std::pair{ u"ExternalTextures", "pictures" } })
            {
                Steps::Append(machine, one, what, &file);
                Expect(throws([&] { call(one, u"Start", false); }, why), "what no film of the game has is not written");
                RemoveFromArray(ElementOf(machine, one, what), list(one, what), 0, 1), CloseMovie(machine, state, one, true), one.pending_kill = false;
            }
        }

        // The steps
        {
            const auto step = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& op = make(kind);
                one_more(op, u"OutputLinks"), one_more(op, u"OutputLinks"), whole(op, u"PlayerIndex") = -1;
                return op;
            };
            const auto link = [&](ScriptObject& op, const char16_t* what, ScriptObject* value) -> ScriptObject*& {
                ScriptObject& place = make(u"Engine.SeqVar_Object");
                in(place, u"ObjValue") = value;
                const Members one = one_more(op, u"VariableLinks");
                one.Get<std::u16string>(u"LinkDesc") = what, one.Get<ScriptObject*>(u"ExpectedType") = world.Load(u"Engine.SeqVar_Object");
                ScriptArray& linked = one.Get<ScriptArray>(u"LinkedVariables");
                ResizeArray(one.ElementOf(u"LinkedVariables"), linked, 1), *reinterpret_cast<ScriptObject**>(linked.data) = &place;
                return in(place, u"ObjValue");
            };
            const auto run = [&](ScriptObject& op, uint32_t function) {
                for (int32_t i = 0; i < 2; i++)
                    Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse") = false;
                Expect(ActivateFilmStep(machine, state, op, function), "a step about films");
                return (Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse") ? 1 : 0) + (Steps::Output(machine, op, 1).Get<bool>(u"bHasImpulse") ? 2 : 0);
            };
            constexpr uint32_t kOpen = 0x8298C7B0, kClose = 0x8298CC80;
            ScriptObject& op = step(u"GFxUI.GFxAction_OpenMovie");
            Expect(run(op, kOpen) == 2, "nothing is opened without a film");
            ScriptObject *&got = link(op, u"Movie Player", nullptr), &listener = make(u"SHGame.Listener");
            link(op, u"External Interface", &listener), link(op, u"Player Owner", &person);
            in(op, u"Movie") = &file, in(op, u"MoviePlayerClass") = world.Load(u"SHGame.SHMovie"), yes(op, u"bTakeFocus") = yes(op, u"bCaptureInput") = yes(op, u"bDisplayWithHudOff") = true;
            add_name(op, u"CaptureKeys", u"Escape"), add_name(op, u"FocusIgnoreKeys", u"F9");
            byte(op, u"RenderTextureMode") = 2;
            Expect(run(op, kOpen) == 1 && got && got == in(op, u"MoviePlayer") && Steps::Is(machine, *got, u"SHGame.SHMovie") && film(*got), "a step opens one, and gives it on");
            Expect(in(*got, u"ExternalInterface") == &listener && whole(*got, u"LocalPlayerOwnerIndex") == 0 && yes(*got, u"bDisplayWithHudOff") && byte(*got, u"RenderTextureMode") == 2 && film(*got)->takes_keys && film(*got)->takes_focus, "with all that it says of it");
            Expect(all.captured[got].contains(name(u"Escape")) && all.ignored[got].contains(name(u"Escape")), "though it mistakes the keys that are left to others");
            ScriptObject &end = step(u"GFxUI.GFxAction_CloseMovie"), &opened = *got;
            Expect(run(end, kClose) == 2, "another closes one that it is given"), link(end, u"Movie Player", got), yes(end, u"bUnload") = true;
            Expect(run(end, kClose) == 1 && in(end, u"Movie") == &opened && !film(opened), "for good if it says so");
            add_name(op, u"FocusIgnoreKeys", u"F8");
            Expect(throws([&] { run(op, kOpen); }, "past the end"), "the mistake may go too far");
            in(op, u"MoviePlayerClass") = world.Load(u"SHGame.Listener");
            Expect(throws([&] { run(op, kOpen); }, "plays none"), "and not everything plays films");
            Expect(!ActivateFilmStep(machine, state, op, 1), "other steps are not its business");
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

// Films in the level: those on things such as televisions, and texts over the screen that one paints. On small packages and a film made here (no game data).
// The comparison with the original is native/parity/script_test.cpp and clouds_parity.inl.

#include "interface_films.h"

#include "engine.h"
#include "film_words.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "test_words.h"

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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("Two", "real: X Y"), words.Structure("LinearColor", "real: R G B A");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds"), cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player");
        cls("LocalPlayer", root, "one: Actor whole: ControllerId Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers");
        cls("TextureRenderTarget2D", root, "whole: SizeX SizeY byte: Format flag: bForceLinearGamma LinearColor: ClearColor");
        words.Structure("Number", "name: ParameterName real: ParameterValue"), words.Structure("Picture", "name: ParameterName one: ParameterValue"), words.Structure("Colour", "name: ParameterName LinearColor: ParameterValue");
        cls("MaterialInstanceConstant", root, "one: Parent list-Number: ScalarParameterValues list-Picture: TextureParameterValues list-Colour: VectorParameterValues");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse text: LinkDesc"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler bActive bLatentExecution bAutoActivateOutputLinks name: HandlerName whole: PlayerIndex");
        return m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        t.Class("SwfMovie", t.Class("GFxMovieInfo", t.anything, {}), words("bytes: RawData")), t.Class("GFxObject", t.anything, {});
        const int32_t player = With(m, build, words, "GFxMoviePlayer", t.anything,
                                    "one: MovieInfo ExternalInterface RenderTexture DataStoreSubscriber FSCmdHandler byte: Priority RenderTextureMode TimingMode whole: LocalPlayerOwnerIndex things: ExternalTextures DataStoreBindings SoundThemes WidgetBindings "
                                    "ObjectValues names: CaptureKeys FocusIgnoreKeys flag: bAllowInput bAllowFocus bCaptureInput bMovieIsOpen bOnlyOwnerFocusable bBlurLesserMovies bHideLesserMovies bWidgetsInitializedThisFrame bEnableGammaCorrection bDisplayWithHudOff "
                                    "bClearBeforeRendering delegate: __OnPostAdvance__Delegate",
                                    { { "Start", "flag: StartPaused", "flag: ReturnValue" }, { "Close", "flag: Unload", "" }, { "Advance", "real: Time", "" }, { "GetVariableNumber", "text: Path", "real: ReturnValue" }, { "GetVariableString", "text: Path", "text: ReturnValue" }, { "OnClose", "", "", false }, { "OnCleanup", "", "", false }, { "ConditionalClearPause", "", "", false },
                                      { "PostWidgetInit", "", "", false }, { "OnFocusLost", "whole: Which", "", false }, { "OnFocusGained", "whole: Which", "", false }, { "ApplyPriorityEffect", "flag: Blur Hide", "", false } });
        With(m, build, words, "GFxMovie", player, "byte: ScaleMode Align DepthPriorityGroup", { { "Start", "flag: StartPaused", "flag: ReturnValue" }, { "SetPriority", "byte: Priority", "" }, { "SetVisible", "flag: V", "" }, { "IsVisible", "", "flag: ReturnValue" } });
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        With(m, build, words, "OurGFxMovie", m.Import("GFxUI", "GFxMovie"), "flag: bFilterKeys bClearPressedKeys bIgnoreMouseInput bPauseGameWhileActive names: KeysToFilter", {});
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("Two", "real: X Y"), words.Structure("Color", "byte: A R G B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); };
        cls("SHMovie", m.Import("OurGameGFx", "OurGFxMovie"), ""), cls("SHPlayerController", m.Import("Engine", "PlayerController"), "one: OnScreenTextManager");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight"), words.Structure("CloudData", "Vector: Position Scale real: Intensity Interp TTime");
        const int32_t clouds = With(m, build, words, "CloudManager", t.anything, "list-CloudInfo: Clouds things: CloudComponents real: DefaultTransitionTime DefaultIntensity", { { "Tick", "real: Seconds", "" } });
        words.Structure("ActiveText", "one: Effect Cloud name: CommonName flag: DestroyableAfterEffect");
        With(m, build, words, "OnScreenTextManager", clouds, "list-ActiveText: ActiveTexts", { { "Tick", "real: Seconds", "" }, { "CreateOnScreenText", "name: Name one: Effect flag: ByItself", "" }, { "RemoveOnScreenText", "name: Name", "" } });
        const int32_t cloud = cls("CloudComponent", 0, "flag: bVisible bFirstInit bInterpolationFinished real: PlaneSizeCoefficient TransitionTime StartTime LastUpdateTime CloudData: DesiredState CurrentState ActualData Vector: MoveVector LastMoveVector ActScale LastScale one: CloudMatInst UniqueCloudMat");
        cls("PreUICloudComponent", cloud, ""), cls("ViewportCloudComponent", cloud, "");
        const std::vector<Task> own{ { "Initialize", "name: Name", "" }, { "Update", "real: Seconds", "" }, { "HasEnded", "", "flag: ReturnValue" } };
        std::vector<Task> all = own;
        all.push_back({ "Reset", "", "" }), all.push_back({ "GetMaterialInstance", "", "one: ReturnValue" }), all.push_back({ "GetPairedDrawerName", "", "name: ReturnValue" });
        const int32_t effect = With(m, build, words, "OnScreenTextEffect", t.anything, "one: RenderTarget real: EffectStartTime one: MaterialInstanceTemplate MaterialInstance name: PairedDrawerName", all);
        std::vector<Task> blurs = own;
        blurs.push_back({ "UpdateMaterialInstances", "real: Seconds", "" });
        With(m, build, words, "OnScreenHorizontalBlurTextEffect", effect, "real: FadeInDuration TextDuration FadeOutDuration MaxBlurAmmount OuterBlurDarkeningAmmount Color: TextColor one: UniqueRenderTarget real: BlurFilterScale", blurs);
        With(m, build, words, "OnScreenHorizontalFadeTextEffect", effect, "real: FadeInDuration TextDuration FadeOutDuration byte: Direction Color: TextColor", own);
        // The steps
        const int32_t step = m.Import("Engine", "SequenceOp");
        words.Structure("Group", "text: m_Name whole: m_ILinkFirst m_ILinksNum m_OLinkFirst m_OLinksNum"), words.Structure("Place", "Two: Position Scale");
        cls("SeqAct_OnScreenText", step, "list-Group: Groups one: MovieInfo RenderTarget Effect Movie Place: ScreenPosition flag: bSelfTerminateAfterEffect");
        std::vector<Member> television = words("one: MovieInfo MoviePlayerClass MaterialInstance RenderTargetLores RenderTargetHires byte: State RenderTextureMode TimingMode ScaleMode Align name: BlendVariableName real: BlendTime BlendDistance BlendValue ElapsedTime one: Players");
        television.back().count = 2;
        t.Class("SeqAct_OpenGFxMovieWithLod", step, television);
        return m.Finish();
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
        using Text = std::u16string;
        using Place = std::array<float, 3>;
        ObjectWorld world(program);
        ScriptMachine m(program, world);
        EngineState state;
        RegisterInterfaceFilms(m, state), RegisterScreenClouds(m, state);
        ScriptObject& transient = *world.Create(program.Find(u"Engine.Object"), u"Transient");
        state.transient = &transient;
        const auto make = [&](const char16_t* kind, const char16_t* name) -> ScriptObject& { return *m.MakeObject(program.Find(kind), &transient, name, nullptr); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(m, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(m, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(m, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(m, o, n); };
        const auto name = [&](const char16_t* text) { return m.NameFrom(text); };
        const auto count = [&](ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(m, o, n).count; };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = Field<ScriptArray>(m, o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            return InList(m, o, n, all, all.count - 1);
        };
        const auto fails = [](const std::function<void()>& act, const char* text) {
            try
            {
                act();
            }
            catch (const std::exception& e)
            {
                return std::string(e.what()).find(text) != std::string::npos;
            }
            return false;
        };
        const auto near_to = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
        // A value of a material by its name; -99 if it has none
        const auto value = [&](ScriptObject& material, const char16_t* which) {
            const ScriptArray& all = Field<ScriptArray>(m, material, u"ScalarParameterValues");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, material, u"ScalarParameterValues", all, i); one.Get<ScriptName>(u"ParameterName") == name(which))
                    return one.Get<float>(u"ParameterValue");
            return -99.0f;
        };
        const auto pressed = [&](ScriptObject& op, int32_t input) {
            for (int32_t i = 0; i < count(op, u"InputLinks"); i++)
                Steps::Input(m, op, i).Get<bool>(u"bHasImpulse") = i == input;
        };
        const auto fired = [&](ScriptObject& op, int32_t output) { return std::exchange(Steps::Output(m, op, output).Get<bool>(u"bHasImpulse"), false); };

        ScriptObject &info = make(u"Engine.WorldInfo", u"World"), &engine = make(u"Engine.GameEngine", u"Engine0"), &local = *world.Create(program.Find(u"Engine.LocalPlayer"), u"Local"), &controller = make(u"SHGame.SHPlayerController", u"Controller"),
                     &person = make(u"Engine.Actor", u"Person"), &texts = make(u"SHGame.OnScreenTextManager", u"Texts"), &file = make(u"GFxUI.SwfMovie", u"File"), &paint = make(u"Engine.MaterialInstanceConstant", u"Paint"),
                     &small_picture = make(u"Engine.TextureRenderTarget2D", u"SmallPicture"), &large_picture = make(u"Engine.TextureRenderTarget2D", u"LargePicture"), &television = make(u"Engine.Actor", u"Television");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.engine = &engine;
        Steps::Append(m, engine, u"GamePlayers", &local), in(local, u"Actor") = in(info, u"ControllerList") = &controller, in(controller, u"Player") = &local, in(controller, u"OnScreenTextManager") = &texts;
        Field<std::array<float, 2>>(m, local, u"Size") = { 1.0f, 1.0f };
        const std::vector<uint8_t> bytes = [] {
            using namespace TestFilm;
            return File(Runs(SetV("begun", K(1))) + kShow);
        }();
        ScriptArray& raw = Field<ScriptArray>(m, file, u"RawData");
        InsertInArray(ElementOf(m, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
        for (ScriptObject* const picture : { &small_picture, &large_picture })
            whole(*picture, u"SizeX") = 512, whole(*picture, u"SizeY") = 256;
        InterfaceFilms& films = FilmsOf(state);
        films.screen = { 1280.0f, 720.0f };

        // ---- A television ----
        ScriptObject& op = make(u"SHGame.SeqAct_OpenGFxMovieWithLod", u"Channel");
        const auto player = [&](int32_t which) -> ScriptObject*& { return *(&in(op, u"Players") + which); };
        const auto plays = [&](int32_t which) { return FilmShows(state, *player(which)) && films.Of(player(which))->plays; };
        const auto tick = [&](float seconds) { return Steps::UpdateStep(m, state, op, 0x82AEE798, seconds); };
        const auto sight = [&] { return byte(op, u"State"); };
        const auto walk = [&](float x) { Field<Place>(m, person, u"Location") = { x, 3, 4 }; };
        for (int32_t i = 0; i < 2; i++)
            one_more(op, u"InputLinks"), one_more(op, u"OutputLinks");
        pressed(op, 0);
        Expect(ActivateFilmInLevel(m, state, op) && !player(0), "a film that is not known does not begin");
        in(op, u"MovieInfo") = &file, in(op, u"MaterialInstance") = &paint, in(op, u"RenderTargetLores") = &small_picture, in(op, u"RenderTargetHires") = &large_picture;
        Steps::Append(m, op, u"Targets", &television);
        Field<ScriptName>(m, op, u"BlendVariableName") = name(u"Far"), real(op, u"BlendTime") = 1, real(op, u"BlendDistance") = 100;
        Expect(fails([&] { ActivateFilmInLevel(m, state, op); }, "plays none"), "it needs a kind of player");
        Field<bool>(m, op, u"bAutoActivateOutputLinks") = true;
        in(op, u"MoviePlayerClass") = world.Load(u"SHGame.SHMovie");
        in(controller, u"Pawn") = &person, walk(200);
        Steps::ActivateStep(m, state, op, 0x82AEE668);
        Expect(player(0) && player(1) && player(0) != player(1) && sight() == 0 && !plays(0) && !plays(1), "both films are there and wait");
        Expect(in(*player(0), u"RenderTexture") == &small_picture && in(*player(1), u"RenderTexture") == &large_picture && m.NameOf(player(1)) == u"Channel_LargePicture", "each on its own picture");
        Expect(!tick(0.5f) && plays(0) && !plays(1) && value(paint, u"Far") == 1.0f, "from far away the small one plays");
        walk(10), tick(0.5f);
        Expect(sight() == 1 && plays(0) && plays(1) && real(op, u"ElapsedTime") == 0, "both play while one comes nearer");
        tick(0.5f);
        Expect(value(paint, u"Far") == 0.5f, "and the picture changes slowly");
        tick(0.75f);
        Expect(sight() == 2 && !plays(0) && plays(1), "then the large one plays alone");
        tick(0.1f);
        Expect(value(paint, u"Far") == 0.0f && sight() == 2, "from nearby it stays");
        walk(300), tick(0.1f), tick(0.5f);
        Expect(sight() == 3 && value(paint, u"Far") == 0.5f && plays(0) && plays(1), "both again on the way back");
        tick(0.6f);
        Expect(sight() == 0 && plays(0) && !plays(1), "and the small one");
        byte(op, u"State") = 9, tick(1), byte(op, u"State") = 0;
        in(controller, u"Pawn") = nullptr, tick(0.1f);
        Expect(sight() == 1, "without a body the player is where they look from");
        in(op, u"MaterialInstance") = nullptr;
        Expect(fails([&] { tick(0.5f); }, "without its material"), "it needs a material"), in(op, u"MaterialInstance") = &paint;
        {
            const ScriptObject* const small = player(0);
            pressed(op, 1);
            Expect(tick(1), "it ends when it is told to"), Steps::DeactivateStep(m, state, op, 0x82AEE728);
            Expect(!player(0) && !player(1) && !films.Of(small) && fired(op, 0) && fired(op, 1), "both films are closed");
            DeactivateFilmInLevel(m, state, op);
            Expect(fired(op, 0), "without films it ends all the same");
        }
        in(op, u"RenderTargetHires") = &small_picture, pressed(op, 0), ActivateFilmInLevel(m, state, op);
        Expect(player(0) == player(1) && films.on_textures.size() == 1 && sight() == 2, "on one picture there is only one film"), DeactivateFilmInLevel(m, state, op);
        reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, op, u"Targets").data)[0] = nullptr, ActivateFilmInLevel(m, state, op);
        Expect(sight() == 2, "nothing is always near"), in(info, u"ControllerList") = nullptr, ActivateFilmInLevel(m, state, op);
        Expect(sight() == 2, "as is everything without a player"), in(info, u"ControllerList") = &controller, DeactivateFilmInLevel(m, state, op);

        // ---- Texts ----
        const auto begins = [&](ScriptObject& effect, const char16_t* cloud) { m.Tell(effect, u"Initialize", name(cloud)); };
        const auto passes = [&](float seconds) { real(info, u"RealTimeSeconds") += seconds, m.Tell(texts, u"Tick", seconds); };
        std::vector<std::string> painted;
        state.clear_picture = [&](ScriptObject& picture) { painted.push_back(&picture == &small_picture ? "clear small" : "clear"); };
        std::array<float, 3> blurred{};
        state.blur_picture = [&](ScriptObject& from, ScriptObject& to, float blur, float scale, float darkening) { blurred = { blur, scale, darkening }, painted.push_back(&from == &small_picture && &to != &from ? "blur small" : "blur"); };
        ScriptObject &blurs = make(u"SHGame.OnScreenHorizontalBlurTextEffect", u"Blurs"), &fades = make(u"SHGame.OnScreenHorizontalFadeTextEffect", u"Fades"), &plain = make(u"SHGame.OnScreenTextEffect", u"Plain");
        for (ScriptObject* const effect : { &blurs, &fades })
        {
            real(*effect, u"FadeInDuration") = 1, real(*effect, u"TextDuration") = 2, real(*effect, u"FadeOutDuration") = 4;
            const Members colour = Inside(m, *effect, u"TextColor");
            colour.Get<uint8_t>(u"R") = 255, colour.Get<uint8_t>(u"G") = 128, colour.Get<uint8_t>(u"A") = 51;
        }
        real(blurs, u"MaxBlurAmmount") = 8, real(blurs, u"BlurFilterScale") = 0.5f, real(blurs, u"OuterBlurDarkeningAmmount") = 0.125f, byte(fades, u"Direction") = 2;
        real(info, u"RealTimeSeconds") = 10;
        Expect(fails([&] { begins(blurs, u"Name"); }, "without a picture"), "a text that blurs needs a picture");
        for (ScriptObject* const effect : { &blurs, &fades, &plain })
            in(*effect, u"RenderTarget") = &small_picture, in(*effect, u"MaterialInstanceTemplate") = &paint;
        begins(blurs, u"One"), begins(fades, u"Two"), begins(plain, u"Three");
        ScriptObject &blurred_paint = *in(blurs, u"MaterialInstance"), &faded_paint = *in(fades, u"MaterialInstance"), &own = *in(blurs, u"UniqueRenderTarget");
        Expect(in(blurred_paint, u"Parent") == &paint && Field<ScriptName>(m, blurs, u"PairedDrawerName") == name(u"One") && painted == std::vector<std::string>{ "clear small" }, "each gets a material of its own");
        Expect(whole(own, u"SizeX") == 512 && whole(own, u"SizeY") == 256 && Field<bool>(m, own, u"bForceLinearGamma") && count(blurred_paint, u"TextureParameterValues") == 1, "and one that blurs a picture");
        const auto adds = [&](const char16_t* cloud, ScriptObject& effect, bool by_itself) { AddText(m, state, texts, name(cloud), effect, by_itself); };
        adds(u"One", blurs, true), adds(u"Two", fades, false), adds(u"Three", plain, true);
        Expect(count(texts, u"ActiveTexts") == 3 && state.drawn_in_view.size() == 3 && state.drawn_before_interface.empty() && in(*state.drawn_in_view[0], u"CloudMatInst") == &blurred_paint && real(blurs, u"EffectStartTime") == 10, "a cloud carries each of them");
        Expect(fails([&] { adds(u"None", plain, true); }, "without a name"), "it needs a name");
        passes(0.25f);
        Expect(value(blurred_paint, u"Opacity") == 0.25f && value(blurred_paint, u"FadePosition") == 1.0f && blurred == std::array<float, 3>{ 6.0f, 0.25f, 0.125f } && painted.back() == "blur small", "one becomes clear as it comes");
        Expect(value(faded_paint, u"FadePosition") == 0.25f && value(faded_paint, u"Opacity") == 1.0f && value(faded_paint, u"FadeDirection") == 2.0f, "the other one comes from a side");
        {
            const auto colour = InList(m, faded_paint, u"VectorParameterValues", Field<ScriptArray>(m, faded_paint, u"VectorParameterValues"), 0).Get<std::array<float, 4>>(u"ParameterValue");
            Expect(colour[0] == 1.0f && near_to(colour[1], 0.2195f) && colour[2] == 0.0f && near_to(colour[3], 0.2f), "in its colour");
        }
        passes(1.75f);
        Expect(value(blurred_paint, u"Opacity") == 1.0f && blurred[0] == 0.0f && value(faded_paint, u"FadePosition") == 1.0f, "then both stay");
        passes(2.0f);
        Expect(value(blurred_paint, u"Opacity") == 0.75f && value(blurred_paint, u"FadePosition") == -1.0f && blurred == std::array<float, 3>{ 2.0f, 0.5f, 0.125f } && !m.AskWith(blurs, u"HasEnded"), "and go again");
        passes(3.5f);
        Expect(m.AskWith(blurs, u"HasEnded") && m.AskWith(fades, u"HasEnded") && !m.AskWith(plain, u"HasEnded") && count(texts, u"ActiveTexts") == 2 && value(faded_paint, u"FadePosition") == 0.0f, "one goes by itself at its end, one only when it is told to");
        m.Tell(texts, u"RemoveOnScreenText", name(u"Two")), RemoveText(m, state, texts, plain);
        Expect(count(texts, u"ActiveTexts") == 0, "by its name or by its effect"), painted.clear();
        m.Tell(plain, u"Reset");
        Expect(real(plain, u"EffectStartTime") == 17.5f, "one can begin anew");
        in(blurs, u"MaterialInstance") = nullptr;
        Expect(fails([&] { m.Tell(blurs, u"Update", 0.1f); }, "without a material"), "it must have begun");

        // ---- The step that shows one ----
        ScriptObject& shows = make(u"SHGame.SeqAct_OnScreenText", u"Shows");
        const auto run = [&](int32_t input) { pressed(shows, input), Steps::ActivateStep(m, state, shows, 0x82AE5948); };
        for (int32_t i = 0; i < 3; i++)
            one_more(shows, u"InputLinks"), one_more(shows, u"OutputLinks");
        run(0);
        Expect(!in(shows, u"Movie"), "without a film there is no text");
        in(shows, u"MovieInfo") = &file, in(shows, u"RenderTarget") = &large_picture, in(shows, u"Effect") = &fades, Field<bool>(m, shows, u"bSelfTerminateAfterEffect") = true;
        const Members where = Inside(m, shows, u"ScreenPosition");
        where.Get<std::array<float, 2>>(u"Position") = { 0.5f, 0.75f }, where.Get<std::array<float, 2>>(u"Scale") = { 0.5f, 0.5f };
        const Members group = one_more(shows, u"Groups");
        group.Get<Text>(u"m_Name") = u"effects", group.Get<int32_t>(u"m_ILinkFirst") = 2, group.Get<int32_t>(u"m_ILinksNum") = 1, group.Get<int32_t>(u"m_OLinkFirst") = 1, group.Get<int32_t>(u"m_OLinksNum") = 1;
        run(0);
        ScriptObject* const movie = in(shows, u"Movie");
        Expect(movie && films.Of(movie) && in(*movie, u"ExternalInterface") == &shows && in(*movie, u"RenderTexture") == &large_picture && in(fades, u"RenderTarget") == &large_picture && fired(shows, 1), "the film paints the text");
        const Members info_of = InList(m, texts, u"Clouds", Field<ScriptArray>(m, texts, u"Clouds"), count(texts, u"Clouds") - 1);
        Expect(info_of.Get<ScriptName>(u"Name") == name(u"Cloud_from::Shows") && info_of.Get<std::array<float, 2>>(u"TopLeft") == std::array<float, 2>{ 0.25f, 0.625f } && info_of.Get<std::array<float, 2>>(u"BottomRight") == std::array<float, 2>{ 0.75f, 0.875f }, "in its place");
        run(0), run(2);
        Expect(in(shows, u"Movie") == movie && count(texts, u"ActiveTexts") == 1 && !fired(shows, 1), "it is shown once");
        run(1);
        Expect(!in(shows, u"Movie") && !films.Of(movie) && !in(*movie, u"MovieInfo") && count(texts, u"ActiveTexts") == 0, "until it ends"), run(1);
        run(2);
        Expect(!in(shows, u"Movie"), "an input for an effect has its name"), Steps::Input(m, shows, 2).Get<Text>(u"LinkDesc") = u"FADES", run(2);
        Expect(in(shows, u"Movie") && where.Get<std::array<float, 2>>(u"Scale")[1] == 0.125f, "no matter in which letters; and each time it is lower"), run(1);
        in(shows, u"Effect") = nullptr, run(0);
        Expect(in(shows, u"Movie") && count(texts, u"ActiveTexts") == 0, "without an effect the film only paints"), run(1);
        in(shows, u"Effect") = &fades, in(local, u"Actor") = nullptr, run(0);
        Expect(in(shows, u"Movie") && count(texts, u"ActiveTexts") == 0, "as it does without a player"), run(1);
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

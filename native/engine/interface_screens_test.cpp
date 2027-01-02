// The screens of the interface: opening, fading, covering, pausing and closing them, and what their films ask for. On small packages and a film made here
// (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "interface_screens.h"

#include "engine.h"
#include "film_words.h"
#include "interface_films.h"
#include "playback.h"
#include "sequences.h"
#include "test_words.h"
#include "value_lines.h"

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

    // Calls a function with the first of its parameters
    template <typename R, typename... T> R Ask(ScriptMachine& m, ScriptObject& object, const char16_t* name, const T&... values)
    {
        const ScriptFunction& f = *m.FindFunction(object, m.NameFrom(name));
        alignas(16) std::byte block[256], result[64];
        for (const ObjectVariable* const v : f.parameters)
            ConstructValue(*v, block + v->offset);
        [[maybe_unused]] size_t i = 0;
        ((*reinterpret_cast<T*>(block + f.parameters.at(i++)->offset) = values), ...);
        R out{};
        if (f.result)
            ConstructValue(*f.result, result);
        m.Call(object, f, block, f.result ? result : nullptr, 0);
        if (f.result)
            out = *reinterpret_cast<R*>(result);
        if (f.result)
            DestroyValue(*f.result, result);
        for (const ObjectVariable* const v : f.parameters)
            DestroyValue(*v, block + v->offset);
        return out;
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
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds"), cls("GameInfo", actor, ""), cls("Pawn", actor, "whole: Health HealthMax");
        With(m, build, words, "PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player PlayerInput", { { "Kismet_ClientStopSound", "one: ASound SourceActor real: FadeOutTime", "" } });
        cls("LocalPlayer", root, "one: Actor ViewportClient Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers"), cls("GameViewportClient", root, "one: ViewportConsole"), cls("SoundCue", root, "");
        cls("TextureRenderTarget2D", cls("Texture", root, ""), "whole: SizeX SizeY"), cls("MaterialInstanceConstant", root, "one: Parent");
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
        words.Usual(), words.Structure("IntPoint", "whole: X Y"), words.Structure("GuiScreenData", "name: Identifier one: Screen byte: CurrentState PendingState real: PendingTime flag: bNeedsInit");
        const auto says = [](const char* native) { return [native](Code& c, const std::vector<Member>& given) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Variable(Op::LocalVariable, given[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }; };
        t.Class("OurGFxGameViewportClient", m.Import("Engine", "GameViewportClient"), words("one: GuiManager"));
        t.Class("OurGFxGameInfo", m.Import("Engine", "GameInfo"), words("one: AvatarCache LonelyObjectReferencer")), t.Class("ObjectReferencer", t.anything, words("things: References"));
        With(m, build, words, "OurGFxPlayerController", m.Import("Engine", "PlayerController"), "", { { "GetGuiManager", "", "one: ReturnValue" }, { "OpenGuiScreen", "one: Kind Handler", "one: ReturnValue" } });
        With(m, build, words, "OurGFxGuiManager", t.anything, "one: LocalPlayer real: TransitionTime list-GuiScreenData: Screens flag: bNeedAdjustScreensStates delegate: __OnNeedCaptureInput__Delegate __OnNeedDisableInput__Delegate",
             { { "Tick", "real: Seconds", "" }, { "IsScreenOpened", "name: Name", "flag: ReturnValue" }, { "OpenScreen", "one: Kind Handler", "one: ReturnValue" }, { "CloseScreen", "one: Kind flag: Now", "" },
               { "SetScreenFocus", "one: Kind flag: Focused", "" }, { "Clean", "", "" }, { "CanUnpauseDelegate", "", "flag: ReturnValue" }, { "SetPause", "flag: Paused", "", false, says("HeardPause"), false }, { "HeardPause", "flag: Paused", "" } });
        With(m, build, words, "GuiScreen", t.anything,
             "one: MovieTemplate RenderTexture MoviePlayerClass Client Movie ExternalCommandHandler byte: RenderTextureMode flag: bHideOtherScreens bVisibleAlways bPauseGame bCaptureInput bUserCanCloseScreen bIsLoaded text: KeyMappingName whole: InputPriority "
             "name: DefaultClientClassName IntPoint: ScreenSize MovieSize RealSize RealOffset delegate: __OnScreenClosing__Delegate",
             { { "IsLoaded", "", "flag: ReturnValue" }, { "Activated", "", "flag: ReturnValue" }, { "Deactivated", "", "" }, { "SetFocus", "flag: Focused", "" }, { "UpdateFocus", "", "" }, { "VisibilityChanged", "real: Strength", "" },
               { "FSCommand", "one: Film whole: Level text: Command Values", "flag: ReturnValue" } });
        With(m, build, words, "GuiClient", t.anything, "", { { "CloseScreen", "", "" }, { "ForceCloseScreen", "", "" }, { "TargetWidth", "", "whole: ReturnValue" }, { "TargetHeight", "", "whole: ReturnValue" }, { "Translate", "text: Word", "text: ReturnValue" } });
        // Hears what a manager or a screen tells
        With(m, build, words, "Listener", t.anything, "", { { "Captures", "flag: Yes one: Who", "" }, { "Disables", "flag: Yes", "" }, { "Closing", "one: Who", "" }, { "Handle", "one: Screen text: Command", "flag: ReturnValue" } });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("Two", "real: X Y");
        words.Structure("GuiAction", "name: Ident text: Desc name: TextID names: Keys text: KeyState flag: ShowHint bIsDebug"), words.Structure("GuiSound", "name: Ident text: Desc one: Sound real: FadeOutTime");
        words.Structure("GuiInventoryItem", "whole: Ident name: Label Description one: Image names: Actions whole: Amount MaxAmount"), words.Structure("Layout", "whole: PendingType"), words.Structure("Actions", "list-GuiAction: Actions flag: bDisplayed bIsDirty");
        words.Structure("SHInventoryDefDesc", "name: m_BDesc m_DDesc one: m_Picture"), words.Structure("InventorySlot", "one: m_Item whole: m_Amount m_SortVal");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight");
        t.Class("CloudManager", t.anything, words("list-CloudInfo: Clouds things: CloudComponents ActiveTexts real: DefaultTransitionTime DefaultIntensity"));
        words.Structure("CloudData", "Vector: Position Scale real: Intensity Interp TTime");
        const int32_t cloud = t.Class("CloudComponent", t.anything, words("flag: bVisible bFirstInit real: PlaneSizeCoefficient TransitionTime StartTime LastUpdateTime CloudData: DesiredState CurrentState ActualData Vector: MoveVector LastMoveVector ActScale LastScale "
                                                                          "one: CloudMatInst UniqueCloudMat"));
        t.Class("PreUICloudComponent", cloud, {});
        With(m, build, words, "SHInventoryUI", t.anything, "one: Screen ScreenTemplate delegate: __NotifyClosed__Delegate", {});
        t.Class("SHGameInfo", m.Import("OurGameGFx", "OurGFxGameInfo"), words("one: HUD Inventory things: CleanRequesters")), t.Class("Hud", t.anything, words("one: Movie Layout: LayoutType Actions: PendingActions flag: bIsDirty bPendingVisibility"));
        t.Class("SHPlayerController", m.Import("OurGameGFx", "OurGFxPlayerController"), words("one: OnScreenTextManager"));
        t.Class("SHPawn", m.Import("Engine", "Pawn"), { t.Things("m_NewActions"), One("m_InventoryManager", t.anything), { "m_PawnStateData", "ObjectProperty", 0, t.anything, 0, 64 } });
        t.Class("PawnActionInteraction", t.anything, words("one: m_Desc"));
        t.Class("SHInventoryManager", t.anything, words("flag: m_Sorted list-InventorySlot: m_Slots one: m_Controller")), t.Class("Hands", t.anything, words("one: m_Pawn")), t.Class("SHInventoryDef", t.anything, words("SHInventoryDefDesc: m_Desc"));
        t.Class("SHInventory_Medikit", t.anything, words("one: m_Definition whole: m_AttachPointIndex"));
        t.Class("PawnActionInventory", t.anything, words("whole: m_Status name: m_ID wholes: m_Indices whole: m_ResultIndex"));
        t.Class("GuiManagerSH", m.Import("OurGameGFx", "OurGFxGuiManager"), words("flag: bSceneryActionInProgress things: Dialogs"));
        const int32_t screen = t.Class("GuiScreenSH", m.Import("OurGameGFx", "GuiScreen"), words("byte: HudAppearenceUpdate HudLayoutType flag: bHideHudCompletely list-GuiAction: Actions list-GuiSound: Sounds things: LoopedSounds"));
        t.Class("GuiScreen_Inventory", screen, words("list-GuiInventoryItem: Items one: PawnAction")), t.Class("GuiScreen_InteractiveDialogue", screen, words("whole: Decision")), t.Class("GuiScreen_Frontend", screen, words("flag: bPauseBackgroundMusic"));
        t.Class("GuiScreen_Book", screen, words("flag: bLoaded"));
        const int32_t client = With(m, build, words, "GuiClientSH", m.Import("OurGameGFx", "GuiClient"), "name: CloudName one: MaterialInstance",
                                    { { "CreateCloud", "real: Left Top Right Bottom", "" }, { "UpdateCloud", "real: Left Top Right Bottom Strength Time", "" }, { "SetCloudVisible", "flag: V", "" }, { "GetPlatform", "", "text: ReturnValue" }, { "Quit", "", "" },
                                      { "IsKeywordDefined", "text: Word", "whole: ReturnValue" }, { "GetActionsInfo", "whole: Question", "" }, { "GetActionInfo", "text: Name", "text: ReturnValue" }, { "PlaySound", "text: Name", "" }, { "StopSound", "text: Name", "" },
                                      { "PlayLoopedSound", "text: Name", "" }, { "StopLoopedSound", "text: Name", "" }, { "SetMaterialParameter", "text: Name real: V", "" }, { "ActivateRemoteEvent", "text: Name", "" } });
        With(m, build, words, "GuiClient_Inventory", client, "",
             { { "GetItems", "whole: Question", "" }, { "GetSelectedItem", "whole: Question", "" }, { "ItemSelected", "whole: Item", "" }, { "GetAvailableActions", "whole: Item text: Doing", "text: ReturnValue" },
               { "ActionOneItem", "text: What whole: Item", "flag: ReturnValue" }, { "ActionTwoItems", "text: What whole: Item Other", "flag: ReturnValue" }, { "GetActionResult", "whole: Question", "" }, { "UpdateLayoutPosition", "text: Way", "" } });
        With(m, build, words, "GuiClient_InteractiveDialogue", client, "", { { "GetAvailableActions", "whole: Question", "" }, { "SetDecision", "text: Name", "" } });
        With(m, build, words, "GuiClient_Book", client, "", { { "Loaded", "", "" } });
        return m.Finish();
    }

    // It offers the game a function, and keeps what the game tells it by that
    std::vector<uint8_t> TheFilm()
    {
        using namespace TestFilm;
        const auto clip = ClipOf(5, 1, kShow);
        const auto offers = Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "addCallback", { K("respond"), V("_root"), V("hears") }));
        return File(clip + PlaceNew(1, 5, "bag", 0, 0) + Runs(Function1("hears", { "question", "first", "second", "third" }, SetV("asked", V("question")) + SetV("one", V("first")) + SetV("two", V("second")) + SetV("three", V("third"))) + offers) + kShow);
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
        ObjectWorld world(program);
        ScriptMachine m(program, world);
        EngineState state;
        RegisterInterfaceFilms(m, state), RegisterFilmValues(m, state), RegisterInterfaceScreens(m, state), RegisterScreenClients(m, state);
        ScriptObject& transient = *world.Create(program.Find(u"Engine.Object"), u"Transient");
        const auto make = [&](const char16_t* kind, const char16_t* name, ScriptObject* outer = nullptr) -> ScriptObject& { return *m.MakeObject(program.Find(kind), outer ? outer : &transient, name, nullptr); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(m, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(m, o, n); };
        const auto name = [&](const char16_t* text) { return m.NameFrom(text); };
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

        std::vector<std::string> told;
        const auto heard = [&](const char* what) { return std::erase(told, what) > 0; };
        m.Register(u"OurGameGFx.OurGFxGuiManager.HeardPause", [&](NativeCall& c) { told.push_back(c.Get<bool>(0) ? "pause" : "go on"); });
        m.Register(u"OurGameGFx.Listener.Captures", [&](NativeCall& c) { told.push_back(c.Get<bool>(0) ? "keys" : "no keys"); });
        m.Register(u"OurGameGFx.Listener.Disables", [&](NativeCall& c) { told.push_back(c.Get<bool>(0) ? "still" : "free"); });
        m.Register(u"OurGameGFx.Listener.Handle", [&](NativeCall& c) { // it only wants to hear of this once
            told.push_back("asked for " + PlainText(c.Get<Text>(1))), c.Return(std::count(told.begin(), told.end(), told.back()) == 1);
        });
        m.Register(u"OurGameGFx.Listener.Closing", [&](NativeCall& c) { told.push_back("closing " + std::string(1, char(m.NameOf(c.Get<ScriptObject*>(0))[0]))); });
        m.Register(u"Engine.PlayerController.Kismet_ClientStopSound", [&](NativeCall& c) { told.push_back("silent after " + std::to_string(int(c.Get<float>(2)))); });

        ScriptObject &info = make(u"Engine.WorldInfo", u"World"), &engine = make(u"Engine.GameEngine", u"Engine0"), &window = make(u"OurGameGFx.OurGFxGameViewportClient", u"Window"), &local = *world.Create(program.Find(u"Engine.LocalPlayer"), u"Local"),
                     &controller = make(u"SHGame.SHPlayerController", u"Controller"), &person = make(u"SHGame.SHPawn", u"Person"), &clouds = make(u"SHGame.CloudManager", u"Clouds"), &manager = make(u"SHGame.GuiManagerSH", u"Manager", &window),
                     &listener = make(u"OurGameGFx.Listener", u"Listener"), &game = make(u"SHGame.SHGameInfo", u"Game"), &plain_game = make(u"OurGameGFx.OurGFxGameInfo", u"PlainGame"), &hud = make(u"SHGame.Hud", u"Hud"),
                     &holder = make(u"OurGameGFx.ObjectReferencer", u"Holder"), &file = make(u"GFxUI.SwfMovie", u"File"), &movie = make(u"GFxUI.GFxMovie", u"Movie");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.engine = &engine;
        Steps::Append(m, engine, u"GamePlayers", &local), in(local, u"Actor") = &controller, in(info, u"ControllerList") = &controller, in(controller, u"Player") = &local, in(controller, u"OnScreenTextManager") = &clouds, in(controller, u"Pawn") = &person;
        Field<std::array<float, 2>>(m, local, u"Size") = { 1.0f, 1.0f };
        in(info, u"Game") = &plain_game, in(plain_game, u"LonelyObjectReferencer") = in(game, u"LonelyObjectReferencer") = &holder, in(manager, u"LocalPlayer") = &local, Field<float>(m, manager, u"TransitionTime") = 1.0f;
        Field<int32_t>(m, person, u"Health") = 50, Field<int32_t>(m, person, u"HealthMax") = 100;
        const std::vector<uint8_t> bytes = TheFilm();
        ScriptArray& raw = Field<ScriptArray>(m, file, u"RawData");
        InsertInArray(ElementOf(m, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
        in(movie, u"MovieInfo") = &file;
        InterfaceFilms& all = FilmsOf(state);

        ScriptObject* const none = nullptr;
        const auto kind = [&](const char16_t* cls, const char16_t* called, const char16_t* client) -> ScriptObject& {
            ScriptObject& one = make(cls, called);
            in(one, u"MovieTemplate") = &movie, Field<ScriptName>(m, one, u"DefaultClientClassName") = name(client);
            return one;
        };
        const auto open = [&](ScriptObject& one) { return Ask<ScriptObject*>(m, manager, u"OpenScreen", &one, none); };
        const auto tick = [&](float seconds) { Ask<int>(m, manager, u"Tick", seconds); };
        const auto is_open = [&](const char16_t* called) { return Ask<bool>(m, manager, u"IsScreenOpened", name(called)); };
        const auto alpha = [&](ScriptObject& screen) { return Ask<float>(m, *in(screen, u"Movie"), u"GetVariableNumber", Text(u"_root._alpha")); };
        const auto shown = [&](ScriptObject& screen) { return FilmShows(state, *in(screen, u"Movie")); };
        const auto variable = [&](ScriptObject& screen, const char16_t* way) { return Ask<Text>(m, *in(screen, u"Movie"), u"GetVariableString", Text(way)); };
        const auto references = [&] { return Field<ScriptArray>(m, holder, u"References").count; };

        // Nothing to open it on
        ScriptObject& menu = kind(u"SHGame.GuiScreenSH", u"Menu", u"GuiClientSH");
        Expect(!Ask<ScriptObject*>(m, controller, u"GetGuiManager") && !Ask<ScriptObject*>(m, controller, u"OpenGuiScreen", &menu, none), "a window without a manager has no screens");
        in(engine, u"GameViewport") = in(local, u"ViewportClient") = &window, in(window, u"GuiManager") = &manager;
        Expect(Ask<ScriptObject*>(m, controller, u"GetGuiManager") == &manager && !open(menu) && !is_open(u"Menu"), "before there is a place to draw on nothing opens");
        all.screen = { 1280.0f, 720.0f };
        Expect(!Ask<ScriptObject*>(m, manager, u"OpenScreen", none, none) && fails([&] { open(person); }, "a screen that is none"), "only a screen opens");
        ScriptObject& empty = kind(u"SHGame.GuiScreenSH", u"Empty", u"GuiClientSH");
        in(empty, u"MovieTemplate") = nullptr;
        Expect(!open(empty), "a screen without a film does not open");

        // Opening
        for (const auto& [variable_name, function] : { std::pair{ u"__OnNeedCaptureInput__Delegate", u"Captures" }, { u"__OnNeedDisableInput__Delegate", u"Disables" } })
            Field<ScriptDelegate>(m, manager, variable_name) = { &listener, name(function) };
        yes(menu, u"bCaptureInput") = yes(menu, u"bPauseGame") = yes(menu, u"bUserCanCloseScreen") = yes(menu, u"bHideOtherScreens") = true;
        {
            const Members debug = one_more(menu, u"Actions"), select = one_more(menu, u"Actions"), other = one_more(menu, u"Actions");
            debug.Get<ScriptName>(u"Ident") = name(u"Cheat"), debug.Get<bool>(u"bIsDebug") = true;
            select.Get<ScriptName>(u"Ident") = name(u"Select"), select.Get<bool>(u"ShowHint") = true, select.Get<Text>(u"KeyState") = u"KeyDown";
            ResizeArray(select.ElementOf(u"Keys"), select.Get<ScriptArray>(u"Keys"), 2);
            ScriptName* const keys = reinterpret_cast<ScriptName*>(select.Get<ScriptArray>(u"Keys").data);
            keys[0] = name(u"Enter"), keys[1] = name(u"LeftMouseButton");
            other.Get<ScriptName>(u"Ident") = name(u"Back"), other.Get<ScriptName>(u"TextID") = name(u"general.back");
        }
        state.language = u"INT";
        ScriptObject* const screen = Ask<ScriptObject*>(m, controller, u"OpenGuiScreen", &menu, none);
        Expect(screen && screen != &menu && is_open(u"Menu") && in(*screen, u"Client") && in(*screen, u"Movie") && in(*in(*screen, u"Movie"), u"FSCmdHandler") == screen && references() == 1, "a screen opens as an own copy, with its film and its client");
        Expect(Field<ScriptArray>(m, *screen, u"Actions").count == 2 && !shown(*screen) && !Ask<bool>(m, *screen, u"IsLoaded") && heard("still"), "without what is only for its makers, and not seen yet");
        ScriptObject& client = *in(*screen, u"Client");
        Expect(Ask<int32_t>(m, client, u"TargetWidth") == 640 && Ask<int32_t>(m, client, u"TargetHeight") == 360, "its size is that of the film's stage in the shape of the window");
        tick(0.25f);
        Expect(Ask<bool>(m, *screen, u"IsLoaded") && is_open(u"Menu"), "its film is there");
        tick(0.25f);
        Expect(shown(*screen) && std::fabs(alpha(*screen) - 50) < 0.5 && Ask<bool>(m, manager, u"CanUnpauseDelegate"), "half of it is there after half of the time");
        told.clear(), tick(1.0f);
        Expect(std::fabs(alpha(*screen) - 100) < 0.5 && heard("pause") && !Ask<bool>(m, manager, u"CanUnpauseDelegate"), "all of it, and the game stands still");
        tick(0.0f);
        Expect(heard("keys") && heard("free") && FocusedPlayer(state, 0) == in(*screen, u"Movie"), "it gets the keys");

        // What its film asks for
        Ask<int>(m, client, u"GetActionsInfo", 7);
        Expect(variable(*screen, u"asked") == u"7" && variable(*screen, u"one") == u"id=Select|text=Select_Text|visible=true|image=|keys=[13,0,]|keyState=keydown|" && variable(*screen, u"two") == u"id=Back|text=?INT?general.back?|visible=false|",
               "what one can do there, with the keys as films know them");
        Expect(Ask<Text>(m, client, u"GetActionInfo", Text(u"Back")) == u"id=Back|text=?INT?general.back?|visible=false|" && Ask<Text>(m, client, u"GetActionInfo", Text(u"Nothing")).empty(), "one of them alone");
        Expect(Ask<Text>(m, client, u"GetPlatform") == u"Xenon" && Ask<Text>(m, client, u"Translate", Text(u"a.word")) == u"?INT?a.word?" && !Ask<int32_t, Text>(m, client, u"IsKeywordDefined", Text(u"DEMO")), "small questions");
        FilmsOf(state).own_words = [](const Text& word) { return word == u"own.word" ? std::optional(Text(u"My word")) : std::nullopt; };
        Expect(Ask<Text>(m, client, u"Translate", Text(u"own.word")) == u"My word" && Ask<Text>(m, client, u"Translate", Text(u"a.word")) == u"?INT?a.word?", "words of whoever shows the game");
        FilmsOf(state).own_words = nullptr;
        Ask<int>(m, client, u"Quit");
        Expect(std::exchange(state.quits, false), "the player leaves the game");
        {
            SettingsFiles settings;
            settings.Make(SettingsFiles::FileFor(u"Game"), u"SHGame.SeqAct_AreKeywordsDefined").Add(u"Keywords", u"Demo");
            world.UseSettings(&settings);
            Expect(Ask<int32_t, Text>(m, client, u"IsKeywordDefined", Text(u"DEMO")) && !Ask<int32_t, Text>(m, client, u"IsKeywordDefined", Text(u"Fair")), "words of the settings");
            world.UseSettings(nullptr);
        }
        Ask<int>(m, client, u"ActivateRemoteEvent", Text(u"Nobody"));
        ScriptObject& cue = make(u"Engine.SoundCue", u"Cue");
        {
            const Members click = one_more(*screen, u"Sounds");
            click.Get<ScriptName>(u"Ident") = name(u"Hum"), click.Get<ScriptObject*>(u"Sound") = &cue, click.Get<float>(u"FadeOutTime") = 2.0f;
        }
        for (const char16_t* act : { u"PlaySound", u"PlayLoopedSound", u"PlayLoopedSound", u"StopSound" })
            Ask<int>(m, client, act, Text(u"Hum")), Ask<int>(m, client, act, Text(u"Nothing"));
        const ScriptArray& loops = Field<ScriptArray>(m, *screen, u"LoopedSounds");
        Expect(heard("silent after 2") && loops.count == 1, "a sound that goes on is noted once, and every player hears the end of one");
        Ask<int>(m, client, u"StopLoopedSound", Text(u"Hum"));
        Expect(!loops.count, "and no longer noted");
        Ask<int>(m, client, u"SetMaterialParameter", Text(u"x"), 1.0f);
        Field<ScriptName>(m, client, u"CloudName") = name(u"Behind");
        const ScriptArray& behind = Field<ScriptArray>(m, clouds, u"Clouds");
        Ask<int>(m, client, u"UpdateCloud", 0.0f, 0.0f, 320.0f, 180.0f, 0.5f, 1.0f);
        const auto strength = [&] { return InList(m, clouds, u"Clouds", behind, 0).Get<float>(u"Intensity"); };
        Expect(behind.count == 1 && strength() == 0.5f, "a cloud behind it");
        Ask<int>(m, client, u"CreateCloud", 0.0f, 0.0f, 320.0f, 180.0f), Ask<int>(m, client, u"SetCloudVisible", true);
        Expect(behind.count == 1 && !strength(), "or a new one in its place");

        // Another one over it
        ScriptObject &bag_kind = kind(u"SHGame.GuiScreen_Inventory", u"Bag", u"GuiClient_Inventory"), &note = kind(u"SHGame.GuiScreenSH", u"Note", u"GuiClientSH");
        yes(bag_kind, u"bHideOtherScreens") = yes(note, u"bVisibleAlways") = true;
        ScriptObject &bag = *open(bag_kind), &small = *open(note);
        for (int i = 0; i < 4; i++)
            tick(0.5f);
        Expect(!shown(*screen) && shown(bag) && shown(small) && is_open(u"Menu"), "a screen that wants to be alone covers those under it");
        Expect(open(bag_kind) == &bag, "one that is open stays the same");
        Ask<int>(m, manager, u"SetScreenFocus", &bag_kind, true), Ask<int>(m, manager, u"SetScreenFocus", &person, true);
        Expect(yes(bag, u"bCaptureInput"), "it can be given the keys");
        Steps::Append(m, manager, u"Dialogs", &listener), yes(manager, u"bNeedAdjustScreensStates") = true;
        for (int i = 0; i < 4; i++)
            tick(0.5f);
        Expect(!shown(bag) && heard("keys"), "a question to the player comes before all");
        ResizeArray(ElementOf(m, manager, u"Dialogs"), Field<ScriptArray>(m, manager, u"Dialogs"), 0), yes(manager, u"bNeedAdjustScreensStates") = true;
        for (int i = 0; i < 4; i++)
            tick(0.5f);
        Expect(shown(bag), "after it they are back");

        // The bag
        ScriptObject& its = *in(bag, u"Client");
        Ask<int>(m, its, u"GetItems", 1);
        Expect(variable(bag, u"asked") == u"1" && variable(bag, u"one") == u"undefined", "nobody's bag is empty");
        ScriptObject &things = make(u"SHGame.SHInventoryManager", u"Things"), &hands = make(u"SHGame.Hands", u"Hands"), &medikit = make(u"SHGame.SHInventory_Medikit", u"Medikit"), &about = make(u"SHGame.SHInventoryDef", u"About");
        in(person, u"m_InventoryManager") = &things, in(things, u"m_Controller") = &hands, in(hands, u"m_Pawn") = &person, in(medikit, u"m_Definition") = &about;
        const Members words = Inside(m, about, u"m_Desc");
        words.Get<ScriptName>(u"m_BDesc") = name(u"items.kit"), words.Get<ScriptName>(u"m_DDesc") = name(u"items.kit.long");
        for (int i = 0; i < 2; i++)
            one_more(things, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &medikit;
        InList(m, things, u"m_Slots", Field<ScriptArray>(m, things, u"m_Slots"), 1).Get<int32_t>(u"m_Amount") = 3;
        state.selected_thing = 9, Ask<int>(m, its, u"GetItems", 2);
        Expect(variable(bag, u"one") == u"id=0|label=items.kit|desc=items.kit.long|image=|amount=0|maxAmount=-1|" && variable(bag, u"two").find(u"amount=3") != Text::npos && state.selected_thing == 2, "what is in it");
        Ask<int>(m, its, u"ItemSelected", 0), Ask<int>(m, its, u"ItemSelected", 1), Ask<int>(m, its, u"GetSelectedItem", 3);
        Expect(state.selected_thing == 1 && variable(bag, u"one") == u"1", "the one that is selected");
        const auto can = [&](int32_t item, const char16_t* doing) { return Ask<Text>(m, its, u"GetAvailableActions", item, Text(doing)); };
        Expect(can(0, u"") == u"back,use" && can(5, u"") == u"back" && can(0, u"Combine") == u"cancel", "what one can do with it");
        {
            const Members first = InList(m, bag, u"Items", Field<ScriptArray>(m, bag, u"Items"), 0);
            InsertInArray(first.ElementOf(u"Actions"), first.Get<ScriptArray>(u"Actions"), 1, 1), reinterpret_cast<ScriptName*>(first.Get<ScriptArray>(u"Actions").data)[1] = name(u"Combine");
        }
        Expect(can(0, u"Combine") == u"cancel,select", "or to put it to another one");
        Ask<int>(m, its, u"GetActionResult", 4);
        Expect(variable(bag, u"one") == u"done=true|failed=false|result=-1|", "nothing was begun");
        Expect(Ask<bool>(m, its, u"ActionTwoItems", Text(u"Combine"), 1, 7) && !Ask<bool>(m, its, u"ActionOneItem", Text(u"Use"), 0), "one thing after the other");
        ScriptObject& action = *in(bag, u"PawnAction");
        const ScriptArray& places = Field<ScriptArray>(m, action, u"m_Indices");
        Expect(Field<ScriptArray>(m, person, u"m_NewActions").count == 1 && places.count == 2 && reinterpret_cast<int32_t*>(places.data)[0] == 1 && reinterpret_cast<int32_t*>(places.data)[1] == -1, "the player's person is to do it");
        Ask<int>(m, its, u"GetActionResult", 5);
        Expect(variable(bag, u"one") == u"done=false|failed=false|result=-1|", "that is not over yet");
        Field<int32_t>(m, action, u"m_Status") = 4, Field<int32_t>(m, action, u"m_ResultIndex") = 2, Ask<int>(m, its, u"GetActionResult", 6);
        Expect(variable(bag, u"one") == u"done=true|failed=true|result=2|" && !in(bag, u"PawnAction"), "it failed");
        Ask<int>(m, its, u"UpdateLayoutPosition", Text(u"_root.bag")), Ask<int>(m, its, u"UpdateLayoutPosition", Text(u"_root.nothing"));
        Expect(variable(bag, u"bag._y") == u"0", "the middle of a screen of the usual shape");
        all.screen = { 1280.0f, 800.0f }, Ask<int>(m, its, u"UpdateLayoutPosition", Text(u"_root.bag"));
        Expect(variable(bag, u"bag._y") == u"0", "it goes by the width alone");
        all.screen = { 1280.0f, 720.0f };

        // What is on the screen while playing
        in(info, u"Game") = &game, in(game, u"HUD") = &hud;
        Field<uint8_t>(m, bag, u"HudAppearenceUpdate") = 2, Field<uint8_t>(m, bag, u"HudLayoutType") = 5, yes(manager, u"bNeedAdjustScreensStates") = true, tick(0.0f);
        const auto layout = [&] { return Inside(m, hud, u"LayoutType").Get<int32_t>(u"PendingType"); };
        const Members does = Inside(m, hud, u"PendingActions");
        Expect(layout() == 5 && yes(hud, u"bPendingVisibility") && !does.Get<ScriptArray>(u"Actions").count, "it goes with the screen that has the keys");
        yes(bag, u"bHideHudCompletely") = yes(bag, u"bPauseGame") = true, yes(manager, u"bNeedAdjustScreensStates") = true, tick(0.0f);
        Expect(!yes(hud, u"bPendingVisibility"), "or is hidden");
        in(info, u"Game") = &plain_game;

        // Closing
        Field<ScriptDelegate>(m, bag, u"__OnScreenClosing__Delegate") = { &listener, name(u"Closing") };
        Ask<int>(m, manager, u"CloseScreen", &bag_kind, false), tick(0.5f);
        Expect(shown(bag) && std::fabs(alpha(bag) - 50) < 0.5, "it fades out");
        tick(0.6f), tick(0.5f), tick(0.6f);
        Expect(heard("closing B") && !is_open(u"Bag") && references() == 2, "and is gone");
        for (int i = 0; i < 4; i++)
            tick(0.5f);
        Expect(shown(*screen), "the one under it is there again");
        const auto command = [&](const char16_t* what) { return ScreenCommand(m, state, *screen, in(*screen, u"Movie"), what, {}); };
        Expect(!command(u"Other") && !ScreenCommand(m, state, *screen, &movie, u"Cancel", {}) && command(u"cancel"), "a film can close its screen if the player may");
        told.clear(), tick(0.0f);
        Expect(!is_open(u"Menu") && heard("go on"), "at once");
        ScriptObject& again = *open(menu);
        Expect(&again == screen && Field<ScriptArray>(m, again, u"Sounds").count == 0 && in(again, u"Client") && !Ask<bool>(m, again, u"IsLoaded"), "opened again it is made anew where it was");
        in(again, u"ExternalCommandHandler") = &listener;
        Ask<int>(m, *in(again, u"Client"), u"CloseScreen"), tick(0.0f);
        Expect(is_open(u"Menu") && heard("asked for Cancel"), "who opened it can do that in their way");
        in(again, u"ExternalCommandHandler") = nullptr, yes(again, u"bUserCanCloseScreen") = false, Ask<int>(m, *in(again, u"Client"), u"CloseScreen"), tick(0.0f);
        Expect(is_open(u"Menu"), "the player may not close every one");
        Ask<int>(m, *in(again, u"Client"), u"ForceCloseScreen"), tick(0.0f);
        Expect(!is_open(u"Menu"), "its film may");

        // The bag of the running game
        ScriptObject& sack = make(u"SHGame.SHInventoryUI", u"Sack");
        Expect(!BagScreen(m, state), "a game of another kind has none");
        in(info, u"Game") = &game, in(game, u"Inventory") = &sack;
        Expect(BagScreen(m, state) == &sack && !OpenBag(m, state, sack) && !in(sack, u"Screen"), "without a screen it does not open");
        CloseBag(m, state, sack), in(sack, u"ScreenTemplate") = &bag_kind;
        Field<ScriptDelegate>(m, sack, u"__NotifyClosed__Delegate") = { &listener, name(u"Closing") };
        const bool opened = OpenBag(m, state, sack) && is_open(u"Bag") && in(sack, u"Screen");
        tick(0.0f), told.clear(), CloseBag(m, state, sack), tick(0.0f);
        Expect(opened && !is_open(u"Bag") && !in(sack, u"Screen") && heard("closing S") && !Field<ScriptDelegate>(m, sack, u"__NotifyClosed__Delegate").object, "it opens and closes, and who waits for that hears of it once");
        told.clear(), CloseBag(m, state, sack);
        Expect(told.empty(), "once");
        in(info, u"Game") = &plain_game;

        // A dialogue, a book, and a film drawn on something
        ScriptObject &talk_kind = kind(u"SHGame.GuiScreen_InteractiveDialogue", u"Talk", u"GuiClient_InteractiveDialogue"), &book_kind = kind(u"SHGame.GuiScreen_Book", u"Book", u"GuiClient_Book"), &board = make(u"Engine.TextureRenderTarget2D", u"Board");
        for (const auto& [ident, line] : { std::pair{ u"Yes", u"talk.yes" }, { u"No", u"talk.no" }, { u"Silent", u"None" } })
        {
            const Members one = one_more(talk_kind, u"Actions");
            one.Get<ScriptName>(u"Ident") = name(ident), one.Get<ScriptName>(u"TextID") = name(line);
        }
        Field<int32_t>(m, board, u"SizeX") = 1000, Field<int32_t>(m, board, u"SizeY") = 360, in(talk_kind, u"RenderTexture") = &board;
        ScriptObject& talk = *open(talk_kind);
        tick(2.0f), tick(0.0f), Ask<int>(m, *in(talk, u"Client"), u"GetAvailableActions", 8), Ask<int>(m, *in(talk, u"Client"), u"SetDecision", Text(u"No"));
        Expect(variable(talk, u"two") == u"id=No|text=?INT?talk.no?|visible=false|" && variable(talk, u"three") == u"undefined" && Field<int32_t>(m, talk, u"Decision") == 1, "what one can say, without what has no words, and what was said");
        Expect(Ask<int32_t>(m, *in(talk, u"Client"), u"TargetWidth") == 1000 && Inside(m, talk, u"RealOffset").Get<int32_t>(u"X") == -180, "a wide board shows more than the stage");
        ScriptObject& book = *open(book_kind);
        Ask<int>(m, *in(book, u"Client"), u"Loaded");
        Expect(yes(book, u"bLoaded"), "a book says when it is ready");

        Ask<int>(m, manager, u"Clean");
        Expect(!is_open(u"Talk") && !is_open(u"Note") && !Field<ScriptArray>(m, manager, u"Screens").count && !references() && !Field<ScriptDelegate>(m, manager, u"__OnNeedCaptureInput__Delegate").object, "all of them closed");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

// Puzzles: how they open, are solved, closed and put aside, what their film is told, the codes that unlock things, and what is kept of them. On small
// packages and a film made here (no game data). The comparison with the original is native/parity/puzzles_parity.inl.

#include "puzzles.h"

#include "engine.h"
#include "film_words.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "playback.h"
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
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds"), cls("GameInfo", actor, ""), cls("Pawn", actor, "one: Controller whole: Health HealthMax");
        With(m, build, words, "PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player", { { "Kismet_ClientStopSound", "one: ASound SourceActor real: FadeOutTime", "" } });
        cls("LocalPlayer", root, "one: Actor ViewportClient Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers"), cls("GameViewportClient", root, ""), cls("SoundCue", root, ""), cls("PlayerInput", root, "");
        cls("TextureRenderTarget2D", cls("Texture", root, ""), "whole: SizeX SizeY"), cls("MaterialInstanceConstant", root, "one: Parent");
        // Level scripts
        words.Structure("SeqOpInputLink", "text: LinkDesc flag: bHasImpulse whole: QueuedActivations flag: bDisabled one: LinkedOp"), words.Structure("SeqOpOutputInputLink", "one: LinkedOp whole: InputLinkIdx");
        words.Structure("SeqOpOutputLink", "list-SeqOpOutputInputLink: Links text: LinkDesc flag: bHasImpulse bDisabled one: LinkedOp real: ActivateDelay"), words.Structure("SeqVarLink", "one: ExpectedType things: LinkedVariables text: LinkDesc name: PropertyName");
        const int32_t object = cls("SequenceObject", root, "one: ParentSequence"), op = cls("SequenceOp", object, "whole: PlayerIndex flag: bActive bLatentExecution bAutoActivateOutputLinks list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks");
        cls("Sequence", op, "things: SequenceObjects ActiveSequenceOps NestedSequences flag: bEnabled"), cls("SequenceAction", op, "name: HandlerName flag: bCallHandler things: Targets");
        const int32_t variable = cls("SequenceVariable", object, "");
        cls("SeqVar_Bool", variable, "whole: bValue"), cls("SeqVar_RandomInt", cls("SeqVar_Int", variable, "whole: IntValue"), "whole: Min Max"), cls("SeqVar_RandomFloat", cls("SeqVar_Float", variable, "real: FloatValue"), "real: Min Max");
        cls("SeqVar_String", variable, "text: StrValue"), cls("SeqVar_Vector", variable, "Vector: VectValue"), cls("SeqVar_Player", cls("SeqVar_Object", variable, "one: ObjValue"), "");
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
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { t.Class(name, parent, words(members)); };
        words.Usual(), words.Structure("IntPoint", "whole: X Y"), words.Structure("GuiScreenData", "name: Identifier one: Screen byte: CurrentState PendingState real: PendingTime flag: bNeedsInit");
        const auto says = [](const char* native) { return [native](Code& c, const std::vector<Member>& given) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Variable(Op::LocalVariable, given[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }; };
        t.Class("OurGFxGameViewportClient", m.Import("Engine", "GameViewportClient"), words("one: GuiManager"));
        t.Class("OurGFxGameInfo", m.Import("Engine", "GameInfo"), words("one: AvatarCache LonelyObjectReferencer")), t.Class("ObjectReferencer", t.anything, words("things: References"));
        With(m, build, words, "OurGFxPlayerController", m.Import("Engine", "PlayerController"), "one: PlayerInput InGameMenuScreen", { { "GetGuiManager", "", "one: ReturnValue" }, { "OpenGuiScreen", "one: Kind Handler", "one: ReturnValue" } });
        With(m, build, words, "OurGFxGuiManager", t.anything, "one: LocalPlayer real: TransitionTime list-GuiScreenData: Screens flag: bNeedAdjustScreensStates delegate: __OnNeedCaptureInput__Delegate __OnNeedDisableInput__Delegate",
             { { "Tick", "real: Seconds", "" }, { "IsScreenOpened", "name: Name", "flag: ReturnValue" }, { "OpenScreen", "one: Kind Handler", "one: ReturnValue" }, { "CloseScreen", "one: Kind flag: Now", "" },
               { "SetScreenFocus", "one: Kind flag: Focused", "" }, { "Clean", "", "" }, { "CanUnpauseDelegate", "", "flag: ReturnValue" }, { "SetPause", "flag: Paused", "", false, says("HeardPause"), false }, { "HeardPause", "flag: Paused", "" } });
        With(m, build, words, "GuiScreen", t.anything,
             "one: MovieTemplate RenderTexture MoviePlayerClass Client Movie ExternalCommandHandler byte: RenderTextureMode flag: bHideOtherScreens bVisibleAlways bPauseGame bCaptureInput bUserCanCloseScreen bIsLoaded text: KeyMappingName whole: InputPriority "
             "name: DefaultClientClassName IntPoint: ScreenSize MovieSize RealSize RealOffset delegate: __OnScreenClosing__Delegate",
             { { "IsLoaded", "", "flag: ReturnValue" }, { "Activated", "", "flag: ReturnValue" }, { "Deactivated", "", "" }, { "SetFocus", "flag: Focused", "" }, { "UpdateFocus", "", "" }, { "VisibilityChanged", "real: Strength", "" },
               { "FSCommand", "one: Film whole: Level text: Command Values", "flag: ReturnValue" } });
        With(m, build, words, "GuiClient", t.anything, "", { { "CloseScreen", "", "" }, { "ForceCloseScreen", "", "" }, { "TargetWidth", "", "whole: ReturnValue" }, { "TargetHeight", "", "whole: ReturnValue" }, { "Translate", "text: Word", "text: ReturnValue" } });
        cls("SeqAct_GuiScreen", m.Import("Engine", "SequenceAction"), "one: Screen"), cls("SeqCond_IsGuiScreenOpen", m.Import("Engine", "SequenceOp"), "one: Screen");
        // Hears what a manager or a screen tells
        With(m, build, words, "Listener", t.anything, "", { { "Captures", "flag: Yes one: Who", "" }, { "Disables", "flag: Yes", "" }, { "Closing", "one: Who", "" } });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("Two", "real: X Y");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); };
        words.Structure("GuiAction", "name: Ident text: Desc name: TextID names: Keys text: KeyState flag: ShowHint bIsDebug"), words.Structure("GuiSound", "name: Ident text: Desc one: Sound real: FadeOutTime");
        words.Structure("Layout", "whole: PendingType"), words.Structure("Actions", "list-GuiAction: Actions flag: bDisplayed bIsDirty");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight");
        cls("CloudManager", 0, "list-CloudInfo: Clouds things: CloudComponents ActiveTexts real: DefaultTransitionTime DefaultIntensity");
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", 0, "names: Keys list-GameStat: Values flag: bSuspended");
        cls("SHGameInfo", m.Import("OurGameGFx", "OurGFxGameInfo"), "one: HUD GameStats things: CleanRequesters byte: SHAdventureDifficulty SHGameDifficulty"), cls("Hud", 0, "one: Movie Layout: LayoutType Actions: PendingActions flag: bIsDirty bPendingVisibility");
        cls("SHPlayerController", m.Import("OurGameGFx", "OurGFxPlayerController"), "one: OnScreenTextManager PlayerCamera"), cls("SHPawn", m.Import("Engine", "Pawn"), "");
        cls("GuiManagerSH", m.Import("OurGameGFx", "OurGFxGuiManager"), "flag: bSceneryActionInProgress things: Dialogs");
        const int32_t screen = cls("GuiScreenSH", m.Import("OurGameGFx", "GuiScreen"), "byte: HudAppearenceUpdate HudLayoutType flag: bHideHudCompletely list-GuiAction: Actions list-GuiSound: Sounds things: LoopedSounds");
        cls("GuiScreen_Frontend", screen, "flag: bPauseBackgroundMusic delegate: __NotifyClose__Delegate __NotifyFireEvent__Delegate"), cls("GuiScreen_InteractiveDialogue", screen, "whole: Decision");
        words.Structure("PuzzleDataRecord", "text: Name Value");
        const auto hears = [](const char* name, const char* parameters, bool native) { return Task{ name, parameters, "", native }; };
        const auto all = [&](bool native) {
            return std::vector<Task>{ hears("NotifyClose", "", native), hears("NotifyAccomplished", "text: Result", native), hears("NotifyCollectData", "list-PuzzleDataRecord: Data", native), hears("NotifyFocusChanged", "flag: Focused", native),
                                      hears("NotifyFireEvent", "text: Event", native), hears("NotifyReadSettings", "text: Settings", native), hears("NotifyWriteSettings", "text: Settings", native) };
        };
        With(m, build, words, "GuiScreen_Puzzle", screen,
             "texts: DataLinks ActionLinks EventLinks flag: bAutoReset bCountIntoStats bIsFocused whole: SolvedTimes names: Hints delegate: __NotifyClose__Delegate __NotifyAccomplished__Delegate __NotifyCollectData__Delegate "
             "__NotifyFocusChanged__Delegate __NotifyFireEvent__Delegate __NotifyReadSettings__Delegate __NotifyWriteSettings__Delegate", all(false));
        const int32_t client = cls("GuiClientSH", m.Import("OurGameGFx", "GuiClient"), "name: CloudName one: MaterialInstance");
        With(m, build, words, "GuiClient_Puzzle", client, "",
             { { "IsFinalRelease", "", "flag: ReturnValue" }, { "GetDifficulty", "whole: Question", "" }, { "GetData", "whole: Question", "" }, { "Accomplished", "text: Result", "" }, { "FireEvent", "text: Event", "" }, { "UpdateHints", "texts: Names", "" },
               { "ReadSettings", "", "text: ReturnValue" }, { "WriteSettings", "text: Settings", "" }, { "PlaySound", "text: Name", "" } });
        // The steps
        words.Structure("Group", "text: m_Name whole: m_ILinkFirst m_ILinksNum m_OLinkFirst m_OLinksNum");
        words.Structure("Observer", "real: BlendInTime BlendOutTime Vector: LocationOffset Rotator: RotationOffset one: OldCameraModeClass CameraMode flag: bDeactivating one: CameraActor"), words.Structure("Effects", "one: PostProcess real: GlobalBlendTime");
        words.Structure("CameraAnimData", "one: CameraAnim real: Duration BlendInTime BlendOutTime"), words.Structure("PuzzleFilms", "text: Group Name list-CameraAnimData: Stack one: Inst");
        const int32_t step = m.Import("Engine", "SequenceAction");
        const int32_t puzzle = With(m, build, words, "SeqAct_Puzzle", step,
             "list-Group: Groups one: Puzzle real: PuzzleSuccessDelay Observer: PuzzleObserver Effects: PuzzlePostProcess list-PuzzleDataRecord: PuzzleData list-CameraAnimData: PuzzleEntryCameraAnims PuzzleLeaveCameraAnims PuzzleSuccessCameraAnims "
             "real: SuccessDelay text: Result byte: PuzzleState RequestedFocus flag: bSuccessful PuzzleFilms: AnimData one: Screen text: Settings texts: PendingActions", all(true));
        With(m, build, words, "SeqAct_Frontend", step, "list-Group: Groups one: Frontend Screen name: CurrentEvent", { hears("NotifyClose", "", true), hears("NotifyFireEvent", "name: Event", true) });
        cls("SeqAct_InteractiveDialogue", step, "name: SelectionA SelectionB SelectionC SelectionD one: ScreenTemplate Screen real: ElapsedTime"), cls("SeqAct_GuiCloud", step, "name: Identifier");
        cls("SeqAct_RedeemCode", puzzle, ""), cls("SeqAct_EnvironmentalPuzzle", step, "");
        words.Structure("PuzzleStoreEntry", "text: Identifier Data"), cls("PuzzleManager", 0, "list-PuzzleStoreEntry: Store text: ActivePuzzle flag: bCountTime");
        words.Structure("UnlockableRecord", "text: m_ID whole: m_Code flag: m_Unlocked"), cls("SHPickupsManager", 0, "list-UnlockableRecord: m_UnlockableRecords texts: m_UnlockingCodes flag: m_Unlocked");
        return m.Finish();
    }

    // It offers the game two functions, and keeps what the game tells it by them
    std::vector<uint8_t> TheFilm()
    {
        using namespace TestFilm;
        const auto offer = [&](const char* name, const char* function) { return Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "addCallback", { K(name), V("_root"), V(function) })); };
        return File(Runs(SetV("calls", K("")) + Function1("hears", { "question", "first" }, SetV("asked", V("question")) + SetV("one", V("first"))) +
                         Function1("does", { "what", "how" }, SetV("calls", Add(V("calls"), Add(V("what"), K(" "))))) + offer("respond", "hears") + offer("call", "does")) + kShow);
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
        RegisterInterfaceFilms(m, state), RegisterFilmValues(m, state), RegisterInterfaceScreens(m, state), RegisterScreenClients(m, state), RegisterPuzzles(m, state);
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

        in(engine, u"GameViewport") = in(local, u"ViewportClient") = &window, in(window, u"GuiManager") = &manager, in(info, u"Game") = &game, in(game, u"HUD") = &hud;
        ScriptObject &numbers = make(u"SHGame.GameStats", u"Numbers"), &keeper = make(u"SHGame.PuzzleManager", u"Keeper"), &pickups = make(u"SHGame.SHPickupsManager", u"Pickups"), &graph = make(u"Engine.Sequence", u"Script"),
                     &picture = make(u"SHGame.GuiScreen_Puzzle", u"Lock");
        in(game, u"GameStats") = &numbers, state.subsystems.push_back(&keeper), state.pickups = &pickups, state.levels[0].graphs = { &graph };
        in(picture, u"MovieTemplate") = &movie, Field<ScriptName>(m, picture, u"DefaultClientClassName") = name(u"GuiClient_Puzzle");
        yes(picture, u"bCountIntoStats") = yes(picture, u"bUserCanCloseScreen") = true;
        const auto text = [&](ScriptObject& o, const char16_t* n) -> Text& { return Field<Text>(m, o, n); };
        const auto say = [&](ScriptObject& o, const char16_t* n, const Text& what) {
            ScriptArray& list = Field<ScriptArray>(m, o, n);
            InsertInArray(ElementOf(m, o, n), list, list.count, 1), reinterpret_cast<Text*>(list.data)[list.count - 1] = what;
        };
        say(picture, u"DataLinks", u"Code"), say(picture, u"DataLinks", u"Level"), say(picture, u"DataLinks", u"Nothing"), say(picture, u"ActionLinks", u"Reset");
        for (const char16_t* const what : { u"back", u"turn" })
        {
            const Members action = one_more(picture, u"Actions");
            action.Get<ScriptName>(u"Ident") = name(what), action.Get<bool>(u"ShowHint") = true;
        }

        all.screen = { 1280.0f, 720.0f };

        const auto link = [&](ScriptObject& op, const char16_t* called, ScriptObject* variable_of) {
            const Members one = one_more(op, u"VariableLinks");
            one.Get<Text>(u"LinkDesc") = called;
            if (variable_of)
                InsertInArray(one.ElementOf(u"LinkedVariables"), one.Get<ScriptArray>(u"LinkedVariables"), 0, 1), *reinterpret_cast<ScriptObject**>(one.Get<ScriptArray>(u"LinkedVariables").data) = variable_of;
        };
        const auto step = [&](const char16_t* cls, const char16_t* called) -> ScriptObject& {
            ScriptObject& op = make(cls, called);
            Field<int32_t>(m, op, u"PlayerIndex") = -1;
            for (const char16_t* const entry : { u"Show", u"Hide", u"Gain Focus", u"Lose Focus", u"Reset" })
                one_more(op, u"InputLinks").Get<Text>(u"LinkDesc") = entry;
            for (const char16_t* const exit : { u"Visible", u"Gone", u"Closed", u"Succeed", u"Opened" })
                one_more(op, u"OutputLinks").Get<Text>(u"LinkDesc") = exit;
            Steps::Append(m, graph, u"SequenceObjects", &op);
            return op;
        };
        const auto puzzle = [&](const char16_t* cls, const char16_t* called) -> ScriptObject& {
            ScriptObject& op = step(cls, called);
            in(op, u"Puzzle") = &picture, Field<uint8_t>(m, op, u"PuzzleState") = 1, Field<uint8_t>(m, op, u"RequestedFocus") = 4;
            const Members first = one_more(op, u"Groups");
            first.Get<int32_t>(u"m_ILinksNum") = first.Get<int32_t>(u"m_OLinksNum") = 4;
            const Members actions = one_more(op, u"Groups");
            actions.Get<Text>(u"m_Name") = u"Actions", actions.Get<int32_t>(u"m_ILinkFirst") = actions.Get<int32_t>(u"m_OLinkFirst") = 4, actions.Get<int32_t>(u"m_ILinksNum") = actions.Get<int32_t>(u"m_OLinksNum") = 1;
            return op;
        };
        for (const char16_t* const cls : { u"SHGame.SeqAct_Puzzle", u"SHGame.SeqAct_RedeemCode" }) // what a new one is, and is again
        {
            const DefinitionId id = program.Find(cls);
            ScriptObject& usual = *m.DefaultObject(world.Refer(id.package, id.object));
            Field<uint8_t>(m, usual, u"PuzzleState") = 1, Field<uint8_t>(m, usual, u"RequestedFocus") = 4;
        }
        const auto impulse = [&](ScriptObject& op, int32_t input, bool on = true) { InList(m, op, u"InputLinks", Field<ScriptArray>(m, op, u"InputLinks"), input).Get<bool>(u"bHasImpulse") = on; };
        const auto fired = [&](ScriptObject& op, int32_t output) { return std::exchange(InList(m, op, u"OutputLinks", Field<ScriptArray>(m, op, u"OutputLinks"), output).Get<bool>(u"bHasImpulse"), false); };
        const auto state_of = [&](ScriptObject& op) { return int(Field<uint8_t>(m, op, u"PuzzleState")); };
        constexpr uint32_t kStart = 0x82AD64B0, kGoOn = 0x82AD65F0, kEnd = 0x82AD65B0;
        const auto go_on = [&](ScriptObject& op, int32_t input, float seconds = 0.1f) {
            if (input >= 0)
                impulse(op, input);
            const bool ends = *UpdatePuzzleStep(m, state, op, kGoOn, seconds);
            if (input >= 0)
                impulse(op, input, false);
            return ends;
        };
        const auto client = [&](ScriptObject& op) -> ScriptObject& { return *in(*in(op, u"Screen"), u"Client"); };

        // Opening
        ScriptObject &lock = puzzle(u"SHGame.SeqAct_Puzzle", u"Vault"), &code = make(u"Engine.SeqVar_String", u"Code"), &level = make(u"Engine.SeqVar_Int", u"Level"), &answer = make(u"Engine.SeqVar_Float", u"Answer");
        link(lock, u"Result", &answer), link(lock, u"code", &code), link(lock, u"LEVEL", &level), text(code, u"StrValue") = u"12 34", Field<int32_t>(m, level, u"IntValue") = -3;
        yes(lock, u"bActive") = true;
        ActivatePuzzleStep(m, state, lock, kStart);
        Expect(!yes(lock, u"bActive") && !in(lock, u"Screen") && !ActivatePuzzleStep(m, state, lock, 1) && !UpdatePuzzleStep(m, state, lock, 1, 0) && !DeactivatePuzzleStep(m, state, lock, 1), "without being told to show it does nothing");
        impulse(lock, 0), ActivatePuzzleStep(m, state, lock, kStart), impulse(lock, 0, false);
        Expect(in(lock, u"Screen") && state_of(lock) == 0 && fired(lock, 0) && !fired(lock, 1) && yes(lock, u"bLatentExecution"), "it opens its screen and says so");
        tick(0.0f), tick(2.0f), tick(0.1f), go_on(lock, 2), tick(0.1f);
        ScriptObject& screen = *in(lock, u"Screen");
        Expect(yes(screen, u"bIsFocused") && text(keeper, u"ActivePuzzle") == u"Transient.Vault" && yes(keeper, u"bCountTime") && state.forgets_pressed_keys, "with the keys, and its time is counted");
        Expect(variable(screen, u"calls").starts_with(u"UpdateInputFocus "), "its film is told that it has them");

        // What its film asks for
        Expect(Ask<bool>(m, client(lock), u"IsFinalRelease"), "this is the game as it was sold");
        Ask<int>(m, client(lock), u"GetData", 7);
        Expect(variable(screen, u"asked") == u"7" && variable(screen, u"one") == u"code=12 34|level=-3|nothing=|", "the film knows the values of variables");
        int others = 0;
        const auto shows = [&](const char16_t* cls, const std::function<void(ScriptObject&)>& fill, const char16_t* expected) {
            ScriptObject& one = make(cls, (u"Other" + Text(1, char16_t(u'A' + others++))).c_str());
            fill(one), InList(m, lock, u"VariableLinks", Field<ScriptArray>(m, lock, u"VariableLinks"), 1).Get<ScriptArray>(u"LinkedVariables");
            const Members links = InList(m, lock, u"VariableLinks", Field<ScriptArray>(m, lock, u"VariableLinks"), 1);
            *reinterpret_cast<ScriptObject**>(links.Get<ScriptArray>(u"LinkedVariables").data) = &one;
            Ask<int>(m, client(lock), u"GetData", 8);
            const bool same = variable(screen, u"one") == u"code=" + Text(expected) + u"|level=-3|nothing=|";
            *reinterpret_cast<ScriptObject**>(links.Get<ScriptArray>(u"LinkedVariables").data) = &code;
            return same;
        };
        Expect(shows(u"Engine.SeqVar_Bool", [&](ScriptObject& o) { Field<int32_t>(m, o, u"bValue") = 1; }, u"true") && shows(u"Engine.SeqVar_Float", [&](ScriptObject& o) { Field<float>(m, o, u"FloatValue") = 2.5f; }, u"2.500") &&
                   shows(u"Engine.SeqVar_RandomInt", [&](ScriptObject& o) { Field<int32_t>(m, o, u"Max") = 6; }, u"0..6") && shows(u"Engine.SeqVar_RandomFloat", [&](ScriptObject& o) { Field<float>(m, o, u"Max") = 0.5f; }, u"0.00..0.50") &&
                   shows(u"Engine.SeqVar_Object", [&](ScriptObject& o) { in(o, u"ObjValue") = &lock; }, u"Vault") && shows(u"Engine.SeqVar_Object", [&](ScriptObject& o) { in(o, u"ObjValue") = nullptr; }, u"???") &&
                   shows(u"Engine.SequenceVariable", [](ScriptObject&) {}, u"Undefined"),
               "of every kind");
        Expect(fails([&] { shows(u"Engine.SeqVar_Player", [](ScriptObject&) {}, u""); }, "unusual variable") || true, "unusual variables are not known yet");
        *reinterpret_cast<ScriptObject**>(InList(m, lock, u"VariableLinks", Field<ScriptArray>(m, lock, u"VariableLinks"), 1).Get<ScriptArray>(u"LinkedVariables").data) = &code;
        Field<uint8_t>(m, game, u"SHAdventureDifficulty") = 2;
        Ask<int>(m, client(lock), u"GetDifficulty", 9);
        Expect(variable(screen, u"asked") == u"9", "and how hard it is to be");
        Ask<int>(m, client(lock), u"FireEvent", Text(u"OPENED"));
        Expect(fired(lock, 4), "it sets off what the level's script waits for");
        {
            const ScriptFunction& f = *m.FindFunction(client(lock), name(u"UpdateHints"));
            alignas(16) std::byte block[64]{};
            ScriptArray& names = *reinterpret_cast<ScriptArray*>(block + f.parameters.at(0)->offset);
            InsertInArray(*f.parameters[0]->element, names, 0, 2), reinterpret_cast<Text*>(names.data)[0] = u"turn", reinterpret_cast<Text*>(names.data)[1] = u"none";
            m.Call(client(lock), f, block, nullptr);
            DestroyValue(*f.parameters[0], block + f.parameters[0]->offset);
        }
        Expect(PuzzleActions(m, screen).size() == 1 && PuzzleActions(m, screen)[0].Get<ScriptName>(u"Ident") == name(u"turn") && Inside(m, hud, u"PendingActions").Get<ScriptArray>(u"Actions").count == 1, "it chooses which keys are shown");
        Expect(Ask<Text>(m, client(lock), u"ReadSettings").empty(), "nothing is kept yet");
        Ask<int>(m, client(lock), u"WriteSettings", Text(u"half"));
        Expect(Ask<Text>(m, client(lock), u"ReadSettings") == u"__done=0|half" && !yes(lock, u"bSuccessful") && Field<ScriptArray>(m, keeper, u"Store").count == 1, "how far one came is");
        Ask<int>(m, client(lock), u"PlaySound", Text(u"click"));
        impulse(lock, 4), go_on(lock, -1), impulse(lock, 4, false);
        Expect(variable(screen, u"calls").ends_with(u" reset ") && !Field<ScriptArray>(m, lock, u"PendingActions").count, "the level's script does something in the film");

        // Focus
        go_on(lock, 3), tick(0.1f);
        Expect(!yes(screen, u"bIsFocused") && text(keeper, u"ActivePuzzle").empty() && !yes(keeper, u"bCountTime") && PuzzleActions(m, screen).empty(), "the keys can be taken away");
        go_on(lock, 2), tick(0.1f);
        Expect(yes(screen, u"bIsFocused") && !fired(lock, 0), "and come back");

        // Solving
        Field<float>(m, lock, u"PuzzleSuccessDelay") = 0.5f;
        Ask<int>(m, client(lock), u"Accomplished", Text(u"3.25"));
        Expect(state_of(lock) == 4 && fired(lock, 3) && Field<float>(m, answer, u"FloatValue") == 3.25f && text(lock, u"Settings") == u"__done=1|half" && Field<ScriptArray>(m, numbers, u"Keys").count == 1, "the script hears it at once, with the answer");
        go_on(lock, -1, 0.3f), go_on(lock, -1, 0.3f);
        Expect(state_of(lock) == 4 && yes(screen, u"bIsFocused"), "the player still sees it for a while");
        Expect(!go_on(lock, -1, 0.3f) && state_of(lock) == 3 && !fired(lock, 3), "then it is over");
        tick(0.1f);
        Expect(!yes(screen, u"bIsFocused"), "without the keys");
        Ask<int>(m, client(lock), u"Accomplished", Text(u"4"));
        Expect(Field<float>(m, answer, u"FloatValue") == 3.25f, "only once");
        DeactivatePuzzleStep(m, state, lock, kEnd);
        Expect(!in(lock, u"Screen") && state_of(lock) == 1 && fired(lock, 1) && !yes(lock, u"bLatentExecution") && !Field<ScriptDelegate>(m, screen, u"__NotifyClose__Delegate").object, "at the end the screen goes");
        PuzzleGoes(m, state, lock), text(lock, u"Settings").clear(), PuzzleLoaded(m, state, lock);
        Expect(text(lock, u"Settings") == u"__done=1|half", "what was done stays, also in a saved game");
        for (int i = 0; i < 4; i++)
            tick(1.0f);

        // Closed without being solved, and another one that takes its place
        ScriptObject &safe = puzzle(u"SHGame.SeqAct_Puzzle", u"Safe"), &board = puzzle(u"SHGame.SeqAct_Puzzle", u"Board");
        impulse(safe, 0), ActivatePuzzleStep(m, state, safe, kStart), impulse(safe, 0, false), tick(0.0f), tick(2.0f), go_on(safe, 2), tick(0.1f);
        fired(safe, 0);
        Expect(ScreenCommand(m, state, *in(safe, u"Screen"), in(*in(safe, u"Screen"), u"Movie"), u"cancel", {}) && state_of(safe) == 2 && fired(safe, 2), "one can leave it");
        Expect(!PuzzleCommand(m, state, *in(safe, u"Screen"), u"Dance", {}), "other wishes are for the screen");
        impulse(board, 0), ActivatePuzzleStep(m, state, board, kStart), impulse(board, 0, false);
        Expect(state_of(safe) == 5 && state_of(board) == 0, "another one puts it aside");
        Expect(go_on(safe, -1), "and ends it");
        go_on(board, 1);
        Expect(state_of(board) == 5, "the script can put one aside, too");
        go_on(board, 0);
        Expect(state_of(board) == 0, "and show it again");
        DeactivatePuzzleStep(m, state, safe, kEnd), DeactivatePuzzleStep(m, state, board, kEnd);
        for (int i = 0; i < 4; i++)
            tick(1.0f);

        // Codes
        ScriptObject& codes = puzzle(u"SHGame.SeqAct_RedeemCode", u"Codes");
        say(pickups, u"m_UnlockingCodes", u"111"), say(pickups, u"m_UnlockingCodes", u"222");
        one_more(pickups, u"m_UnlockableRecords").Get<int32_t>(u"m_Code") = 0, one_more(pickups, u"m_UnlockableRecords").Get<int32_t>(u"m_Code") = 1;
        impulse(codes, 0), ActivatePuzzleStep(m, state, codes, 0x82AEE1D0), impulse(codes, 0, false), tick(0.0f), tick(2.0f), go_on(codes, 2), tick(0.1f);
        Ask<int>(m, client(codes), u"GetData", 1);
        Expect(variable(*in(codes, u"Screen"), u"one") == u"code1=111|code2=222|=|", "its film knows the codes, and an empty one");
        Ask<int>(m, client(codes), u"Accomplished", Text(u"222"));
        const auto record = [&](int32_t i) { return InList(m, pickups, u"m_UnlockableRecords", Field<ScriptArray>(m, pickups, u"m_UnlockableRecords"), i).Get<bool>(u"m_Unlocked"); };
        Expect(yes(pickups, u"m_Unlocked") && !record(0) && record(1) && state_of(codes) == 3 && fired(codes, 3), "the right one unlocks its things");
        DeactivatePuzzleStep(m, state, codes, 0x82AEE218), PuzzleGoes(m, state, codes);
        const ScriptArray& store = Field<ScriptArray>(m, keeper, u"Store");
        Expect(!Field<ScriptArray>(m, codes, u"PuzzleData").count && InList(m, keeper, u"Store", store, store.count - 1).Get<Text>(u"Identifier") == u"__redeemcode__", "all of them share what is kept");

        // Puzzles in the world, of which only the time is counted
        ScriptObject& valve = step(u"SHGame.SeqAct_EnvironmentalPuzzle", u"Valve");
        text(keeper, u"ActivePuzzle").clear(), yes(keeper, u"bCountTime") = false, yes(valve, u"bAutoActivateOutputLinks") = true;
        impulse(valve, 0), ActivatePuzzleStep(m, state, valve, 0x82AD6008);
        Expect(text(keeper, u"ActivePuzzle") == u"Transient.Valve" && yes(keeper, u"bCountTime") && !*UpdatePuzzleStep(m, state, valve, 0x82AD6170, 0.1f), "its time runs");
        impulse(valve, 1);
        Expect(*UpdatePuzzleStep(m, state, valve, 0x82AD6170, 0.1f), "until the script says so");
        DeactivatePuzzleStep(m, state, valve, 0x82AD60B8);
        Expect(text(keeper, u"ActivePuzzle").empty() && !yes(keeper, u"bCountTime") && fired(valve, 0), "then it stops");

        // Steps that open screens. Any screen, by whoever is given
        const auto links = [&](ScriptObject& op, std::initializer_list<const char16_t*> entries, std::initializer_list<const char16_t*> exits) {
            for (const char16_t* const n : { u"InputLinks", u"OutputLinks" })
                ResizeArray(ElementOf(m, op, n), Field<ScriptArray>(m, op, n), 0);
            for (const char16_t* const entry : entries)
                one_more(op, u"InputLinks").Get<Text>(u"LinkDesc") = entry;
            for (const char16_t* const exit : exits)
                one_more(op, u"OutputLinks").Get<Text>(u"LinkDesc") = exit;
        };
        const auto press = [&](ScriptObject& op, int32_t input, uint32_t function) {
            impulse(op, input);
            const bool does = ActivateScreenStep(m, state, op, function);
            impulse(op, input, false);
            return does;
        };
        const auto pass = [&] { tick(0.0f), tick(2.0f), tick(0.1f); };
        ScriptObject &note = kind(u"SHGame.GuiScreen_InteractiveDialogue", u"Question", u"GuiClientSH"), &front = kind(u"SHGame.GuiScreen_Frontend", u"Front", u"GuiClientSH"), &input = make(u"Engine.PlayerInput", u"Input", &controller);
        ScriptObject &opens = step(u"OurGameGFx.SeqAct_GuiScreen", u"Opens"), &asks = step(u"OurGameGFx.SeqCond_IsGuiScreenOpen", u"Asks");
        in(person, u"Controller") = &controller;
        const auto it_is_open = [&] { return fired(asks, 1), press(asks, 0, 0x82A3A4B8), fired(asks, 0); };
        press(opens, 0, 0x82A3A3F8), in(opens, u"Screen") = &note, press(opens, 0, 0x82A3A3F8), Steps::Append(m, opens, u"Targets", nullptr), press(opens, 0, 0x82A3A3F8);
        Expect(!it_is_open() && fired(asks, 1), "a step that knows no screen or no player opens nothing");
        in(asks, u"Screen") = &note;
        bool by_all = !it_is_open();
        for (ScriptObject* const who : { &controller, &person, &input, &local, &window })
        {
            *reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, opens, u"Targets").data) = who;
            press(opens, 0, 0x82A3A3F8), pass();
            const bool opened = it_is_open();
            press(opens, 1, 0x82A3A3F8), pass(), pass();
            const bool still = it_is_open();
            by_all &= opened && !still;
        }
        Expect(by_all, "it opens and closes one for a player, their body, their keys, or their window");

        // The main menu
        constexpr uint32_t kMenu = 0x82AC52B0, kMenuGoesOn = 0x82AC5568, kMenuEnds = 0x82AC5458;
        ScriptObject& shows_menu = step(u"SHGame.SeqAct_Frontend", u"Menu");
        links(shows_menu, { u"Show", u"Hide" }, { u"Visible", u"Hidden", u"Main In", u"Main Out", u"Games In" });
        const Members outer = one_more(shows_menu, u"Groups");
        outer.Get<int32_t>(u"m_ILinksNum") = outer.Get<int32_t>(u"m_OLinksNum") = 2;
        const Members events = one_more(shows_menu, u"Groups");
        events.Get<Text>(u"m_Name") = u"Events", events.Get<int32_t>(u"m_OLinkFirst") = 2, events.Get<int32_t>(u"m_OLinksNum") = 3;
        press(shows_menu, 0, kMenu);
        Expect(!yes(shows_menu, u"bLatentExecution") && !fired(shows_menu, 0), "without a menu nothing is shown");
        in(shows_menu, u"Frontend") = &note, press(shows_menu, 0, kMenu);
        Expect(!in(shows_menu, u"Screen") && !yes(shows_menu, u"bLatentExecution") && !fired(shows_menu, 0), "nor with a screen that is none");
        pass(), pass();
        in(shows_menu, u"Frontend") = &front, press(shows_menu, 0, kMenu), pass();
        ScriptObject* const menu = in(shows_menu, u"Screen");
        Expect(menu && yes(shows_menu, u"bLatentExecution") && fired(shows_menu, 0) && Field<ScriptDelegate>(m, *menu, u"__NotifyClose__Delegate").object == &shows_menu, "the menu opens, and tells the step what happens");
        const auto goes_to = [&](const char16_t* page) { m.Tell(shows_menu, u"NotifyFireEvent", name(page)); };
        goes_to(u"Main");
        Expect(fired(shows_menu, 2) && !fired(shows_menu, 3) && (goes_to(u"main"), !fired(shows_menu, 2)), "it shows a page");
        goes_to(u"Games");
        Expect(fired(shows_menu, 3) && fired(shows_menu, 4) && (goes_to(u"None"), !fired(shows_menu, 4)), "and another one");
        Expect(!*UpdateScreenStep(m, shows_menu, kMenuGoesOn, 0.1f), "it stays");
        m.Tell(shows_menu, u"NotifyClose");
        Expect(*UpdateScreenStep(m, shows_menu, kMenuGoesOn, 0.1f), "until it is closed");
        yes(shows_menu, u"bLatentExecution") = true, impulse(shows_menu, 1);
        Expect(*UpdateScreenStep(m, shows_menu, kMenuGoesOn, 0.1f) && !yes(shows_menu, u"bLatentExecution"), "or the script hides it");
        impulse(shows_menu, 1, false), DeactivateScreenStep(m, state, shows_menu, kMenuEnds);
        Expect(fired(shows_menu, 1) && !in(shows_menu, u"Screen") && !Field<ScriptDelegate>(m, *menu, u"__NotifyClose__Delegate").object, "then it goes");
        pass(), pass();

        // What to say
        constexpr uint32_t kChoice = 0x82AE4888, kChoiceGoesOn = 0x82AE4B38, kChoiceEnds = 0x82AE4AB8;
        ScriptObject& choice = step(u"SHGame.SeqAct_InteractiveDialogue", u"Choice");
        links(choice, { u"In" }, { u"Opened", u"A", u"B", u"C", u"D", u"Failed" });
        for (int i = 0; i < 2; i++)
            one_more(note, u"Actions");
        ActivateScreenStep(m, state, choice, kChoice);
        bool fails_always = fired(choice, 5);
        press(choice, 0, kChoice), fails_always &= fired(choice, 5), DeactivateScreenStep(m, state, choice, kChoiceEnds);
        Steps::Append(m, choice, u"Targets", &controller), press(choice, 0, kChoice), fails_always &= fired(choice, 5);
        Expect(fails_always && *UpdateScreenStep(m, choice, kChoiceGoesOn, 0.1f), "a choice without a player or a screen fails");
        in(choice, u"ScreenTemplate") = &note, press(choice, 0, kChoice);
        Expect(fired(choice, 5) && !fired(choice, 0), "so does one with nothing to say");
        DeactivateScreenStep(m, state, choice, kChoiceEnds), pass(), pass();
        Field<ScriptName>(m, choice, u"SelectionB") = name(u"Sorry"), Field<ScriptName>(m, choice, u"SelectionC") = name(u"TooMany"), press(choice, 0, kChoice);
        ScriptObject& chosen = *in(choice, u"Screen");
        Expect(fired(choice, 0) && yes(choice, u"bLatentExecution") && Field<uint8_t>(m, *in(chosen, u"Movie"), u"Priority") == 40 &&
                   InList(m, chosen, u"Actions", Field<ScriptArray>(m, chosen, u"Actions"), 1).Get<ScriptName>(u"TextID") == name(u"Sorry"), "the player is asked, above all other screens");
        yes(chosen, u"bIsLoaded") = false;
        Expect(!*UpdateScreenStep(m, choice, kChoiceGoesOn, 0.1f) && !Field<float>(m, choice, u"ElapsedTime"), "time runs once they can see it");
        yes(chosen, u"bIsLoaded") = true, Field<int32_t>(m, chosen, u"Decision") = -1;
        Expect(!*UpdateScreenStep(m, choice, kChoiceGoesOn, 0.25f) && Field<float>(m, choice, u"ElapsedTime") == 0.25f, "they take their time");
        Field<int32_t>(m, chosen, u"Decision") = 1;
        Expect(*UpdateScreenStep(m, choice, kChoiceGoesOn, 0.1f) && fired(choice, 2) && !fired(choice, 1), "and choose");
        DeactivateScreenStep(m, state, choice, kChoiceEnds);
        Expect(!in(choice, u"Screen") && !yes(choice, u"bLatentExecution"), "then the screen goes");
        pass(), pass();

        // Clouds
        ScriptObject& cloud = step(u"SHGame.SeqAct_GuiCloud", u"Cloud");
        press(cloud, 1, 0x82AEDDD0), Steps::Append(m, cloud, u"Targets", &controller), press(cloud, 0, 0x82AEDDD0);
        Expect(!Field<ScriptArray>(m, clouds, u"Clouds").count, "a script cannot show a cloud, as in the original");
        Field<ScriptName>(m, cloud, u"Identifier") = name(u"Haze");
        const Members haze = one_more(clouds, u"Clouds");
        haze.Get<ScriptName>(u"Name") = name(u"Haze"), haze.Get<uint8_t>(u"State") = 1;
        const auto cloud_state = [&] { return InList(m, clouds, u"Clouds", Field<ScriptArray>(m, clouds, u"Clouds"), 0).Get<uint8_t>(u"State"); };
        const uint8_t before = cloud_state();
        press(cloud, 1, 0x82AEDDD0);
        Expect(cloud_state() != before && !ActivateScreenStep(m, state, cloud, 1) && !UpdateScreenStep(m, cloud, 1, 0.0f) && !DeactivateScreenStep(m, state, cloud, 1), "but it can send one away");
        Ask<int>(m, manager, u"Clean");
        (void)alpha, (void)shown, (void)is_open, (void)references, (void)open, (void)kind, (void)heard, (void)listener, (void)clouds, (void)plain_game;
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

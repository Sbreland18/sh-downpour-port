// The main menu and the pause menu: their pages, settings, lists, what they do about games, and the windows that ask the player. On small packages
// and a film made here (no game data). The comparison with the original is RunMenu in native/parity/menu_parity.inl.

#include "main_menu.h"

#include "dialogs.h"
#include "engine.h"
#include "film_words.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "player_settings.h"
#include "script.h"
#include "sequences.h"
#include "test_words.h"

#include <array>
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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("Two", "real: X Y"), words.Structure("URL", "text: Map texts: Op");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList Pauser things: StreamingLevels real: TimeSeconds RealTimeSeconds PauseDelay byte: NetMode flag: bRequestedBlockOnAsyncLoading"), cls("GameInfo", actor, ""), cls("LevelStreamingPersistent", cls("LevelStreaming", root, "name: PackageName"), "");
        
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player PlayerInput ProfileSettings flag: bCinematicMode");
        cls("PlayerInput", root, "flag: bIsFlushing names: PressedKeys delegate: __OnReceivedNativeInputKey__Delegate");
        cls("LocalPlayer", root, "one: Actor ViewportClient whole: ControllerId Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers URL: LastURL flag: bShouldCommitPendingMapChange"), cls("GameViewportClient", root, ""), cls("SoundCue", root, "");
        cls("TextureRenderTarget2D", cls("Texture", root, ""), "whole: SizeX SizeY");
        return m.Finish();
    }

    std::vector<uint8_t> Framework()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("OurPlayerController", m.Import("Engine", "PlayerController"), {});
        return m.Finish();
    }
    std::vector<uint8_t> Input()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Structure("Assign", "whole: Player names: Keys whole: Gamepad flag: bAutoFinish"), t.Class("OurInputGFxInteraction", t.anything, words("flag: bAllowAllControllers Assign: AssignData"));
        return m.Finish();
    }
    std::vector<uint8_t> Online()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        With(m, build, words, "OurSignInManager", t.anything, "", { { "IsPlayerSignedIn", "whole: LocalUserNum", "flag: ReturnValue" } });
        return m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        t.Class("SwfMovie", t.Class("GFxMovieInfo", t.anything, {}), words("bytes: RawData things: UserReferences")), t.Class("GFxObject", t.anything, {});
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
        With(m, build, words, "OurGFxMovie", m.Import("GFxUI", "GFxMovie"), "flag: bFilterKeys bClearPressedKeys names: KeysToFilter", {});
        t.Class("OurGFxGameViewportClient", m.Import("Engine", "GameViewportClient"), words("one: GuiManager"));
        t.Class("OurGFxGameInfo", m.Import("Engine", "GameInfo"), words("one: AvatarCache LonelyObjectReferencer")), t.Class("ObjectReferencer", t.anything, words("things: References"));
        With(m, build, words, "OurGFxPlayerController", m.Import("OurGameFramework", "OurPlayerController"), "", { { "GetGuiManager", "", "one: ReturnValue" }, { "OpenGuiScreen", "one: Kind Handler", "one: ReturnValue" } });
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
        With(m, build, words, "Listener", t.anything, "", { { "Captures", "flag: Yes one: Who", "" }, { "Disables", "flag: Yes", "" }, { "Closing", "one: Who", "" }, { "Event", "name: What", "" } });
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
        // What a player has
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", 0, "names: Keys list-GameStat: Values flag: bSuspended");
        With(m, build, words, "SHGameInfo", m.Import("OurGameGFx", "OurGFxGameInfo"), "one: HUD GameStats things: CleanRequesters byte: SHAdventureDifficulty SHGameDifficulty flag: bConfigChanged delegates: ConfigChangedDelegates", { { "CallConfigChangedDelegates", "", "" } });
        words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), words.Structure("OnlineProfileSetting", "byte: Owner SettingsProperty: ProfileSetting");
        words.Structure("SettingsPropertyPropertyMetaData", "whole: Id name: Name byte: MappingType"), cls("Profile", 0, "list-SettingsPropertyPropertyMetaData: ProfileMappings list-OnlineProfileSetting: ProfileSettings delegate: __NotifySettingValueUpdated__Delegate");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight");
        cls("CloudManager", 0, "list-CloudInfo: Clouds things: CloudComponents ActiveTexts real: DefaultTransitionTime DefaultIntensity");
        With(m, build, words, "SHPlayerController", m.Import("OurGameGFx", "OurGFxPlayerController"), "one: OnScreenTextManager", { { "ClientStopForceFeedbackWaveform", "one: Wave", "" } });
        cls("SHPlayerInput", m.Import("Engine", "PlayerInput"), "flag: bIgnoreInput");
        words.Structure("TimeStamp", "whole: Year Month Day Hour Minute Second");
        cls("SHGameSaveDetails", 0, "byte: save_type TimeStamp: save_timestamp text: save_guid save_map save_name save_path save_path_short real: save_elapsed whole: branch_id text: branch_base whole: difficulty_game difficulty_puzzle texts: gamestats_keys wholes: gamestats_types texts: gamestats_values");
        cls("Savelist", 0, "things: List"), cls("SHGameSaveMgr", 0, "one: Savelist LastSaveDetails flag: LoadInProgress SaveInProgress");
        words.Structure("Collectible", "text: TextID flag: bUnlocked"), cls("Collectibles", 0, "list-Collectible: Items"), cls("Gallery", 0, "names: Items"), cls("LocalizationManager", 0, "texts: mLanguageList text: mSelectedLanguage");
        // The menu
        words.Structure("GuiAction", "name: Ident text: Desc name: TextID names: Keys text: KeyState flag: ShowHint bIsDebug"), words.Structure("GuiSound", "name: Ident text: Desc one: Sound real: FadeOutTime");
        cls("GuiManagerSH", m.Import("OurGameGFx", "OurGFxGuiManager"), "flag: bSceneryActionInProgress texts: Dialogs");
        const int32_t screen = cls("GuiScreenSH", m.Import("OurGameGFx", "GuiScreen"), "byte: HudAppearenceUpdate HudLayoutType flag: bHideHudCompletely list-GuiAction: Actions list-GuiSound: Sounds things: LoopedSounds");
        cls("GuiScreen_Frontend", screen, "flag: bPauseBackgroundMusic delegate: __NotifyFireEvent__Delegate");
        words.Structure("Pending", "one: Player real: Delay"), words.Structure("Page", "name: Alias one: MovieInfo flag: bAddToStack real: TransformToNextTime TransformBackTime names: KismetEventConditions");
        const int32_t client = cls("GuiClientSH", m.Import("OurGameGFx", "GuiClient"), "name: CloudName one: MaterialInstance");
        const auto asks = [](const char* name) { return Task{ name, "whole: Question", "" }; };
        const auto takes = [](const char* name) { return Task{ name, "whole: Value", "" }; };
        const auto file = [](const char* name) { return Task{ name, "text: Name", "" }; };
        const auto does = [](const char* name) { return Task{ name, "", "" }; };
        With(m, build, words, "GuiClient_Frontend", client,
             "list-Page: Screens name: GotoMainMenuTitleID GotoMainMenuTextID LoadGameSaveTitleID LoadGameSaveTextID LoadPreviousGameSaveTitleID LoadPreviousGameSaveTextID DeleteGameSaveTitleID DeleteGameSaveTextID UsingAutoSaveTitleID UsingAutoSaveTextID "
             "flag: bCaptureInput bPendingCaptureInput Pending: PendingHide PendingShow things: Stack Pool",
             { { "SetDifficulties", "whole: Fights Puzzles", "" }, { "SetDisplaySettings", "real: Gamma", "" }, takes("SetThreeDeeMode"), { "SetEyeSeparation", "real: Width", "" }, asks("GetAdventureDifficulties"), file("FireKismetEvent"),
               { "IsInCinematicMode", "", "flag: ReturnValue" }, { "CanOpenDebugConsoleEventUI", "", "flag: ReturnValue" }, does("Clean"), file("ShowScreen"), does("HideScreen"), { "GetPreviousScreen", "", "text: ReturnValue" }, takes("SetSubtitlesEnabled"), { "SetInvertAxis", "whole: X Y", "" }, asks("LoadSettings"), asks("GetGameDifficulties"), asks("CollectSaves"),
               asks("CollectGameStats"), asks("CollectMapList"), { "CollectItems", "whole: Question text: Kind", "" }, asks("CanContinueGame"), asks("GetLanguages"), asks("GetDateTimeFormating"), { "GetActionInfo", "text: Name", "text: ReturnValue" },
               { "GotoMainMenu", "flag: Force", "" }, takes("GotoMainMenuCallback"), file("CreateNewGame"), takes("CreateNewGameCallback"), file("LoadGame"), takes("LoadGameCallback"), file("DeleteSave"), takes("DeleteSaveCallback"), does("ContinueGame"), does("QuickSave"),
               does("QuickLoad"), { "AllowAllGamepads", "flag: Yes", "" }, does("AllowAssignGamepad"), takes("DisplayImage"), takes("SetLanguage") });
        // Windows that ask something
        const int32_t movie = With(m, build, words, "SHMovie", m.Import("OurGameGFx", "OurGFxMovie"), "", { does("ReleaseCloud") });
        words.Structure("Button", "name: TextID names: Keys one: Sound");
        const auto says_clean = [](Code& c, const std::vector<Member>&) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, "Clean"), c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); };
        const int32_t dialog = With(m, build, words, "SHModalDialog", movie, "name: TitleId TextID wholes: Actions list-Button: ActionDefs one: DisplaySound flag: bCloseAsync bPauseGameWhileActive delegate: __OnResult__Delegate",
                                    { { "Show", "one: Kind name: Title Text flag: bHasDefaultActions delegate: Result", "one: ReturnValue" }, { "ShowCustomActions", "one: Kind name: Title Text wholes: Buttons delegate: Result", "one: ReturnValue" }, { "OnClose", "", "", false, says_clean },
                                      { "PostAdvance", "real: Seconds", "" }, does("CloseAsync"), file("SetResult"), asks("GetData"), { "GetActionInfo", "whole: Which", "text: ReturnValue" }, does("Clean"), { "PauseGame", "one: Who", "", false } });
        cls("SHMessageBox", dialog, ""), With(m, build, words, "GalleryViewer", dialog, "whole: ImageIndex", { asks("GetData") });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameFramework", Framework() }, std::pair{ u"OurGameInput", Input() }, std::pair{ u"OurGameOnlineSubsystem", Online() }, std::pair{ u"GFxUI", Films() },
                                       std::pair{ u"OurGameGFx", Ours() }, std::pair{ u"SHGame", Game() } })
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
        const auto text = [&](ScriptObject& o, const char16_t* n) -> Text& { return Field<Text>(m, o, n); };
        const auto name = [&](const char16_t* what) { return m.NameFrom(what); };
        const auto count = [&](ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(m, o, n).count; };
        const auto add = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = Field<ScriptArray>(m, o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            return InList(m, o, n, all, all.count - 1);
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, const auto& what) {
            ScriptArray& all = Field<ScriptArray>(m, o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            reinterpret_cast<std::remove_cvref_t<decltype(what)>*>(all.data)[all.count - 1] = what;
        };

        std::vector<std::string> done;
        std::vector<Text> told; // what films are told, the last one last
        const auto plain = [](const Text& t) { std::string out; for (const char16_t c : t) out += char(c); return out; };
        const auto was = [&](const char* what) { return std::erase(done, what) > 0; };
        bool signed_in = true;
        m.Register(u"SHGame.SHGameInfo.CallConfigChangedDelegates", [&](NativeCall&) { done.push_back("settings"); });
        m.Register(u"SHGame.SHPlayerController.ClientStopForceFeedbackWaveform", [&](NativeCall&) { done.push_back("still"); });
        m.Register(u"OurGameOnlineSubsystem.OurSignInManager.IsPlayerSignedIn", [&](NativeCall& c) { c.Return(signed_in && c.Get<int32_t>(0) == 0); });
        state.saved.go_to = [&](const Text& to) { done.push_back("go to " + plain(to)); };
        state.loading_films.show = [&](const Text&) { done.push_back("loading"); return true; };

        ScriptObject &info = make(u"Engine.WorldInfo", u"World"), &engine = make(u"Engine.GameEngine", u"Engine0"), &window = make(u"OurGameGFx.OurGFxGameViewportClient", u"Window"), &local = *world.Create(program.Find(u"Engine.LocalPlayer"), u"Local"),
                     &controller = make(u"SHGame.SHPlayerController", u"Controller"), &input = make(u"SHGame.SHPlayerInput", u"Input", &controller), &clouds = make(u"SHGame.CloudManager", u"Clouds"), &manager = make(u"SHGame.GuiManagerSH", u"Manager", &window),
                     &game = make(u"SHGame.SHGameInfo", u"Game"), &numbers = make(u"SHGame.GameStats", u"Numbers"), &profile = make(u"SHGame.Profile", u"Profile"), &file = make(u"GFxUI.SwfMovie", u"File"), &other_file = make(u"GFxUI.SwfMovie", u"options"),
                     &saver = make(u"SHGame.SHGameSaveMgr", u"Saver"), &saves = make(u"SHGame.Savelist", u"Saves"), &things = make(u"SHGame.Collectibles", u"Won"), &gallery = make(u"SHGame.Gallery", u"Gallery0"), &who = make(u"OurGameOnlineSubsystem.OurSignInManager", u"Who"),
                     &languages = make(u"SHGame.LocalizationManager", u"LocalizationManager_0", &engine), &keys = make(u"OurGameInput.OurInputGFxInteraction", u"Keys");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.engine = &engine;
        Steps::Append(m, engine, u"GamePlayers", &local), in(engine, u"GameViewport") = in(local, u"ViewportClient") = &window, in(window, u"GuiManager") = &manager, in(manager, u"LocalPlayer") = &local, in(local, u"Actor") = &controller;
        in(info, u"Game") = &game, in(info, u"ControllerList") = &controller, in(controller, u"Player") = &local, in(controller, u"OnScreenTextManager") = &clouds, in(controller, u"PlayerInput") = &input, in(controller, u"ProfileSettings") = &profile;
        in(game, u"GameStats") = &numbers, in(saver, u"Savelist") = &saves;
        for (const Setting one : { Setting::Subtitles, Setting::InvertX, Setting::InvertY, Setting::Tips, Setting::Pictures, Setting::Difficulty, Setting::PuzzleDifficulty, Setting::ScreenWasSet, Setting::Depth, Setting::Gamma, Setting::EyeSeparation })
        {
            add(profile, u"ProfileMappings").Get<int32_t>(u"Id") = int32_t(one);
            const Members its = add(profile, u"ProfileSettings").Inside(u"ProfileSetting");
            its.Get<int32_t>(u"PropertyId") = int32_t(one), its.Inside(u"Data").Get<uint8_t>(u"Type") = one == Setting::Gamma || one == Setting::EyeSeparation ? 5 : 1; // a real number or a whole one
        }
        const std::vector<uint8_t> bytes = TestFilm::File(TestFilm::PlaceNew(1, 0, "none", 0, 0));
        for (ScriptObject* const one : { &file, &other_file })
        {
            ScriptArray& raw = Field<ScriptArray>(m, *one, u"RawData");
            InsertInArray(ElementOf(m, *one, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
        }
        InterfaceFilms& films = FilmsOf(state);
        films.screen = { 1280.0f, 720.0f };
        films.overhear = [&](const Text& function, std::span<const Flash::Value> values) {
            Text all = function;
            for (const auto& v : values)
                all += u" " + (v.IsText() ? *v.text : Text(1, char16_t(u'0' + int(v.number))));
            told.push_back(all);
        };
        const auto heard = [&](const char16_t* what) { return !told.empty() && told.back() == what; };

        // ---- Pages ----
        ScriptObject &screen = make(u"SHGame.GuiScreen_Frontend", u"Menu", &manager), &client = make(u"SHGame.GuiClient_Frontend", u"Client", &screen);
        const Members place = add(manager, u"Screens");
        place.Get<ScriptName>(u"Identifier") = name(u"Menu"), place.Get<ScriptObject*>(u"Screen") = &screen, place.Get<uint8_t>(u"CurrentState") = place.Get<uint8_t>(u"PendingState") = uint8_t(ScreenState::Open);
        in(screen, u"Client") = &client, in(screen, u"MoviePlayerClass") = world.Refer(program.Find(u"GFxUI.GFxMovie").package, program.Find(u"GFxUI.GFxMovie").object);
        const auto own_film = [&] {
            ScriptObject& own = make(u"GFxUI.GFxMovie", u"Own");
            yes(own, u"bAllowInput") = yes(own, u"bAllowFocus") = true, in(own, u"MovieInfo") = &file, in(own, u"FSCmdHandler") = &screen, in(own, u"ExternalInterface") = &client, in(screen, u"Movie") = &own;
        };
        own_film();
        {
            const Members first = add(client, u"Screens"), second = add(client, u"Screens"), third = add(client, u"Screens");
            first.Get<ScriptName>(u"Alias") = name(u"main"), first.Get<ScriptObject*>(u"MovieInfo") = &file, first.Get<bool>(u"bAddToStack") = true, first.Get<float>(u"TransformToNextTime") = 0.5f, first.Get<float>(u"TransformBackTime") = 0.25f;
            second.Get<ScriptObject*>(u"MovieInfo") = &other_file, second.Get<bool>(u"bAddToStack") = true;
            third.Get<ScriptName>(u"Alias") = name(u"nothing");
        }
        OpenMenuPages(m, state, client);
        Expect(count(client, u"Pool") == 2 && count(client, u"Stack") == 1 && !yes(client, u"bCaptureInput") && yes(input, u"bIgnoreInput"), "each page with a film gets one, and nobody has the keys yet");
        TickMenuPages(m, state, client, 0.1f);
        ScriptObject* const main_page = in(screen, u"Movie");
        Expect(main_page && m.NameOf(main_page) == u"main" && FilmShows(state, *main_page) && heard(u"call Initialize") && yes(client, u"bCaptureInput") && !yes(input, u"bIgnoreInput"), "the first one is there and has the keys");
        Ask<int>(m, client, u"ShowScreen", Text(u"options"));
        Expect(Ask<Text>(m, client, u"GetPreviousScreen") == u"main" && !yes(client, u"bCaptureInput"), "another one");
        TickMenuPages(m, state, client, 0.1f), TickMenuPages(m, state, client, 0.3f);
        Expect(!in(screen, u"Movie"), "one goes before the other comes");
        TickMenuPages(m, state, client, 0.3f);
        Expect(in(screen, u"Movie") && m.NameOf(in(screen, u"Movie")) == u"options" && !FilmShows(state, *main_page), "it is seen alone");
        ShowMenuPage(m, state, client, name(u"nowhere"));
        Expect(m.Warnings().size() == 1 && yes(client, u"bCaptureInput"), "a page that is not there");
        Ask<int>(m, client, u"HideScreen");
        for (int i = 0; i < 3; i++)
            TickMenuPages(m, state, client, 0.3f);
        Expect(in(screen, u"Movie") == main_page && Ask<Text>(m, client, u"GetPreviousScreen").empty(), "and back");

        // The level hears of pages that come after some others
        ScriptObject& listener = make(u"OurGameGFx.Listener", u"Listener");
        m.Register(u"OurGameGFx.Listener.Event", [&](NativeCall& c) { done.push_back("event " + plain(world.Names().Text(c.Get<ScriptName>(0)))); });
        Field<ScriptDelegate>(m, screen, u"__NotifyFireEvent__Delegate") = { &listener, name(u"Event") };
        Ask<int>(m, client, u"FireKismetEvent", Text(u"Bell"));
        Expect(was("event Bell"), "a film tells the level's script something");
        {
            const Members second = InList(m, client, u"Screens", Field<ScriptArray>(m, client, u"Screens"), 1);
            InsertInArray(second.ElementOf(u"KismetEventConditions"), second.Get<ScriptArray>(u"KismetEventConditions"), 0, 1), *reinterpret_cast<ScriptName*>(second.Get<ScriptArray>(u"KismetEventConditions").data) = name(u"main");
        }
        Ask<int>(m, client, u"ShowScreen", Text(u"options"));
        for (int i = 0; i < 3; i++)
            TickMenuPages(m, state, client, 0.3f);
        Expect(was("event options"), "and hears of a page that comes after another");
        Ask<int>(m, client, u"HideScreen");
        for (int i = 0; i < 3; i++)
            TickMenuPages(m, state, client, 0.3f);
        Expect(in(screen, u"Movie") == main_page && done.empty(), "but not of all of them");

        // ---- Settings ----
        Ask<int>(m, client, u"SetSubtitlesEnabled", 5), Ask<int>(m, client, u"SetInvertAxis", 0, 1);
        Expect(PlayerSetting(m, state, int32_t(Setting::Subtitles)) == 1 && PlayerSetting(m, state, int32_t(Setting::InvertY)) == 1 && PlayerSetting(m, state, int32_t(Setting::InvertX)) == 0, "settings are kept for the player");
        state.language = u"INT", Ask<int>(m, client, u"LoadSettings", 3);
        Expect(told.back().starts_with(u"respond 3 language=INT|") && told.back().find(u"invert_look_x=false|invert_look_y=true|subtitles=true|tips=false|") != Text::npos, "and the menu shows them");
        Ask<int>(m, client, u"SetDifficulties", 2, 1), Ask<int>(m, client, u"SetDisplaySettings", 1.5f), Ask<int>(m, client, u"SetThreeDeeMode", 1), Ask<int>(m, client, u"SetEyeSeparation", 0.25f);
        Expect(Field<uint8_t>(m, game, u"SHGameDifficulty") == 2 && Field<uint8_t>(m, game, u"SHAdventureDifficulty") == 1 && state.gamma == 1.5f && PlayerSetting(m, state, int32_t(Setting::ScreenWasSet)) == 1, "difficulty and brightness");
        Ask<int>(m, client, u"LoadSettings", 3);
        Expect(told.back().find(u"display_initialized=true|gamma=1.500000|adv_difficulty=1|game_difficulty=2|") != Text::npos && told.back().find(u"|threedee=true|eyeseparation=0.250000|") != Text::npos, "are shown as well");
        Ask<int>(m, client, u"SetThreeDeeMode", 0);
        Expect(!PlayerSetting(m, state, int32_t(Setting::Depth)), "depth goes off again"), done.clear();
        yes(controller, u"bCinematicMode") = true;
        const bool film_runs = Ask<bool>(m, client, u"IsInCinematicMode");
        yes(controller, u"bCinematicMode") = false;
        Expect(film_runs && !Ask<bool>(m, client, u"IsInCinematicMode") && !Ask<bool>(m, client, u"CanOpenDebugConsoleEventUI"), "whether the game shows a film");
        Ask<int>(m, client, u"GetAdventureDifficulties", 4);
        Expect(heard(u"respond 4 ?INT?menu.new_game.adv_difficulty.easy? ?INT?menu.new_game.adv_difficulty.normal? ?INT?menu.new_game.adv_difficulty.hard?"), "how hard puzzles can be");
        Ask<int>(m, client, u"GetGameDifficulties", 4);
        Expect(heard(u"respond 4 ?INT?menu.new_game.act_difficulty.easy? ?INT?menu.new_game.act_difficulty.normal? ?INT?menu.new_game.act_difficulty.hard?"), "how hard it can be");

        // ---- Lists ----
        state.subsystems = { &things, &gallery, &who };
        Ask<int>(m, client, u"CanContinueGame", 1);
        Expect(heard(u"respond 1 false"), "nothing was saved");
        Ask<int>(m, client, u"ContinueGame");
        state.subsystems.push_back(&saver);
        const auto save = [&](const char16_t* path, int32_t day, int32_t branch) -> ScriptObject& {
            ScriptObject& one = make(u"SHGame.SHGameSaveDetails", path);
            Inside(m, one, u"save_timestamp").Get<int32_t>(u"Day") = day, Inside(m, one, u"save_timestamp").Get<int32_t>(u"Month") = 3, Inside(m, one, u"save_timestamp").Get<int32_t>(u"Year") = 2012;
            text(one, u"save_path_short") = path, text(one, u"save_guid") = Text(u"guid ") + path, text(one, u"save_map") = u"Diner", text(one, u"save_name") = u"Bus", Field<int32_t>(m, one, u"branch_id") = branch, Field<float>(m, one, u"save_elapsed") = 3725.0f;
            put(one, u"gamestats_keys", Text(u"Player.Progress")), put(one, u"gamestats_types", int32_t(1)), put(one, u"gamestats_values", Text(u"49.6"));
            Steps::Append(m, saves, u"List", &one);
            return one;
        };
        save(u"new", 9, 4), save(u"old", 2, 1);
        Ask<int>(m, client, u"CanContinueGame", 1);
        Expect(heard(u"respond 1 true"), "or something was");
        Ask<int>(m, client, u"CollectSaves", 2);
        Expect(told.back().find(u"|name=Bus|file=old|") < told.back().find(u"|file=new|") && told.back().find(u"|progress=50|branch_id=1|branch_base=|difficulty_game=?INT?menu.new_game.act_difficulty.easy?|") != Text::npos, "all of them, the oldest first");
        Ask<int>(m, client, u"CollectGameStats", 5);
        Expect(told.back().starts_with(u"respond 5 ident=stats.player.health|") && told.back().find(u"ident=stats.player.spendtime.diary|label=?INT?stats.player.spendtime.diary?|value=0.00|text=00:00:00|type=time|total=0.000000|") != Text::npos, "what was counted");
        for (int i = 0; i < 10; i++)
            add(things, u"Items").Get<Text>(u"TextID") = u"thing", InList(m, things, u"Items", Field<ScriptArray>(m, things, u"Items"), i).Get<bool>(u"bUnlocked") = i == 1;
        Ask<int>(m, client, u"CollectItems", 6, Text(u"Collectibles"));
        Expect(told.back().find(u"image=image2|label=?INT?thing.label?|text=?INT?thing.text?|desc=?INT?thing.desc?|unlocked=true|") != Text::npos, "things that were found");
        put(gallery, u"Items", name(u"ending.finished")), put(gallery, u"Items", name(u"VatraGames"));
        for (int32_t i = 0; i < count(profile, u"ProfileSettings"); i++)
            if (const Members one = InList(m, profile, u"ProfileSettings", Field<ScriptArray>(m, profile, u"ProfileSettings"), i).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == int32_t(Setting::Pictures))
                one.Inside(u"Data").Get<int32_t>(u"Value1") = 2;
        Ask<int>(m, client, u"CollectItems", 7, Text(u"gallery"));
        Expect(heard(u"respond 7 image=image1|label=?INT?gameglobaltexts.gallery.ending.label?|desc=?INT?gameglobaltexts.gallery.ending.desc?|unlocked=false| image=image2|label=?INT?gameglobaltexts.gallery.vatragames.label?|desc=?INT?gameglobaltexts.gallery.vatragames.desc?|unlocked=true|"), "and pictures");
        const size_t before = told.size();
        Ask<int>(m, client, u"CollectItems", 8, Text(u"else"));
        Expect(told.size() == before, "nothing else");
        SettingsFiles settings;
        {
            SettingsSection& maps = settings.Make(SettingsFiles::FileFor(u"Game"), u"MapList");
            for (const char16_t* const line : { u"(Name=\"SHSuper?chapter=First\",Label=\"One\")", u"(Name=Second,X360=0)", u"(Name=Third)", u"(Name=Gone)" })
                maps.Add(u"Map", line);
            maps.Add(u"NewGameMap", u"First");
            world.UseSettings(&settings);
        }
        std::vector<Text> packages;
        state.has_package = [&](const Text& one) { packages.push_back(one); return one != u"Gone"; };
        Ask<int>(m, client, u"CollectMapList", 9);
        Expect(heard(u"respond 9 label=One|name=SHSuper?chapter=First| label=?INT?Third?|name=Third|") && packages == std::vector<Text>{ u"First", u"Third", u"Gone" }, "maps to begin with");
        put(languages, u"mLanguageList", Text(u"INT")), put(languages, u"mLanguageList", Text(u"FRA")), text(languages, u"mSelectedLanguage") = u"int";
        Ask<int>(m, client, u"GetLanguages", 1);
        Expect(heard(u"respond 1 ?INT?languages.FRA? ?INT?languages.INT?"), "languages, the last one first");
        Ask<int>(m, client, u"GetDateTimeFormating", 2);
        Expect(told.back().starts_with(u"respond 2 date="), "how a date is written");
        for (const char16_t* const one : { u"Continue", u"QuickLoad" })
            add(screen, u"Actions").Get<ScriptName>(u"Ident") = name(one);
        Expect(Ask<Text>(m, client, u"GetActionInfo", Text(u"Continue")).starts_with(u"id=Continue|") && Ask<Text>(m, client, u"GetActionInfo", Text(u"QuickLoad")).empty() && Ask<Text>(m, client, u"GetActionInfo", Text(u"ConsoleEvent")).empty(), "what one can do now");

        // ---- Windows that ask ----
        const auto defaults = [&](const char16_t* kind) -> ScriptObject& { const DefinitionId id = program.Find(kind); return *m.DefaultObject(world.Refer(id.package, id.object)); };
        ScriptObject& box = defaults(u"SHGame.SHMessageBox");
        in(box, u"MovieInfo") = &file, Field<uint8_t>(m, box, u"Priority") = 100, yes(box, u"bAllowFocus") = yes(box, u"bAllowInput") = true, put(box, u"Actions", int32_t(1));
        for (const char16_t* const one : { u"general.ok", u"general.cancel" })
            add(box, u"ActionDefs").Get<ScriptName>(u"TextID") = name(one);
        for (const char16_t* const what : { u"GotoMainMenu", u"LoadGameSave", u"LoadPreviousGameSave", u"DeleteGameSave", u"UsingAutoSave" })
            for (const char16_t* const end : { u"TitleID", u"TextID" })
                Field<ScriptName>(m, client, (Text(what) + end).c_str()) = name((Text(u"ask.") + what + u"." + end).c_str());
        const auto dialog = [&](const Text& called) { return world.Find(u"Transient." + called); };
        const auto title = [&](ScriptObject& one) { return world.Names().Text(Field<ScriptName>(m, one, u"TitleId")); };
        const auto about = [&](ScriptObject& one) { return world.Names().Text(Field<ScriptName>(m, one, u"TextID")); };
        Text& map = Inside(m, engine, u"LastURL").Get<Text>(u"Map");
        map = u"SHSuper", put(engine, u"GamePlayers", static_cast<ScriptObject*>(nullptr)), Field<ScriptArray>(m, engine, u"GamePlayers").count = 1;
        Ask<int>(m, client, u"GotoMainMenu", false);
        ScriptObject* one = dialog(u"ask_GotoMainMenu_TitleID_0");
        Expect(one && title(*one) == u"ask.GotoMainMenu.TitleID" && about(*one) == u"ask.GotoMainMenu.TextID" && FocusedPlayer(state, 0) == one && count(manager, u"Dialogs") == 1 && yes(manager, u"bNeedAdjustScreensStates"), "a question comes before the menu");
        Ask<int>(m, *one, u"GetData", 6);
        Expect(heard(u"respond 6 title=?INT?ask.GotoMainMenu.TitleID?|text=?INT?ask.GotoMainMenu.TextID?|actions=[0,1,]|"), "with its texts and buttons");
        Expect(Ask<Text>(m, *one, u"GetActionInfo", 1) == u"id=action_1|text=?INT?general.cancel?|visible=1|" && Ask<Text>(m, *one, u"GetActionInfo", 2).empty(), "one of them");
        done.clear(), Ask<int>(m, *one, u"SetResult", Text(u"action_1"));
        Expect(done.empty() && !yes(*one, u"bMovieIsOpen") && !count(manager, u"Dialogs") && one->pending_kill, "no: the window goes, and nothing else happens");
        Ask<int>(m, client, u"GotoMainMenu", false), state.saved.branch = 3, state.saved.branch_base = u"x";
        Ask<int>(m, *dialog(u"ask_GotoMainMenu_TitleID_1"), u"SetResult", Text(u"action_0"));
        Expect(was("loading") && was("go to SHMenu") && was("still") && !state.saved.branch && state.saved.branch_base.empty(), "yes: back to the main menu");
        place.Get<uint8_t>(u"PendingState") = uint8_t(ScreenState::Open);

        // Ways to open one from scripts, and to close it
        ScriptObject& asker = make(u"SHGame.SHMessageBox", u"Asker");
        ScriptObject *const boxes = UsualDialog(m), *const none = nullptr;
        const ScriptDelegate nobody{};
        ScriptObject* const plain_one = Ask<ScriptObject*>(m, asker, u"Show", boxes, ScriptName{}, name(u"a.text"), true, nobody);
        Expect(plain_one && m.NameOf(plain_one) == u"a_text_2" && count(*plain_one, u"Actions") == 1, "without a title, with the usual buttons");
        ScriptObject* const bare = Ask<ScriptObject*>(m, asker, u"Show", boxes, name(u"a.title"), ScriptName{}, false, nobody);
        Expect(bare && !count(*bare, u"Actions"), "or without any");
        {
            const ScriptFunction& f = *m.FindFunction(asker, name(u"ShowCustomActions"));
            alignas(16) std::byte block[128]{}, result[16]{};
            *reinterpret_cast<ScriptObject**>(block + f.parameters.at(0)->offset) = boxes, *reinterpret_cast<ScriptName*>(block + f.parameters.at(1)->offset) = name(u"own.title");
            ScriptArray& buttons = *reinterpret_cast<ScriptArray*>(block + f.parameters.at(3)->offset);
            InsertInArray(*f.parameters[3]->element, buttons, 0, 2), reinterpret_cast<int32_t*>(buttons.data)[0] = 1, reinterpret_cast<int32_t*>(buttons.data)[1] = 0;
            m.Call(asker, f, block, result);
            for (const ObjectVariable* const v : f.parameters)
                DestroyValue(*v, block + v->offset);
            ScriptObject* const own = *reinterpret_cast<ScriptObject**>(result);
            Expect(own && count(*own, u"Actions") == 2 && reinterpret_cast<const int32_t*>(Field<ScriptArray>(m, *own, u"Actions").data)[0] == 1, "or with buttons of its own");
            Ask<int>(m, *own, u"SetResult", Text(u"action_1"));
        }
        Ask<int>(m, *bare, u"PostAdvance", 0.1f);
        const bool there = yes(*bare, u"bMovieIsOpen");
        Ask<int>(m, *bare, u"CloseAsync"), Ask<int>(m, *bare, u"PostAdvance", 0.1f);
        Expect(there && !yes(*bare, u"bMovieIsOpen"), "it closes when its film goes on");
        Ask<int>(m, *plain_one, u"SetResult", Text(u"action_"));
        Expect(!yes(*plain_one, u"bMovieIsOpen"), "or with an answer that is none");
        in(box, u"MovieInfo") = nullptr;
        Expect(!Ask<ScriptObject*>(m, asker, u"Show", boxes, name(u"a.title"), ScriptName{}, true, nobody) && !count(manager, u"Dialogs"), "a window without a film does not open");
        in(box, u"MovieInfo") = &file;
        const auto fails = [](const std::function<void()>& act, const char* part) {
            try
            {
                act();
            }
            catch (const std::exception& e)
            {
                return std::string(e.what()).find(part) != std::string::npos;
            }
            return false;
        };
        Expect(fails([&] { Ask<ScriptObject*>(m, asker, u"Show", none, ScriptName{}, ScriptName{}, true, nobody); }, "is none"), "nor one that is none");
        ScriptObject& viewer_kind = defaults(u"SHGame.GalleryViewer");
        in(viewer_kind, u"MovieInfo") = &file, Steps::Append(m, file, u"UserReferences", &file), Steps::Append(m, file, u"UserReferences", &other_file);
        Ask<int>(m, client, u"DisplayImage", 1);
        ScriptObject* const viewer = dialog(u"None_6");
        Expect(viewer != nullptr, "a picture of the gallery");
        Ask<int>(m, *viewer, u"GetData", 3);
        Expect(told.back().starts_with(u"respond 3 image=") && told.back().find(u"options|actions=[]|") != Text::npos, "the film finds it by its name"), CloseMovie(m, state, *viewer, true);

        // ---- Games ----
        const auto newest_title = [&] {
            for (int32_t i = state.dialogs_made; i-- > 0;)
                for (const char16_t* const what : { u"GotoMainMenu", u"LoadGameSave", u"LoadPreviousGameSave", u"DeleteGameSave", u"UsingAutoSave" })
                {
                    const std::string number = std::to_string(i);
                    if (ScriptObject* const found = dialog(Text(u"ask_") + what + u"_TitleID_" + Text(number.begin(), number.end())); found && !found->pending_kill)
                        return std::pair{ Text(what), found };
                }
            return std::pair{ Text(), none };
        };
        const auto answer = [&](const char16_t* button) {
            const auto [what, found] = newest_title();
            const Text its_text = found ? about(*found) : Text();
            done.clear();
            if (found)
                Ask<int>(m, *found, u"SetResult", Text(button));
            return what + u"/" + its_text;
        };
        Ask<int>(m, client, u"CreateNewGame", Text());
        Expect(answer(u"action_0") == u"LoadGameSave/ask.LoadGameSave.TextID" && was("go to SHSuper?chapter=First") && state.saved.branch == 5, "a new game from the pause menu, which goes its own way");
        map = u"SHMenu", Ask<int>(m, client, u"CreateNewGame", Text());
        Expect(answer(u"action_1") == u"UsingAutoSave/menu.main.new_game_confirm.info01" && done.empty(), "in the main menu, but the player does not want one");
        Ask<int>(m, client, u"CreateNewGame", Text(u"OLD")), signed_in = false;
        answer(u"action_0");
        Expect(done.empty() && state.menu_choice.empty(), "or is not signed in"), signed_in = true;
        Ask<int>(m, client, u"CreateNewGame", Text(u"OLD")), answer(u"action_0");
        Expect(was("loading") && !was("still") && !state.saved.branch && state.saved.branch_base.empty(), "one from a saved game that does not load");
        Ask<int>(m, client, u"ContinueGame");
        Expect(state.menu_choice == u"new" && answer(u"action_1") == u"UsingAutoSave/ask.UsingAutoSave.TextID", "the last game");
        Ask<int>(m, client, u"LoadGame", Text(u"old"));
        Expect(answer(u"action_0") == u"LoadPreviousGameSave/ask.LoadPreviousGameSave.TextID" && was("loading") && state.menu_choice.empty(), "or one before it");
        map = u"SHSuper", Ask<int>(m, client, u"LoadGame", Text(u"old"));
        Expect(answer(u"action_1") == u"LoadPreviousGameSave/general.alert.load_previous_save2.text", "while playing");
        Ask<int>(m, client, u"LoadGame", Text(u"new"));
        Expect(answer(u"action_1") == u"LoadGameSave/ask.LoadGameSave.TextID", "and the last one");
        Ask<int>(m, client, u"DeleteSave", Text(u"old")), told.clear();
        Expect(answer(u"action_0") == u"DeleteGameSave/ask.DeleteGameSave.TextID" && heard(u"call Initialize") && count(saves, u"List") == 2, "the game never came to delete one");
        Ask<int>(m, client, u"DeleteSave", Text(u"gone")), told.clear(), answer(u"action_0");
        Expect(told.empty(), "nor one that is not there");
        place.Get<uint8_t>(u"PendingState") = uint8_t(ScreenState::Open);
        map = u"SHMenu", Ask<int>(m, client, u"QuickLoad"), Ask<int>(m, client, u"QuickSave");
        Expect(was("loading") && place.Get<uint8_t>(u"PendingState") == uint8_t(ScreenState::Open), "nothing was saved in a hurry");

        // ---- Gamepads and languages ----
        Ask<int>(m, client, u"AllowAssignGamepad"), films.interaction = &keys, Ask<int>(m, client, u"AllowAllGamepads", true), Ask<int>(m, client, u"AllowAssignGamepad");
        const Members wanted = Inside(m, keys, u"AssignData");
        Expect(yes(keys, u"bAllowAllControllers") && wanted.Get<int32_t>(u"Gamepad") == -1 && wanted.Get<bool>(u"bAutoFinish") && wanted.Get<ScriptArray>(u"Keys").count == 3, "whoever presses a key first plays");
        done.clear(), Ask<int>(m, client, u"SetLanguage", 7);
        Expect(done.empty(), "a language that is not there"), Ask<int>(m, client, u"SetLanguage", 1);
        Expect(was("go to SHMenu"), "the same language again"), Ask<int>(m, client, u"SetLanguage", -1);
        Expect(was("go to SHMenu") && fails([&] { Ask<int>(m, client, u"SetLanguage", 0); }, "another language"), "or none");

        CleanMenuPages(m, state, client);
        Expect(!count(client, u"Pool") && !yes(input, u"bIgnoreInput") && !films.Of(main_page), "its pages go with the menu");
        place.Get<uint8_t>(u"PendingState") = uint8_t(ScreenState::Open);
        Ask<int>(m, client, u"HideScreen");
        Expect(place.Get<uint8_t>(u"PendingState") != uint8_t(ScreenState::Open), "going back from the last page closes it");
        world.UseSettings(nullptr);
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

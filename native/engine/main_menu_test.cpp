// The main menu and the pause menu: their pages, settings, lists, what they do about games, and the windows that ask the player. On small packages
// and a film made here (no game data). The comparison with the original is RunMenu in native/parity/menu_parity.inl.

#include "main_menu.h"

#include "dialogs.h"
#include "engine.h"
#include "film_words.h"
#include "game_window.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "player_settings.h"
#include "script.h"
#include "sequences.h"
#include "sign_in.h"
#include "small_steps.h"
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
        cls("WorldInfo", actor, "one: Game ControllerList Pauser things: StreamingLevels real: TimeSeconds RealTimeSeconds PauseDelay byte: NetMode flag: bRequestedBlockOnAsyncLoading"), cls("GameInfo", actor, "");
        const int32_t part = cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bHasUnloadRequestPending bHasLoadRequestPending");
        cls("LevelStreamingPersistent", part, ""), cls("LevelStreamingAlwaysLoaded", part, "flag: bIsProceduralBuildingLODLevel");
        
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player PlayerInput ProfileSettings flag: bCinematicMode bIsExternalUIOpen");
        cls("PlayerInput", root, "flag: bIsFlushing names: PressedKeys delegate: __OnReceivedNativeInputKey__Delegate");
        cls("LocalPlayer", root, "one: Actor ViewportClient whole: ControllerId Two: Origin Size"), cls("GameEngine", root, "one: GameViewport things: GamePlayers names: LevelsToLoadForPendingMapChange URL: LastURL flag: bShouldCommitPendingMapChange"), cls("GameViewportClient", root, ""), cls("SoundCue", root, "");
        // Level scripts, and what hears keys
        words.Structure("SeqOpInputLink", "flag: bHasImpulse bDisabled"), words.Structure("SeqOpOutputInputLink", "one: LinkedOp whole: InputLinkIdx"), words.Structure("SeqOpOutputLink", "list-SeqOpOutputInputLink: Links flag: bHasImpulse bDisabled"), words.Structure("SeqVarLink", "things: LinkedVariables text: LinkDesc");
        const int32_t op = cls("SequenceOp", root, "one: ParentSequence whole: PlayerIndex ActivateCount flag: bActive bLatentExecution bAutoActivateOutputLinks bOutputObjCommentToScreen list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks");
        cls("Sequence", op, "things: SequenceObjects ActiveSequenceOps NestedSequences flag: bEnabled"), cls("SequenceAction", op, "name: HandlerName flag: bCallHandler things: Targets");
        With(m, build, words, "SequenceEvent", op, "one: Originator Instigator whole: TriggerCount MaxTriggerCount flag: bEnabled bPlayerOnly bClientSideOnly real: ActivationTime ReTriggerDelay", { { "Activated", "", "", false } });
        With(m, build, words, "Interaction", root, "", { { "Init", "", "" } });
        cls("TextureRenderTarget2D", cls("Texture", root, ""), "whole: SizeX SizeY");
        return m.Finish();
    }

    std::vector<uint8_t> Framework()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Structure("Pending", "text: ChapterName flag: bIsDirty bShowLoadingScreen"), t.Class("OurGameEngine", m.Import("Engine", "GameEngine"), words("Pending: PendingChapter"));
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
        const auto listens = [](const char* name) { return Task{ name, "one: Listener name: Callback", "" }; };
        With(m, build, words, "OurSignInManager", t.anything, "one: SignInInteraction byte: SignInState delegates: SignedInDelegates CanSignInDelegates SignedOutDelegates CanSignOutDelegates",
             { { "IsPlayerSignedIn", "whole: LocalUserNum", "flag: ReturnValue" }, { "RegisterCallbacks", "one: Player", "" }, { "UnregisterCallbacks", "one: Player", "" }, { "SetControllerId", "one: Player whole: Controller", "" }, { "ShowLoginUI", "", "flag: ReturnValue" },
               { "OnLoginChange", "byte: User", "" }, { "OnSignInKeyPressed", "whole: Controller name: Key", "" }, listens("RegisterSignedInDelegate"), listens("UnregisterSignedInDelegate"), listens("RegisterCanSignInDelegate"), listens("UnregisterCanSignInDelegate"),
               listens("RegisterSignedOutDelegate"), listens("UnregisterSignedOutDelegate"), listens("RegisterCanSignOutDelegate"), listens("UnregisterCanSignOutDelegate") });
        t.Class("OurSignInInteraction", m.Import("Engine", "Interaction"), words("names: SignInKeys flag: bIgnoreInput delegate: __OnSignInKeyPressed__Delegate"));
        With(m, build, words, "SeqAct_SignIn", m.Import("Engine", "SequenceAction"), "one: MovieInfo MoviePlayerClass RenderTexture MoviePlayer byte: RenderTextureMode ScaleMode State",
             { { "SignedIn", "byte: User How", "" }, { "SignedOut", "byte: User How", "" }, { "SignInResult", "byte: User flag: Came", "" }, { "Clean", "", "" } });
        With(m, build, words, "SeqCond_IsSignedIn", m.Import("Engine", "SequenceOp"), "", { { "IsPlayerSignedIn", "whole: LocalUserNum", "flag: ReturnValue" } });
        t.Class("SeqAct_LoadChapter", m.Import("Engine", "SequenceAction"), words("text: MapName")), t.Class("SeqEvent_SignedOut", m.Import("Engine", "SequenceEvent"), {});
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
                                    "ObjectValues names: CaptureKeys FocusIgnoreKeys flag: bAllowInput bAllowFocus bCaptureInput bMovieIsOpen bOnlyOwnerFocusable bBlurLesserMovies bHideLesserMovies bIgnoreMouseInput bWidgetsInitializedThisFrame bEnableGammaCorrection bDisplayWithHudOff "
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
        With(m, build, words, "OurGFxGameViewportClient", m.Import("Engine", "GameViewportClient"), "one: GuiManager things: GlobalInteractions", { { "InsertInteraction", "one: New whole: Place", "whole: ReturnValue" } });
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
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("Kept", 0, "things: RegistredEntries"), cls("GameStats", 0, "names: Keys list-GameStat: Values flag: bSuspended");
        With(m, build, words, "SHGameInfo", m.Import("OurGameGFx", "OurGFxGameInfo"), "one: HUD GameStats things: CleanRequesters byte: SHAdventureDifficulty SHGameDifficulty flag: bConfigChanged delegates: ConfigChangedDelegates", { { "CallConfigChangedDelegates", "", "" } });
        words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), words.Structure("OnlineProfileSetting", "byte: Owner SettingsProperty: ProfileSetting");
        words.Structure("SettingsPropertyPropertyMetaData", "whole: Id name: Name byte: MappingType"), cls("Profile", 0, "list-SettingsPropertyPropertyMetaData: ProfileMappings list-OnlineProfileSetting: ProfileSettings delegate: __NotifySettingValueUpdated__Delegate");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight");
        cls("CloudManager", 0, "list-CloudInfo: Clouds things: CloudComponents ActiveTexts real: DefaultTransitionTime DefaultIntensity");
        With(m, build, words, "SHPlayerController", m.Import("OurGameGFx", "OurGFxPlayerController"), "one: OnScreenTextManager", { { "ClientStopForceFeedbackWaveform", "one: Wave", "" } });
        cls("SHPlayerInput", m.Import("Engine", "PlayerInput"), "flag: bIgnoreInput");
        words.Structure("TimeStamp", "whole: Year Month Day Hour Minute Second");
        cls("SHGameSaveDetails", 0, "byte: save_type TimeStamp: save_timestamp text: save_guid save_map save_name save_path save_path_short real: save_elapsed whole: branch_id text: branch_base whole: difficulty_game difficulty_puzzle texts: gamestats_keys wholes: gamestats_types texts: gamestats_values");
        cls("Savelist", 0, "things: List"), With(m, build, words, "SHGameSaveMgr", t.anything, "one: Savelist LastSaveDetails flag: LoadInProgress SaveInProgress ShouldCancelLoading",
                                         { { "CanSignIn", "byte: User", "byte: ReturnValue" }, { "CanSignOut", "byte: User", "flag: ReturnValue" }, { "OnUserSignedIn", "byte: User How", "" }, { "OnUserSignedOut", "byte: User How", "" } });
        With(m, build, words, "SHSignInManager", m.Import("OurGameOnlineSubsystem", "OurSignInManager"), "one: ModalDialog name: MsgBoxTitleID MsgBoxTextID whole: TicksToOpenMessageBox", { { "OnModalDialogResult", "whole: Which", "" } });
        cls("SeqEvent_SignInStarted", m.Import("Engine", "SequenceEvent"), "");
        words.Structure("Collectible", "text: TextID flag: bUnlocked"), cls("Collectibles", 0, "list-Collectible: Items"), cls("Gallery", 0, "names: Items"), cls("LocalizationManager", 0, "texts: mLanguageList text: mSelectedLanguage");
        // The menu
        words.Structure("GuiAction", "name: Ident text: Desc name: TextID names: Keys text: KeyState flag: ShowHint bIsDebug"), words.Structure("GuiSound", "name: Ident text: Desc one: Sound real: FadeOutTime");
        cls("GuiManagerSH", m.Import("OurGameGFx", "OurGFxGuiManager"), "flag: bSceneryActionInProgress texts: Dialogs");
        const int32_t screen = cls("GuiScreenSH", m.Import("OurGameGFx", "GuiScreen"), "byte: HudAppearenceUpdate HudLayoutType flag: bHideHudCompletely list-GuiAction: Actions list-GuiSound: Sounds things: LoopedSounds");
        cls("GuiScreen_Frontend", screen, "flag: bPauseBackgroundMusic delegate: __NotifyFireEvent__Delegate");
        words.Structure("Pending", "one: Player real: Delay"), words.Structure("Page", "name: Alias one: MovieInfo flag: bAddToStack real: TransformToNextTime TransformBackTime names: KismetEventConditions");
        const int32_t client = With(m, build, words, "GuiClientSH", m.Import("OurGameGFx", "GuiClient"), "name: CloudName one: MaterialInstance", { { "LoadMap", "text: Name", "flag: ReturnValue" } });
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
        RegisterInterfaceFilms(m, state), RegisterFilmValues(m, state), RegisterInterfaceScreens(m, state), RegisterScreenClients(m, state), RegisterSignIn(m, state), RegisterWindow(m, state);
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
        const bool goes = Ask<bool>(m, client, u"LoadMap", Text(u"Elsewhere?chapter=Two"));
        ScriptObject* const played = std::exchange(in(local, u"Actor"), nullptr);
        Expect(goes && was("go to Elsewhere?chapter=Two") && was("still") && !Ask<bool>(m, client, u"LoadMap", Text(u"Elsewhere")) && !was("go to Elsewhere"), "any map, if somebody plays"), in(local, u"Actor") = played;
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

        // ---- Who plays ----
        {
            ScriptObject &signs = make(u"SHGame.SHSignInManager", u"Signs"), &graph = make(u"Engine.Sequence", u"Script"), &op = make(u"OurGameOnlineSubsystem.SeqAct_SignIn", u"SignIn", &graph), &asks = make(u"OurGameOnlineSubsystem.SeqCond_IsSignedIn", u"IsSignedIn", &graph),
                         &started = make(u"SHGame.SeqEvent_SignInStarted", u"Started", &graph), &left = make(u"OurGameOnlineSubsystem.SeqEvent_SignedOut", u"Left", &graph), &kept = make(u"SHGame.Kept", u"Kept");
            state.subsystems = { &signs, &saver }, state.levels[0].graphs = { &graph }, state.saves = &kept, put(kept, u"RegistredEntries", &kept), map = u"SHMenu", signed_in = false;
            for (ScriptObject* const one : { &op, &asks, &started, &left })
                in(*one, u"ParentSequence") = &graph, put(graph, u"SequenceObjects", one), add(*one, u"OutputLinks"), add(*one, u"OutputLinks");
            yes(started, u"bEnabled") = yes(left, u"bEnabled") = false; // these happen all the same
            in(op, u"MovieInfo") = &file, in(op, u"MoviePlayerClass") = world.Refer(program.Find(u"GFxUI.GFxMovie").package, program.Find(u"GFxUI.GFxMovie").object);
            m.Register(u"OurGameGFx.OurGFxGameViewportClient.InsertInteraction", [&](NativeCall& c) {
                ScriptArray& all = Field<ScriptArray>(m, window, u"GlobalInteractions");
                const int32_t at = std::min(c.Get<int32_t>(1), all.count);
                InsertInArray(ElementOf(m, window, u"GlobalInteractions"), all, at, 1), reinterpret_cast<ScriptObject**>(all.data)[at] = c.Get<ScriptObject*>(0);
                m.Tell(*c.Get<ScriptObject*>(0), u"Init"), c.Return(at);
            });
            m.Register(u"OurGameOnlineSubsystem.OurSignInManager.RegisterCallbacks", [&](NativeCall& c) { done.push_back(c.Get<ScriptObject*>(0) == &local ? "hears" : "hears nobody"); });
            m.Register(u"OurGameOnlineSubsystem.OurSignInManager.UnregisterCallbacks", [&](NativeCall&) { done.push_back("deaf"); });
            m.Register(u"OurGameOnlineSubsystem.OurSignInManager.SetControllerId", [&](NativeCall& c) { Field<int32_t>(m, *c.Get<ScriptObject*>(0), u"ControllerId") = c.Get<int32_t>(1); });
            m.Register(u"OurGameOnlineSubsystem.OurSignInManager.ShowLoginUI", [&](NativeCall& c) { done.push_back("window"), c.Return(true); });
            m.Register(u"OurGameOnlineSubsystem.SeqCond_IsSignedIn.IsPlayerSignedIn", [&](NativeCall& c) { c.Return(signed_in); });
            const auto hears = [&](const char* what) { return [&, what](NativeCall& c) { done.push_back(std::string(what) + char('0' + c.Get<uint8_t>(1))); }; };
            m.Register(u"OurGameOnlineSubsystem.SeqAct_SignIn.SignedIn", hears("in ")), m.Register(u"OurGameOnlineSubsystem.SeqAct_SignIn.SignedOut", hears("out "));
            const auto phase = [&] { return SignInManagerState(Field<uint8_t>(m, signs, u"SignInState")); };
            const auto fired = [&](ScriptObject& one, int32_t i) { return std::exchange(InList(m, one, u"OutputLinks", Field<ScriptArray>(m, one, u"OutputLinks"), i).Get<bool>(u"bHasImpulse"), false); };
            const auto happened = [&](ScriptObject& event) { yes(event, u"bActive") = false; return std::exchange(Field<int32_t>(m, event, u"TriggerCount"), 0); };
            const auto nothing = make(u"Engine.Interaction", u"Other").type;
            Expect(nothing != nullptr, "another who hears keys"), put(window, u"GlobalInteractions", world.Find(u"Transient.Other"));
            const auto key = [&](const char16_t* which, bool pressed = true) { return KeyForSignIn(m, state, *in(signs, u"SignInInteraction"), 0, name(which), pressed); };
            done.clear();

            BeginSignIns(m, state, signs);
            Expect(was("hears"), "the platform tells it who comes and goes");
            for (const char16_t* const what : { u"SignIn", u"SignOut" })
                for (int i = 0; i < 2; i++) // the second time changes nothing
                    Ask<int>(m, signs, (Text(u"RegisterCan") + what + u"Delegate").c_str(), &saver, name((Text(u"Can") + what).c_str()));
            Ask<int>(m, signs, u"RegisterSignedInDelegate", &saver, name(u"OnUserSignedIn")), Ask<int>(m, signs, u"RegisterSignedOutDelegate", &saver, name(u"OnUserSignedOut"));
            Expect(count(signs, u"CanSignInDelegates") == 1 && count(signs, u"CanSignOutDelegates") == 1, "each hears it once");

            ActivateSignInStep(m, state, asks, 0x82A52D70);
            Expect(!fired(asks, 0) && fired(asks, 1), "nobody is there");
            Steps::ActivateStep(m, state, op, 0x82A528D8);
            ScriptObject* const film = in(op, u"MoviePlayer");
            Expect(film && yes(*film, u"bMovieIsOpen") && !Steps::UpdateStep(m, state, op, 0x82A505B0, 0.1f) && phase() == SignInManagerState::SigningIn && was("in 2") && count(game, u"CleanRequesters") == 1, "a film asks for a key");
            ScriptObject* const hearer = in(signs, u"SignInInteraction");
            Expect(hearer && count(window, u"GlobalInteractions") == 2 && Steps::At(Field<ScriptArray>(m, window, u"GlobalInteractions"), 1) == hearer, "and there is somebody who hears it");
            put(*hearer, u"SignInKeys", name(u"XboxTypeS_A"));
            Expect(SignInWantsInput(m, *hearer) && !key(u"XboxTypeS_B") && !key(u"XboxTypeS_A", false) && done.empty(), "not every key");
            Expect(key(u"XboxTypeS_A") && was("window") && phase() == SignInManagerState::WaitingForLogIn && happened(started) == 1, "somebody comes, whom the platform does not know yet");
            Ask<int>(m, signs, u"OnLoginChange", uint8_t(1));
            Expect(phase() == SignInManagerState::WaitingForLogIn && done.empty(), "another player is none of its business");
            signed_in = true, Ask<int>(m, signs, u"OnLoginChange", uint8_t(0));
            Expect(phase() == SignInManagerState::CheckingSignIn && was("in 0"), "now it does");
            yes(controller, u"bIsExternalUIOpen") = true, TickSignIns(m, state, signs);
            Expect(phase() == SignInManagerState::CheckingSignIn && yes(*hearer, u"bIgnoreInput"), "while the platform's window is open nothing goes on");
            yes(controller, u"bIsExternalUIOpen") = false, TickSignIns(m, state, signs);
            Expect(phase() == SignInManagerState::SignedIn && was("in 1") && !SignInWantsInput(m, *hearer) && !yes(*hearer, u"bIgnoreInput"), "then somebody plays");
            Ask<int>(m, op, u"SignInResult", uint8_t(0), true);
            Expect(!in(op, u"MoviePlayer") && Steps::UpdateStep(m, state, op, 0x82A505B0, 0.1f) && !yes(*film, u"bMovieIsOpen"), "the film goes");
            Steps::DeactivateStep(m, state, op, 0x82A529F0);
            Expect(fired(op, 0) && !fired(op, 1) && !count(game, u"CleanRequesters") && count(signs, u"SignedInDelegates") == 1, "and the script goes on");
            ActivateSignInStep(m, state, asks, 0x82A52D70);
            Expect(fired(asks, 0) && !fired(asks, 1), "somebody is there");

            // A script asks for a chapter; this engine knows none
            ScriptObject& chapter = make(u"OurGameOnlineSubsystem.SeqAct_LoadChapter", u"Chapter", &graph);
            text(chapter, u"MapName") = u"Diner", Steps::ActivateStep(m, state, chapter, 0x82A5B598);
            Expect(done.empty(), "only the game's own engine goes to a chapter");
            ScriptObject& ours = make(u"OurGameFramework.OurGameEngine", u"Engine1");
            state.engine = &ours, Steps::ActivateStep(m, state, chapter, 0x82A5B598), state.engine = &engine;
            const Members next = Inside(m, ours, u"PendingChapter");
            Expect(next.Get<Text>(u"ChapterName") == u"Diner" && next.Get<bool>(u"bIsDirty") && next.Get<bool>(u"bShowLoadingScreen"), "which does in its next turn");

            // They leave while playing
            map = u"SHSuper", yes(saver, u"SaveInProgress") = false, yes(saver, u"LoadInProgress") = false;
            AddListener(m, signs, u"SignedOutDelegates", op, u"SignedOut");
            signed_in = false, LogInChanged(m, state, signs, 0);
            Expect(phase() == SignInManagerState::SigningOut && was("out 0") && Field<int32_t>(m, signs, u"TicksToOpenMessageBox") == 3, "somebody leaves");
            yes(saver, u"ShouldCancelLoading") = true, TickSignIns(m, state, signs);
            Expect(phase() == SignInManagerState::SigningOut, "not before the saves are ready");
            yes(saver, u"ShouldCancelLoading") = false, TickSignIns(m, state, signs);
            Expect(phase() == SignInManagerState::SignedOut && was("out 1") && was("go to SHMenu") && happened(left) == 1, "then the game goes back to its menu");

            // Which says why
            map = u"SHMenu", WaitForSignIn(m, state, signs);
            Expect(in(signs, u"SignInInteraction") == hearer && count(window, u"GlobalInteractions") == 2, "the same one hears the keys");
            ScriptObject& part = make(u"Engine.LevelStreaming", u"Part");
            put(info, u"StreamingLevels", &part), Field<ScriptName>(m, part, u"PackageName") = name(u"Part"), yes(part, u"bHasLoadRequestPending") = true;
            for (int i = 0; i < 4; i++)
                TickSignIns(m, state, signs);
            Expect(!in(signs, u"ModalDialog") && Field<int32_t>(m, signs, u"TicksToOpenMessageBox") == 3, "but not while a part of the level is still to come");
            yes(part, u"bHasLoadRequestPending") = false, in(part, u"LoadedLevel") = &part;
            TickSignIns(m, state, signs);
            Expect(Field<int32_t>(m, signs, u"TicksToOpenMessageBox") == 3, "or not shown yet");
            in(part, u"LoadedLevel") = nullptr, state.loading_films.plays = [] { return true; }, TickSignIns(m, state, signs), state.loading_films.plays = nullptr;
            TickSignIns(m, state, signs), TickSignIns(m, state, signs);
            Expect(!in(signs, u"ModalDialog"), "nor at once"), TickSignIns(m, state, signs);
            ScriptObject* const window_of_it = in(signs, u"ModalDialog");
            Expect(window_of_it && about(*window_of_it) == u"menu.profile_sign_in" && yes(*hearer, u"bIgnoreInput") && Field<ScriptName>(m, signs, u"MsgBoxTextID") == ScriptName{}, "a window tells the player to sign in");
            Ask<int>(m, *window_of_it, u"SetResult", Text(u"action_0")), TickSignIns(m, state, signs);
            Expect(!in(signs, u"ModalDialog") && !yes(*hearer, u"bIgnoreInput"), "until it is read");

            // Known already; and somebody who does not get in
            signed_in = true, done.clear(), key(u"XboxTypeS_A");
            Expect(phase() == SignInManagerState::CheckingSignIn && done.empty(), "somebody whom the platform knows");
            signed_in = false, WaitForSignIn(m, state, signs), Field<uint8_t>(m, signs, u"SignInState") = uint8_t(SignInManagerState::WaitingForLogIn), done.clear(), LogInChanged(m, state, signs, 0);
            Expect(phase() == SignInManagerState::SignedOut && was("out 1") && !was("go to SHMenu") && !SignInWantsInput(m, *hearer), "or one who thinks better of it");

            // While a game loads, that is given up
            ScriptObject& last = make(u"SHGame.SHGameSaveDetails", u"Last");
            in(saver, u"LastSaveDetails") = &last, yes(saver, u"LoadInProgress") = true, map = u"SHSuper";
            Field<uint8_t>(m, signs, u"SignInState") = uint8_t(SignInManagerState::SignedIn), LogInChanged(m, state, signs, 0);
            Expect(yes(saver, u"ShouldCancelLoading") && !in(saver, u"LastSaveDetails") && !count(kept, u"RegistredEntries"), "a game that loads stops"), done.clear(), TickSignIns(m, state, signs);
            Expect(phase() == SignInManagerState::SignedOut && state.saved.given_up && !was("go to SHMenu"), "and the loading goes back by itself");
            yes(saver, u"LoadInProgress") = yes(saver, u"ShouldCancelLoading") = false;

            // A window without keys, and the end
            done.clear(), ForgetSignInKeys(m, state, signs);
            Expect(!in(signs, u"SignInInteraction") && count(window, u"GlobalInteractions") == 1, "nobody hears keys");
            EndSignIns(m, state, signs);
            Expect(was("deaf") && !count(signs, u"SignedInDelegates") && !count(signs, u"CanSignInDelegates") && !count(signs, u"SignedOutDelegates") && !count(signs, u"CanSignOutDelegates"), "nor who comes");
            Ask<int>(m, signs, u"RegisterSignedInDelegate", &saver, name(u"OnUserSignedIn")), Ask<int>(m, signs, u"UnregisterSignedInDelegate", &saver, name(u"OnUserSignedIn"));
            Expect(!count(signs, u"SignedInDelegates"), "or somebody stops listening");
            in(op, u"MovieInfo") = nullptr, ActivateSignInStep(m, state, op, 0x82A528D8);
            Expect(!yes(op, u"bLatentExecution") && Field<uint8_t>(m, op, u"State") == 1, "a step without a film fails at once");
            Field<ScriptArray>(m, engine, u"GamePlayers").count = 0, signed_in = true, ActivateSignInStep(m, state, asks, 0x82A52D70);
            Expect(!fired(asks, 0) && fired(asks, 1), "where nobody plays nobody is there"), Field<ScriptArray>(m, engine, u"GamePlayers").count = 1;
        }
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

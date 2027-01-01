// Books that the player opens: the shelf, what is in a book, how its pages turn, what holds it before the camera and the keys for it. On small packages and a film
// made here (no game data). The comparison with the original is native/parity/books_parity.inl.

#include "books.h"

#include "book_contents.h"
#include "character_parts.h"
#include "engine.h"
#include "film_words.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "playback.h"
#include "puzzles.h"
#include "scenery.h"
#include "sequences.h"
#include "test_words.h"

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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("Two", "real: X Y"), words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location DrawScale3D PrePivot Rotator: Rotation real: DrawScale one: Owner PlayerReplicationInfo things: Components AllComponents flag: bDeleteMe bPendingDelete bStatic bTickIsDisabled");
        cls("WorldInfo", actor, "one: Game ControllerList Pauser real: TimeSeconds RealTimeSeconds PauseDelay byte: NetMode flag: bRequestedBlockOnAsyncLoading"), cls("GameInfo", actor, ""), cls("Pawn", actor, "one: Controller LightEnvironment whole: Health HealthMax");
        words.Structure("Sight", "one: Target PRI"), cls("Camera", actor, "one: PCOwner Sight: ViewTarget PendingViewTarget");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player PlayerInput PlayerCamera ViewTarget RealViewTarget");
        cls("LocalPlayer", root, "one: Actor ViewportClient whole: ControllerId Two: Origin Size");
        words.Structure("SeqOpInputLink", "text: LinkDesc flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "text: LinkDesc flag: bHasImpulse bDisabled");
        cls("SequenceAction", cls("SequenceOp", root, "one: ParentSequence whole: PlayerIndex flag: bActive bLatentExecution bAutoActivateOutputLinks list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks things: VariableLinks"), "name: HandlerName flag: bCallHandler things: Targets");
        cls("GameEngine", root, "one: GameViewport things: GamePlayers flag: bShouldCommitPendingMapChange"), cls("GameViewportClient", root, ""), cls("SoundCue", root, "");
        cls("AudioComponent", root, "flag: bIsUISound"), cls("SkeletalMesh", root, "things: Materials");
        cls("SkeletalMeshComponent", root, "one: Owner flag: HiddenGame bAttached bNeedsReattach");
        cls("TextureRenderTarget2D", cls("Texture", root, ""), "whole: SizeX SizeY flag: bCleared");
        words.Structure("Number", "name: ParameterName real: ParameterValue"), words.Structure("Picture", "name: ParameterName one: ParameterValue"), cls("MaterialInstanceConstant", root, "one: Parent list-Number: ScalarParameterValues list-Picture: TextureParameterValues");
        return m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("ASValue", "byte: Type flag: B real: N text: S");
        t.Class("AnyObject", t.anything, {});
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
        With(m, build, words, "Listener", t.anything, "", { { "Captures", "flag: Yes one: Who", "" }, { "Disables", "flag: Yes", "" }, { "Closing", "one: Who", "" } });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        // A script function that hands what it is given to one of the test's
        const auto calls = [](const char* native, bool answers = false) {
            return [=](Code& c, const std::vector<Member>& given) {
                if (answers)
                    c.Do(Op::Return);
                c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native);
                for (size_t i = 0; i < given.size() - (answers ? 1 : 0); i++)
                    c.Variable(Op::LocalVariable, given[i].object);
                c.Do(Op::EndOfParameters);
                if (!answers)
                    c.Do(Op::Return).Do(Op::Nothing);
            };
        };
        words.Usual(), words.Structure("Two", "real: X Y"), words.Structure("IntPoint", "whole: X Y"), words.Structure("Color", "byte: B G R A"), words.Structure("ASValue", "byte: Type flag: B real: N text: S");
        words.Structure("GuiAction", "name: Ident text: Desc name: TextID names: Keys text: KeyState flag: ShowHint bIsDebug"), words.Structure("GuiSound", "name: Ident text: Desc one: Sound real: FadeOutTime");
        words.Structure("Layout", "whole: PendingType"), words.Structure("Actions", "list-GuiAction: Actions flag: bDisplayed bIsDirty");
        cls("CloudManager", t.anything, "things: Clouds CloudComponents ActiveTexts");
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", t.anything, "names: Keys list-GameStat: Values flag: bSuspended");
        words.Structure("WorldTypeInfo", "byte: Current"), cls("World", t.anything, "WorldTypeInfo: WorldType");
        cls("SHGameInfo", m.Import("OurGameGFx", "OurGFxGameInfo"), "one: HUD BookCase GameStats WorldState MapWorker things: CleanRequesters byte: SHAdventureDifficulty"), cls("Hud", t.anything, "one: Movie Layout: LayoutType Actions: PendingActions flag: bIsDirty bPendingVisibility");
        words.Structure("LocalizedChunk", "name: Token text: Text one: Sound SoundCue names: Tags"), cls("LocalizationTable", t.anything, "list-LocalizedChunk: Chunks"), cls("LocalizedPackageInfo", t.anything, "one: mLocalizationTable");

        // The player
        With(m, build, words, "SHPlayerController", m.Import("OurGameGFx", "OurGFxPlayerController"), "one: OnScreenTextManager",
             { { "HeardDark", "flag: On Color: Tint Two: Strength real: Seconds", "" }, { "ClientSetCameraFade", "flag: On Color: Tint Two: Strength real: Seconds", "", false, calls("HeardDark"), false } });
        cls("SHPlayerCamera", m.Import("Engine", "Camera"), "one: ActiveCameraMode things: CameraModes flag: bOtherWorld bZoomEnabled"), cls("CameraModeFixedEye", t.anything, "Vector: PivotLocation real: FOV PanY PanZ BlendTime");
        words.Structure("AttachPoint", "one: m_Item m_Weapon"), words.Structure("InventorySlot", "one: m_Item whole: m_Amount m_SortVal");
        cls("SHPawnCharlesBase", cls("SHPlayerPawn", cls("SHPawn", m.Import("Engine", "Pawn"), "one: m_InventoryManager m_InventoryController DitherEffect"), ""), "");
        cls("Hands", t.anything, "list-AttachPoint: m_AttachPoints"), cls("Bag", t.anything, "list-InventorySlot: m_Slots");
        With(m, build, words, "Fades", t.anything, "", { { "HeardFade", "flag: On real: Strength", "" }, { "SetEnabled", "flag: On real: Strength", "", false, calls("HeardFade"), false }, { "HeardNear", "real: Seconds", "flag: ReturnValue" }, { "UpdateDistanceBasedDithering", "real: Seconds", "flag: ReturnValue", false, calls("HeardNear", true), false } });

        // The screens
        cls("GuiManagerSH", m.Import("OurGameGFx", "OurGFxGuiManager"), "flag: bSceneryActionInProgress things: Dialogs");
        const int32_t screen = cls("GuiScreenSH", m.Import("OurGameGFx", "GuiScreen"), "byte: HudAppearenceUpdate HudLayoutType flag: bHideHudCompletely list-GuiAction: Actions list-GuiSound: Sounds things: LoopedSounds");
        cls("GuiScreen_Diary", cls("GuiScreen_Book", screen, "flag: bLoaded one: Book"), "");
        const Task does{ "ExecuteAction", "text: What", "flag: ReturnValue" };
        const int32_t client = cls("GuiClientSH", m.Import("OurGameGFx", "GuiClient"), "name: CloudName one: MaterialInstance"), of_scenery = With(m, build, words, "GuiClientScenery", client, "one: Scenery", { does });
        const int32_t of_book = With(m, build, words, "GuiClient_Book", of_scenery, "", { { "Loaded", "", "" }, does, { "GetAvailableTabs", "whole: Question", "" }, { "GetAvailableActions", "whole: Question Kind", "" }, { "GetActiveCorners", "whole: Question Kind", "" } });
        With(m, build, words, "GuiClient_Diary", of_book, "", { does });

        // What is held before the camera
        words.Structure("Channels", "flag: bInitialized Static Dynamic");
        cls("WetLensCameraComponent", t.anything, "one: Owner flag: bAttached bNeedsReattach bNeedsUpdateTransform HiddenGame byte: TickGroup Channels: LightingChannels whole: Scene one: LightEnvironment PreviousLightEnvironment SkeletalMesh "
                                                  "flag: bEnabled LinearColor: AmbientGlow things: AffectedComponents"); // a component that has nothing to do when it comes and goes; also the lights here
        words.Structure("Number4", "whole: Page"), words.Structure("GuiSceneryAction", "name: AnimName one: SoundCue Number4: UserData"), words.Structure("CurrentSceneryAction", "name: AnimName one: SoundCue Number4: UserData byte: ComponentID");
        words.Structure("PendingSceneryAction", "GuiSceneryAction: Action byte: ComponentID one: Validator name: Function"), words.Structure("ZoomInfo", "real: PrevFOV NextFOV Time flag: bZoomed"), words.Structure("PanInfo", "Two: CurrPan");
        std::vector<Task> of_holding{ { "Animate", "name: Which byte: Mesh", "" }, { "PlayAnim", "name: Which byte: Mesh", "", false, calls("Animate"), false }, { "Stopped", "", "" }, { "StopAnim", "", "", false, calls("Stopped"), false }, { "Moves", "", "flag: ReturnValue" }, { "IsPlaying", "", "flag: ReturnValue", false, calls("Moves", true), false },
                                      { "Fades", "", "" }, { "StartFade", "", "", false, calls("Fades"), false }, { "Frozen", "one: PC", "" }, { "FreezeCamera", "one: PC", "", false, calls("Frozen"), false }, { "Free", "one: PC", "" }, { "UnfreezeCamera", "one: PC", "", false, calls("Free"), false } };
        of_holding.insert(of_holding.end(), { { "IsVisible", "", "flag: ReturnValue" }, { "Initialize", "", "flag: ReturnValue" }, { "Deinitialize", "", "" }, { "Show", "", "flag: ReturnValue" }, { "Hide", "", "" }, { "ToggleVisibility", "", "" }, { "ToggleZoom", "", "" }, { "GetZoomState", "", "flag: ReturnValue" }, { "SetZoomState", "flag: Near", "" },
                                              { "SetPan", "real: X Y flag: Force", "" }, { "GetPanOffset", "real: X Y", "" }, { "SetPanOffset", "real: X Y", "" }, { "ResetPan", "", "" }, { "Tick", "real: Seconds", "" }, { "AttachComponent", "byte: Which", "" }, { "DettachComponent", "byte: Which", "" }, { "SetComponentVisible", "byte: Which flag: V", "" },
                                              { "Handle", "one: From text: What", "flag: ReturnValue" } });
        const int32_t scenery = With(m, build, words, "GuiScenery", t.anything,
                                     "Vector: PivotLocation Two: PanMaxOffset real: FOV1 FOV2 FOVTransitionTime flag: bUseFade bUseWaterEffectOnMaterial bUseDynamicLightEnvironment bAffectByFlashlight bInitialized bVisible bPendingHide bCameraLocked bFlashlightEnabled Color: FadeColor real: FadeTime "
                                     "GuiSceneryAction: ActionShow ActionHide real: AmbientLightCoefficient one: ScreenTemplate Screen real: FadeTimeRemaining byte: FadeState FadeStart MeshVisibility CurrentSceneryAction: CurrentAction list-PendingSceneryAction: PendingActions "
                                     "one: LightEnvironment three: Components ZoomInfo: ZoomInfo PanInfo: PanInfo one: OldCameraMode real: OldCameraModeBlendTime1 OldCameraModeBlendTime2",
                                     of_holding);
        cls("GuiScenery_Diary", cls("GuiScenery_Book", scenery, "GuiSceneryAction: ActionPrevTab ActionNextTab ActionPrevPage ActionNextPage one: Book"), "");

        // Books
        words.Structure("Active", "name: Identifier whole: Index"), words.Structure("Pending", "one: Book name: Content"), words.Structure("OpenPage", "whole: PageIdx PlayerIdx flag: bIsLeft");
        const int32_t base = cls("BookBase", t.anything, "name: Identifier byte: Type flag: bDisplayTabs bVisible bDirty bUpdateActiveRecord bNeedsUpdateMovie one: Scenery Active: ActiveContent things: Contents one: GuiSceneryClass delegate: __NotifyClosed__Delegate");
        cls("Book", base, ""), cls("DiaryBook", base, "");
        With(m, build, words, "BookCase", t.anything, "things: Books names: ForbiddenBooks one: CurrentBook Pending: PendingBook delegate: __NotifyClosed__Delegate __NotifyOpenFailed__Delegate",
             { { "Initialize", "", "" }, { "Clean", "", "" }, { "Destroy", "", "" }, { "Tick", "real: Seconds", "" }, { "GetCurrentBook", "", "one: ReturnValue" }, { "FindBook", "name: Which", "one: ReturnValue" }, { "ContainsBook", "name: Which", "flag: ReturnValue" }, { "OpenBook", "name: Which Content", "flag: ReturnValue" }, { "CloseBook", "name: Which", "" },
               { "InsertBook", "one: Which flag: Replace", "flag: ReturnValue" }, { "ForbidBook", "name: Which flag: Forbidden", "" }, { "RemoveBook", "name: Which", "" }, { "OnBookClosed", "one: Which", "" }, { "HeardClosed", "one: Which", "" }, { "HeardFailed", "one: Which", "" } });
        std::vector<Member> looks = words("name: Identifier text: LocFormat whole: NextPageStep one: SaveDataClass OpenPage: VisiblePages name: ActiveRecordID flag: bDirty whole: TimeStamp one: MovieInfo PlayerClass things: Players Materials name: MaterialTextureParamName things: RenderTargets");
        looks[4].count = 3;
        const int32_t content = m.Add("Class", "BookContentBase", 0);
        std::vector<Member> judged = words("one: Scenery GuiSceneryAction: Action flag: ReturnValue");
        for (Member& v : judged)
            v.flags |= kParameter;
        judged[2].flags |= kResult;
        const int32_t judge = build.Add(content, "ValidateAction", 0, kDefined | kNative, judged, nullptr).object;
        m.PutName(m.Data(build.AddClass("BookContentBase", t.anything, looks, { { "ValidateAction", judge } }, 0, "None", content).defaults), "None");
        words.Structure("BookTextInfo", "whole: Height text: Color"), words.Structure("BookTextStyle", "BookTextInfo: Normal Selected"), words.Structure("BookPageStyle", "BookTextStyle: Header Text"), words.Structure("TipsPageStyle", "BookTextStyle: Text");
        words.Structure("ObjectivesPageStyle", "BookTextStyle: Header Text whole: IconWidth IconHeight");
        words.Structure("Saved", "one: Registrator Container"), cls("Saves", t.anything, "list-Saved: RegistredEntries"), cls("SavedSheets", t.anything, "");
        words.Structure("Sheet", "one: LeftPage RightPage"), cls("BookContent", content, "list-Sheet: Records");
        With(m, build, words, "SeqAct_Book", m.Import("Engine", "SequenceAction"), "flag: bUserCanKeep name: Identifier list-Sheet: Data one: BookClass BookContentClass Book byte: BookState", { { "OnBookClosed", "one: Which", "" }, { "OnBookOpenFailed", "one: Which", "" } });
        const int32_t part = cls("DiaryContent", content, "real: ActivatedTime flag: bFullPagePanX");
        words.Structure("TipRecord", "name: BriefTextID FullTextID"), cls("Tips", part, "list-TipRecord: Records wholes: Pages name: LastAddedRecord TipsPageStyle: PageStyle");
        words.Structure("NotePage", "name: RecordID text: Header Text name: BitmapReference IntPoint: BitmapSize"), cls("NotesRecordProvider", t.anything, ""), cls("Notes", part, "names: Records name: LastAddedRecord one: RecordProvider list-NotePage: Pages BookPageStyle: PageStyle");
        words.Structure("NoteRecord", "name: Title Text Bitmap"), cls("NoteProvider", t.anything, "list-NoteRecord: Records");
        words.Structure("Task", "name: TitleId TextID whole: Count MaxCount flag: bEasy bNormal bHard byte: State"), words.Structure("TaskPage", "wholes: Indexes"), words.Structure("StateIcon", "one: Screen Page");
        cls("Objectives", part, "list-Task: Records list-TaskPage: Pages ObjectivesPageStyle: PageStyle list-StateIcon: StateIcons");
        words.Structure("Mystery", "name: Identifier one: Renderer"), cls("Mysteries", part, "list-Mystery: Records name: LastAddedRecord texts: PendingPackages");
        words.Structure("MapNumber", "whole: A B C D"), words.Structure("AreaInfo", "MapNumber: VolumeID one: Map name: MapBoundaries"), words.Structure("Areas", "list-AreaInfo: Infos MapNumber: ActiveVolumeID");
        words.Structure("MapInfo", "text: PathName Resource whole: UpMap DownMap list-MapNumber: Volumes"), cls("SHMapWorker", t.anything, "list-MapInfo: CollectedMaps Areas: Volumes whole: FisrtTransientMapIndex delegate: __OnMapVolumeTouched__Delegate __OnNewMapCollected__Delegate");
        cls("SHMap", part, "things: Cache flag: bNeedDeduceCurrentMap bNeedSortMaps");
        With(m, build, words, "BookMovie", m.Import("GFxUI", "GFxMovie"), "one: Renderer flag: bIsLeft list-ASValue: Data",
             { { "HeardData", "flag: Left list-ASValue: What", "" }, { "CallSetData", "flag: Left list-ASValue: What", "", false, calls("HeardData"), false }, { "Splits", "list-ASValue: What", "one: ReturnValue" }, { "CallSplitText", "list-ASValue: What", "one: ReturnValue", false, calls("Splits", true), false } });
        return m.Finish();
    }

    // It offers the game a function and keeps what the game tells it by that; `call` counts how often it is to show itself anew
    std::vector<uint8_t> TheFilm()
    {
        using namespace TestFilm;
        const auto offers = Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "addCallback", { K("respond"), V("_root"), V("hears") })) + Do(CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "addCallback", { K("call"), V("_root"), V("again") }));
        return File(Runs(SetV("times", K("")) + Function1("hears", { "question", "first", "second", "third", "fourth" }, SetV("asked", V("question")) + SetV("one", V("first")) + SetV("two", V("second")) + SetV("three", V("third")) + SetV("four", V("fourth"))) +
                         Function1("again", { "what" }, SetV("times", Add(V("times"), K("+")))) + offers) + kShow);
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
        RegisterInterfaceFilms(m, state), RegisterFilmValues(m, state), RegisterInterfaceScreens(m, state), RegisterBooks(m, state), RegisterPuzzles(m, state), RegisterScenery(m, state), RegisterBookClients(m, state);
        ScriptObject& transient = *world.Create(program.Find(u"Engine.Object"), u"Transient");
        const auto make = [&](const char16_t* kind, const char16_t* name, ScriptObject* outer = nullptr) -> ScriptObject& { return *m.MakeObject(program.Find(kind), outer ? outer : &transient, name, nullptr); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(m, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(m, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(m, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(m, o, n); };
        const auto name = [&](const char16_t* text) { return m.NameFrom(text); };
        const auto text_of = [&](ScriptName n) { return world.Names().Text(n); };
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
        ScriptObject* const none = nullptr;

        // ---- What the scripts of the game would do ----
        std::vector<std::string> told;
        const auto heard = [&](const char* what) { return std::erase(told, what) > 0; };
        bool moves = false;
        std::vector<std::pair<bool, std::vector<Text>>> pages; // what the films of the pages were given, the last one at the end
        const auto lines = [&](const ScriptArray& all, const ObjectVariable& list) {
            std::vector<Text> out;
            for (int32_t i = 0; i < all.count; i++)
                out.push_back(*reinterpret_cast<const Text*>(all.data + size_t(i) * list.element->element_size + list.element->structure->variables.at(3).offset));
            return out;
        };
        const auto place_of = [](NativeCall& c, size_t i) -> const ScriptArray& { return *reinterpret_cast<const ScriptArray*>(c.Place(i)); };
        m.Register(u"SHGame.GuiScenery.Animate", [&](NativeCall& c) {
            const Members now = Inside(m, *c.self, u"CurrentAction");
            now.Get<ScriptName>(u"AnimName") = c.Get<ScriptName>(0), now.Get<uint8_t>(u"ComponentID") = c.Get<uint8_t>(1), moves = true;
            const Text what = text_of(c.Get<ScriptName>(0));
            told.push_back(std::string(what.begin(), what.end()));
        });
        m.Register(u"SHGame.GuiScenery.Stopped", [&](NativeCall&) { moves = false; });
        m.Register(u"SHGame.GuiScenery.Moves", [&](NativeCall& c) { c.Return(real(*c.self, u"FadeTimeRemaining") != 0.0f || moves); });
        m.Register(u"SHGame.GuiScenery.Fades", [&](NativeCall& c) { Field<uint8_t>(m, *c.self, u"FadeState") = 1; });
        m.Register(u"SHGame.GuiScenery.Frozen", [&](NativeCall& c) { yes(*c.self, u"bCameraLocked") = true, told.push_back("still"); });
        m.Register(u"SHGame.GuiScenery.Free", [&](NativeCall& c) { yes(*c.self, u"bCameraLocked") = false, told.push_back("free"); });
        m.Register(u"SHGame.SHPlayerController.HeardDark", [&](NativeCall& c) { told.push_back(c.Get<bool>(0) ? "dark" : "light"); });
        m.Register(u"SHGame.Fades.HeardFade", [&](NativeCall& c) { told.push_back(c.Get<bool>(0) ? "may fade" : "no fading"); });
        m.Register(u"SHGame.Fades.HeardNear", [&](NativeCall& c) { c.Return(false); });
        m.Register(u"SHGame.BookCase.HeardClosed", [&](NativeCall&) { told.push_back("closed"); });
        m.Register(u"SHGame.BookCase.HeardFailed", [&](NativeCall&) { told.push_back("failed"); });
        m.Register(u"OurGameGFx.OurGFxGuiManager.HeardPause", [&](NativeCall&) {});
        m.Register(u"SHGame.BookMovie.HeardData", [&](NativeCall& c) { pages.push_back({ c.Get<bool>(0), lines(place_of(c, 1), *c.function.parameters.at(1)) }); });
        // Two go on a page; a long one is cut in two
        m.Register(u"SHGame.BookMovie.Splits", [&](NativeCall& c) {
            const std::vector<Text> all = lines(place_of(c, 0), *c.function.parameters.at(0));
            const auto film = FilmsOf(state).Of(c.self);
            Flash::Machine& scripts = PlaybackOf(m, state, film).Scripts();
            std::vector<Flash::Value> parts;
            if (all.size() == 1 && all[0].find(u"header=A letter|") != Text::npos)
                parts = { Flash::Value(Text(u"first half")), Flash::Value(Text(u"second half")) };
            else
                for (size_t i = 0; i < all.size(); i += 2)
                    parts.push_back(Flash::Value(double(std::min(i + 1, all.size() - 1))));
            ScriptObject* const thing = m.MakeObject(program.Find(u"GFxUI.GFxObject"), &transient, {}, nullptr);
            film->things[thing] = Flash::Value(scripts.MakeList(std::move(parts)));
            c.Return(thing);
        });

        // ---- The world ----
        ScriptObject &info = make(u"Engine.WorldInfo", u"World"), &engine = make(u"Engine.GameEngine", u"Engine0"), &window = make(u"OurGameGFx.OurGFxGameViewportClient", u"Window"), &local = *world.Create(program.Find(u"Engine.LocalPlayer"), u"Local"),
                     &controller = make(u"SHGame.SHPlayerController", u"Controller"), &person = make(u"SHGame.SHPawnCharlesBase", u"Person"), &clouds = make(u"SHGame.CloudManager", u"Clouds"), &manager = make(u"SHGame.GuiManagerSH", u"Manager", &window),
                     &game = make(u"SHGame.SHGameInfo", u"Game"), &hud = make(u"SHGame.Hud", u"Hud"), &holder = make(u"OurGameGFx.ObjectReferencer", u"Holder"), &file = make(u"GFxUI.SwfMovie", u"File"), &movie = make(u"GFxUI.GFxMovie", u"Movie"),
                     &camera = make(u"SHGame.SHPlayerCamera", u"Camera"), &view = make(u"SHGame.CameraModeFixedEye", u"View"), &shelf = make(u"SHGame.BookCase", u"Shelf"), &counts = make(u"SHGame.GameStats", u"Counts"),
                     &mind = make(u"SHGame.SHMapWorker", u"Maps"), &place = make(u"SHGame.World", u"WorldState");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.engine = &engine, state.language = u"INT";
        Steps::Append(m, engine, u"GamePlayers", &local), in(local, u"Actor") = &controller, in(info, u"ControllerList") = &controller, in(controller, u"Player") = &local, in(controller, u"OnScreenTextManager") = &clouds, in(controller, u"Pawn") = &person;
        in(person, u"Controller") = &controller, in(person, u"DitherEffect") = &make(u"SHGame.Fades", u"Fades"), in(controller, u"PlayerCamera") = &camera, in(camera, u"PCOwner") = &controller, in(camera, u"ActiveCameraMode") = &view;
        real(person, u"DrawScale") = 1.0f, Field<Vector>(m, person, u"DrawScale3D") = { 1.0f, 1.0f, 1.0f };
        Field<std::array<float, 2>>(m, local, u"Size") = { 1.0f, 1.0f };
        in(info, u"Game") = &game, in(game, u"HUD") = &hud, in(game, u"BookCase") = &shelf, in(game, u"GameStats") = &counts, in(game, u"MapWorker") = &mind, in(game, u"WorldState") = &place, in(game, u"LonelyObjectReferencer") = &holder;
        in(manager, u"LocalPlayer") = &local, real(manager, u"TransitionTime") = 0.0f, in(engine, u"GameViewport") = in(local, u"ViewportClient") = &window, in(window, u"GuiManager") = &manager;
        const std::vector<uint8_t> bytes = TheFilm();
        ScriptArray& raw = Field<ScriptArray>(m, file, u"RawData");
        InsertInArray(ElementOf(m, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
        in(movie, u"MovieInfo") = &file;
        InterfaceFilms& all = FilmsOf(state);
        all.screen = { 1280.0f, 720.0f };
        double clock = 0;
        all.clock = [&] { return clock += 0.01; };

        ScriptObject &texts = make(u"SHGame.LocalizedPackageInfo", u"Texts"), &table = make(u"SHGame.LocalizationTable", u"Table");
        in(texts, u"mLocalizationTable") = &table, state.texts.push_back({ u"Loc_a", &texts });
        const auto line = [&](const char16_t* token, const char16_t* what, const char16_t* tag) {
            const Members one = one_more(table, u"Chunks");
            one.Get<ScriptName>(u"Token") = name(token), one.Get<Text>(u"Text") = what;
            ResizeArray(one.ElementOf(u"Tags"), one.Get<ScriptArray>(u"Tags"), 1), *reinterpret_cast<ScriptName*>(one.Get<ScriptArray>(u"Tags").data) = name(tag);
        };
        line(u"tip0", u"Mind the fog", u"fog"), line(u"task0", u"Leave", u"fog"), line(u"letter", u"A letter", u"post"), line(u"words", u"a long\nletter", u"post");

        // Two sceneries, with a mesh for the book and two for the pages that are turned
        const auto prepare = [&](const char16_t* kind, const char16_t* called, const char16_t* screen, const char16_t* client) -> ScriptObject& {
            ScriptObject &one = make(screen, called), &o = *m.DefaultObject(world.Refer(program.Find(kind).package, program.Find(kind).object));
            in(one, u"MovieTemplate") = &movie, named(one, u"DefaultClientClassName") = name(client), in(o, u"ScreenTemplate") = &one;
            for (int i = 0; i < 3; i++)
                (&in(o, u"Components"))[i] = &make(u"SHGame.WetLensCameraComponent", (Text(called) + u"_mesh" + char16_t(u'0' + i)).c_str());
            for (const auto& [action, animation] : { std::pair{ u"ActionShow", u"Take" }, { u"ActionHide", u"PutAway" }, { u"ActionPrevTab", u"TabBack" }, { u"ActionNextTab", u"TabOn" }, { u"ActionPrevPage", u"LeafBack" }, { u"ActionNextPage", u"LeafOn" } })
                Inside(m, o, action).Get<ScriptName>(u"AnimName") = name(animation);
            real(o, u"FOV1") = 60.0f, real(o, u"FOV2") = 40.0f, real(o, u"FOVTransitionTime") = 1.0f, real(o, u"FadeTime") = 1.0f, yes(o, u"bUseFade") = true, Inside(m, o, u"CurrentAction").Get<uint8_t>(u"ComponentID") = 3;
            const Members most = Inside(m, o, u"PanMaxOffset");
            most.Get<float>(u"X") = 10.0f, most.Get<float>(u"Y") = 20.0f, real(o, u"OldCameraModeBlendTime1") = real(o, u"OldCameraModeBlendTime2") = -1.0f;
            return one;
        };
        ScriptObject &diary_screen = prepare(u"SHGame.GuiScenery_Diary", u"DiaryScreen", u"SHGame.GuiScreen_Diary", u"GuiClient_Diary"), &book_screen = prepare(u"SHGame.GuiScenery_Book", u"BookScreen", u"SHGame.GuiScreen_Book", u"GuiClient_Book");
        (void)diary_screen;
        for (const char16_t* ident : { u"Back", u"Drop", u"Keep", u"Go_Left", u"PrevTab", u"NextTab", u"RelatedRecords", u"Tips" })
            for (ScriptObject* const screen : { &diary_screen, &book_screen })
            {
                const Members one = one_more(*screen, u"Actions");
                one.Get<ScriptName>(u"Ident") = name(ident), one.Get<bool>(u"ShowHint") = true;
                ResizeArray(one.ElementOf(u"Keys"), one.Get<ScriptArray>(u"Keys"), 1), *reinterpret_cast<ScriptName*>(one.Get<ScriptArray>(u"Keys").data) = name(u"Enter");
            }

        const auto content = [&](const char16_t* kind, const char16_t* called) -> ScriptObject& {
            ScriptObject& one = make(kind, (Text(u"Its") + called).c_str());
            named(one, u"Identifier") = name(called), Field<Text>(m, one, u"LocFormat") = u"a.%s", Field<int32_t>(m, one, u"NextPageStep") = 2, yes(one, u"bDirty") = true, in(one, u"MovieInfo") = &file, named(one, u"MaterialTextureParamName") = name(u"Sheet");
            in(one, u"PlayerClass") = none;
            for (int i = 0; i < 3; i++)
            {
                const Text number(1, char16_t(u'0' + i));
                Steps::Append(m, one, u"RenderTargets", &make(u"Engine.TextureRenderTarget2D", (called + (u"_target" + number)).c_str())), Steps::Append(m, one, u"Materials", &make(u"Engine.MaterialInstanceConstant", (called + (u"_paint" + number)).c_str()));
                const Members page = VisiblePage(m, one, i);
                page.Get<int32_t>(u"PageIdx") = i == 2 ? -1 : i, page.Get<int32_t>(u"PlayerIdx") = i, page.Get<bool>(u"bIsLeft") = i == 0;
            }
            return one;
        };

        // ---- The parts of a diary ----
        ScriptObject &tips = content(u"SHGame.Tips", u"Tips"), &tasks = content(u"SHGame.Objectives", u"Tasks"), &notes = content(u"SHGame.Notes", u"Notes"), &mysteries = content(u"SHGame.Mysteries", u"Mysteries"), &maps = content(u"SHGame.SHMap", u"Map"), &diary = make(u"SHGame.DiaryBook", u"Diary");
        named(diary, u"Identifier") = name(u"Diary"), yes(diary, u"bDisplayTabs") = yes(diary, u"bUpdateActiveRecord") = true, in(diary, u"GuiSceneryClass") = Persons::ClassObject(m, program.Find(u"SHGame.GuiScenery_Diary")), Inside(m, diary, u"ActiveContent").Get<int32_t>(u"Index") = -1;
        Expect(!HasSomething(m, state, tips) && !HasSomething(m, state, tasks) && !HasSomething(m, state, maps) && !PagesOf(m, state, mysteries), "nothing is in a new diary");
        for (const char16_t* const tip : { u"tip0", u"tip1", u"tip2", u"tip3", u"tip4" })
            one_more(tips, u"Records").Get<ScriptName>(u"BriefTextID") = name(tip);
        const auto task = [&](const char16_t* title, uint8_t is, bool easy, int32_t most) {
            const Members one = one_more(tasks, u"Records");
            one.Get<ScriptName>(u"TitleId") = name(title), one.Get<ScriptName>(u"TextID") = name(u"words"), one.Get<uint8_t>(u"State") = is, one.Get<bool>(u"bEasy") = easy, one.Get<int32_t>(u"Count") = 1, one.Get<int32_t>(u"MaxCount") = most;
        };
        task(u"done", 2, true, 0), task(u"hard", 0, false, 0), task(u"task0", 0, true, 3);
        for (int i = 0; i < 4; i++)
            one_more(tasks, u"StateIcons");
        AddContent(m, state, diary, &tips), AddContent(m, state, diary, &tasks), AddContent(m, state, diary, &tips), AddContent(m, state, diary, nullptr);
        Expect(Field<ScriptArray>(m, diary, u"Contents").count == 2 && fails([&] { AddContent(m, state, diary, &notes); }, "loading a package"), "each part is there once; nobody brings the texts of the notes");
        std::u16string asked;
        std::function<void(ScriptObject*)> comes;
        state.has_package = [](const std::u16string& package) { return package == u"NotesRecords_SF"; };
        state.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { asked = package, comes = then; };
        ResizeArray(ElementOf(m, diary, u"Contents"), Field<ScriptArray>(m, diary, u"Contents"), 2);
        AddContent(m, state, diary, &notes);
        const size_t before_texts = m.Warnings().size();
        comes(nullptr);
        Expect(asked == u"NotesRecords_SF" && m.Warnings().size() == before_texts + 1, "their package is asked for as it is on the disc"), comes(&diary);
        ScriptObject* const provider = Field<ScriptObject*>(m, notes, u"RecordProvider");
        Expect(provider && provider->type->id == program.Find(u"SHGame.NotesRecordProvider"), "and once it is there the notes have their texts");
        state.has_package = nullptr, state.load_package = nullptr, Field<ScriptObject*>(m, notes, u"RecordProvider") = nullptr;
        Steps::Append(m, diary, u"Contents", &mysteries);
        ScriptObject& unnamed = content(u"SHGame.SHMap", u"None");
        named(unnamed, u"Identifier") = {}, AddContent(m, state, diary, &unnamed);
        Expect(text_of(named(unnamed, u"Identifier")) == u"SHMap" && Field<ScriptDelegate>(m, mind, u"__OnNewMapCollected__Delegate").object == &unnamed, "one without a name has that of its kind, and that with the maps hears of new ones");

        // ---- The shelf ----
        const auto shelf_tick = [&](float seconds) { Ask<int>(m, shelf, u"Tick", seconds); };
        Ask<int>(m, shelf, u"Initialize");
        Expect(Field<ScriptArray>(m, game, u"CleanRequesters").count == 1, "the shelf asks to be cleaned with the game");
        Expect(!Ask<bool>(m, shelf, u"InsertBook", none, false) && Ask<bool>(m, shelf, u"InsertBook", &diary, false) && !Ask<bool>(m, shelf, u"InsertBook", &diary, false) && Ask<bool>(m, shelf, u"InsertBook", &diary, true) && Field<ScriptArray>(m, shelf, u"Books").count == 1, "a book is on it once");
        Expect(Ask<ScriptObject*>(m, shelf, u"FindBook", name(u"Diary")) == &diary && !Ask<ScriptObject*>(m, shelf, u"FindBook", name(u"Atlas")) && Ask<bool>(m, shelf, u"ContainsBook", name(u"Diary")) && !Ask<bool>(m, shelf, u"ContainsBook", name(u"Atlas")), "by its name");
        const auto open = [&](const char16_t* which, const char16_t* part) { return Ask<bool>(m, shelf, u"OpenBook", name(which), part ? name(part) : ScriptName{}); };
        Ask<int>(m, shelf, u"ForbidBook", name(u"Diary"), true), Ask<int>(m, shelf, u"ForbidBook", name(u"Diary"), true);
        const bool forbidden = !open(u"Diary", nullptr) && Field<ScriptArray>(m, shelf, u"ForbiddenBooks").count == 1;
        Ask<int>(m, shelf, u"ForbidBook", name(u"Diary"), false);
        Expect(forbidden && !open(u"Atlas", nullptr) && open(u"Diary", u"Tips") && open(u"Diary", u"Tips") && !Ask<ScriptObject*>(m, shelf, u"GetCurrentBook"), "one that is forbidden is not opened; another is with the next frame");
        for (const auto& [variable, function] : { std::pair{ u"__NotifyClosed__Delegate", u"HeardClosed" }, { u"__NotifyOpenFailed__Delegate", u"HeardFailed" } })
            Field<ScriptDelegate>(m, shelf, variable) = { &shelf, name(function) };

        // ---- Opening it ----
        ScriptObject& mesh = make(u"Engine.SkeletalMeshComponent", u"Coat");
        in(mesh, u"Owner") = &person, Steps::Append(m, person, u"Components", &mesh);
        shelf_tick(0.1f);
        ScriptObject* const scenery = in(diary, u"Scenery");
        Expect(scenery && Ask<ScriptObject*>(m, shelf, u"GetCurrentBook") == &diary && Ask<bool>(m, *scenery, u"IsVisible") && yes(diary, u"bVisible") && PagesTurn(state), "the diary is taken out");
        ScriptObject &screen = *in(*scenery, u"Screen"), &client = *in(screen, u"Client"), &cover = *in(*scenery, u"Components");
        const auto variable = [&](const char16_t* way) { return Ask<Text>(m, *in(screen, u"Movie"), u"GetVariableString", Text(way)); };
        Expect(HolderOf(m, state, *scenery) == &person && in(client, u"Scenery") == scenery && in(screen, u"Book") == &diary && yes(cover, u"bAttached") && !yes(cover, u"HiddenGame") && heard("Take"), "in the player's hands, with a screen of its own");
        AdvanceFilm(m, state, *in(screen, u"Movie"), 0.0f), Ask<int>(m, client, u"Loaded");
        Expect(yes(screen, u"bLoaded"), "whose film is there");
        const auto turns = [&](ScriptObject& book, bool forwards = false) { // the game's animation of a page to the left says its steps in another order
            for (const uint8_t step : forwards ? std::array<uint8_t, 5>{ 0, 3, 2, 1, 4 } : std::array<uint8_t, 5>{ 0, 1, 2, 3, 4 })
                HearPages(m, state, book, step), shelf_tick(0.05f);
        };
        turns(diary);
        Expect(ActiveContent(m, diary) == &tips && Field<ScriptArray>(m, tips, u"Players").count == 3 && PagesOf(m, state, tips) == 3 && PageOfRecord(m, state, tips, name(u"tip2")) == 1 && PageOfRecord(m, state, tips, name(u"nothing")) == -1, "five tips on three pages");
        Expect(pages.size() == 2 && pages[0].first && !pages[1].first && pages[0].second.size() == 2 && pages[0].second[0] == u"text=Mind the fog|selected=false|textHeight=0|textColor=|" && pages[1].second.size() == 2, "the open ones are painted");
        Expect(text_of(named(tips, u"ActiveRecordID")) == u"tip0" && yes(manager, u"bSceneryActionInProgress"), "the first that is seen is the active one");
        {
            ScriptObject& paint = *Steps::At(Field<ScriptArray>(m, tips, u"Materials"), 1);
            const ScriptArray& values = Field<ScriptArray>(m, paint, u"TextureParameterValues");
            Expect(values.count == 1 && InList(m, paint, u"TextureParameterValues", values, 0).Get<ScriptObject*>(u"ParameterValue") == Steps::At(Field<ScriptArray>(m, tips, u"RenderTargets"), 1), "on the book's material");
        }
        // Darker, then everything changes places, and lighter again
        shelf_tick(1.0f), shelf_tick(1.0f), shelf_tick(1.0f), shelf_tick(1.0f);
        Expect(heard("still") && heard("dark") && heard("light") && heard("no fading") && yes(mesh, u"HiddenGame") && real(view, u"FOV") == 60.0f && in(*scenery, u"OldCameraMode") == &view, "the camera is in front of it, and the player is not seen");
        moves = false, shelf_tick(0.1f);
        Expect(!PagesTurn(state) && !yes(manager, u"bSceneryActionInProgress") && Inside(m, *scenery, u"CurrentAction").Get<ScriptName>(u"AnimName") == ScriptName{} && variable(u"times").size() > 0, "it is open, and its film knows");

        // ---- What its film asks ----
        Ask<int>(m, client, u"GetAvailableTabs", 1);
        Expect(variable(u"asked") == u"1" && variable(u"one") == u"id=tips|text=?INT?general.diary.Tips?|state=active|visible=true|" && variable(u"two").find(u"id=tasks|") == 0 && variable(u"two").find(u"state=rear") != Text::npos && variable(u"three") == u"undefined", "the parts with something in them");
        Ask<int>(m, client, u"GetActiveCorners", 2, 0);
        Expect(variable(u"one") == u"none" && variable(u"two") == u"page" && variable(u"three") == u"page", "which pages can be turned");
        Ask<int>(m, client, u"GetActiveCorners", 3, 1), Ask<int>(m, client, u"GetAvailableActions", 3, 1);
        Expect(variable(u"asked") == u"2", "but only for the first kind of question");
        const auto id = [&](const char16_t* which) { return variable(which).substr(0, variable(which).find(u'|')); };
        Ask<int>(m, client, u"GetAvailableActions", 4, 0);
        Expect(id(u"one") == u"id=Back" && id(u"two") == u"id=Go_Left" && id(u"three") == u"id=NextTab" && variable(u"three").find(u"text=?INT?a.Tasks?") != Text::npos && id(u"four") == u"id=RelatedRecords" && state.books.related.size() == 1 && state.books.related[0].first == &tasks, "what one can do, and a task about the same thing");
        Expect(Inside(m, hud, u"PendingActions").Get<ScriptArray>(u"Actions").count == 4, "it is shown by the game's notices");

        // ---- Turning pages ----
        const auto act = [&](const char16_t* what) { return Ask<bool>(m, client, u"ExecuteAction", Text(what)); };
        const auto rest = [&] { moves = false, shelf_tick(0.01f), shelf_tick(0.01f); };
        const auto page = [&](ScriptObject& of, int32_t i) { return VisiblePage(m, of, i).Get<int32_t>(u"PageIdx"); };
        Expect(!act(u"go_left") && act(u"GO_RIGHT") && PagesTurn(state), "there is nothing before the first page");
        shelf_tick(0.01f);
        Expect(heard("LeafOn") && !act(u"go_right"), "a page is turned, and only one at a time");
        turns(diary, true), rest();
        Expect(page(tips, 0) == 2 && page(tips, 1) == 3 && page(tips, 2) == -1 && text_of(named(tips, u"ActiveRecordID")) == u"tip4" && !act(u"go_right"), "the last one");
        Expect(act(u"go_left"), "and back");
        shelf_tick(0.01f), turns(diary), rest();
        Expect(heard("LeafBack") && page(tips, 0) == 0 && page(tips, 1) == 1 && text_of(named(tips, u"ActiveRecordID")) == u"tip0", "with the first record there");
        AddSceneryAction(m, *scenery, u"ActionPrevPage", 2, &tips, NewPageAction(state, PageAction::Kind::PreviousPage, &tips)), shelf_tick(0.01f);
        Expect(!heard("LeafBack") && !PagesTurn(state), "a turn that is not possible is left out");
        Expect(!act(u"go_up") && !act(u"nothing") && !act(u"prevtab"), "nothing to do");
        named(tips, u"ActiveRecordID") = name(u"tip0"), Ask<int>(m, client, u"GetAvailableActions", 5, 0);
        Expect(act(u"relatedrecords") && heard("TabOn"), "to the other part with the task");
        turns(diary), rest();
        Expect(ActiveContent(m, diary) == &tasks && PagesOf(m, state, tasks) == 2 && text_of(named(tasks, u"ActiveRecordID")) == u"task0" && RecordsOn(m, state, tasks, -1).size() == 2, "tasks that are done come last, and those for another difficulty not at all");
        Expect(pages.back().second.size() == 1 && pages.back().second[0].find(u"strikeout=1|header=?INT?done?|") != Text::npos && pages.back().second[0].find(u"|text=|") != Text::npos && pages[pages.size() - 2].second[0].find(u"header=Leave 1/3|") != Text::npos, "with how much of it is done");
        Expect(PageOfRecord(m, state, tasks, name(u"done")) == 1 && RecordBeside(m, state, tasks, name(u"task0"), Neighbour::After) == ScriptName{}, "where a task is");
        Expect(act(u"prevtab") && heard("TabBack"), "back to the tips");
        turns(diary), rest();
        Expect(ActiveContent(m, diary) == &tips, "they are open again");

        // ---- Looking closer ----
        const auto near_by = [&] { return Ask<bool>(m, *scenery, u"GetZoomState"); };
        Expect(act(u"zoomin") && near_by(), "nearer");
        shelf_tick(0.5f);
        Expect(std::fabs(real(view, u"FOV") - 50.0f) < 1e-3f, "half of the way after half of the time");
        shelf_tick(0.6f);
        Expect(real(view, u"FOV") == 40.0f, "all of it");
        Expect(act(u"panup") && act(u"panright"), "to the upper right corner");
        shelf_tick(0.25f);
        Expect(std::fabs(real(view, u"PanY") - 5.0f) < 1e-3f && std::fabs(real(view, u"PanZ") - 10.0f) < 1e-3f, "the camera follows");
        shelf_tick(1.0f);
        Expect(std::fabs(real(view, u"PanY") - 10.0f) < 1e-3f && std::fabs(real(view, u"PanZ") - 20.0f) < 1e-3f && act(u"pandown") && act(u"panleft") && act(u"zoomout") && !near_by() && Inside(m, *scenery, u"PanInfo").Inside(u"CurrPan").Get<float>(u"X") == 0.0f, "and back");
        Ask<int>(m, *scenery, u"SetZoomState", true), Ask<int>(m, *scenery, u"SetPanOffset", 0.5f, -7.0f);
        const Members pan = Inside(m, *scenery, u"PanInfo").Inside(u"CurrPan");
        const bool part = pan.Get<float>(u"X") == 5.0f && pan.Get<float>(u"Y") == -20.0f && PanOffset(state) == std::array{ 0.5f, -1.0f };
        Ask<int>(m, *scenery, u"SetPan", 30.0f, 3.0f, false);
        Expect(part && pan.Get<float>(u"X") == 10.0f && pan.Get<float>(u"Y") == 3.0f, "not past its edges");
        Ask<int>(m, *scenery, u"ResetPan"), Ask<int>(m, *scenery, u"ToggleZoom");
        Expect(!near_by() && pan.Get<float>(u"X") == 0.0f && act(u"flashlight"), "as it was");

        // ---- Closing it ----
        told.clear();
        Expect(Ask<bool>(m, *scenery, u"Handle", none, Text(u"Cancel")) && !Ask<bool>(m, *scenery, u"Handle", none, Text(u"Other")) && heard("PutAway"), "it is put away");
        turns(diary);
        for (int i = 0; i < 4; i++)
            shelf_tick(1.0f);
        Expect(!yes(mesh, u"HiddenGame") && heard("may fade") && heard("free"), "the player is there again");
        rest();
        Expect(!Ask<bool>(m, *scenery, u"IsVisible") && heard("closed") && !Ask<ScriptObject*>(m, shelf, u"GetCurrentBook") && !yes(diary, u"bVisible") && !in(*scenery, u"Screen"), "and it is closed");
        const ScriptArray& keys = Field<ScriptArray>(m, counts, u"Keys");
        Expect(keys.count == 3, "how long, and which parts, was counted");
        Expect(Field<int32_t>(m, tips, u"TimeStamp") == 0 && !Field<ScriptArray>(m, *scenery, u"PendingActions").count, "nothing is left to do");

        // ---- Notes ----
        ScriptObject& known = make(u"SHGame.NoteProvider", u"Known");
        {
            const Members one = one_more(known, u"Records");
            one.Get<ScriptName>(u"Title") = name(u"letter"), one.Get<ScriptName>(u"Text") = name(u"words"), one.Get<ScriptName>(u"Bitmap") = name(u"Pictures.Letter_x512y256");
            ScriptArray& records = Field<ScriptArray>(m, notes, u"Records");
            ResizeArray(ElementOf(m, notes, u"Records"), records, 1), *reinterpret_cast<ScriptName*>(records.data) = name(u"letter");
        }
        Expect(!SpreadOverPages(m, state, notes, true) && !SpreadOverPages(m, state, notes, false), "notes without their texts have no pages");
        in(notes, u"RecordProvider") = &known, named(notes, u"LastAddedRecord") = name(u"letter"), Field<int32_t>(m, notes, u"TimeStamp") = 7;
        Expect(open(u"Diary", nullptr), "the diary once more");
        shelf_tick(0.1f);
        ScriptObject& second = *in(*scenery, u"Screen");
        AdvanceFilm(m, state, *in(second, u"Movie"), 0.0f), yes(second, u"bLoaded") = true, turns(diary), rest();
        Expect(ActiveContent(m, diary) == &notes && PagesOf(m, state, notes) == 2 && PageOfRecord(m, state, notes, name(u"letter")) == 0 && named(notes, u"LastAddedRecord") == ScriptName{}, "it opens where something is new");
        const Text left = pages[pages.size() - 2].second.at(0), right = pages.back().second.at(0);
        Expect(left.find(u"identifier=letter|selected=true|header=A letter|") == 0 && left.find(u"|text=first half|") != Text::npos && left.find(u"image=img://Pictures/Letter_x512y256|imageWidth=512|imageHeight=256|") != Text::npos && right.find(u"header=|") != Text::npos && right.find(u"text=second half|") != Text::npos, "a letter with its picture over two pages");

        // ---- Mysteries and maps ----
        for (const char16_t* const which : { u"Who", u"Why", u"Where" })
            one_more(mysteries, u"Records").Get<ScriptName>(u"Identifier") = name(which);
        InList(m, mysteries, u"Records", Field<ScriptArray>(m, mysteries, u"Records"), 0).Get<ScriptObject*>(u"Renderer") = &file;
        Expect(!SpreadOverPages(m, state, mysteries, true), "no new mystery");
        named(mysteries, u"LastAddedRecord") = name(u"Where");
        Expect(SpreadOverPages(m, state, mysteries, false) && page(mysteries, 0) == 2 && !InList(m, mysteries, u"Records", Field<ScriptArray>(m, mysteries, u"Records"), 0).Get<ScriptObject*>(u"Renderer"), "the new one is opened, and what is far from it forgotten");
        yes(mysteries, u"bDirty") = false;
        Expect(PageOfRecord(m, state, mysteries, name(u"Why")) == 1 && RecordBeside(m, state, mysteries, name(u"Who"), Neighbour::After) == ScriptName{}, "each has a page");
        {
            // The films of those beside the open page are fetched while it is shown
            std::vector<std::pair<Text, std::function<void(ScriptObject*)>>> wanted;
            const auto load = std::exchange(state.load_package, [&](const Text& package, const std::function<void(ScriptObject*)>& then) { wanted.push_back({ package, then }); });
            const auto there = std::exchange(state.has_package, [](const Text& package) { return package != u"Who" && package != u"Why" && package != u"Why_SF"; });
            for (int32_t i = 0; i < 2; i++)
                Steps::Append(m, mysteries, u"Players", Steps::At(Field<ScriptArray>(m, notes, u"Players"), i));
            const size_t before = pages.size();
            PaintPages(m, state, mysteries), PaintPages(m, state, mysteries);
            const auto film_of = [&](int32_t i) { return InList(m, mysteries, u"Records", Field<ScriptArray>(m, mysteries, u"Records"), i).Get<ScriptObject*>(u"Renderer"); };
            Expect(pages.size() == before + 2 && pages[before].second.size() == 1 && pages[before + 1].second.empty() && wanted.size() == 2 && wanted[0].first == u"Who_SF" && wanted[1].first == u"Where" && Field<ScriptArray>(m, mysteries, u"PendingPackages").count == 2,
                   "each of their packages is asked for once, if there is one");
            ScriptObject& who = *world.Create(program.Find(u"GFxUI.SwfMovie"), u"Who");
            wanted[0].second(nullptr);
            Expect(film_of(0) == &who && !film_of(1) && !film_of(2) && Field<ScriptArray>(m, mysteries, u"PendingPackages").count == 1, "what has come is used");
            wanted[0].second(nullptr), wanted[1].second(nullptr);
            Expect(!film_of(2) && !Field<ScriptArray>(m, mysteries, u"PendingPackages").count, "what has not stays away");
            Field<ScriptArray>(m, mysteries, u"Players").count = 0, state.load_package = load, state.has_package = there;
        }
        for (const auto& [path, up, down] : { std::tuple{ u"House.Cellar", 1, -1 }, { u"House.Ground", -1, 0 } })
        {
            const Members one = one_more(mind, u"CollectedMaps");
            one.Get<Text>(u"PathName") = path, one.Get<int32_t>(u"UpMap") = up, one.Get<int32_t>(u"DownMap") = down;
        }
        yes(maps, u"bDirty") = false;
        Expect(HasSomething(m, state, maps) && PagesOf(m, state, maps) == 4 && PageOfRecord(m, state, maps, name(u"House.Ground")) == 2 && PageOfRecord(m, state, maps, name(u"Elsewhere")) == -1 && RecordsOn(m, state, maps, 2).size() == 1, "each map has two pages");
        Expect(RecordBeside(m, state, maps, name(u"House.Cellar"), Neighbour::Before) == name(u"House.Ground") && RecordBeside(m, state, maps, name(u"House.Cellar"), Neighbour::After) == ScriptName{} && RecordBeside(m, state, maps, name(u"House.Cellar"), Neighbour::PageAfter) == name(u"House.Ground"), "the floor above, and the next map");
        ForgetRecords(m, maps, Forget::All);
        {
            Expect(yes(maps, u"bNeedDeduceCurrentMap"), "where the player is has to be found again");
            ScriptObject& ground = *world.Create(program.Find(u"GFxUI.SwfMovie"), u"House.Ground");
            const Members areas = Inside(m, mind, u"Volumes");
            ScriptArray& infos = areas.Get<ScriptArray>(u"Infos");
            InsertInArray(areas.ElementOf(u"Infos"), infos, 0, 1);
            areas.InList(u"Infos", 0).Get<ScriptObject*>(u"Map") = &ground, areas.InList(u"Infos", 0).Get<std::array<int32_t, 4>>(u"VolumeID") = areas.Get<std::array<int32_t, 4>>(u"ActiveVolumeID") = { 7, 0, 0, 0 };
            InList(m, mind, u"CollectedMaps", Field<ScriptArray>(m, mind, u"CollectedMaps"), 1).Get<Text>(u"Resource") = u"gfx://House/Ground";
            yes(maps, u"bNeedSortMaps") = true, ContentOpens(m, state, maps);
            Expect(page(maps, 0) == 2 && page(maps, 1) == 3 && !yes(maps, u"bNeedDeduceCurrentMap") && !yes(maps, u"bNeedSortMaps"), "it opens at the map of where the player is");
            for (int32_t i = 0; i < 2; i++)
                Steps::Append(m, maps, u"Players", Steps::At(Field<ScriptArray>(m, notes, u"Players"), i));
            const size_t before = pages.size();
            PaintPages(m, state, maps);
            Expect(pages.size() == before + 2 && pages[before].first && pages[before].second == std::vector<Text>{ u"source=gfx://House/Ground|bounds=default|" } && Steps::At(Field<ScriptArray>(m, maps, u"Cache"), 0) == &ground, "and its pages show it");
            Field<ScriptArray>(m, maps, u"Players").count = 0;
        }
        {
            const Members one = one_more(tips, u"Records");
            one.Get<ScriptName>(u"BriefTextID") = one.Get<ScriptName>(u"FullTextID") = name(u"tip5"), named(tips, u"LastAddedRecord") = name(u"tip5");
        }
        Expect(SpreadOverPages(m, state, tips, true) && page(tips, 0) == 2 && PageOfRecord(m, state, tips, name(u"tip5")) == 2, "a new tip is where it opens next");

        // ---- A book that lies around ----
        ScriptObject &sheets = content(u"SHGame.BookContent", u"Sheets"), &atlas = make(u"SHGame.Book", u"Atlas"), &picture = make(u"GFxUI.SwfMovie", u"Picture");
        named(atlas, u"Identifier") = name(u"Atlas"), Field<uint8_t>(m, atlas, u"Type") = 1, in(atlas, u"GuiSceneryClass") = Persons::ClassObject(m, program.Find(u"SHGame.GuiScenery_Book")), Inside(m, atlas, u"ActiveContent").Get<int32_t>(u"Index") = -1, yes(atlas, u"bUpdateActiveRecord") = true;
        one_more(sheets, u"Records").Get<ScriptObject*>(u"LeftPage") = &picture, one_more(sheets, u"Records"), yes(sheets, u"bDirty") = false;
        ScriptObject& saves = make(u"SHGame.Saves", u"Saves");
        const auto saved = [&] { return Field<ScriptArray>(m, saves, u"RegistredEntries").count; };
        in(sheets, u"SaveDataClass") = Persons::ClassObject(m, program.Find(u"SHGame.SavedSheets")), state.saves = &saves;
        const bool played = std::exchange(state.playing, true);
        AddContent(m, state, atlas, &sheets);
        Expect(saved() == 1 && InList(m, saves, u"RegistredEntries", Field<ScriptArray>(m, saves, u"RegistredEntries"), 0).Get<ScriptObject*>(u"Registrator") == &sheets, "its sheets are kept in saved games");
        Expect(!AskForBook(m, state, shelf, &atlas, {}) && !AskForBook(m, state, shelf, nullptr, {}), "only one is open at a time");
        const auto settle = [&] { // all that waits is done
            for (int i = 0; i < 10; i++)
                shelf_tick(1.0f), moves = false;
        };
        Ask<int>(m, shelf, u"CloseBook", name(u"Diary")), settle(), told.clear();
        Expect(!PagesTurn(state) && !Ask<bool>(m, *scenery, u"IsVisible"), "it is put away before another one is taken");
        ScriptObject& its_defaults = *m.DefaultObject(world.Refer(program.Find(u"SHGame.GuiScenery_Book").package, program.Find(u"SHGame.GuiScenery_Book").object));
        yes(its_defaults, u"bUseDynamicLightEnvironment") = yes(its_defaults, u"bUseWaterEffectOnMaterial") = true, real(its_defaults, u"AmbientLightCoefficient") = 0.25f;
        ScriptObject &light = make(u"SHGame.WetLensCameraComponent", u"Light"), &around = make(u"SHGame.WetLensCameraComponent", u"Around"), &shape = make(u"Engine.SkeletalMesh", u"Shape"), &skin = make(u"Engine.MaterialInstanceConstant", u"Skin");
        in(its_defaults, u"LightEnvironment") = &light, in(person, u"LightEnvironment") = &around, Field<std::array<float, 4>>(m, around, u"AmbientGlow") = { 1.0f, 2.0f, 3.0f, 4.0f };
        in(*in(its_defaults, u"Components"), u"SkeletalMesh") = &shape, Steps::Append(m, shape, u"Materials", &skin), Inside(m, place, u"WorldType").Get<uint8_t>(u"Current") = 1;
        Expect(AskForBook(m, state, shelf, &atlas, {}), "a book that is not on the shelf");
        shelf_tick(0.1f);
        ScriptObject& other = *in(atlas, u"Scenery");
        Expect(in(shelf, u"CurrentBook") == &atlas && Field<ScriptArray>(m, light, u"AffectedComponents").count == 3 && Field<std::array<float, 4>>(m, light, u"AmbientGlow") == std::array{ 1.25f, 2.25f, 3.25f, 4.0f }, "it is somewhat brighter than what is around the player");
        const ScriptArray& wet = Field<ScriptArray>(m, skin, u"ScalarParameterValues");
        Expect(wet.count == 1 && InList(m, skin, u"ScalarParameterValues", wet, 0).Get<float>(u"ParameterValue") == 0.5f, "and wet in the other world");
        ScriptObject &third = *in(other, u"Screen"), &reader = *in(third, u"Client");
        AdvanceFilm(m, state, *in(third, u"Movie"), 0.0f), yes(third, u"bLoaded") = true, turns(atlas), settle();
        Expect(PagesOf(m, state, sheets) == 4 && pages[pages.size() - 2].second.at(0).find(u"identifier=Transient_Picture|source=gfx://Transient/Picture|") == 0 && pages.back().second.at(0).empty(), "its pages are pictures");
        Expect(PageOfRecord(m, state, sheets, name(u"Transient.Picture")) == 0 && PageOfRecord(m, state, sheets, name(u"None1")) == -1 && RecordBeside(m, state, sheets, name(u"Transient.Picture"), Neighbour::PageAfter) == ScriptName{}, "a picture has a page");
        GuiActions can = BookActions(m, state, reader, third);
        Expect(can.All(m).size() == 5 && can.All(m)[0].Get<ScriptName>(u"Ident") == name(u"Drop") && can.All(m)[1].Get<ScriptName>(u"Ident") == name(u"Keep"), "one can keep it or not");
        Expect(Ask<bool>(m, reader, u"ExecuteAction", Text(u"Keep")) && Ask<bool>(m, shelf, u"ContainsBook", name(u"Atlas")) && !in(shelf, u"CurrentBook") && in(atlas, u"Scenery"), "then it is on the shelf");
        settle();
        for (const char16_t* const mover : { u"DettachComponent", u"AttachComponent" })
            Ask<int>(m, other, mover, uint8_t(1));
        Ask<int>(m, other, u"SetComponentVisible", uint8_t(1), true);
        ScriptObject& leaf = *(&in(other, u"Components"))[1];
        Expect(yes(leaf, u"bAttached") && !yes(leaf, u"HiddenGame") && fails([&] { Ask<int>(m, other, u"AttachComponent", uint8_t(3)); }, "no scenery has"), "each mesh alone");

        // ---- Steps of level scripts that open one ----
        {
            Ask<int>(m, shelf, u"CloseBook", name(u"Atlas")), settle();
            const ScriptDelegate heard_closed = Field<ScriptDelegate>(m, shelf, u"__NotifyClosed__Delegate"), heard_failed = Field<ScriptDelegate>(m, shelf, u"__NotifyOpenFailed__Delegate");
            const DefinitionId of_books = program.Find(u"SHGame.Book"), of_sheets = program.Find(u"SHGame.BookContent");
            ScriptObject &usual_book = *m.DefaultObject(world.Refer(of_books.package, of_books.object)), &step = make(u"SHGame.SeqAct_Book", u"Step");
            in(usual_book, u"GuiSceneryClass") = in(atlas, u"GuiSceneryClass"), Inside(m, usual_book, u"ActiveContent").Get<int32_t>(u"Index") = -1;
            in(step, u"BookClass") = world.Refer(of_books.package, of_books.object), in(step, u"BookContentClass") = world.Refer(of_sheets.package, of_sheets.object);
            for (const char16_t* const entry : { u"Open", u"Close" })
                one_more(step, u"InputLinks").Get<Text>(u"LinkDesc") = entry;
            for (const char16_t* const exit : { u"Read", u"Kept", u"Failed" })
                one_more(step, u"OutputLinks").Get<Text>(u"LinkDesc") = exit;
            one_more(step, u"Data").Get<ScriptObject*>(u"LeftPage") = &picture;
            constexpr uint32_t kRead = 0x82AEB270, kReads = 0x82AEB460, kHasRead = 0x82AEB308;
            const auto press = [&](int32_t input, bool on) { InList(m, step, u"InputLinks", Field<ScriptArray>(m, step, u"InputLinks"), input).Get<bool>(u"bHasImpulse") = on; };
            const auto fired = [&](int32_t output) { return std::exchange(InList(m, step, u"OutputLinks", Field<ScriptArray>(m, step, u"OutputLinks"), output).Get<bool>(u"bHasImpulse"), false); };
            const auto begins = [&](int32_t input) { press(input, true), ActivatePuzzleStep(m, state, step, kRead), press(input, false); };
            const auto ends = [&] { DeactivatePuzzleStep(m, state, step, kHasRead), settle(); };
            const auto is = [&] { return int(Field<uint8_t>(m, step, u"BookState")); };
            begins(1);
            Expect(!yes(step, u"bLatentExecution") && *UpdatePuzzleStep(m, state, step, kReads, 0.1f), "a step that is told to close a book does nothing else");
            for (const bool keeps : { false, true })
            {
                yes(step, u"bUserCanKeep") = keeps, named(step, u"Identifier") = keeps ? name(u"Letter") : ScriptName{}, real(info, u"RealTimeSeconds") = 12.5f;
                begins(0);
                ScriptObject* const made = in(step, u"Book");
                const ScriptArray* const parts = made ? &Field<ScriptArray>(m, *made, u"Contents") : nullptr;
                Expect(made && yes(step, u"bLatentExecution") && is() == 1 && parts->count == 1 && Field<ScriptArray>(m, *Steps::At(*parts, 0), u"Records").count == 1 && Field<int32_t>(m, *Steps::At(*parts, 0), u"TimeStamp") == 12 &&
                           (named(*made, u"Identifier") == name(u"Letter")) == keeps && (Field<uint8_t>(m, *made, u"Type") == 1) == keeps, "it makes a book of its pages, which the player may keep");
                Expect(!*UpdatePuzzleStep(m, state, step, kReads, 0.1f) && Field<ScriptDelegate>(m, shelf, u"__NotifyClosed__Delegate").object == &step, "the player reads it");
                if (keeps)
                    Expect(InsertBook(m, shelf, made, false), "and keeps it"), m.Tell(step, u"OnBookClosed", made);
                else
                    m.Tell(step, u"OnBookOpenFailed", made);
                Expect(*UpdatePuzzleStep(m, state, step, kReads, 0.1f) && is() == (keeps ? 0 : 2), "until it is closed, or cannot be opened");
                ends();
                Expect(fired(keeps ? 1 : 2) && !fired(0) && !in(step, u"Book") && !Field<ScriptDelegate>(m, shelf, u"__NotifyClosed__Delegate").object, "then the script hears how it was");
            }
            begins(0);
            Expect(in(step, u"Book") == FindBook(m, shelf, name(u"Letter")), "one that the player has is opened again"), Ask<int>(m, shelf, u"RemoveBook", name(u"Letter")), m.Tell(step, u"OnBookClosed", none), ends();
            Expect(fired(0) && !fired(1), "and may have been put away since");
            in(step, u"BookClass") = nullptr;
            Expect(fails([&] { begins(0); }, "a book of no kind"), "it needs to know what kind of book");
            ends();
            Field<ScriptDelegate>(m, shelf, u"__NotifyClosed__Delegate") = heard_closed, Field<ScriptDelegate>(m, shelf, u"__NotifyOpenFailed__Delegate") = heard_failed;
        }

        // ---- The player is somebody else, and the end ----
        PutBooksAway(m, state, shelf);
        Expect(!yes(other, u"bInitialized") && !yes(leaf, u"bAttached"), "nobody holds the books");
        PrepareBooks(m, state, shelf);
        Expect(yes(other, u"bInitialized") && yes(leaf, u"bAttached") && Ask<bool>(m, other, u"Initialize"), "the next one does");
        Ask<int>(m, shelf, u"RemoveBook", name(u"Atlas"));
        Expect(saved() == 1, "one that is taken away stays in saved games");
        Expect(!Ask<bool>(m, shelf, u"ContainsBook", name(u"Atlas")) && !in(atlas, u"Scenery"), "one is taken away"), InsertBook(m, shelf, &atlas, false);
        in(diary, u"GuiSceneryClass") = nullptr, Ask<int>(m, shelf, u"Clean"), told.clear();
        Expect(open(u"Diary", nullptr) && (shelf_tick(0.1f), heard("failed")) && !in(shelf, u"CurrentBook"), "without a scenery it does not open");
        Ask<int>(m, shelf, u"Destroy");
        Expect(!Field<ScriptArray>(m, shelf, u"Books").count && !Field<ScriptArray>(m, diary, u"Contents").count && !Field<ScriptDelegate>(m, mind, u"__OnNewMapCollected__Delegate").object, "an empty shelf");
        Expect(!saved(), "and nothing of it in saved games"), state.playing = played;
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

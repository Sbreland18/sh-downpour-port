// Loading the game: what a file says is given back to things and to the values of event graphs, the order in which a whole game comes back, and the
// levels that the player leaves and finds again. Also the settings that the game asks for when it goes on. On small packages made here (no game
// data). The comparison with the original is RunLoads and RunLevels in native/parity/saves_parity.inl.

#include "loading.h"
#include "loading_game.h"
#include "loading_hints.h"
#include "platform.h"
#include "player_settings.h"
#include "radios.h"
#include "reach.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "sha1.h"
#include "statistics.h"
#include "test_words.h"

#include <algorithm>
#include <bit>
#include <bit>
#include <cstdio>
#include <deque>
#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Values = std::vector<std::pair<std::u16string, std::u16string>>;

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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("URL", "text: Map texts: Op");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location Rotator: Rotation one: WorldInfo flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList Pauser things: StreamingLevels names: PreparingLevelNames real: TimeSeconds PauseDelay byte: NetMode flag: bRequestedBlockOnAsyncLoading");
        cls("Pawn", actor, "one: Controller"), cls("LevelStreamingVolume", actor, "flag: bDisabled");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player ProfileSettings");
        cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bShouldBeVisible bShouldBeLoaded bIsVisible bHasBeenAddedToWorld bHasUnloadRequestPending");
        cls("GameEngine", root, "one: OnlineSubsystem real: TimeBetweenPurgingPendingKillObjects things: GamePlayers URL: LastURL names: LevelsToLoadForPendingMapChange things: LoadedLevelsForPendingMapChange text: PendingMapChangeFailureDescription flag: bShouldCommitPendingMapChange");
        cls("LocalPlayer", root, "one: Actor whole: ControllerId");
        words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled"), words.Structure("SeqVarLink", "things: LinkedVariables");
        const int32_t op = cls("SequenceOp", root, "list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks"), variable = cls("SequenceVariable", root, "");
        cls("Sequence", op, "things: SequenceObjects NestedSequences"), cls("SequenceEvent", op, "whole: TriggerCount MaxTriggerCount");
        cls("SeqVar_Bool", variable, "whole: bValue"), cls("SeqVar_Int", variable, "whole: IntValue"), cls("SeqVar_Float", variable, "real: FloatValue"), cls("SeqVar_String", variable, "text: StrValue"), cls("SeqVar_Object", variable, "one: ObjValue");
        return m.Finish();
    }

    std::vector<uint8_t> Controls()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("OurPlayerController", m.Import("Engine", "PlayerController"), {});
        return m.Finish();
    }

    std::vector<uint8_t> Online()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Structure("Cache", "one: Profile delegates: ReadDelegates WriteDelegates");
        const int32_t service = m.Add("Class", "Service", 0);
        std::vector<Member> kept{ { "ProfileCache", "StructProperty", 0, words.structures["Cache"], 0, 4 } };
        m.PutName(m.Data(build.AddClass("Service", t.anything, kept, {}, 0, "None", service).defaults), "None");
        With(m, build, words, "OnlineSubsystemLive", service, "", { { "ReadProfileSettings", "byte: User one: Settings", "flag: ReturnValue" }, { "Heard", "byte: User flag: Done", "" } });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        Words words{ t, {} };
        for (const char* name : { "Vector", "Rotator" })
            words.structures[name] = m.Import("Engine", name);
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : anything, words(members)); };
        const auto loads = [&](const char* name, int32_t parent, const std::string& members, std::vector<Task> more = {}) {
            more.push_back({ "Load", "one: Data", "" });
            return With(m, build, words, name, parent ? parent : anything, members, std::move(more));
        };
        cls("Nothing", 0, ""), cls("SHPlayerController", m.Import("OurGameFramework", "OurPlayerController"), "");
        // The game
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", 0, "names: Keys list-GameStat: Values flag: bSuspended");
        words.Structure("Kind", "byte: Current"), With(m, build, words, "SHWorldState", anything, "Kind: WorldType", { { "SwitchWorldType", "byte: To real: Seconds", "" } });
        std::vector<Task> settings;
        std::deque<std::string> texts; // the functions point to their names
        const auto keep = [&](std::string name) { return texts.emplace_back(std::move(name)).c_str(); };
        for (const char* flag : { "InvertLookAxisX", "InvertLookAxisY", "SubtitlesEnabled", "TipsEnabled", "HighlightingEnabled" })
            settings.push_back({ keep(std::string("Get") + flag), "", "flag: ReturnValue" }), settings.push_back({ keep(std::string("Set") + flag), "flag: To", "" });
        settings.push_back({ "GetHintsEnabled", "flag: AsSet", "flag: ReturnValue" }), settings.push_back({ "SetHintsEnabled", "flag: To", "" });
        for (const char* chosen : { "AdventureDifficulty", "GameDifficulty", "ThreeDeeMode" })
            settings.push_back({ keep(std::string("Get") + chosen), "", "byte: ReturnValue" }), settings.push_back({ keep(std::string("Set") + chosen), "byte: To", "" });
        for (const char* part : { "DisplayGamma", "EyeSeparation" })
            settings.push_back({ keep(std::string("Get") + part), "", "real: ReturnValue" }), settings.push_back({ keep(std::string("Set") + part), "real: To", "" });
        settings.push_back({ "NotifyConfigChanged", "flag: Now", "" }), settings.push_back({ "CallConfigChangedDelegates", "", "" });
        settings.push_back({ "OnProfileSettingsChanged", "one: Settings", "" }), settings.push_back({ "SetupOnProfileSettingsChangedDelegate", "text: Callback", "" });
        words.Structure("Item", "flag: bUnlocked"), cls("Collectibles", 0, "list-Item: Items"), words.Structure("Prize", "flag: m_Unlocked"), cls("SHPickupsManager", 0, "list-Prize: m_UnlockableRecords flag: m_Unlocked");
        settings.push_back({ "AddConfigChangedDelegate", "one: Who name: How", "flag: ReturnValue" }), settings.push_back({ "RemoveConfigChangedDelegate", "one: Who name: How", "" });
        With(m, build, words, "SHGameInfo", actor, "one: GameStats HUD WorldState BookCase byte: SHAdventureDifficulty SHGameDifficulty whole: TownTravel flag: bConfigChanged delegates: ConfigChangedDelegates things: CleanRequesters", settings);
        words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), words.Structure("OnlineProfileSetting", "byte: Owner SettingsProperty: ProfileSetting");
        words.Structure("SettingsPropertyPropertyMetaData", "whole: Id name: Name byte: MappingType");
        cls("Profile", 0, "byte: AsyncState whole: VersionNumber list-SettingsPropertyPropertyMetaData: ProfileMappings list-OnlineProfileSetting: ProfileSettings DefaultSettings wholes: ProfileSettingIds delegate: __OnSettingsChanged__Delegate __NotifySettingValueUpdated__Delegate");
        // Things, and what was saved about them
        const int32_t data = cls("SHGameSaveDataContainer", 0, "texts: RequiredPackages byte: LoadMode flag: AllowFind AllowCreate");
        cls("ThingData", data, "whole: Number text: Said"), loads("Thing", actor, "whole: Number one: World");
        cls("SHPawnSaveData", data, "flag: PlayerPawn"), cls("SHPawn", m.Import("Engine", "Pawn"), "whole: Health"), cls("BookCase", 0, "things: Books"), cls("Book", 0, "one: Scenery");
        loads("SHTriggerVolume", actor, "flag: m_Enabled"), cls("SHTriggerVolumeSaveData", data, "flag: m_Enabled");
        loads("SHDamageVolume", actor, "flag: m_Enabled whole: m_DmgAccum"), cls("SHDamageVolumeSaveData", data, "flag: m_Enabled whole: m_DmgAccum");
        loads("SmashableActor", actor, "one: SaveDataTmp"), cls("SmashableActorSaveData", data, "");
        loads("SeqAct_AIPawnFactory", m.Import("Engine", "SequenceOp"), "flag: m_Spawned"), cls("AIPawnFactorySaveData", data, "flag: m_Spawned");
        words.Structure("Puzzle", "text: Identifier Data"), loads("PuzzleManager", 0, "list-Puzzle: Store"), cls("PuzzleSaveData", data, "texts: Identifiers Data");
        words.Structure("Table", "reals: Profile"), loads("PsychoProfile", 0, "Table: TheTable"), cls("PsychoProfileSaveData", data, "reals: Profile");
        loads("RichPresenceManager", 0, "whole: m_LocationVal m_ActivityVal real: m_ActivityTime", { { "UpdateRichPresence", "whole: Player", "" } }), cls("RichPresenceManagerSaveData", data, "whole: m_Location m_Activity real: m_ActivityTime");
        const int32_t entity = loads("EntityBase", actor, "flag: m_IsEnabled one: m_MapComponent"), of_entity = cls("EntityBaseSaveData", data, "flag: m_IsEnabled m_IsVisibleOnMap");
        cls("SHMapComponent", 0, "flag: bIsExplored"), loads("BreakableGlass", entity, "whole: m_Durability"), cls("BreakableGlassSaveData", of_entity, "whole: m_Durability");
        loads("ActionPoint2", entity, "whole: m_ActiveCompIndex things: m_CompList"), cls("ActionPoint2SaveData", of_entity, "whole: m_ActiveCompIndex");
        words.Structure("Which", "whole: Dummy"), words.Structure("Track", "things: AudioComponents Which: Track real: Duration"), words.Structure("Tune", "byte: Type text: SpeechID one: Wave1 Wave2 real: BlendTime"), loads("Radio", entity, "list-Tune: TrackList TrackList2 one: IdleLoopWave Track: CurrentTrack LastTrack flag: bLoopTrackList bSubtitlesVisible bIsTurnedOn byte: InternalState whole: CurrentTrackIndex CurrentTrackListIndex real: FadeTime", { { "BeforeLoad", "", "" } });
        cls("RadioSaveData", of_entity, "byte: InternalState whole: CurrentTrackIndex CurrentTrackListIndex");
        // The diary
        words.Structure("Tip", "name: BriefTextID FullTextID"), words.Structure("Task", "name: TitleId TextID byte: LifeSpan whole: Count MaxCount flag: bEasy bNormal bHard byte: State"), words.Structure("Page", "whole: PageIdx");
        const auto part = [&](const char* name, const std::string& members) { // with three pages that can be seen
            std::vector<Member> own = words("Page: VisiblePages things: Pages flag: bDirty " + members), given = words("one: Data");
            own[0].count = 3, given[0].flags |= kParameter;
            const int32_t object = m.Add("Class", name, 0), load = build.Add(object, "Load", 0, kDefined | kNative, given, nullptr).object;
            m.PutName(m.Data(build.AddClass(name, anything, own, { { "Load", load } }, 0, "None", object).defaults), "None");
        };
        part("Notes", "names: Records"), cls("NotesSaveData", data, "whole: FirstPage texts: Records");
        part("Tips", "list-Tip: Records"), cls("TipsSaveData", data, "whole: FirstPage texts: BriefTexts FullTexts");
        part("Objectives", "list-Task: Records things: Objectives"), cls("ObjectivesSaveData", data, "whole: FirstPage texts: Titles Texts wholes: LifeSpans Count MaxCount Easy Normal Hard States");
        cls("Objective", actor, "Task: Record one: m_MapComponent");
        // Who keeps all that
        words.Structure("Entry", "one: Registrator Container"), words.Structure("Needs", "one: Obj things: Targets"), words.Structure("SaveRecord", "text: InstancePath one: Container");
        cls("SHGameSaveRegistrator", 0, "list-Entry: RegistredEntries list-Needs: RegistredDependenciesData list-SaveRecord: Records texts: DependencyTable"), cls("SeqEvent_SavedVariable", m.Import("Engine", "SequenceEvent"), "");
        words.Structure("Waiting", "text: m_Level one: m_Save whole: m_SpawningTries"), words.Structure("Prerequisity", "text: m_Name one: m_object whole: m_ID");
        cls("LoadingSubsystem", 0, "list-Waiting: m_SaveDataForLoad list-Prerequisity: m_Prerequisities things: m_ThisFrameSpawnedPawns whole: m_FrameSpawnedPawnsLimit m_MaximalSpawningTries");
        words.Structure("TimeStamp", "whole: Year Month Day Hour Minute Second");
        cls("SHGameSaveDetails", cls("SHGameSaveDetailsBase", 0, "whole: Version byte: save_type TimeStamp: save_timestamp text: save_guid"),
            "text: save_map save_name save_path save_path_short real: save_elapsed whole: save_seq_no branch_id text: branch_base whole: world_type difficulty_game difficulty_puzzle texts: gamestats_keys wholes: gamestats_types texts: gamestats_values text: Owner");
        words.Structure("TempListEntry", "whole: save_type text: Path ShortPath whole: Size"), cls("Templist", 0, "list-TempListEntry: List"), cls("Savelist", 0, "things: List");
        words.Structure("StreamingLevel", "name: LevelName flag: bShouldBeVisible bShouldBeLoaded");
        With(m, build, words, "SHGameSaveMgr", anything,
             "list-StreamingLevel: StreamingLevels flag: LoadInProgress SaveInProgress SaveIconIsShown ShouldCancelLoading text: CurrentSaveName CurrentFilename CurrentFilenameShort one: CurrentSaveDetails LastSaveDetails Templist Savelist real: SaveIconTimeToHide SaveIconShowTime",
             { { "PauseGame", "one: Who flag: Pause", "" } });
        return m.Finish();
    }

    struct Thing
    {
        std::u16string cls, path;
        Values values;
    };

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *engine = nullptr, *manager = nullptr, *known = nullptr, *parts = nullptr, *game = nullptr, *player = nullptr, *worlds = nullptr, *numbers = nullptr, *profile = nullptr;
        std::vector<std::u16string> fetched, maps;
        std::vector<std::pair<ScriptObject*, ScriptObject*>> told;
        std::vector<int> switched, paused;
        ScriptObject* world_then = nullptr;
        int made = 0, heard = 0, silent = 0, presence = 0;

        auto make(std::u16string cls, std::u16string path = {}) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            if (path.empty())
                path = u"Things.thing" + std::u16string(number.begin(), number.end());
            return *world.Create(program.Find(cls.find(u'.') == std::u16string::npos ? u"SHGame." + cls : cls), path);
        }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto list(ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); }
        auto name(const std::u16string& n) { return machine.NameFrom(n); }
        auto of(ScriptObject& o) { return Members(machine, *o.type, o.data); }
        template <class T> static void put(const Members& of, const char16_t* n, const T& what)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        }
        template <class T> void fill(ScriptObject& o, const char16_t* n, std::initializer_list<T> what)
        {
            for (const T& one : what)
                put(of(o), n, one);
        }
        static auto more(const Members& of, const char16_t* n)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            return of.InList(n, all.count - 1);
        }
        auto entry(ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); }
        void clear(ScriptObject& o, const char16_t* n) { ResizeArray(ElementOf(machine, o, n), list(o, n), 0); }
        template <class Problem = ScriptError> static bool fails(const std::function<void()>& what)
        {
            try
            {
                what();
            }
            catch (const Problem&)
            {
                return true;
            }
            return false;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            RegisterSavedGames(machine, state), RegisterPlayerSettings(machine, state), RegisterLoading(machine, state), RegisterRadios(machine, state);
            machine.Register(u"SHGame.Thing.Load", [this](NativeCall& c) {
                ScriptObject* const data = c.Get<ScriptObject*>(0);
                told.push_back({ c.self, data }), whole(*c.self, u"Number") = whole(*data, u"Number"), world_then = in(*c.self, u"WorldInfo");
            });
            machine.Register(u"SHGame.SHWorldState.SwitchWorldType", [this](NativeCall& c) { switched.push_back(c.Get<uint8_t>(0)); });
            machine.Register(u"SHGame.SHGameInfo.CallConfigChangedDelegates", [this](NativeCall&) { heard++; });
            machine.Register(u"SHGame.SHGameSaveMgr.PauseGame", [this](NativeCall& c) { paused.push_back(c.Get<ScriptObject*>(0) == player && c.Get<bool>(1)); });
            machine.Register(u"SHGame.RichPresenceManager.UpdateRichPresence", [this](NativeCall& c) { presence = c.Get<int32_t>(0); });
            info = &make(u"Engine.WorldInfo", u"Main.Info"), engine = &make(u"Engine.GameEngine"), manager = &make(u"SHGameSaveMgr"), known = &make(u"Savelist"), parts = &make(u"Templist");
            game = &make(u"SHGameInfo", u"Main.Game"), player = &make(u"SHPlayerController", u"Main.Player"), worlds = &make(u"SHWorldState"), numbers = &make(u"GameStats"), profile = &make(u"Profile");
            ScriptObject& local = make(u"Engine.LocalPlayer");
            state.levels.resize(2), state.levels[0].object = &make(u"Nothing", u"Main.Level"), state.levels[0].actors = { info, nullptr, game, player }, state.levels[1].object = &make(u"Nothing", u"Town.Level");
            in(*info, u"Game") = game, in(*info, u"ControllerList") = player, in(*player, u"Player") = &local, in(local, u"Actor") = player, whole(local, u"ControllerId") = 3, put(of(*engine), u"GamePlayers", &local);
            in(*game, u"WorldState") = worlds, in(*game, u"GameStats") = numbers;
            state.engine = engine, state.saves = &make(u"SHGameSaveRegistrator"), state.subsystems = { nullptr, state.saves, manager }, state.playing = true;
            in(*manager, u"Savelist") = known, in(*manager, u"Templist") = parts;
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHSuper";
            state.saved.now = [] { return EngineState::SavedGames::Time{ 2024, 3, 0, 7, 9, 5, 2, 0 }; };
        }

        // ---- Files ----

        static void values(SaveWriter& out, const Values& all)
        {
            out.Int(int32_t(all.size()));
            for (const auto& [called, value] : all)
                out.Text(called), out.Byte(0), out.Text(value);
        }
        static std::vector<std::byte> things(const std::vector<Thing>& all, std::initializer_list<const char16_t*> packages = {})
        {
            SaveWriter out;
            out.Int(int32_t(all.size())), out.Int(0);
            for (const Thing& one : all)
                out.Text(u"Class SHGame." + one.cls), out.Text(one.path), values(out, one.values);
            out.Change(4, int32_t(out.Place())), out.Int(int32_t(packages.size()));
            for (const char16_t* package : packages)
                out.Text(package);
            return out.Bytes();
        }
        bool load(const std::vector<std::byte>& bytes, LoadFor which = LoadFor::All)
        {
            told.clear();
            SaveReader reader(bytes);
            return LoadThings(machine, state, reader, u"Town", which);
        }

        void Files()
        {
            SaveWriter out;
            out.Byte(200), out.Int(-2), out.Float(0.5f), out.Text(u"Ab"), out.Text(u"\u0416a"), out.Text(u"");
            SaveReader reader(out.Bytes());
            Expect(reader.Byte() == 200 && reader.Int() == -2 && reader.Float() == 0.5f && reader.Text() == u"Ab" && reader.Text() == u"\u0416a" && reader.Text().empty() && reader.Place() == reader.Size(), "a file is read as it was written");
            Expect(fails<FormatError>([&] { reader.Byte(); }), "up to its end");
            const auto broken = [&](int32_t length) { SaveWriter bad; bad.Int(length), bad.Byte('a'), bad.Byte(0); return fails<FormatError>([&] { SaveReader(bad.Bytes()).Text(); }); };
            Expect(broken(3) && broken(-2) && broken(INT32_MIN) && !broken(2) && !broken(-1), "a text can't be longer than the rest");

            ScriptObject& data = make(u"ThingData");
            const auto read = [&](const Values& all) { SaveWriter one; values(one, all); SaveReader of_it(one.Bytes()); return ReadVariables(machine, data, of_it); };
            Expect(read({ { u"number", u"7" }, { u"Said", u"Hello" }, { u"LoadMode", u"1" } }) && whole(data, u"Number") == 7 && text(data, u"Said") == u"Hello" && byte(data, u"LoadMode") == 1, "values by name, also those of the parents");
            Expect(!read({ { u"Colour", u"3" }, { u"Number", u"8" } }) && whole(data, u"Number") == 8, "one that there is not");
        }

        void Things()
        {
            ScriptObject &door = make(u"Thing", u"Town.Door"), &gone = make(u"Thing", u"Town.Gone");
            make(u"Nothing", u"Town.Plain");
            yes(gone, u"bDeleteMe") = true;
            const auto bytes = things({ { u"ThingData", u"Town.Door", { { u"Number", u"5" } } }, { u"ThingData", u"Town.Gone", {} }, { u"ThingData", u"Town.Nobody", {} }, { u"ThingData", u"Town.Plain", {} } }, { u"Town", u"Main", u"town" });
            put(of(*state.saves), u"DependencyTable", std::u16string(u"old")), more(of(*state.saves), u"Records"), more(of(*state.saves), u"RegistredEntries");
            Expect(load(bytes) && told.size() == 1 && told[0].first == &door && whole(door, u"Number") == 5, "a thing is told what was saved about it");
            Expect(world_then == info && !in(door, u"WorldInfo"), "and knows its world meanwhile");
            const ScriptArray &records = list(*state.saves, u"Records"), &needs = list(*state.saves, u"DependencyTable");
            Expect(records.count == 4 && entry(*state.saves, u"Records", 2).Get<std::u16string>(u"InstancePath") == u"Town.Nobody" && entry(*state.saves, u"Records", 0).Get<ScriptObject*>(u"Container") == told[0].second && told[0].second, "all are noted");
            Expect(needs.count == 2 && reinterpret_cast<const std::u16string*>(needs.data)[1] == u"Main" && list(*state.saves, u"RegistredEntries").count == 0, "and what they need, once");
            Expect(load(things({ { u"ThingData", u"Town.Plain", {} }, { u"ThingData", u"Town.Door", { { u"Number", u"6" } } } })) && whole(door, u"Number") == 6 && told.size() == 1, "one that can't be told anything doesn't matter");
            const auto mode = [&](const char16_t* own, LoadFor which) { return load(things({ { u"ThingData", u"Town.Door", { { u"LoadMode", own } } } }), which) && told.size() == 1; };
            Expect(mode(u"0", LoadFor::Loaded) && !mode(u"1", LoadFor::Loaded) && mode(u"1", LoadFor::Returned) && !mode(u"0", LoadFor::Returned) && mode(u"1", LoadFor::All), "each when it wants to be");
            Expect(load(things({ { u"Strange", u"Town.Door", {} }, { u"ThingData", u"Town.Door", { { u"Colour", u"1" } } } })) && told.empty() && records.count == 0, "nor what nobody knows any more");
            Expect(!load({}) && !load(std::vector<std::byte>(8)), "an empty file");
            Expect(fails<NotWritten>([&] { load(things({}, { u"Forest" })); }), "a package that is missing is not written, and says so");
            ScriptObject& puzzles = make(u"PuzzleManager");
            const auto found = things({ { u"PuzzleSaveData", u"Old.Puzzles", { { u"AllowFind", u"True" } } } });
            Expect(load(found), "nobody is there");
            state.subsystems.push_back(&puzzles), more(of(puzzles), u"Store");
            Expect(load(found) && list(puzzles, u"Store").count == 0, "one that has another name now");
            Expect(load(things({ { u"NotesSaveData", u"x.y", { { u"AllowFind", u"True" } } }, { u"SHGameInfoSaveData", u"x.y", {} }, { u"ThingData", u"x.y", { { u"AllowFind", u"True" }, { u"AllowCreate", u"True" } } } })) && told.empty(), "or none");
            const auto player_is_saved = [&] { return load(things({ { u"SHPawnSaveData", u"x.y", { { u"PlayerPawn", u"True" }, { u"AllowFind", u"True" } } } })) && told.empty(); };
            const bool nobody = player_is_saved();
            ScriptObject &body = make(u"SHPawn"), &shelf = make(u"BookCase");
            in(*player, u"Pawn") = &body, in(*game, u"BookCase") = &shelf, put(of(shelf), u"Books", &make(u"Book"));
            Expect(nobody && player_is_saved() && in(*player, u"Pawn") == &body, "the body that the player has until then is not the one that was saved");
            in(*player, u"Pawn") = in(*game, u"BookCase") = nullptr;
        }

        void Waiting()
        {
            ScriptObject &loading = make(u"LoadingSubsystem"), &level = make(u"Engine.LevelStreaming"), &skin = make(u"Nothing", u"Town.Skin");
            state.subsystems.push_back(&loading), whole(loading, u"m_FrameSpawnedPawnsLimit") = 1, whole(loading, u"m_MaximalSpawningTries") = 2;
            const auto someone = things({ { u"SHPawnSaveData", u"Town.Someone", { { u"RequiredPackages", u"(\"Town.Skin\",\"town.skin\")" } } } });
            load(someone);
            const ScriptArray &waiting = list(loading, u"m_SaveDataForLoad"), &needs = list(loading, u"m_Prerequisities");
            Expect(waiting.count == 1 && entry(loading, u"m_SaveDataForLoad", 0).Get<std::u16string>(u"m_Level") == u"Town" && list(*state.saves, u"Records").count == 0, "people wait to appear");
            Expect(needs.count == 1 && entry(loading, u"m_Prerequisities", 0).Get<ScriptObject*>(u"m_object") == &skin, "until what they need is there");
            ScriptObject& data = *entry(loading, u"m_SaveDataForLoad", 0).Get<ScriptObject*>(u"m_Save");
            const auto turn = [&] { BringWaiting(machine, state, loading); return waiting.count; };
            Expect(turn() == 1, "and their level");
            Field<ScriptName>(machine, level, u"PackageName") = name(u"Town"), put(of(*info), u"StreamingLevels", &level), put(of(*info), u"StreamingLevels", static_cast<ScriptObject*>(nullptr));
            yes(level, u"bIsVisible") = true;
            Expect(turn() == 1, "which is to be seen");
            yes(level, u"bShouldBeVisible") = true, entry(loading, u"m_Prerequisities", 0).Get<ScriptObject*>(u"m_object") = nullptr;
            Expect(turn() == 1, "not without their things");
            entry(loading, u"m_Prerequisities", 0).Get<ScriptObject*>(u"m_object") = &skin, whole(loading, u"m_FrameSpawnedPawnsLimit") = 0;
            Expect(turn() == 1, "nor more than are allowed");
            // Somebody who can't be made is tried as often as is allowed
            entry(loading, u"m_SaveDataForLoad", 0).Get<ScriptObject*>(u"m_Save") = &make(u"ThingData"), whole(loading, u"m_FrameSpawnedPawnsLimit") = 1;
            Expect(turn() == 1 && entry(loading, u"m_SaveDataForLoad", 0).Get<int32_t>(u"m_SpawningTries") == 1 && needs.count == 1, "a first try");
            Expect(turn() == 0 && needs.count == 0, "and the last one");
            Expect(yes(data, u"PlayerPawn") == false, "they are not the player");
            clear(*info, u"StreamingLevels"), state.subsystems.pop_back();
        }

        void Graphs()
        {
            ScriptObject &flag = make(u"Engine.SeqVar_Bool", u"Town.Flag"), &number = make(u"Engine.SeqVar_Int", u"Town.Number"), &part = make(u"Engine.SeqVar_Float", u"Town.Part"), &said = make(u"Engine.SeqVar_String", u"Town.Said"), &other = make(u"Engine.SeqVar_Object", u"Town.Other");
            SaveWriter out;
            out.Int(5);
            out.Byte(1), out.Text(u"Town.Flag"), out.Int(1), out.Byte(2), out.Text(u"Town.Number"), out.Int(17), out.Byte(3), out.Text(u"Town.Said"), out.Text(u"Hello"), out.Byte(5), out.Text(u"Town.Other"), out.Byte(4), out.Text(u"Town.Part"), out.Float(2.5f);
            const auto event = [&](int32_t count, int32_t most, int links) -> ScriptObject& {
                ScriptObject& one = make(u"SeqEvent_SavedVariable");
                whole(one, u"TriggerCount") = count, whole(one, u"MaxTriggerCount") = most;
                for (int i = 0; i < links; i++)
                    more(of(one), u"OutputLinks");
                return one;
            };
            const std::vector<ScriptObject*> events{ &event(0, 2, 2), &event(2, 2, 2), &event(0, 1, 2), &event(0, 2, 1) };
            SaveReader reader(out.Bytes());
            ReadValues(machine, reader, events);
            Expect(whole(flag, u"bValue") == 1 && whole(number, u"IntValue") == 17 && real(part, u"FloatValue") == 2.5f && text(said, u"StrValue").empty() && !in(other, u"ObjValue") && reader.Place() == reader.Size(), "the values of an event graph, except texts, as in the original");
            const auto fired = [&](ScriptObject* one) { const ScriptArray& links = list(*one, u"OutputLinks"); return links.count > 1 && entry(*one, u"OutputLinks", 1).Get<bool>(u"bHasImpulse"); };
            Expect(fired(events[0]) && !fired(events[1]) && !fired(events[2]) && !fired(events[3]) && !entry(*events[0], u"OutputLinks", 0).Get<bool>(u"bHasImpulse"), "and those who wait for them go on");
            SaveWriter wrong;
            wrong.Int(4), wrong.Byte(2), wrong.Text(u"Town.Flag"), wrong.Byte(1), wrong.Text(u"Town.Number"), wrong.Byte(1), wrong.Text(u"Town.Said"), wrong.Byte(1), wrong.Text(u"Town.Part");
            SaveReader of_it(wrong.Bytes());
            ReadValues(machine, of_it, {});
            Expect(whole(flag, u"bValue") == 1 && whole(number, u"IntValue") == 17 && of_it.Place() == of_it.Size(), "a value of another kind is not taken");
        }

        // ---- A whole game ----

        static void body(SaveWriter& out)
        {
            out.Float(1), out.Float(2), out.Float(3), out.Int(4), out.Int(5), out.Int(6);
        }
        static std::vector<std::byte> levels(const std::vector<std::pair<const char16_t*, bool>>& all, std::initializer_list<const char16_t*> areas)
        {
            SaveWriter out;
            body(out), out.Int(int32_t(all.size()));
            for (const auto& [called, visible] : all)
                out.Text(called), out.Byte(1), out.Byte(1), out.Byte(visible);
            out.Int(int32_t(areas.size()));
            for (const char16_t* one : areas)
                out.Text(one), out.Byte(1);
            return out.Bytes();
        }
        static std::vector<std::byte> nowhere(const std::vector<std::byte>& of_things)
        {
            SaveWriter out;
            body(out);
            const size_t before = out.Place();
            out.Raw(of_things), out.Change(before + 4, int32_t(before) + int32_t(std::to_integer<int>(of_things[4]) << 24 | std::to_integer<int>(of_things[5]) << 16 | std::to_integer<int>(of_things[6]) << 8 | std::to_integer<int>(of_things[7])));
            return out.Bytes();
        }
        struct Piece
        {
            int32_t kind;
            std::u16string called, own;
            std::vector<std::byte> bytes;
        };
        static std::vector<std::byte> file(const Values& details, const std::vector<Piece>& pieces)
        {
            SaveWriter out;
            out.Int(2);
            for (int i = 0; i < 5; i++)
                out.Int(0);
            out.Int(0), values(out, details), out.Int(int32_t(pieces.size()));
            for (const Piece& one : pieces)
                out.Int(one.kind), out.Text(one.called), out.Text(one.own), out.Int(int32_t(one.bytes.size())), out.Raw(one.bytes);
            std::vector<std::byte> bytes = out.Bytes();
            std::ranges::copy(Sha1(bytes), bytes.begin() + 4);
            return bytes;
        }

        ScriptObject& streamed(const char16_t* called)
        {
            ScriptObject& one = make(u"Engine.LevelStreaming");
            return Field<ScriptName>(machine, one, u"PackageName") = name(called), put(of(*info), u"StreamingLevels", &one), one;
        }

        void Whole()
        {
            ScriptObject &details = make(u"SHGameSaveDetails"), &main = streamed(u"Main"), &town = streamed(u"Town"), &lake = streamed(u"Lake"), &old = streamed(u"Old");
            ScriptObject &area = make(u"Engine.LevelStreamingVolume", u"Main.Area"), &second = make(u"Engine.LevelStreamingVolume", u"Main.Second"), &all = make(u"Thing", u"Main.All"), &tree = make(u"Thing", u"Town.Tree");
            state.levels[0].actors.push_back(&area), state.levels[0].actors.push_back(&second);
            text(details, u"save_name") = u"First", text(details, u"save_path_short") = u"short1", real(details, u"save_elapsed") = 77.5f, whole(details, u"world_type") = 1, whole(details, u"difficulty_game") = 2, whole(details, u"difficulty_puzzle") = 1;
            for (const auto& [key, kind, value] : { std::tuple(u"some.count", 0, u"12"), std::tuple(u"some.part", 1, u"0.25"), std::tuple(u"some.text", 2, u"abc"), std::tuple(u"nothing", 9, u"9") })
                put(of(details), u"gamestats_keys", std::u16string(key)), put(of(details), u"gamestats_types", int32_t(kind)), put(of(details), u"gamestats_values", std::u16string(value));
            put(of(*known), u"List", static_cast<ScriptObject*>(nullptr)), put(of(*known), u"List", &make(u"SHGameSaveDetails")), put(of(*known), u"List", &details);
            const auto start = [&] { return LoadTheGame(machine, state, *manager, u"SHORT1"); };
            Expect(!start(), "nobody fetches files");
            state.saved.fetch = [this](const std::u16string& which) { fetched.push_back(which); };
            yes(*manager, u"SaveInProgress") = true;
            Expect(!start() && fetched.empty(), "not while the game is being saved");
            yes(*manager, u"SaveInProgress") = false;
            Expect(fails([&] { LoadTheGame(machine, state, *manager, u"other"); }), "nor one that nobody knows");
            more(of(*parts), u"List").Get<std::u16string>(u"Path") = u"T_R_OLD", state.saved.parts.push_back({ 1, u"T_R_OLD", {} }), more(of(*state.saves), u"RegistredEntries").Get<ScriptObject*>(u"Registrator") = &tree;
            whole(*game, u"TownTravel") = 2, state.saved.silence = [this](bool) { silent++; }, state.clear_up = false;
            Expect(start() && fetched == std::vector<std::u16string>{ u"SHORT1" } && silent == 1 && paused == std::vector<int>{ 1 } && state.clear_up && whole(*game, u"TownTravel") == 0, "a saved game is asked for");
            Expect(yes(*manager, u"LoadInProgress") && yes(*manager, u"SaveIconIsShown") && real(*manager, u"SaveIconShowTime") == 1 && text(*manager, u"CurrentSaveName") == u"First" && text(*manager, u"CurrentFilename") == u"001_SHSuper_SHORT1" && text(*manager, u"CurrentFilenameShort") == u"SHORT1" && state.saved.sign_is_there,
                   "and the player sees that");
            Expect(list(*parts, u"List").count == 0 && state.saved.parts.empty() && list(*state.saves, u"RegistredEntries").count == 0, "what was there before is forgotten");
            Expect(!start(), "one after the other");
            TickLoading(machine, state);
            Expect(maps.empty(), "until the file is there nothing happens");

            const auto whole_game = file({ { u"save_name", u"First" } }, { { 3, u"T_PART_VISIBILITY", u"a", levels({ { u"Town", true }, { u"Lake", false }, { u"Sea", true } }, { u"Main.Second", u"Main.Nothing" }) },
                                                                               { 4, u"T_TRANSIENT", u"b", nowhere(things({ { u"ThingData", u"Main.All", { { u"Number", u"3" } } } })) },
                                                                               { 1, u"T_R_TOWN", u"c", things({ { u"ThingData", u"Town.Tree", { { u"Number", u"4" } } } }) } });
            auto bad = whole_game;
            bad.back() ^= std::byte(1);
            const auto take = [&](const std::vector<std::byte>& bytes) { return TakeSavedGame(machine, state, *manager, bytes); };
            Expect(!take(bad) && yes(*manager, u"ShouldCancelLoading") && !take({}) && !take(std::vector<std::byte>(23)) && state.saved.gives_up_in == 10 && !state.saved.levels, "a broken file");
            for (int i = 0; i < 9; i++)
                TickLoading(machine, state);
            const bool before = state.saved.broken;
            TickLoading(machine, state);
            Expect(!before && state.saved.broken && maps.empty(), "of which the player is told a little later");
            Expect(fails([&] { take(file({}, {})); }), "one that does not say where the player was");
            auto longer = file({}, { { 1, u"x", u"y", {} } });
            longer.back() = std::byte(1), std::fill_n(longer.begin() + 4, 20, std::byte{}), std::ranges::copy(Sha1(longer), longer.begin() + 4);
            Expect(fails<FormatError>([&] { take(longer); }), "or has less than it says");
            in(*manager, u"LastSaveDetails") = nullptr, clear(*parts, u"List"), state.saved.parts.clear();
            Expect(take(whole_game) && state.saved.parts.size() == 3 && list(*parts, u"List").count == 3 && state.saved.levels && text(*in(*manager, u"LastSaveDetails"), u"save_name") == u"First", "a good one has all parts");

            Expect(fails([&] { TickLoading(machine, state); }), "nobody can load the map");
            clear(*manager, u"StreamingLevels"), take(whole_game);
            bool then = false;
            state.saved.go_to = [&](const std::u16string& where) { maps.push_back(where), then = state.saved.changes_map; };
            yes(*info, u"bRequestedBlockOnAsyncLoading") = true, state.areas_wait = 0, state.game_was_loaded = false, yes(old, u"bShouldBeLoaded") = true, yes(old, u"bShouldBeVisible") = true;
            yes(*engine, u"bShouldCommitPendingMapChange") = true, text(*engine, u"PendingMapChangeFailureDescription") = u"x", put(of(*engine), u"LevelsToLoadForPendingMapChange", name(u"x")), put(of(*info), u"PreparingLevelNames", name(u"x")), yes(main, u"bShouldBeLoaded") = true;
            state.saved.asks_for_levels_in = 0, switched.clear(), heard = 0;
            TickLoading(machine, state);
            Expect(maps == std::vector<std::u16string>{ u"SHSuper?chapter=Town" } && then && !state.saved.changes_map && state.areas_wait == 1 && state.game_was_loaded && !yes(*info, u"bRequestedBlockOnAsyncLoading"), "the map comes back as if the first level had been chosen");
            Expect(!yes(old, u"bShouldBeLoaded") && !yes(old, u"bShouldBeVisible") && yes(main, u"bShouldBeLoaded") && yes(town, u"bShouldBeLoaded") && yes(town, u"bShouldBeVisible") && yes(lake, u"bShouldBeLoaded") && !yes(lake, u"bShouldBeVisible"), "with the levels of that time and no others");
            Expect(!yes(*engine, u"bShouldCommitPendingMapChange") && text(*engine, u"PendingMapChangeFailureDescription").empty() && list(*engine, u"LevelsToLoadForPendingMapChange").count == 0 && list(*info, u"PreparingLevelNames").count == 0, "whatever else was prepared");
            Expect(yes(area, u"bDisabled") && yes(second, u"bDisabled") && state.saved.areas.size() == 2 && state.saved.game && !state.saved.levels, "meanwhile no area asks for levels");
            for (int i = 0; i < 5; i++)
                TickLoading(machine, state);
            Expect(yes(*manager, u"LoadInProgress") && list(*manager, u"StreamingLevels").count == 3, "it goes on when they are there");
            in(town, u"LoadedLevel") = state.levels[1].object, yes(town, u"bIsVisible") = true, told.clear();
            int turns = 0;
            for (; yes(*manager, u"LoadInProgress") && turns < 10; turns++)
                TickLoading(machine, state);
            Expect(!yes(*manager, u"LoadInProgress") && turns == 3 && list(*manager, u"StreamingLevels").count == 0 && !state.saved.game, "three turns later");
            Expect(whole(all, u"Number") == 3 && whole(tree, u"Number") == 4 && told.size() == 2, "all things are told");
            Expect(!yes(area, u"bDisabled") && yes(second, u"bDisabled") && state.saved.areas.empty(), "and the areas are as they were");
            whole(all, u"Number") = 8, ReadGameAgain(machine, state, *manager);
            const bool again = whole(all, u"Number") == 3;
            for (auto& part : state.saved.parts)
                if (part.name == u"T_TRANSIENT")
                    part.bytes.clear();
            whole(all, u"Number") = 8, ReadGameAgain(machine, state, *manager);
            Expect(again && whole(all, u"Number") == 8, "a player who died gets them again, if the game was saved with a player");
            whole(all, u"Number") = 3;
            Expect(byte(*game, u"SHGameDifficulty") == 2 && byte(*game, u"SHAdventureDifficulty") == 1 && switched == std::vector<int>{ 1 } && real(*info, u"TimeSeconds") == 77.5f && state.saved.check_achievements && heard + yes(*game, u"bConfigChanged") == 1, "the game goes on as difficult as before");
            Expect(list(*numbers, u"Keys").count == 4 && WholeStatistic(machine, *numbers, name(u"some.count")) == 12 && NumberOf(machine, *numbers, name(u"some.part")) == 0.25f && entry(*numbers, u"Values", 2).Get<std::u16string>(u"String") == u"abc" && entry(*numbers, u"Values", 3).Get<int32_t>(u"Int") == 0, "with all that was counted");
            put(of(details), u"gamestats_keys", std::u16string(u"x"));
            Expect(fails([&] { RecallStatistics(machine, *numbers, details); }), "each with its value");

            // Whether the levels are there
            const auto want = [&](const char16_t* called, bool visible) { const Members one = more(of(*manager), u"StreamingLevels"); one.Get<ScriptName>(u"LevelName") = name(called), one.Get<bool>(u"bShouldBeLoaded") = true, one.Get<bool>(u"bShouldBeVisible") = visible; };
            const auto there = [&] { return state.areas_wait = 0, LevelsAreThere(machine, state, *manager); };
            want(u"Lake", true), in(lake, u"LoadedLevel") = &tree;
            Expect(!there() && yes(lake, u"bShouldBeVisible") && state.areas_wait == 1 && state.levels_to_show.contains(&tree), "a level that somebody has hidden is asked for again");
            Expect(!there() && !state.areas_wait, "and waited for");
            yes(lake, u"bIsVisible") = true;
            Expect(there(), "until it can be seen");
            yes(lake, u"bShouldBeLoaded") = false;
            Expect(!there() && yes(lake, u"bShouldBeLoaded") && state.areas_wait == 1 && there(), "the same if it is not even wanted");
            // Giving up
            state.saved.levels.emplace(), state.saved.game.emplace(), state.saved.areas = { u"x" }, state.saved.returned = { { name(u"Town"), 1 } }, state.clear_up = false, yes(*manager, u"LoadInProgress") = true;
            StopLoading(machine, state, *manager);
            Expect(!state.saved.levels && !state.saved.game && state.saved.areas.empty() && state.saved.returned.empty() && state.clear_up && !yes(*manager, u"LoadInProgress"), "the player can give up");
            clear(*manager, u"StreamingLevels");
        }

        void Levels()
        {
            ScriptObject &level = *state.levels[1].object, &tree = *world.Find(u"Town.Tree"), &graph = make(u"Engine.Sequence"), &event = make(u"SeqEvent_SavedVariable", u"Town.Event"), &town = *Steps::At(list(*info, u"StreamingLevels"), 1);
            put(of(graph), u"SequenceObjects", &event), state.levels[1].graphs = { &graph };
            const auto known_parts = [&] { return list(*parts, u"List").count; };
            clear(*parts, u"List"), state.saved.parts.clear(), state.saved.present.clear();
            LevelComes(machine, state, level);
            Expect(state.saved.present == std::vector<ScriptName>{ name(u"Town") } && state.saved.returned.size() == 1, "a level that comes");
            LevelComes(machine, state, level);
            Expect(state.saved.returned.size() == 1, "comes once");
            state.saved.returned.clear();
            const Members own = more(of(*state.saves), u"RegistredEntries");
            const DefinitionId data = program.Find(u"SHGame.ThingData");
            ScriptObject& elsewhere = make(u"Thing", u"Forest.Thing");
            own.Get<ScriptObject*>(u"Registrator") = &tree, own.Get<ScriptObject*>(u"Container") = world.Refer(data.package, data.object);
            const Members other = more(of(*state.saves), u"RegistredEntries");
            other.Get<ScriptObject*>(u"Registrator") = &elsewhere, other.Get<ScriptObject*>(u"Container") = world.Refer(data.package, data.object);
            state.saved.changes_map = true, LevelGoes(machine, state, level);
            Expect(state.saved.present.size() == 1 && known_parts() == 0, "nothing is kept while the whole map goes");
            state.saved.changes_map = false, state.clear_up = false, LevelGoes(machine, state, level);
            Expect(state.saved.present.empty() && known_parts() == 2 && state.saved.parts.size() == 2 && state.clear_up && list(*state.saves, u"RegistredEntries").count == 1, "one that goes keeps its things and values");
            LevelGoes(machine, state, level);
            Expect(known_parts() == 2, "once");
            // Things that want to know at once, and the others three turns later
            const auto put_things = [&](const char16_t* mode, const char16_t* number) { PutPart(machine, state, *manager, 1, u"T_R_TOWN", u"x", things({ { u"ThingData", u"Town.Tree", { { u"LoadMode", mode }, { u"Number", number } } } })); };
            put_things(u"1", u"21"), told.clear(), LevelComes(machine, state, level);
            Expect(told.size() == 1 && whole(tree, u"Number") == 21, "one that comes back tells its things");
            put_things(u"0", u"22"), told.clear(), yes(town, u"bHasBeenAddedToWorld") = false, TickLoading(machine, state);
            yes(town, u"bHasBeenAddedToWorld") = true;
            for (int i = 0; i < 3; i++)
                TickLoading(machine, state);
            Expect(told.empty() && state.saved.returned.size() == 1, "others hear of it");
            TickLoading(machine, state);
            Expect(told.size() == 1 && whole(tree, u"Number") == 22 && state.saved.returned.empty(), "a little later");
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHMenu", state.saved.present.clear(), told.clear(), put_things(u"1", u"23");
            LevelComes(machine, state, level), state.saved.returned.clear();
            Expect(told.empty(), "but nothing in the main menu");
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHSuper", state.saved.parts.clear(), state.saved.present.clear();
            Expect(fails([&] { LevelComes(machine, state, level); }), "a part that is missing");
            // All of them
            const auto all_go = [&](int32_t travel, const char16_t* next, bool sign) {
                clear(*parts, u"List"), state.saved.parts.clear(), PutPart(machine, state, *manager, 1, u"T_R_TOWN", u"x", {}), PutPart(machine, state, *manager, 1, u"T_R_T_x", u"x", {}), PutPart(machine, state, *manager, 1, u"Other", u"x", {});
                whole(*game, u"TownTravel") = travel, state.saved.next_map = next, state.saved.sign_is_there = sign, state.saved.present = { name(u"Town") };
                AllLevelsGo(machine, state);
                return known_parts() * 10 + int(state.saved.present.size()) + 100 * state.saved.sign_is_there;
            };
            Expect(all_go(0, u"SHSuper", false) == 0 && all_go(2, u"SHSuper", false) == 20 && all_go(1, u"SHSuper", false) == 31, "when all go, what they kept goes, too, except on the way to the town");
            Expect(all_go(0, u"SHMENU", false) == 30 && all_go(0, u"SHSuper", true) == 30, "or if somebody has seen to it");
            whole(*game, u"TownTravel") = 0;
            const auto subsystems = std::exchange(state.subsystems, {});
            LevelComes(machine, state, level), LevelGoes(machine, state, level), AllLevelsGo(machine, state), TickLoading(machine, state);
            state.subsystems = subsystems;
            Expect(state.saved.present.empty(), "nobody loads anything then");
        }

        // ---- Things ----

        ScriptObject& tell(ScriptObject& thing, ScriptObject& data) { return machine.Tell(thing, u"Load", &data), thing; }

        void Kinds()
        {
            ScriptObject &area = make(u"SHTriggerVolume"), &hurts = make(u"SHDamageVolume"), &a = make(u"SHTriggerVolumeSaveData"), &b = make(u"SHDamageVolumeSaveData"), &wrong = make(u"ThingData");
            yes(a, u"m_Enabled") = yes(b, u"m_Enabled") = true, whole(b, u"m_DmgAccum") = 9;
            Expect(yes(tell(area, a), u"m_Enabled") && yes(tell(hurts, b), u"m_Enabled") && whole(hurts, u"m_DmgAccum") == 9, "areas");
            yes(area, u"m_Enabled") = false;
            Expect(!yes(tell(area, b), u"m_Enabled") && !yes(tell(area, wrong), u"m_Enabled"), "with what is theirs");
            ScriptObject &breaks = make(u"SmashableActor"), &how = make(u"SmashableActorSaveData"), &step = make(u"SeqAct_AIPawnFactory"), &spawned = make(u"AIPawnFactorySaveData");
            yes(spawned, u"m_Spawned") = true;
            Expect(in(tell(breaks, how), u"SaveDataTmp") == &how && !in(tell(breaks, a), u"SaveDataTmp") && yes(tell(step, spawned), u"m_Spawned"), "something that breaks, and a step that makes people");

            ScriptObject &glass = make(u"BreakableGlass"), &mark = make(u"SHMapComponent"), &cracked = make(u"BreakableGlassSaveData");
            in(glass, u"m_MapComponent") = &mark, whole(cracked, u"m_Durability") = 2, yes(cracked, u"m_IsVisibleOnMap") = true;
            Expect(whole(tell(glass, cracked), u"m_Durability") == 2 && yes(mark, u"bIsExplored") && !yes(glass, u"m_IsEnabled"), "glass, and its mark on the map");
            ScriptObject &place = make(u"ActionPoint2"), &active = make(u"ActionPoint2SaveData");
            fill<ScriptObject*>(place, u"m_CompList", { &mark, nullptr }), whole(place, u"m_ActiveCompIndex") = -1;
            const auto choose = [&](int32_t i) { return whole(active, u"m_ActiveCompIndex") = i, whole(tell(place, active), u"m_ActiveCompIndex") == i; };
            Expect(choose(0) && choose(-1) && fails([&] { choose(1); }), "a place for actions");
            ScriptObject &radio = make(u"Radio"), &heard_last = make(u"RadioSaveData");
            whole(heard_last, u"CurrentTrackListIndex") = 3, yes(radio, u"bIsTurnedOn") = true, byte(radio, u"InternalState") = 2;
            machine.Tell(radio, u"BeforeLoad");
            Expect(!yes(radio, u"bIsTurnedOn") && byte(radio, u"InternalState") == 0 && whole(radio, u"CurrentTrackIndex") == -1 && whole(tell(radio, heard_last), u"CurrentTrackListIndex") == 3, "a radio that is silent");
            byte(heard_last, u"InternalState") = 1;
            Expect(!yes(tell(radio, heard_last), u"bIsTurnedOn"), "one that played, but has no tracks any more"); // radios_test.cpp has others

            ScriptObject &puzzles = make(u"PuzzleManager"), &solved = make(u"PuzzleSaveData"), &mind = make(u"PsychoProfile"), &kept = make(u"PsychoProfileSaveData"), &says = make(u"RichPresenceManager"), &said = make(u"RichPresenceManagerSaveData");
            fill<std::u16string>(solved, u"Identifiers", { u"a", u"b" }), fill<std::u16string>(solved, u"Data", { u"1", u"2" }), more(of(puzzles), u"Store").Get<std::u16string>(u"Data") = u"old";
            tell(puzzles, solved);
            Expect(list(puzzles, u"Store").count == 2 && entry(puzzles, u"Store", 1).Get<std::u16string>(u"Identifier") == u"b" && entry(puzzles, u"Store", 0).Get<std::u16string>(u"Data") == u"1", "puzzles");
            put(of(solved), u"Identifiers", std::u16string(u"c"));
            Expect(fails([&] { tell(puzzles, solved); }) && fails([&] { tell(puzzles, kept); }), "each with its state");
            fill(kept, u"Profile", { 0.5f, 2.0f }), tell(mind, kept);
            const ScriptArray& traits = Inside(machine, mind, u"TheTable").Get<ScriptArray>(u"Profile");
            Expect(traits.count == 2 && reinterpret_cast<const float*>(traits.data)[1] == 2.0f, "what the game thinks of the player");
            whole(said, u"m_Location") = 4, whole(said, u"m_Activity") = 5, real(said, u"m_ActivityTime") = 6, tell(says, said);
            Expect(whole(says, u"m_LocationVal") == 4 && whole(says, u"m_ActivityVal") == 5 && real(says, u"m_ActivityTime") == 6 && presence == 3, "and what friends see");

            // The diary
            const auto page = [&](ScriptObject& o, int i) { const ObjectVariable& v = VariableOf(machine, *o.type, u"VisiblePages"); return Members(machine, *v.structure, o.data + v.offset + size_t(i) * v.element_size).Get<int32_t>(u"PageIdx"); };
            ScriptObject &notes = make(u"Notes"), &written = make(u"NotesSaveData"), &tips = make(u"Tips"), &hints = make(u"TipsSaveData"), &tasks = make(u"Objectives"), &open = make(u"ObjectivesSaveData");
            fill<ScriptObject*>(notes, u"Pages", { nullptr, nullptr, nullptr, nullptr, nullptr }), fill<std::u16string>(written, u"Records", { u"One", u"Two" }), whole(written, u"FirstPage") = 3;
            tell(notes, written);
            Expect(page(notes, 0) == 2 && page(notes, 1) == 3 && page(notes, 2) == -1 && yes(notes, u"bDirty") && list(notes, u"Records").count == 2 && reinterpret_cast<const ScriptName*>(list(notes, u"Records").data)[1] == name(u"Two"), "notes, open where they were");
            const auto opened = [&](int32_t at) { return whole(written, u"FirstPage") = at, page(tell(notes, written), 0); };
            Expect(opened(9) == 4 && opened(-3) == 0, "as far as there are pages");
            fill<std::u16string>(hints, u"BriefTexts", { u"Brief" }), fill<std::u16string>(hints, u"FullTexts", { u"Full" }), tell(tips, hints);
            Expect(entry(tips, u"Records", 0).Get<ScriptName>(u"BriefTextID") == name(u"Brief") && entry(tips, u"Records", 0).Get<ScriptName>(u"FullTextID") == name(u"Full") && yes(tips, u"bDirty"), "tips");
            ScriptObject &goal = make(u"Objective"), &hidden = make(u"Objective");
            Inside(machine, goal, u"Record").Get<ScriptName>(u"TitleId") = name(u"Find"), in(goal, u"m_MapComponent") = &mark, Inside(machine, hidden, u"Record").Get<ScriptName>(u"TitleId") = name(u"Leave");
            fill<ScriptObject*>(tasks, u"Objectives", { nullptr, &goal, &hidden });
            fill<std::u16string>(open, u"Titles", { u"Find", u"Leave" }), fill<std::u16string>(open, u"Texts", { u"T1", u"T2" }), fill(open, u"LifeSpans", { 1, 2 }), fill(open, u"States", { 2, 1 }), fill(open, u"Count", { 7 }), fill(open, u"Easy", { 0 });
            tell(tasks, open);
            const Members first = entry(tasks, u"Records", 0), second = entry(tasks, u"Records", 1);
            Expect(first.Get<ScriptName>(u"TitleId") == name(u"Find") && first.Get<ScriptName>(u"TextID") == name(u"T1") && first.Get<uint8_t>(u"LifeSpan") == 1 && first.Get<int32_t>(u"Count") == 7 && first.Get<uint8_t>(u"State") == 2 && !first.Get<bool>(u"bEasy") && first.Get<bool>(u"bHard"), "what is to be done");
            Expect(second.Get<int32_t>(u"Count") == 0 && second.Get<int32_t>(u"MaxCount") == 1 && second.Get<bool>(u"bEasy") && second.Get<bool>(u"bNormal"), "older files have less");
            Expect(Inside(machine, goal, u"Record").Get<uint8_t>(u"State") == 2 && Inside(machine, hidden, u"Record").Get<uint8_t>(u"State") == 0, "the thing on the map knows it, too");
        }

        // ---- Settings ----

        template <class T> T answer(const std::u16string& what)
        {
            const ScriptFunction* const f = machine.FindFunction(*game, name(what));
            T result{};
            std::byte block[8]{};
            machine.Call(*game, *f, block, reinterpret_cast<std::byte*>(&result));
            return result;
        }

        void Settings()
        {
            in(*player, u"ProfileSettings") = profile;
            const auto add = [&](Setting which, uint8_t type) {
                const Members kind = more(of(*profile), u"ProfileMappings");
                kind.Get<int32_t>(u"Id") = int32_t(which), kind.Get<ScriptName>(u"Name") = name(u"Some");
                const Members one = more(of(*profile), u"ProfileSettings").Inside(u"ProfileSetting");
                one.Get<int32_t>(u"PropertyId") = int32_t(which), one.Inside(u"Data").Get<uint8_t>(u"Type") = type;
            };
            for (const Setting which : { Setting::InvertX, Setting::InvertY, Setting::Subtitles, Setting::Tips, Setting::Highlights, Setting::Hints, Setting::Difficulty, Setting::PuzzleDifficulty, Setting::Depth })
                add(which, 1);
            add(Setting::Gamma, 5), add(Setting::EyeSeparation, 5);
            const auto value = [&](Setting which) { return PlayerSetting(machine, state, int32_t(which)); };
            const auto number = [&](const char16_t* what) { return answer<bool>(what); };
            for (const auto& [called, which] : { std::pair(u"InvertLookAxisX", Setting::InvertX), std::pair(u"InvertLookAxisY", Setting::InvertY), std::pair(u"SubtitlesEnabled", Setting::Subtitles), std::pair(u"TipsEnabled", Setting::Tips), std::pair(u"HighlightingEnabled", Setting::Highlights) })
            {
                const std::u16string get = std::u16string(u"Get") + called, set = std::u16string(u"Set") + called;
                const bool before = number(get.c_str());
                heard = 0, yes(*game, u"bConfigChanged") = true, machine.Tell(*game, set.c_str(), true);
                Expect(!before && number(get.c_str()) && value(which) == 1 && heard + yes(*game, u"bConfigChanged") == 1, "a setting that is on or off");
            }
            yes(*game, u"bConfigChanged") = false, heard = 0, machine.Tell(*game, u"NotifyConfigChanged", false);
            const bool later = yes(*game, u"bConfigChanged") && heard == 0;
            machine.Tell(*game, u"NotifyConfigChanged", true);
            Expect(later && heard == 1 && !yes(*game, u"bConfigChanged"), "who wants to know hears of it, at once or with the next turn");
            in(*info, u"Pauser") = player, machine.Tell(*game, u"NotifyConfigChanged", false);
            Expect(heard == 2, "at once if there is none");
            in(*info, u"Pauser") = nullptr;

            for (const auto& [called, own, which] : { std::tuple(u"AdventureDifficulty", u"SHAdventureDifficulty", Setting::PuzzleDifficulty), std::tuple(u"GameDifficulty", u"SHGameDifficulty", Setting::Difficulty) })
            {
                machine.Tell(*game, (std::u16string(u"Set") + called).c_str(), uint8_t(2));
                Expect(byte(*game, own) == 2 && value(which) == 2 && answer<uint8_t>((std::u16string(u"Get") + called).c_str()) == 2, "how difficult it is");
            }
            const auto hints = [&](bool as_set) { return machine.AskWith(*game, u"GetHintsEnabled", as_set); };
            machine.Tell(*game, u"SetHintsEnabled", true);
            const bool hard = hints(true) && !hints(false);
            machine.Tell(*game, u"SetAdventureDifficulty", uint8_t(1));
            const bool normal = hints(false);
            machine.Tell(*game, u"SetHintsEnabled", false);
            Expect(hard && normal && !hints(true), "hints, except when puzzles are hard");
            machine.Tell(*game, u"SetDisplayGamma", 0.75f), machine.Tell(*game, u"SetEyeSeparation", 0.25f), machine.Tell(*game, u"SetThreeDeeMode", uint8_t(2));
            Expect(state.gamma == 0.75f && answer<float>(u"GetDisplayGamma") == 0.75f && answer<float>(u"GetEyeSeparation") == 0.25f && answer<uint8_t>(u"GetThreeDeeMode") == 2, "and how bright and deep it looks");
            const auto listen = [&](ScriptObject* who, const char16_t* how) { return machine.AskWith(*game, u"AddConfigChangedDelegate", who, name(how)); };
            Expect(listen(info, u"A") && listen(info, u"B") && !listen(info, u"A") && listen(engine, u"A") && list(*game, u"ConfigChangedDelegates").count == 3, "each listens once");
            machine.Tell(*game, u"RemoveConfigChangedDelegate", info, name(u"B")), machine.Tell(*game, u"RemoveConfigChangedDelegate", player, name(u"B"));
            Expect(list(*game, u"ConfigChangedDelegates").count == 2 && reinterpret_cast<const ScriptDelegate*>(list(*game, u"ConfigChangedDelegates").data)[1].object == engine, "until they don't want to any more");
        }

        // The settings of a player are read, and the game takes what it needs of them
        void Read()
        {
            ScriptObject &online = make(u"OnlineSubsystemLive.OnlineSubsystemLive"), &things = make(u"Collectibles"), &prizes = make(u"SHPickupsManager"), &other = make(u"Profile");
            const auto set = [&](ScriptObject& o, const char16_t* where, int32_t which, uint8_t type, int32_t value) {
                const Members one = more(of(o), where).Inside(u"ProfileSetting");
                one.Get<int32_t>(u"PropertyId") = which, one.Inside(u"Data").Get<uint8_t>(u"Type") = type, one.Inside(u"Data").Get<int32_t>(u"Value1") = value;
                more(of(o), u"ProfileMappings").Get<int32_t>(u"Id") = which;
            };
            for (int i = 0; i < 10; i++)
                more(of(things), u"Items");
            for (int i = 0; i < 3; i++)
                more(of(prizes), u"m_UnlockableRecords");
            clear(*profile, u"ProfileSettings"), clear(*profile, u"ProfileMappings");
            for (const auto& [which, value] : { std::pair{ Setting::Subtitles, 0 }, { Setting::TimesStored, 1 }, { Setting::Collectibles, 0b10'0000'0101 }, { Setting::Weapons, 0b010 } })
                set(*profile, u"ProfileSettings", int32_t(which), 1, value);
            const auto changed = [&] { machine.Tell(*game, u"OnProfileSettingsChanged", profile); };
            const auto subtitles = [&] { return PlayerSetting(machine, state, int32_t(Setting::Subtitles)); };
            state.language = u"INT", state.gamma = 2, heard = 0, changed();
            Expect(state.gamma == 2.0f && subtitles() == 0 && heard == 1, "settings have been read, and who wants to know hears of it");
            state.subsystems.push_back(&things), state.pickups = &prizes, state.language = u"Deu", set(*profile, u"ProfileSettings", int32_t(Setting::Gamma), 5, std::bit_cast<int32_t>(0.5f)), changed();
            Expect(state.gamma == 0.5f && subtitles() == 1, "who does not hear English sees what is said at first");
            std::string found;
            for (int i = 0; i < 10; i++)
                found += entry(things, u"Items", i).Get<bool>(u"bUnlocked") ? '1' : '0';
            Expect(found == "1010000001" && yes(prizes, u"m_Unlocked") && !entry(prizes, u"m_UnlockableRecords", 0).Get<bool>(u"m_Unlocked") && entry(prizes, u"m_UnlockableRecords", 1).Get<bool>(u"m_Unlocked"), "what was found and won in earlier games is there");
            const auto store = [&](Setting which, int32_t value) { ChangeSetting(machine, *profile, int32_t(which), value); };
            store(Setting::Subtitles, 0), store(Setting::TimesStored, 2), store(Setting::Weapons, 0), changed();
            Expect(subtitles() == 0 && !yes(prizes, u"m_Unlocked"), "later it is as the player has set it");
            SettingsFiles files;
            files.Make(SettingsFiles::FileFor(u"Game"), u"SHGame.SeqAct_AreKeywordsDefined").Add(u"Keywords", u"Subtitles_On");
            world.UseSettings(&files), changed();
            Expect(subtitles() == 1 && IsKeyword(machine, u"SUBTITLES_ON") && !IsKeyword(machine, u"demo"), "unless a keyword asks for it"), world.UseSettings(nullptr);
            state.language = u"INT", state.pickups = nullptr;
            machine.Tell(*game, u"SetupOnProfileSettingsChangedDelegate", std::u16string(u"OnProfileSettingsChanged"));
            Expect(Field<ScriptDelegate>(machine, *profile, u"__OnSettingsChanged__Delegate").object == game, "the game hears when they change");

            // Who kills the player again and again
            set(*profile, u"ProfileSettings", 51, 4, 0);
            const auto killer = [&](const char16_t* deaths) { return state.setting_texts[{ profile, 51 }] = deaths, Killer(machine, state); };
            Expect(Killer(machine, state).empty() && killer(u"SHDoll#2").empty() && killer(u"SHDoll").empty() && killer(u"SHDoll#3") == u"shdoll" && killer(u"A#B#12") == u"a#b", "after three deaths one hears how to do better");
            ScriptObject& body = make(u"SHPawn");
            in(*player, u"Pawn") = &body;
            const bool dead = Killer(machine, state) == u"a#b";
            whole(body, u"Health") = 1;
            Expect(dead && Killer(machine, state).empty(), "but not while the player lives"), in(*player, u"Pawn") = nullptr;

            // From the console
            std::vector<bool> told_done;
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.Heard", [&](NativeCall& c) { told_done.push_back(c.Get<bool>(1)); });
            const ObjectVariable& caches = VariableOf(machine, *online.type, u"ProfileCache");
            const Members cache(machine, *caches.structure, online.data + caches.offset);
            const auto listens = [&] {
                ScriptArray& all = cache.Get<ScriptArray>(u"ReadDelegates");
                InsertInArray(cache.ElementOf(u"ReadDelegates"), all, all.count, 1);
                reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = { nullptr, name(u"Heard") };
            };
            const auto reads = [&](ScriptObject* settings, uint8_t user = 0) { return machine.AskWith(online, u"ReadProfileSettings", user, settings); };
            listens(), set(*profile, u"DefaultSettings", 7, 1, 3), set(*profile, u"DefaultSettings", 26, 1, 0), whole(*profile, u"VersionNumber") = 9;
            const auto value = [&](ScriptObject& o, int32_t i) { return list(o, u"ProfileSettings").count > i ? entry(o, u"ProfileSettings", i).Inside(u"ProfileSetting").Inside(u"Data").Get<int32_t>(u"Value1") : -1; };
            Expect(!reads(nullptr) && told_done.empty() && fails([&] { reads(profile, 4); }), "without settings, and for a fifth player, there is nothing to read");
            state.signed_in[0] = EngineState::SignedIn::Nobody;
            Expect(!reads(profile) && told_done == std::vector<bool>{ true } && value(*profile, 0) == 3 && value(*profile, 1) == 9 && byte(*profile, u"AsyncState") == 0 && list(*profile, u"ProfileSettingIds").count == 1, "who is not signed in has the usual ones");
            Expect(reads(&other) && value(other, 0) == 3 && told_done.size() == 2 && cache.Get<ScriptObject*>(u"Profile") == &other, "what has been read once is copied");
            Expect(fails([&] { reads(nullptr); }), "into nothing it cannot be"), cache.Get<ScriptObject*>(u"Profile") = profile;
            const auto first = [&](ScriptObject& o) { return entry(o, u"ProfileSettings", 0).Inside(u"ProfileSetting").Inside(u"Data"); };
            constexpr uint8_t kText = 4;
            first(*profile).Get<uint8_t>(u"Type") = kText, state.setting_texts = { { { profile, 7 }, u"abc" } };
            Expect(reads(&other) && state.setting_texts.at({ &other, 7 }) == u"abc", "with their texts"), cache.Get<ScriptObject*>(u"Profile") = profile, state.setting_texts.erase({ profile, 7 });
            Expect(fails<NotWritten>([&] { reads(&other); }), "a text must be known"), cache.Get<ScriptObject*>(u"Profile") = profile, first(*profile).Get<int32_t>(u"Value1") = 0;
            Expect(reads(&other) && state.setting_texts.empty(), "or empty"), first(*profile).Get<uint8_t>(u"Type") = 1, told_done.resize(2);
            cache.Get<ScriptObject*>(u"Profile") = nullptr, state.signed_in[0] = EngineState::SignedIn::Here;
            Expect(reads(profile) && state.settings_to_read.size() == 1 && list(*profile, u"ProfileSettings").count == 0 && list(*profile, u"ProfileSettingIds").count == 1 && byte(*profile, u"AsyncState") == 1 && told_done.size() == 2, "others wait for the console");
            Expect(!reads(&other) && !told_done.back(), "and nobody can read them meanwhile");
            state.load_settings = [&](ScriptObject& o) { set(o, u"ProfileSettings", 7, 1, 5), set(o, u"ProfileSettings", 26, 1, 9); };
            FinishReadingSettings(machine, state, online);
            Expect(value(*profile, 0) == 5 && byte(*profile, u"AsyncState") == 0 && told_done.back() && state.settings_to_read.empty(), "then they are there");
            for (const int version : { 8, -1 })
            {
                cache.Get<ScriptObject*>(u"Profile") = nullptr, reads(profile);
                state.load_settings = [&](ScriptObject& o) { set(o, u"ProfileSettings", 7, 1, 5), set(o, u"ProfileSettings", version < 0 ? 25 : 26, 1, version); };
                FinishReadingSettings(machine, state, online);
                Expect(value(*profile, 0) == 3 && value(*profile, 1) == 9, "those of another version do not count");
            }
            cache.Get<ScriptObject*>(u"Profile") = nullptr, reads(profile), cache.Get<ScriptObject*>(u"Profile") = nullptr;
            const size_t before = told_done.size();
            GivePlatformItsTurn(machine, state); // there is none yet
            Expect(told_done.size() == before, "nobody hears of it before the platform has its turn");
            Field<ScriptObject*>(machine, *state.engine, u"OnlineSubsystem") = &online;
            online.pending_kill = true, GivePlatformItsTurn(machine, state), online.pending_kill = false;
            Expect(told_done.size() == before, "a platform that goes has no turn");
            GivePlatformItsTurn(machine, state);
            Expect(told_done.size() == before + 1, "whoever waits hears of it even if they are not wanted any more"), state.load_settings = nullptr;
        }

        void Run() { Files(), Things(), Waiting(), Graphs(), Whole(), Levels(), Kinds(), Settings(), Read(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameFramework", Controls() }, std::pair{ u"OnlineSubsystemLive", Online() }, std::pair{ u"SHGame", Game() } })
        {
            auto package = Package::Parse(bytes, error);
            if (!package || !program.Add(name, std::move(*package), error))
            {
                std::printf("FAIL: %s\n", error.c_str());
                return 1;
            }
        }
        Test(program).Run();
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

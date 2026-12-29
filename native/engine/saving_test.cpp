// Saving the game: names, the list of saved games, the player's progress, and the one file that all parts go into. On small packages made here
// (no game data). The comparison with the original is RunSavedGames in native/parity/saves_parity.inl; the parts are in saved_games_test.cpp.

#include "player_settings.h"
#include "player_turn.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "sha1.h"
#include "statistics.h"
#include "test_words.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <initializer_list>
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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("URL", "text: Map texts: Op");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location Rotator: Rotation flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList things: StreamingLevels real: TimeSeconds"), cls("Pawn", actor, "one: Controller"), cls("LevelStreamingVolume", actor, "flag: bDisabled");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player ProfileSettings");
        cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bShouldBeVisible bShouldBeLoaded bIsVisible bHasUnloadRequestPending");
        cls("GameEngine", root, "things: GamePlayers URL: LastURL"), cls("LocalPlayer", root, "one: Actor");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        const int32_t op = cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler bActive bLatentExecution bAutoActivateOutputLinks name: HandlerName whole: ActivateCount PlayerIndex");
        cls("Sequence", op, "things: SequenceObjects NestedSequences"), cls("SequenceEvent", op, "whole: TriggerCount MaxTriggerCount"), cls("SeqVar_Bool", root, "whole: bValue"), cls("SeqVar_Int", root, "whole: IntValue"), cls("SeqVar_Float", root, "real: FloatValue");
        return m.Finish();
    }

    std::vector<uint8_t> Controls()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        t.Class("OurPlayerController", m.Import("Engine", "PlayerController"), {});
        return m.Finish();
    }

    std::vector<uint8_t> Console()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        std::vector<Member> told = { t.List("WriteDelegates", "DelegateProperty") };
        for (Member& v : words("one: Profile byte: Unused"))
            told.push_back(v);
        words.structures["Cache"] = t.Structure("Cache", told);
        std::vector<Member> own = words("Cache: ProfileCache");
        own[0].count = 4;
        const int32_t cls = m.Add("Class", "OnlineSubsystemLive", 0);
        std::vector<Member> given = words("byte: LocalUserNum one: ProfileSettings flag: ReturnValue");
        for (Member& v : given)
            v.flags |= kParameter;
        given[2].flags |= kResult;
        const int32_t write = build.Add(cls, "WriteProfileSettings", 0, kDefined | kNative, given, nullptr).object;
        m.PutName(m.Data(build.AddClass("OnlineSubsystemLive", anything, own, { { "WriteProfileSettings", write } }, 0, "None", cls).defaults), "None");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        Words words{ t, {} };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : anything, words(members)); };
        cls("SHPlayerController", m.Import("OurGameFramework", "OurPlayerController"), ""), cls("Nothing", 0, "");
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", 0, "names: Keys list-GameStat: Values flag: bSuspended");
        words.Structure("Kind", "byte: Current"), cls("SHWorldState", 0, "Kind: WorldType");
        cls("SHGameInfo", actor, "one: GameStats HUD WorldState byte: SHAdventureDifficulty SHGameDifficulty");
        words.Structure("HudInfo", "name: TextID text: Text Image flag: bIsPlainText bIsDirty"), cls("SHHudWorker", 0, "list-HudInfo: PendingInfos flag: bIsDirty name: GameSavingTextID whole: GameSavedTimes");
        words.Structure("LocalizedChunk", "name: Token text: Text one: Sound SoundCue names: Tags"), cls("LocalizationTable", 0, "list-LocalizedChunk: Chunks"), cls("LocalizedPackageInfo", 0, "one: mLocalizationTable");
        // The settings
        words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), words.Structure("OnlineProfileSetting", "byte: Owner SettingsProperty: ProfileSetting");
        words.Structure("SettingsPropertyPropertyMetaData", "whole: Id name: Name byte: MappingType");
        const int32_t teller = m.Add("Class", "Teller", 0);
        std::vector<Member> nothing, which = words("name: Which"), done = words("byte: LocalUserNum flag: bWasSuccessful"), whose = words("one: PC");
        for (std::vector<Member>* all : { &which, &done, &whose })
            for (Member& v : *all)
                v.flags |= kParameter;
        const int32_t changed = build.Add(teller, "Changed", 0, kDefined | kNative, which, nullptr).object, stored = build.Add(teller, "Stored", 0, kDefined | kNative, done, nullptr).object, asked = build.Add(teller, "Asked", 0, kDefined | kNative, whose, nullptr).object;
        m.PutName(m.Data(build.AddClass("Teller", anything, nothing, { { "Changed", changed }, { "Stored", stored }, { "Asked", asked } }, 0, "None", teller).defaults), "None");
        const auto passes = [](int32_t to) {
            return [to](Code& c, const std::vector<Member>& v) {
                c.Variable(Op::FinalFunction, to);
                for (const Member& one : v)
                    c.Variable(Op::LocalVariable, one.object);
                c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
            };
        };
        With(m, build, words, "Witness", teller, "", { { "OnChanged", "name: Which", "", false, passes(changed), false }, { "OnStored", "byte: LocalUserNum flag: bWasSuccessful", "", false, passes(stored), false }, { "OnAsked", "one: What", "", false, passes(asked), false } });
        With(m, build, words, "Profile", teller, "byte: AsyncState whole: VersionNumber list-SettingsPropertyPropertyMetaData: ProfileMappings list-OnlineProfileSetting: ProfileSettings delegate: __NotifySettingValueUpdated__Delegate",
             { { "SaveProfile", "one: PC delegate: InOnFinished", "flag: ReturnValue", false, [asked](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, asked).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }, false } });
        // The saved games
        const int32_t data = cls("SHGameSaveDataContainer", 0, "texts: RequiredPackages");
        cls("ThingData", data, "whole: Number");
        const auto saves = [&](const char* name) { return With(m, build, words, name, anything, "", { { "Save", "one: Data", "" } }); };
        saves("Thing"), saves("PuzzleManager"), cls("PuzzleSaveData", data, "whole: Number");
        words.Structure("Entry", "one: Registrator Container"), words.Structure("Needs", "one: Obj things: Targets"), cls("SHGameSaveRegistrator", 0, "list-Entry: RegistredEntries list-Needs: RegistredDependenciesData");
        cls("SeqEvent_SavedVariable", m.Import("Engine", "SequenceEvent"), ""), cls("SeqAct_SHSaveGame", m.Import("Engine", "SequenceOp"), "text: Filename real: DelayBeforeFinished");
        words.Structure("TimeStamp", "whole: Year Month Day Hour Minute Second");
        cls("SHGameSaveDetails", cls("SHGameSaveDetailsBase", 0, "whole: Version byte: save_type TimeStamp: save_timestamp text: save_guid"),
            "text: save_map save_name save_path save_path_short real: save_elapsed whole: save_seq_no branch_id text: branch_base whole: world_type difficulty_game difficulty_puzzle texts: gamestats_keys wholes: gamestats_types texts: gamestats_values text: Owner");
        words.Structure("TempListEntry", "whole: save_type text: Path ShortPath whole: Size"), cls("Templist", 0, "list-TempListEntry: List"), cls("Savelist", 0, "things: List");
        cls("SHGameSaveMgr", 0, "things: StreamingLevels flag: LoadInProgress SaveInProgress SaveIconIsShown text: CurrentSaveName CurrentFilename CurrentFilenameShort one: CurrentSaveDetails LastSaveDetails Templist Savelist real: SaveIconTimeToHide SaveIconShowTime");
        return m.Finish();
    }

    // Reads a file as somebody would who knows only what the console writes
    struct File
    {
        const std::vector<std::byte>& bytes;
        size_t at = 0;
        int Byte() { return int(bytes.at(at++)); }
        int32_t Int()
        {
            uint32_t value = 0;
            for (int i = 0; i < 4; i++)
                value = value << 8 | uint32_t(Byte());
            return int32_t(value);
        }
        std::u16string Text() // of letters with one byte
        {
            std::u16string text;
            for (int32_t i = Int(); i > 0; i--)
                text += char16_t(Byte());
            if (!text.empty())
                text.pop_back();
            return text;
        }
    };

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *engine = nullptr, *manager = nullptr, *known = nullptr, *parts = nullptr, *game = nullptr, *player = nullptr, *screen = nullptr, *numbers = nullptr, *table = nullptr, *profile = nullptr, *witness = nullptr, *asked = nullptr, *profile_for = nullptr;
        EngineState::SavedGames::Time now{ 2024, 3, 0, 7, 9, 5, 2, 0 };
        std::vector<std::pair<std::u16string, std::vector<std::byte>>> files;
        std::vector<std::u16string> changed;
        std::vector<std::pair<int, bool>> told;
        int made = 0, profiles = 0;
        bool whole_game = false;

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
        static auto more(const Members& of, const char16_t* n)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            return of.InList(n, all.count - 1);
        }
        auto kept(ScriptObject* o) { return (Inside(machine, *o, u"ObjectFlags").Get<uint32_t>(u"B") & 0x4000) != 0; }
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
            RegisterSavedGames(machine, state), RegisterPlayerSettings(machine, state);
            machine.Register(u"SHGame.Teller.Asked", [this](NativeCall& c) { (c.self == witness ? asked : profile_for) = c.Get<ScriptObject*>(0), profiles += c.self == profile && profile_for == player; });
            machine.Register(u"SHGame.Thing.Save", [this](NativeCall& c) { whole(*c.Get<ScriptObject*>(0), u"Number") = 5; });
            machine.Register(u"SHGame.PuzzleManager.Save", [this](NativeCall& c) { whole(*c.Get<ScriptObject*>(0), u"Number") = 6, whole_game = state.saving; });
            machine.Register(u"SHGame.Teller.Changed", [this](NativeCall& c) { changed.push_back(world.Names().Text(c.Get<ScriptName>(0))); });
            machine.Register(u"SHGame.Teller.Stored", [this](NativeCall& c) { told.push_back({ c.Get<uint8_t>(0), c.Get<bool>(1) }); });
            info = &make(u"Engine.WorldInfo", u"Main.Info"), engine = &make(u"Engine.GameEngine"), manager = &make(u"SHGameSaveMgr"), known = &make(u"Savelist"), parts = &make(u"Templist");
            state.levels.resize(2), state.levels[0].object = &make(u"Nothing", u"Main.Level"), state.levels[0].actors = { info }, state.levels[1].object = &make(u"Nothing", u"00_pe_Town.Level");
            state.engine = engine, state.saves = &make(u"SHGameSaveRegistrator"), state.subsystems = { nullptr, state.saves, manager }, state.playing = true;
            in(*manager, u"Savelist") = known, in(*manager, u"Templist") = parts;
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHSuper";
            state.saved.now = [this] { return now; };
            state.new_number = [] { return std::array<int32_t, 4>{ 1, -1, 0x1234, 0 }; };
        }
        void store()
        {
            state.saved.store = [this](const std::u16string& called, const std::vector<std::byte>& bytes) { files.push_back({ called, bytes }); };
        }
        ScriptObject& details() { return make(u"SHGameSaveDetails"); }
        ScriptObject& older(const char16_t* called, int32_t number, SaveKind kind)
        {
            ScriptObject& one = details();
            text(one, u"save_name") = called, text(one, u"save_path") = std::u16string(u"long") + called, text(one, u"save_path_short") = std::u16string(u"short") + called;
            whole(one, u"save_seq_no") = number, byte(one, u"save_type") = uint8_t(kind), put(of(*known), u"List", &one);
            return one;
        }
        bool save(const std::u16string& called, SaveKind kind = SaveKind::Asked) { return SaveTheGame(machine, state, *manager, called, kind); }
        void done() { TickSaving(machine, state, 0.0f); }

        void Names()
        {
            Expect(NewSaveName(state) == u"20240307090502_00" && NewSaveName(state) == u"20240307090502_01", "a name from the time, with a number");
            state.saved.named = 199;
            Expect(NewSaveName(state) == u"20240307090502_99" && NewSaveName(state) == u"20240307090502_00", "of two digits");
            Expect(LongSaveName(machine, state, u"N") == u"001_SHSuper_N" && LongSaveName(machine, state, u"") == u"SHSuper", "the longer one has the map");
            const Members address = Inside(machine, *engine, u"LastURL");
            put(address, u"Op", std::u16string(u"chapte")), put(address, u"Op", std::u16string(u"Chapter=00_pe_Town")), put(address, u"Op", std::u16string(u"chapter=Other"));
            state.saved.branch = 12;
            Expect(LongSaveName(machine, state, u"N") == u"012_00_pe_Town_N", "or the part of the story that was asked for");
            state.engine = nullptr;
            Expect(LongSaveName(machine, state, u"N") == u"N", "or nothing more, without a game");
            state.engine = engine;
            Expect(SaveManager(machine, state) == manager, "who saves");
        }

        void Refusals()
        {
            Expect(!save(u"First"), "nobody keeps files");
            store();
            yes(*manager, u"SaveInProgress") = true;
            Expect(!save(u"First"), "not while it is being saved");
            yes(*manager, u"SaveInProgress") = false, yes(*manager, u"LoadInProgress") = true;
            Expect(!save(u"First"), "or loaded");
            yes(*manager, u"LoadInProgress") = false, put(of(*manager), u"StreamingLevels", static_cast<ScriptObject*>(nullptr));
            Expect(!save(u"First"), "or levels still come");
            ResizeArray(ElementOf(machine, *manager, u"StreamingLevels"), list(*manager, u"StreamingLevels"), 0);
            state.saved.ready = [] { return false; };
            Expect(!save(u"First") && files.empty() && !yes(*manager, u"SaveInProgress") && list(*known, u"List").count == 0, "or nobody is there to save for");
            state.saved.ready = [] { return true; };
        }

        // Without a player, a game or a screen
        void Simple()
        {
            real(*info, u"TimeSeconds") = 31.5f, state.saved.branch_base = u"Root", state.saved.made = 7;
            Expect(save(u"First") && files.size() == 1 && files[0].first == u"20240307090502_01", "the first saved game");
            ScriptObject* const about = in(*manager, u"CurrentSaveDetails");
            Expect(about && kept(about) && in(*manager, u"LastSaveDetails") == about && yes(*manager, u"SaveInProgress") && yes(*manager, u"SaveIconIsShown") && text(*manager, u"CurrentSaveName") == u"First" && text(*manager, u"CurrentFilename") == u"012_00_pe_Town_20240307090502_01" &&
                       text(*manager, u"CurrentFilenameShort") == u"20240307090502_01",
                   "is under way");
            const Members when = Inside(machine, *about, u"save_timestamp");
            Expect(when.Get<int32_t>(u"Year") == 2024 && when.Get<int32_t>(u"Month") == 3 && when.Get<int32_t>(u"Day") == 7 && when.Get<int32_t>(u"Hour") == 9 && when.Get<int32_t>(u"Minute") == 5 && when.Get<int32_t>(u"Second") == 2, "when it was");
            Expect(text(*about, u"save_map") == u"00_pe_Town" && text(*about, u"save_name") == u"First" && text(*about, u"save_path") == text(*manager, u"CurrentFilename") && text(*about, u"save_path_short") == files[0].first && text(*about, u"save_guid") == u"00000001FFFFFFFF0000123400000000" &&
                       real(*about, u"save_elapsed") == 31.5f && whole(*about, u"save_seq_no") == 7 && whole(*about, u"branch_id") == 12 && text(*about, u"branch_base") == u"Root" && text(*about, u"Owner") == u"<unknown>" && byte(*about, u"save_type") == 0,
                   "and what else is known of it");
            Expect(state.saved.branch_base.empty() && state.saved.made == 8 && !state.saving, "the next one begins where this one is");
            Expect(!save(u"Second"), "one after the other");
            state.saved.stored = [] { return false; };
            TickSaving(machine, state, 0.25f);
            Expect(yes(*manager, u"SaveInProgress") && real(*manager, u"SaveIconShowTime") == 0.25f && list(*known, u"List").count == 0, "until the file is there");
            state.saved.stored = [] { return true; };
            TickSaving(machine, state, 0.25f);
            Expect(!yes(*manager, u"SaveInProgress") && !in(*manager, u"CurrentSaveDetails") && list(*known, u"List").count == 1 && Steps::At(list(*known, u"List"), 0) == about && !kept(about) && real(*manager, u"SaveIconTimeToHide") == 0.5f && yes(*manager, u"SaveIconIsShown"), "then it is in the list");
            TickSaving(machine, state, 0.25f);
            const bool still = yes(*manager, u"SaveIconIsShown");
            TickSaving(machine, state, 0.25f);
            Expect(still && !yes(*manager, u"SaveIconIsShown"), "and the sign goes after a second");
            Expect(!save(u"FIRST") && files.size() == 1, "the same is not saved twice");
            const auto left = [&](float so_far) {
                in(*manager, u"CurrentSaveDetails") = about, yes(*manager, u"SaveInProgress") = true, yes(*manager, u"SaveIconIsShown") = false, real(*manager, u"SaveIconShowTime") = so_far;
                TickSaving(machine, state, 0.0f);
                return real(*manager, u"SaveIconTimeToHide");
            };
            Expect(left(1.0f) == 0.0f && left(1.25f) == 1.75f && left(3.0f) == 0.0f && left(3.25f) == 0.0f && left(3.5f) == 0.0f && list(*known, u"List").count == 1, "or after three, if it took longer");
            state.saved.stored = nullptr, state.saved.owner = [] { return std::u16string(u"Me"); };
        }

        void Old()
        {
            ResizeArray(ElementOf(machine, *known, u"List"), list(*known, u"List"), 0), files.clear(), in(*manager, u"LastSaveDetails") = nullptr;
            ScriptObject &a = older(u"A", 30, SaveKind::Asked), &b = older(u"B", 10, SaveKind::Kept), &c = older(u"C", 20, SaveKind::Quick), &d = older(u"D", 40, SaveKind::Asked);
            const auto names = [&] {
                std::u16string all;
                const ScriptArray& saved = list(*known, u"List");
                for (int32_t i = 0; i < saved.count; i++)
                    all += text(*Steps::At(saved, i), u"save_name");
                return all;
            };
            Expect(save(u"c", SaveKind::Quick) && files.back().first == u"shortC" && byte(c, u"save_type") == 1 && Inside(machine, c, u"save_timestamp").Get<int32_t>(u"Year") == 2024, "one with the same name is written over");
            ScriptObject* const again = in(*manager, u"CurrentSaveDetails");
            done();
            Expect(names() == u"ABcD" && Steps::At(list(*known, u"List"), 2) == again && text(*again, u"Owner") == u"Me" && !in(*manager, u"LastSaveDetails"), "in its place");
            Expect(save(u"E", SaveKind::Kept) && files.back().first.starts_with(u"2024"), "a new one");
            done();
            Expect(names() == u"ABcDE", "comes last");
            Expect(save(u"F", SaveKind::Kept) && files.back().first.starts_with(u"2024"), "one that is to be kept drives nobody out");
            done();
            Expect(names() == u"ABcDEF", "however many there are");
            Inside(machine, a, u"ObjectFlags").Get<uint32_t>(u"B") = 0x4001, whole(*again, u"save_seq_no") = 35;
            Expect(save(u"G") && files.back().first == u"shortA" && Inside(machine, a, u"ObjectFlags").Get<uint32_t>(u"B") == 1, "from five on the oldest makes room");
            done();
            Expect(names() == u"BcDEFG", "and leaves the list");
            whole(d, u"save_seq_no") = -1, text(d, u"save_path_short") = u"";
            Expect(save(u"H", SaveKind::Quick) && files.back().first.empty(), "whatever it is called");
            done();
            byte(b, u"save_type") = 2;
            const ScriptArray& all = list(*known, u"List");
            for (int32_t i = 0; i < all.count; i++)
                byte(*Steps::At(all, i), u"save_type") = 2;
            Expect(fails([&] { save(u"I"); }), "but not if all are to be kept");
            text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", ResizeArray(ElementOf(machine, *known, u"List"), list(*known, u"List"), 0);
            // The same path is the same saved game, too
            ScriptObject& path = older(u"J", 1, SaveKind::Asked);
            text(path, u"save_path") = u"012_00_pe_town_20240307090502_10", state.saved.named = 10;
            save(u"K"), done();
            Expect(names() == u"K", "nor are there two with the same file");
        }

        void Parts()
        {
            game = &make(u"SHGameInfo"), player = &make(u"SHPlayerController"), screen = &make(u"SHHudWorker"), numbers = &make(u"GameStats");
            ScriptObject &body = make(u"Engine.Pawn"), &worlds = make(u"SHWorldState"), &local = make(u"Engine.LocalPlayer");
            in(*info, u"Game") = game, in(*info, u"ControllerList") = player, in(*player, u"Pawn") = &body, in(*player, u"Player") = &local, in(*game, u"WorldState") = &worlds, Inside(machine, worlds, u"WorldType").Get<uint8_t>(u"Current") = 2;
            byte(*game, u"SHAdventureDifficulty") = 1, byte(*game, u"SHGameDifficulty") = 2, put(of(*engine), u"GamePlayers", &local), in(local, u"Actor") = player;
            const auto level = [&](const char16_t* called, bool loaded, bool going) {
                ScriptObject& one = make(u"Engine.LevelStreaming");
                Field<ScriptName>(machine, one, u"PackageName") = called ? name(called) : ScriptName{}, in(one, u"LoadedLevel") = loaded ? info : nullptr, yes(one, u"bHasUnloadRequestPending") = going, put(of(*info), u"StreamingLevels", &one);
            };
            level(u"00_pe_Town", false, false), level(u"Forest", true, true), level(u"Lake", true, false), level(u"Main", true, false), level(nullptr, true, false), level(u"00_pe_Town", true, false), put(of(*info), u"StreamingLevels", static_cast<ScriptObject*>(nullptr));
            const auto enter = [&](const char16_t* thing, const char16_t* path, const char16_t* data) {
                const Members entry = more(of(*state.saves), u"RegistredEntries");
                const DefinitionId id = program.Find(std::u16string(u"SHGame.") + data);
                entry.Get<ScriptObject*>(u"Registrator") = &make(thing, path), entry.Get<ScriptObject*>(u"Container") = world.Refer(id.package, id.object);
            };
            enter(u"Thing", u"00_pe_Town.Door", u"ThingData"), enter(u"Thing", u"Forest.Tree", u"ThingData"), enter(u"PuzzleManager", u"Main.Puzzles", u"PuzzleSaveData");
            ScriptObject &graph = make(u"Engine.Sequence"), &event = make(u"SeqEvent_SavedVariable");
            put(of(graph), u"SequenceObjects", &event), state.levels[1].graphs = { &graph };

            files.clear(), text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", state.saved.named = 20;
            Expect(save(u"Whole") && files.size() == 1, "a whole game");
            ScriptObject& about = *in(*manager, u"CurrentSaveDetails");
            Expect(whole(about, u"world_type") == 2 && whole(about, u"difficulty_puzzle") == 1 && whole(about, u"difficulty_game") == 2 && real(about, u"save_elapsed") == 31.5f, "how it is played");
            std::vector<std::byte> bytes = files[0].second;
            File f{ bytes };
            const bool version = f.Int() == 2;
            std::vector<std::byte> sum(bytes.begin() + 4, bytes.begin() + 24);
            f.at = 24;
            const int32_t length = f.Int();
            const size_t first = f.at;
            const int32_t variables = f.Int();
            Expect(version && variables > 5 && f.Text() == u"save_map" && f.Byte() == 0 && f.Text() == u"00_pe_Town", "the file begins with what is known of it");
            f.at = first + size_t(length);
            const auto part = [&](int32_t kind, const char16_t* called, const char16_t* own) {
                const bool same = f.Int() == kind && f.Text() == called && f.Text() == own;
                const int32_t size = f.Int();
                f.at += size_t(size);
                return same && size > 0;
            };
            Expect(f.Int() == 4 && part(3, u"T_PART_VISIBILITY", u"T_PART_VISIBILITY") && part(4, u"T_TRANSIENT", u"T_TRANSIENT") && part(1, u"T_R_00_PE_TOWN", u"20240307090502_21") && part(2, u"T_V_00_PE_TOWN", u"20240307090502_22") && f.at == bytes.size(), "and has all parts");
            std::fill_n(bytes.begin() + 4, 20, std::byte{});
            Expect(std::ranges::equal(Sha1(bytes), sum), "with a sum of all of it");
            Expect(whole_game && !state.saving, "what belongs to no level knows that all is saved");
            done();
            // The next time: another level has gone, and its part stays
            const ScriptArray& temporary = list(*parts, u"List");
            const auto entry = [&](int32_t i) { return InList(machine, *parts, u"List", temporary, i); };
            const int32_t size = entry(2).Get<int32_t>(u"Size");
            in(*Steps::At(list(*info, u"StreamingLevels"), 5), u"LoadedLevel") = nullptr;
            save(u"Without"), done();
            Expect(temporary.count == 4 && entry(2).Get<std::u16string>(u"ShortPath") == u"20240307090502_21" && entry(2).Get<int32_t>(u"Size") == size && entry(2).Get<int32_t>(u"save_type") == 1, "what a level had before stays");
            in(*Steps::At(list(*info, u"StreamingLevels"), 5), u"LoadedLevel") = info;
            save(u"Again"), done();
            Expect(temporary.count == 4 && entry(2).Get<std::u16string>(u"ShortPath") == u"20240307090502_25", "until it is there again");
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHMenu", ResizeArray(ElementOf(machine, *parts, u"List"), list(*parts, u"List"), 0);
            save(u"Menu"), done();
            Expect(temporary.count == 3 && entry(2).Get<int32_t>(u"save_type") == 2, "the main menu has no things");
            Inside(machine, *engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHSuper";
            more(of(*parts), u"List").Get<std::u16string>(u"Path") = u"T_R_SEA";
            Expect(fails([&] { SavedGameFile(machine, state, *manager, about); }), "a part that nobody has");
            ResizeArray(ElementOf(machine, *parts, u"List"), list(*parts, u"List"), 3);
        }

        void Screen()
        {
            in(*game, u"HUD") = screen, Field<ScriptName>(machine, *screen, u"GameSavingTextID") = name(u"Saving");
            const auto go = [&](const char16_t* called) { return text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", save(called); };
            Expect(fails([&] { go(u"One"); }), "a screen without a place for it");
            yes(*manager, u"SaveInProgress") = false;
            const Members first = more(of(*screen), u"PendingInfos");
            const auto shows = [&](const char16_t* what, const char16_t* image) { return first.Get<ScriptName>(u"TextID") == (what ? name(what) : ScriptName{}) && first.Get<std::u16string>(u"Image") == image; };
            go(u"One");
            Expect(shows(u"Saving", u"show") && first.Get<bool>(u"bIsPlainText") && first.Get<bool>(u"bIsDirty") && yes(*screen, u"bIsDirty") && whole(*screen, u"GameSavedTimes") == 1, "the screen says that the game is being saved");
            done(), first.Get<bool>(u"bIsDirty") = yes(*screen, u"bIsDirty") = false;
            TickSaving(machine, state, 1.0f);
            Expect(shows(nullptr, u"") && first.Get<bool>(u"bIsDirty") && yes(*screen, u"bIsDirty") && whole(*screen, u"GameSavedTimes") == 1, "and then no longer");
            first.Get<ScriptName>(u"TextID") = name(u"Loading"), first.Get<std::u16string>(u"Image") = u"x", yes(*screen, u"bIsDirty") = false;
            go(u"Two"), done(), TickSaving(machine, state, 1.0f);
            Expect(shows(u"Loading", u"x") && !yes(*screen, u"bIsDirty") && whole(*screen, u"GameSavedTimes") == 2, "unless it says something else");
            first.Get<ScriptName>(u"TextID") = {};
        }

        void Progress()
        {
            ScriptObject &package = make(u"LocalizedPackageInfo"), &empty = make(u"LocalizedPackageInfo");
            table = &make(u"LocalizationTable"), in(package, u"mLocalizationTable") = table;
            const auto line = [&](ScriptObject& where, const char16_t* token, std::initializer_list<const char16_t*> tags) {
                const Members one = more(of(where), u"Chunks");
                one.Get<ScriptName>(u"Token") = name(token);
                for (const char16_t* tag : tags)
                    put(one, u"Tags", name(tag));
            };
            line(*table, u"00_pe_town", { u"x", u"0.4", u"0.9" }), line(*table, u"00_pe_town.A", { u"story", u"town" }), line(*table, u"00_pe_town.B", { u"town", u"story" }), line(*table, u"00_pe_town.C", { u"sq", u"town" }), line(*table, u"00_pe_town.A", { u"story", u"town" }), line(*table, u"lake.D", { u"story" });
            line(*table, u"lake", { u"0.5" }), line(*table, u"00_pe_hill", { u"x" });
            for (const char16_t* one : { u"sea.F", u"00_pe_hill.G", u"sea.H", u"sea.I" })
                line(*table, one, { u"story", u"hill" });
            ScriptObject& elsewhere = make(u"LocalizedPackageInfo");
            in(elsewhere, u"mLocalizationTable") = &make(u"LocalizationTable"), line(*in(elsewhere, u"mLocalizationTable"), u"Other", { u"story" });
            state.texts = { { u"loc_other", &elsewhere }, { u"Loc_GameSave", &package } };
            ScriptObject& about = details();
            const auto count = [&](const char16_t* map, const char16_t* called) { text(about, u"save_map") = map, text(about, u"save_name") = called, CountProgress(machine, state, about); };
            count(u"00_pe_Town", u"a");
            Expect(list(*numbers, u"Keys").count == 0, "a game that counts nothing");
            in(*game, u"GameStats") = numbers;
            const auto number = [&](const char16_t* what) { return NumberOf(machine, *numbers, name(what)); };
            count(u"00_pe_Town", u"A");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 12.5f && WholeStatistic(machine, *numbers, name(u"gamesave.00_pe_town.a")) == 1, "a part of the points of its place, and one of all saved games");
            count(u"00_pe_town", u"a");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 12.5f && WholeStatistic(machine, *numbers, name(u"gamesave.00_pe_town.a")) == 2, "only the first time");
            count(u"00_pe_town", u"C");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 25, "what one may do besides is no progress");
            count(u"lake", u"D");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 37.5f, "nor a place that is none of the story's");
            count(u"sea", u"F"), count(u"00_pe_hill", u"G");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 62.5f, "nor one without points");
            count(u"nowhere", u"E");
            Expect(number(u"player.progress") == 20 && number(u"player.complete") == 62.5f && WholeStatistic(machine, *numbers, name(u"gamesave.nowhere.e")) == 1, "nor what nobody knows");
            count(u"00_pe_prison", u"Anne_Boss");
            Expect(number(u"player.progress") == 100, "the end is all of it");
            const auto from = [&](float before, const char16_t* place, const char16_t* called) {
                ScriptArray &keys = list(*numbers, u"Keys"), &values = list(*numbers, u"Values");
                SetStatistic(machine, *numbers, name(u"player.progress"), before), AddToWholeStatistic(machine, *numbers, name(std::u16string(u"gamesave.") + place + u"." + called), -WholeStatistic(machine, *numbers, name(std::u16string(u"gamesave.") + place + u"." + called)));
                const float complete = number(u"player.complete");
                count(place, called), SetStatistic(machine, *numbers, name(u"player.complete"), complete);
                return keys.count == values.count ? number(u"player.progress") : -1.0f;
            };
            Expect(from(-50, u"00_pe_prison", u"anne_boss") == 50 && from(99.2f, u"sea", u"h") == 100 && from(99, u"sea", u"h") == 99 && from(98.9f, u"sea", u"h") == 98.9f, "from 99 on it is all");
            in(package, u"mLocalizationTable") = nullptr, state.texts.push_back({ u"loc_gamesave", nullptr }), count(u"00_pe_town", u"b");
            Expect(number(u"player.complete") == 62.5f, "without texts nothing counts");
            in(package, u"mLocalizationTable") = table, state.texts.pop_back();

            // All of that goes into the saved game
            SetStatistic(machine, *numbers, name(u"player.spendtime.town"), 50), SetStatistic(machine, *numbers, name(u"player.spendtime.lake"), 25);
            text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", save(u"F");
            ScriptObject& whole_one = *in(*manager, u"CurrentSaveDetails");
            const ScriptArray &keys = list(whole_one, u"gamestats_keys"), &types = list(whole_one, u"gamestats_types"), &values = list(whole_one, u"gamestats_values");
            const auto place = [&](const std::u16string& key) { const auto* const all = reinterpret_cast<const std::u16string*>(keys.data); return std::find(all, all + keys.count, key) - all; };
            const auto a = place(u"gamesave.00_pe_town.a"), p = place(u"player.progress");
            Expect(keys.count == list(*numbers, u"Keys").count && types.count == keys.count && values.count == keys.count && a < keys.count && p < keys.count, "with all that is counted");
            Expect(reinterpret_cast<const std::u16string*>(values.data)[a] == u"2" && reinterpret_cast<const int32_t*>(types.data)[a] != reinterpret_cast<const int32_t*>(types.data)[p], "each as what it is");
            Expect(WholeStatistic(machine, *numbers, name(u"gamesave.00_pe_town.f")) == 1, "and this one is counted");
            Expect(real(whole_one, u"save_elapsed") == 75, "and how long it was played");
            done();
            ResizeArray(ElementOf(machine, *numbers, u"Values"), list(*numbers, u"Values"), 1);
            Expect(fails([&] { KeepStatistics(machine, *numbers, about); }), "a number that is missing");
            ResizeArray(ElementOf(machine, *numbers, u"Keys"), list(*numbers, u"Keys"), 0), ResizeArray(ElementOf(machine, *numbers, u"Values"), list(*numbers, u"Values"), 0);
        }

        auto setting(int32_t which) { return InList(machine, *profile, u"ProfileSettings", list(*profile, u"ProfileSettings"), which).Inside(u"ProfileSetting"); }
        auto value(int32_t which) { return setting(which).Inside(u"Data"); }
        void Settings()
        {
            profile = &make(u"Profile"), witness = &make(u"Witness"), in(*player, u"ProfileSettings") = profile;
            const auto add = [&](int32_t number, uint8_t type, uint8_t mapping) {
                const Members kind = more(of(*profile), u"ProfileMappings");
                kind.Get<int32_t>(u"Id") = number, kind.Get<ScriptName>(u"Name") = name(u"S" + std::u16string(1, char16_t(u'0' + number / 10)) + char16_t(u'0' + number % 10)), kind.Get<uint8_t>(u"MappingType") = mapping;
                const Members one = more(of(*profile), u"ProfileSettings").Inside(u"ProfileSetting");
                one.Get<int32_t>(u"PropertyId") = number, one.Inside(u"Data").Get<uint8_t>(u"Type") = type;
            };
            add(52, 1, 0), add(54, 4, 0), add(60, 5, 0), add(61, 3, 0), add(62, 1, 3), add(63, 0, 0);
            Field<ScriptDelegate>(machine, *profile, u"__NotifySettingValueUpdated__Delegate") = { witness, name(u"OnChanged") };
            ResizeArray(ElementOf(machine, *known, u"List"), list(*known, u"List"), 0);
            const auto change = [&](int32_t which, const char16_t* to) { return changed.clear(), ChangeSetting(machine, state, *profile, which, to); };
            Expect(change(54, u"Name") && state.setting_texts.at({ profile, 54 }) == u"Name" && value(1).Get<int32_t>(u"Value1") == 4 && changed == std::vector<std::u16string>{ u"S54" }, "a setting that is a text");
            Expect(change(54, u"Name") && changed.empty() && change(54, u"name") && changed.size() == 1, "tells only what is new");
            Expect(change(52, u"17") && value(0).Get<int32_t>(u"Value1") == 17 && change(60, u"0.5") && value(2).Get<float>(u"Value1") == 0.5f, "a text for a number");
            Expect(!change(99, u"1") && changed.empty() && change(63, u"1") && value(5).Get<int32_t>(u"Value1") == 0, "a setting that there is not, and an empty one");
            Expect(fails<NotWritten>([&] { change(61, u"1"); }) && fails<NotWritten>([&] { change(62, u"1"); }), "some kinds are not written, and say so");

            // Saving the game changes some, and has them stored
            in(*game, u"GameStats") = numbers, SetStatistic(machine, *numbers, name(u"player.progress"), 18.5f), profiles = 0;
            state.saved.named = 40, text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", save(u"L"), done();
            Expect(state.setting_texts.at({ profile, 54 }) == u"20240307090502_40" && value(0).Get<int32_t>(u"Value1") == 19 && profiles == 1, "the last saved game, and the most that was reached");
            SetStatistic(machine, *numbers, name(u"player.progress"), 3), save(u"M"), done();
            Expect(value(0).Get<int32_t>(u"Value1") == 19 && profiles == 2, "which stays");
            const auto reached = [&](float progress) { SetStatistic(machine, *numbers, name(u"player.progress"), progress), value(0).Get<int32_t>(u"Value1") = -3, text(*in(*manager, u"LastSaveDetails"), u"save_name") = u"", save(u"M"), done(); return value(0).Get<int32_t>(u"Value1"); };
            Expect(reached(18.3f) == 18 && reached(18.5f) == 19 && reached(-5) == 0, "in whole percent");

            // Storing them
            ScriptObject &console = make(u"OnlineSubsystemLive.OnlineSubsystemLive"), &second = make(u"Profile");
            const ObjectVariable& all = VariableOf(machine, *console.type, u"ProfileCache");
            const Members cache(machine, *all.structure, console.data + all.offset + size_t(all.element_size));
            const auto write = [&](uint8_t user, ScriptObject* what) { return changed.clear(), told.clear(), machine.AskWith(console, u"WriteProfileSettings", user, what); };
            ScriptObject* stored = nullptr;
            whole(*profile, u"VersionNumber") = 33;
            Expect(write(1, profile) && cache.Get<ScriptObject*>(u"Profile") == profile && byte(*profile, u"AsyncState") == 0 && told.empty(), "nobody has to keep them");
            Expect(setting(6).Get<int32_t>(u"PropertyId") == 26 && value(6).Get<uint8_t>(u"Type") == 1 && value(6).Get<int32_t>(u"Value1") == 33 && InList(machine, *profile, u"ProfileSettings", list(*profile, u"ProfileSettings"), 6).Get<uint8_t>(u"Owner") == 2 && changed == std::vector<std::u16string>{ u"None" }, "their version is among them");
            put(cache, u"WriteDelegates", ScriptDelegate{ witness, name(u"OnStored") }), put(cache, u"WriteDelegates", ScriptDelegate{ witness, {} }), put(cache, u"WriteDelegates", ScriptDelegate{ witness, name(u"OnStored") });
            state.store_settings = [&](ScriptObject& what) { stored = &what, whole(second, u"VersionNumber") = byte(what, u"AsyncState"); };
            Expect(write(1, profile) && stored == profile && whole(second, u"VersionNumber") == 2 && changed.empty() && list(*profile, u"ProfileSettings").count == 7, "once");
            Expect(told == std::vector<std::pair<int, bool>>{ { 1, true }, { 1, true } }, "whoever waits hears of it");
            add(26, 1, 0), ResizeArray(ElementOf(machine, *profile, u"ProfileSettings"), list(*profile, u"ProfileSettings"), 7);
            const auto noted = [&](uint8_t type, int32_t before) { value(6).Get<uint8_t>(u"Type") = type, value(6).Get<int32_t>(u"Value1") = before, value(6).Get<int32_t>(u"Value2") = 9; return write(1, profile) && value(6).Get<int32_t>(u"Value1") == 33 && value(6).Get<uint8_t>(u"Type") == 1 && value(6).Get<int32_t>(u"Value2") == 0 && changed == std::vector<std::u16string>{ u"S26" }; };
            Expect(noted(1, 32) && noted(5, 33), "a new version is told of");
            byte(*profile, u"AsyncState") = 2, stored = nullptr;
            Expect(!write(1, &second) && !stored && cache.Get<ScriptObject*>(u"Profile") == profile && byte(*profile, u"AsyncState") == 0 && told == std::vector<std::pair<int, bool>>{ { 1, false }, { 1, false } }, "not while others are being stored");
            Expect(!write(1, nullptr) && told.size() == 2 && !told[0].second && write(1, &second) && stored == &second && cache.Get<ScriptObject*>(u"Profile") == &second, "nor nothing at all");
            Expect(fails([&] { write(0, nullptr); }) && fails([&] { write(4, profile); }) && write(3, profile), "each player has their own");
        }

        void Step()
        {
            ScriptObject& op = make(u"SeqAct_SHSaveGame");
            more(of(op), u"InputLinks").Get<bool>(u"bHasImpulse") = true, whole(op, u"PlayerIndex") = -1;
            ResizeArray(ElementOf(machine, *known, u"List"), list(*known, u"List"), 0);
            for (const char16_t* called : { u"Out", u"Finished", u"Failed" })
                more(of(op), u"OutputLinks").Get<std::u16string>(u"LinkDesc") = called;
            const auto fired = [&] {
                std::string which;
                for (int32_t i = 0; i < 3; i++)
                    which += std::exchange(Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse"), false) ? '1' : '0';
                return which;
            };
            const auto start = [&] { return ActivateSaveStep(machine, state, op, 0x82C65E18); };
            const auto update = [&](float seconds) { return UpdateSaveStep(machine, state, op, 0x82C65EF0, seconds); };
            Expect(!ActivateSaveStep(machine, state, op, 0x82C65EF0) && !UpdateSaveStep(machine, state, op, 0x82C65E18, 1) && fired() == "000", "other steps");
            yes(op, u"bCallHandler") = true, Field<ScriptName>(machine, op, u"HandlerName") = name(u"OnAsked"), Steps::Append(machine, op, u"Targets", witness), asked = nullptr;
            files.clear(), text(op, u"Filename") = u"Step", yes(*manager, u"SaveIconIsShown") = false;
            Expect(start() && files.size() == 1 && text(*manager, u"CurrentSaveName") == u"Step" && fired() == "100" && real(op, u"DelayBeforeFinished") == 1, "a step that saves");
            Expect(update(5) == false && asked == &op && real(op, u"DelayBeforeFinished") == 1, "waits until that is done");
            done();
            Expect(update(0.75f) == false && fired() == "000" && update(0.25f) == true && fired() == "010", "and a second longer");
            Expect(start() && files.size() == 1 && fired() == "101", "the same again fails");
            state.subsystems = { nullptr };
            Expect(start() && fired() == "101" && update(0) == true && fired() == "000", "and so does it if nobody saves");
            TickSaving(machine, state, 1);
            Expect(!SaveManager(machine, state), "then nothing happens at all");
            state.subsystems = { manager }, state.new_number = nullptr, text(op, u"Filename") = u"Other";
            Expect(fails([&] { start(); }), "each needs a number");
        }

        void Run() { Names(), Refusals(), Simple(), Old(), Parts(), Screen(), Progress(), Settings(), Step(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameFramework", Controls() }, std::pair{ u"OnlineSubsystemLive", Console() }, std::pair{ u"SHGame", Game() } })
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

// The engine's services: their turn in a frame, achievements and the gallery's pictures, on small packages made here (no game data). The
// comparison with the original is native/parity/services_parity.inl.

#include "achievements.h"
#include "character_parts.h"
#include "collectibles.h"
#include "interface_films.h"
#include "player_settings.h"
#include "sequences.h"
#include "statistics.h"
#include "subsystems.h"
#include "test_words.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <map>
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

    struct Made
    {
        Maker m;
        Builder build{ m };
        int32_t anything;
        Types t;
        Words words{ t, {} };
        explicit Made(bool first) : anything(first ? m.Add("Class", "Object", 0) : m.Import("Engine", "Object")), t{ m, build, anything } { words.Usual(); }
        int32_t cls(const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); }
    };

    std::vector<uint8_t> Engine()
    {
        Made p(true);
        const int32_t root = p.anything;
        p.words.Structure("QWord", "whole: A B"), p.cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = p.cls("Actor", root, "flag: bDeleteMe");
        p.cls("WorldInfo", actor, "one: Game ControllerList Pauser things: StreamingLevels real: TimeSeconds RealTimeSeconds PauseDelay TimeDilation flag: bRequestedBlockOnAsyncLoading byte: NetMode"), p.cls("LocalPlayer", root, "one: Actor whole: ControllerId");
        p.cls("GameEngine", root, "things: GamePlayers one: SubsystemManager flag: bShouldCommitPendingMapChange"), p.cls("Pawn", actor, "");
        p.cls("PlayerController", p.cls("Controller", actor, "one: Pawn NextController"), "one: Player OnlineSub flag: bCinematicMode");
        const std::string details = "name: Identifier whole: Priority flag: bIsTickable byte: TickGroup real: TickLatency flag: bReactivateOnMapChange bActivateInPIE";
        p.words.Structure("SubsystemDetails", details), p.words.Structure("SubsystemInfo", details + " one: Class Instance real: Delta flag: bIsActive"), p.words.Structure("SubsystemGroup", "list-SubsystemInfo: Subsystems flag: bDirty");
        p.cls("Subsystem", root, "SubsystemDetails: Details"), p.t.Class("SubsystemManager", root, { { "TickGroups", "StructProperty", 0, p.words.structures.at("SubsystemGroup"), 0, 4 } });
        return p.m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Made p(false);
        p.cls("GFxMoviePlayer", p.anything, "one: MovieInfo");
        return p.m.Finish();
    }

    std::vector<uint8_t> Controls()
    {
        Made p(false);
        p.cls("OurPlayerController", p.m.Import("Engine", "PlayerController"), "one: ProfileSettings");
        return p.m.Finish();
    }

    // The platform, which has a list of achievements of its own
    std::vector<uint8_t> Platform()
    {
        Made p(false);
        p.words.Structure("AchievementDetails", "whole: Id text: AchievementName Description HowTo whole: GamerPoints flag: bIsSecret bWasAchievedOnline bWasAchievedOffline");
        p.words.Structure("CachedAchievements", "whole: PlayerNum TitleId byte: ReadState list-AchievementDetails: Achievements"), p.words.Structure("PerUser", "delegates: AchievementDelegates AchievementReadDelegates");
        const int32_t base = p.t.Class("Platform", p.anything, { { "PerUserDelegates", "StructProperty", 0, p.words.structures.at("PerUser"), 0, 4 } });
        With(p.m, p.build, p.words, "OnlineSubsystemLive", base, "one: PlayerInterface list-CachedAchievements: AchievementList",
            { Task{ "UnlockAchievement", "byte: User whole: Id", "flag: ReturnValue" }, Task{ "ReadAchievements", "byte: User whole: Title", "flag: ReturnValue" }, Task{ "GetAchievements", "byte: User list-AchievementDetails: All whole: Title", "byte: ReturnValue" } });
        return p.m.Finish();
    }

    std::vector<uint8_t> Online()
    {
        Made p(false);
        p.words.Structure("OurAchievementInfo", "whole: Id byte: State one: Type"), p.words.Structure("AchievementDetails", "whole: Id flag: bWasAchievedOnline bWasAchievedOffline");
        With(p.m, p.build, p.words, "OurAchievement", p.anything, "", { Task{ "GetId", "", "whole: ReturnValue" }, Task{ "Unlock", "", "" }, Task{ "IsUnlocked", "", "flag: ReturnValue" } });
        With(p.m, p.build, p.words, "OurAchievements", p.m.Import("Engine", "Subsystem"), "list-OurAchievementInfo: Achievements byte: OnlineAchievementsState",
            { Task{ "Unlock", "whole: Id", "" }, Task{ "DoesOnlineSubSystemExist", "", "flag: ReturnValue" }, Task{ "OnLoginChange", "byte: User", "" }, Task{ "OnAchievementUnlocked", "flag: Worked", "" }, Task{ "OnAchievementsChanged", "whole: Title", "" },
                Task{ "RegisterCallbacks", "one: Player", "" }, Task{ "UnregisterCallbacks", "one: Player", "" }, Task{ "IsPlayerSignedIn", "whole: User", "flag: ReturnValue" }, Task{ "ReadOnlineAchievements", "one: Player", "flag: ReturnValue" },
                Task{ "UnlockUsingOnlineSubSystem", "one: Player whole: Id", "flag: ReturnValue" }, Task{ "GetOnlineAchievements", "one: Player list-AchievementDetails: All", "flag: ReturnValue" } });
        With(p.m, p.build, p.words, "OurSignInManager", p.m.Import("Engine", "Subsystem"), "delegates: SignedInDelegates SignedOutDelegates CanSignInDelegates CanSignOutDelegates byte: SignInState", { Task{ "RegisterCallbacks", "one: Player", "" } });
        return p.m.Finish();
    }

    constexpr const char* kCounted[] = { "FightOrFlight", "GunControl", "Hypochondriac", "SilentHillHistoricSociety", "SilentHillTourGuide", "StayOfExecution", "SilenceIsGolden", "ShadowBoxer", "PinataParty", "Lockdown", "TheBiggerTheyAre", "OfNoKind" };

    std::vector<uint8_t> Game()
    {
        Made p(false);
        const int32_t service = p.m.Import("Engine", "Subsystem"), reward = p.cls("SHAchievement", p.m.Import("OurGameOnlineSubsystem", "OurAchievement"), ""), counted = p.cls("SHAchievementAtLeast", reward, "whole: Value ValueToCheck");
        static std::vector<std::string> names;
        names.reserve(std::size(kCounted) + 1), names.push_back("SHAchievement_EndingA");
        for (const char* const one : kCounted)
            names.push_back(std::string("SHAchievement_") + one);
        for (size_t i = 0; i < names.size(); i++)
            p.cls(names[i].c_str(), i ? counted : reward, "");
        p.cls("SHPlayerController", p.m.Import("OurGameFramework", "OurPlayerController"), ""), p.words.Structure("Bits", "whole: High Low"), p.cls("SHPawn", p.m.Import("Engine", "Pawn"), "Bits: m_PawnState");
        p.words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), p.cls("GameStats", p.anything, "names: Keys list-GameStat: Values flag: bSuspended");
        p.cls("SHGameInfo", p.m.Import("Engine", "Actor"), "one: GameStats HUD BookCase whole: TownTravel");
        p.words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), p.words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), p.words.Structure("OnlineProfileSetting", "SettingsProperty: ProfileSetting"), p.words.Structure("SettingsMeta", "whole: Id name: Name byte: MappingType");
        With(p.m, p.build, p.words, "Profile", p.anything, "list-SettingsMeta: ProfileMappings list-OnlineProfileSetting: ProfileSettings delegate: __NotifySettingValueUpdated__Delegate", { Task{ "SaveProfile", "one: PC delegate: InOnFinished", "flag: ReturnValue" } });
        p.words.Structure("HudItems", "real: DisplayedFor"), p.words.Structure("Layout", "whole: CurrentType"), p.words.Structure("HudSubtitle", "real: StartTime Duration flag: bIsSpeech"), p.words.Structure("HudSubtitleTrack", "list-HudSubtitle: Subtitles real: Elapsed");
        p.t.Class("SHHudSubtitles", p.anything, { { "Tracks", "StructProperty", 0, p.words.structures.at("HudSubtitleTrack"), 0, 3 } }), p.cls("SHHudWorker", p.anything, "one: Movie Subtitles HudItems: PendingItems Layout: LayoutType");
        p.cls("BookCase", p.anything, "things: Books one: CurrentBook"), p.cls("DiaryBook", p.cls("BookBase", p.anything, "name: Identifier flag: bVisible"), "");
        p.cls("SHAchievements", p.m.Import("OurGameOnlineSubsystem", "OurAchievements"), ""), p.cls("Gallery", service, "names: Items"), p.cls("PuzzleManager", service, "things: Store text: ActivePuzzle"), p.cls("PuzzleSaveData", p.anything, "");
        p.words.Structure("Collectible", "flag: bUnlocked"), p.cls("Collectibles", service, "list-Collectible: Items"), p.cls("SHDiscCacheMgr", service, "flag: bIsPlayedFromHardDrive bTickMe real: DelayBeforeCaching"), p.cls("EndSelector", service, "");
        p.words.Structure("LevelWanted", "name: LevelName flag: bShouldBeLoaded bShouldBeVisible"), With(p.m, p.build, p.words, "SHGameSaveMgr", service, "list-LevelWanted: StreamingLevels flag: LoadInProgress SaveInProgress SaveIconIsShown one: CurrentSaveDetails Templist Savelist real: SaveIconShowTime SaveIconTimeToHide",
            { Task{ "RegisterOnlineSubsystemDelegates", "", "" }, Task{ "UnregisterOnlineSubsystemDelegates", "", "" } });
        p.words.Structure("OfLevel", "text: Path ShortPath"), p.cls("PartsOfGame", p.anything, "list-OfLevel: List");
        p.words.Structure("Entry", "one: Registrator Container"), p.cls("Saves", p.anything, "list-Entry: RegistredEntries");
        return p.m.Finish();
    }

    struct Test
    {
        explicit Test(ScriptProgram& given) : program(given), world(given), machine(given, world) {}
        ScriptProgram& program;
        ObjectWorld world;
        ScriptMachine machine;
        EngineState state;
        int made = 0;
        ScriptObject *info = nullptr, *game = nullptr, *numbers = nullptr, *engine = nullptr, *local = nullptr, *player = nullptr, *profile = nullptr, *screen = nullptr, *subtitles = nullptr, *diary = nullptr, *online = nullptr, *manager = nullptr;
        InterfaceFilm* film = nullptr;

        auto make(const std::u16string& kind) -> ScriptObject& { return made++, *world.Create(program.Find(kind), u"Thing" + std::u16string(1, char16_t(u'A' + made / 26)) + char16_t(u'a' + made % 26)); }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto list(ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); }
        auto at(ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); }
        auto more(ScriptObject& o, const char16_t* n)
        {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return at(o, n, all.count - 1);
        }
        auto kind(const std::u16string& cls) -> ScriptObject* { return Persons::ClassObject(machine, program.Find(cls)); }
        auto usual(const std::u16string& cls) -> ScriptObject& { return *machine.Use(machine.DefaultObject(kind(cls))); }
        bool fails(const std::function<void()>& what, const char* why)
        {
            try
            {
                what();
            }
            catch (const std::exception& e)
            {
                return std::string(e.what()).find(why) != std::string::npos;
            }
            return false;
        }
        auto setting(Setting which) -> int32_t&
        {
            for (int32_t i = 0; i < list(*profile, u"ProfileSettings").count; i++)
                if (const Members one = at(*profile, u"ProfileSettings", i).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == int32_t(which))
                    return one.Inside(u"Data").Get<int32_t>(u"Value1");
            more(*profile, u"ProfileMappings").Get<int32_t>(u"Id") = int32_t(which);
            const Members one = more(*profile, u"ProfileSettings").Inside(u"ProfileSetting");
            one.Get<int32_t>(u"PropertyId") = int32_t(which), one.Inside(u"Data").Get<uint8_t>(u"Type") = 1;
            return one.Inside(u"Data").Get<int32_t>(u"Value1");
        }
        void count(const char16_t* what, int32_t value)
        {
            const ScriptName name = machine.NameFrom(what);
            AddToWholeStatistic(machine, *numbers, name, value - WholeStatistic(machine, *numbers, name));
        }
        void clear() { ResizeArray(ElementOf(machine, *numbers, u"Keys"), list(*numbers, u"Keys"), 0), ResizeArray(ElementOf(machine, *numbers, u"Values"), list(*numbers, u"Values"), 0); }
        auto group(uint32_t which)
        {
            const ObjectVariable& all = VariableOf(machine, *manager->type, u"TickGroups");
            return Members(machine, *all.structure, manager->data + all.offset + size_t(which) * all.element_size);
        }
        auto entry(uint32_t which, const std::u16string& cls, int32_t priority, bool ticks, float latency = 0)
        {
            const Members of = group(which);
            ScriptArray& all = of.Get<ScriptArray>(u"Subsystems");
            InsertInArray(of.ElementOf(u"Subsystems"), all, all.count, 1);
            const Members one = of.InList(u"Subsystems", all.count - 1);
            one.Get<ScriptObject*>(u"Class") = cls.empty() ? nullptr : kind(cls), one.Get<ScriptName>(u"Identifier") = machine.NameFrom(cls.substr(cls.find(u'.') + 1));
            one.Get<int32_t>(u"Priority") = priority, one.Get<bool>(u"bIsTickable") = ticks, one.Get<uint8_t>(u"TickGroup") = uint8_t(which), one.Get<float>(u"TickLatency") = latency;
            return one;
        }
        auto delta(uint32_t which, int32_t i) -> float& { return group(which).InList(u"Subsystems", i).Get<float>(u"Delta"); }

        void Begin()
        {
            info = &make(u"Engine.WorldInfo"), game = &make(u"SHGame.SHGameInfo"), numbers = &make(u"SHGame.GameStats"), engine = &make(u"Engine.GameEngine"), local = &make(u"Engine.LocalPlayer"), player = &make(u"SHGame.SHPlayerController");
            profile = &make(u"SHGame.Profile"), screen = &make(u"SHGame.SHHudWorker"), subtitles = &make(u"SHGame.SHHudSubtitles"), diary = &make(u"SHGame.DiaryBook"), online = &make(u"OnlineSubsystemLive.OnlineSubsystemLive"), manager = &make(u"Engine.SubsystemManager");
            ScriptObject &shelf = make(u"SHGame.BookCase"), &shown = make(u"GFxUI.GFxMoviePlayer");
            state.levels.emplace_back().actors = { info }, state.world = info, state.engine = engine, in(*engine, u"SubsystemManager") = manager, Steps::Append(machine, *engine, u"GamePlayers", local);
            in(*info, u"Game") = game, in(*info, u"ControllerList") = player, real(*info, u"TimeDilation") = 1, in(*game, u"GameStats") = numbers, in(*game, u"HUD") = screen, in(*game, u"BookCase") = &shelf;
            in(*local, u"Actor") = player, whole(*local, u"ControllerId") = 1, in(*player, u"Player") = local, in(*player, u"ProfileSettings") = profile, in(*player, u"OnlineSub") = online, in(*online, u"PlayerInterface") = online;
            Steps::Append(machine, shelf, u"Books", diary), Field<ScriptName>(machine, *diary, u"Identifier") = machine.NameFrom(u"Diary"), in(*screen, u"Movie") = &shown, in(*screen, u"Subtitles") = subtitles;
            FilmsOf(state).by_player[&shown] = std::make_shared<InterfaceFilm>(), film = FilmsOf(state).by_player[&shown].get();
            RegisterAchievements(machine, state);
        }

        // ---- Achievements ----
        std::vector<int32_t> given, told;
        std::vector<ScriptObject*> hears;
        bool takes = true, signed_in = true;
        int read = 0; // how often the platform's list was asked for
        int stored = 0; // how often the settings were stored
        auto states(ScriptObject& service)
        {
            std::vector<int> all;
            for (int32_t i = 0; i < list(service, u"Achievements").count; i++)
                all.push_back(at(service, u"Achievements", i).Get<uint8_t>(u"State"));
            return all;
        }

        void Earned()
        {
            ScriptObject& service = make(u"SHGame.SHAchievements");
            for (const char* const one : { "EndingA", "GunControl", "FightOrFlight" })
                more(service, u"Achievements").Get<ScriptObject*>(u"Type") = kind(u"SHGame.SHAchievement_" + std::u16string(one, one + std::string(one).size()));
            const auto on = [&](const char16_t* f, std::function<void(NativeCall&)> what) { machine.Register(std::u16string(u"OurGameOnlineSubsystem.OurAchievements.") + f, std::move(what)); };
            read = 0;
            on(u"RegisterCallbacks", [&](NativeCall& c) { hears.push_back(c.Get<ScriptObject*>(0)); }), on(u"UnregisterCallbacks", [&](NativeCall&) { hears.clear(); });
            on(u"IsPlayerSignedIn", [&](NativeCall& c) { c.Return(signed_in && c.Get<int32_t>(0) == 1); }), on(u"ReadOnlineAchievements", [&](NativeCall& c) { read++, c.Return(true); });
            on(u"UnlockUsingOnlineSubSystem", [&](NativeCall& c) { given.push_back(c.Get<int32_t>(1)), c.Return(takes); });
            uint8_t& known = byte(service, u"OnlineAchievementsState");
            using States = std::vector<int>;
            using Ids = std::vector<int32_t>;
            ScriptObject &guns = usual(u"SHGame.SHAchievement_GunControl"), &flights = usual(u"SHGame.SHAchievement_FightOrFlight"), &ending = usual(u"SHGame.SHAchievement_EndingA");
            whole(guns, u"Value") = 3, whole(guns, u"ValueToCheck") = 9, whole(flights, u"Value") = 2, known = 1;
            WinAchievement(machine, state, ending);
            Expect(!machine.AskWith(ending, u"IsUnlocked"), "nothing is earned without the service");
            state.subsystems = { &service };
            BeginAchievements(machine, state, service);
            Expect(at(service, u"Achievements", 0).Get<int32_t>(u"Id") == 9 && at(service, u"Achievements", 1).Get<int32_t>(u"Id") == 44 && whole(guns, u"ValueToCheck") == 0 && known == 0 && hears == std::vector<ScriptObject*>{ local }, "it begins, and listens");
            TickAchievements(machine, state, service);
            Expect(read == 1, "first the platform's list is read");
            known = 1, count(u"enemy.killed.firearm.SHPawnMiner", 3), TickAchievements(machine, state, service);
            Expect(read == 1 && states(service) == States{ 0, 0, 0 }, "until then nothing happens");
            known = 2, yes(*player, u"bCinematicMode") = true, TickAchievements(machine, state, service);
            Expect(states(service) == States{ 0, 1, 0 } && given.empty(), "three were shot, but a scene plays");
            yes(*player, u"bCinematicMode") = false, takes = false, TickAchievements(machine, state, service);
            Expect(states(service) == States{ 0, 1, 0 } && given == Ids{ 44 }, "it is tried again while the platform refuses");
            takes = true, given.clear(), TickAchievements(machine, state, service), TickAchievements(machine, state, service);
            Expect(states(service) == States{ 0, 2, 0 } && given == Ids{ 44 }, "it is told once");
            machine.Tell(ending, u"Unlock"), machine.Tell(service, u"Unlock", int32_t(44)), machine.Tell(service, u"Unlock", int32_t(77));
            Expect(states(service) == States{ 1, 2, 0 } && machine.AskWith(ending, u"IsUnlocked") && machine.AskWith(guns, u"IsUnlocked") && !machine.AskWith(flights, u"IsUnlocked"), "a step of a level brings the others");

            // When it would disturb
            const auto quiet = [&] { given.clear(), at(service, u"Achievements", 0).Get<uint8_t>(u"State") = 1, GiveEarned(machine, state, service, false); return given.empty(); };
            const Members items = Inside(machine, *screen, u"PendingItems"), layout = Inside(machine, *screen, u"LayoutType"), track = Inside(machine, *subtitles, u"Tracks");
            ScriptArray& lines = track.Get<ScriptArray>(u"Subtitles");
            Expect(!quiet(), "nothing is in the way");
            items.Get<float>(u"DisplayedFor") = 1, layout.Get<int32_t>(u"CurrentType") = 2;
            Expect(!quiet() && (film->shown = true) && quiet(), "things that were found are shown");
            items.Get<float>(u"DisplayedFor") = 0, InsertInArray(track.ElementOf(u"Subtitles"), lines, 0, 1);
            const Members line = track.InList(u"Subtitles", 0);
            line.Get<float>(u"StartTime") = 1, line.Get<float>(u"Duration") = 2, track.Get<float>(u"Elapsed") = 2.5f;
            Expect(quiet() && (track.Get<float>(u"Elapsed") = 3, !quiet()), "a text is on the screen");
            track.Get<float>(u"Elapsed") = 0, line.Get<bool>(u"bIsSpeech") = true, setting(Setting::Subtitles) = 0;
            Expect(!quiet() && (setting(Setting::Subtitles) = 1, quiet()), "what somebody says counts if it is written there");
            line.Get<float>(u"StartTime") = line.Get<float>(u"Duration") = 0;
            Expect(!quiet(), "a text without a time does not");
            yes(*diary, u"bVisible") = true;
            Expect(quiet() && (yes(*diary, u"bVisible") = false, !quiet()), "nor while the diary is read");
            ScriptObject& pawn = *(in(*player, u"Pawn") = &make(u"SHGame.SHPawn"));
            Inside(machine, pawn, u"m_PawnState").Get<int32_t>(u"Low") = 1 << 28;
            Expect(quiet() && (in(*player, u"Pawn") = nullptr, !quiet()), "nor when somebody dies");

            // Who can't have any
            in(*online, u"PlayerInterface") = nullptr;
            Expect(quiet() && !machine.AskWith(service, u"DoesOnlineSubSystemExist") && (in(*player, u"OnlineSub") = nullptr, !CanGiveAchievements(machine, state)) && (in(*local, u"Actor") = nullptr, !CanGiveAchievements(machine, state)), "without the platform nobody is told");
            in(*local, u"Actor") = player, in(*player, u"OnlineSub") = online, in(*online, u"PlayerInterface") = online;
            Expect(CanGiveAchievements(machine, state), "with it they are");

            // An old game is read
            clear(), count(u"enemy.escaped.SHPawnMiner", 5), state.saved.check_achievements = true, whole(guns, u"ValueToCheck") = 9, TickAchievements(machine, state, service);
            Expect(whole(flights, u"ValueToCheck") == 6 && whole(guns, u"ValueToCheck") == 9 && !state.saved.check_achievements && states(service)[2] == 0, "what an old game counted is no reason for one");
            count(u"enemy.escaped.SHPawnMiner", 6), TickAchievements(machine, state, service);
            Expect(states(service)[2] == 2, "only what comes after it");

            // Somebody else signs in, and the platform knows of some
            known = 2, machine.Tell(service, u"OnLoginChange", uint8_t(0));
            Expect(known == 2 && states(service)[2] == 2, "another player signs in");
            machine.Tell(service, u"OnLoginChange", uint8_t(1));
            Expect(known == 0 && states(service) == States{ 0, 0, 0 }, "this one begins anew");
            known = 2, machine.Tell(service, u"OnAchievementUnlocked", false);
            Expect(known == 2 && (machine.Tell(service, u"OnAchievementUnlocked", true), known == 0), "the list is read again after one was given");
            std::vector<std::pair<int32_t, int>> theirs{ { 9, 0 }, { 44, 1 }, { 39, 2 } };
            bool answers = true;
            on(u"GetOnlineAchievements", [&](NativeCall& c) {
                const ObjectVariable& all = *c.function.parameters[1];
                ResizeArray(*all.element, c.Get<ScriptArray>(1), int32_t(theirs.size()));
                for (size_t i = 0; i < theirs.size(); i++)
                {
                    const Members one(machine, *all.element->structure, c.Get<ScriptArray>(1).data + i * all.element->element_size);
                    one.Get<int32_t>(u"Id") = theirs[i].first, one.Get<bool>(u"bWasAchievedOnline") = theirs[i].second == 1, one.Get<bool>(u"bWasAchievedOffline") = theirs[i].second == 2;
                }
                c.Return(answers);
            });
            const auto changed = [&] { machine.Tell(service, u"OnAchievementsChanged", int32_t(0)); return states(service); };
            answers = false;
            Expect(changed() == States{ 0, 0, 0 } && (answers = true, theirs.pop_back(), changed() == States{ 0, 0, 0 }), "a list that is not there, or another game's");
            theirs.push_back({ 39, 2 });
            Expect(changed() == States{ 0, 3, 3 } && (theirs[1].first = 50, changed() == States{ 0, 3, 3 }), "those that the player has already");
            at(service, u"Achievements", 0).Get<uint8_t>(u"State") = 1, given.clear(), signed_in = false, EndAchievements(machine, state, service);
            Expect(given.empty() && hears.empty() && (signed_in = true, EndAchievements(machine, state, service), given == Ids{ 9 }), "at its end it tells what is left");
            more(service, u"Achievements");
            Expect(fails([&] { BeginAchievements(machine, state, service); }, "of no kind"), "each has its kind");
            state.subsystems.clear();
        }

        // What each of them counts
        void Counts()
        {
            struct Case { const char* kind; std::vector<std::pair<const char16_t*, int32_t>> counted; int32_t all; };
            const Case cases[] = {
                { "FightOrFlight", { { u"enemy.escaped.hands.SHPawnMiner", 2 }, { u"enemy.killed.hands.SHPawnMiner", 9 } }, 2 },
                { "GunControl", { { u"enemy.killed.firearm.A", 2 }, { u"enemy.instantlykilled.firearm.B", 3 }, { u"enemy.killed.melee.A", 9 } }, 5 },
                { "Hypochondriac", { { u"items.used.medikit", 4 } }, 4 },
                { "SilentHillHistoricSociety", { { u"items.pickedup.mystery", 4 } }, 4 },
                { "SilentHillTourGuide", { { u"sidequest.ribbons.finished", 1 }, { u"sidequest.gramophone.finished", 1 }, { u"sidequest.gramophone.started", 9 } }, 2 },
                { "StayOfExecution", { { u"enemy.incapacitatednotkilled.hands.A", 4 } }, 4 },
                { "SilenceIsGolden", { { u"enemy.killed.hands.SHPawnScreamerA", 1 }, { u"enemy.incapacitatednotkilled.hands.SHPawnScreamer", 2 }, { u"enemy.instantlykilled.melee.SHPawnScreamer", 4 }, { u"enemy.killed.hands.SHPawnMiner", 9 } }, 7 },
                { "ShadowBoxer", { { u"enemy.killed.hands.SHPawnShadowDollB", 1 } }, 1 },
                { "PinataParty", { { u"enemy.killed.hands.SHPawnMinerBig", 1 } }, 1 },
                { "Lockdown", { { u"enemy.killed.hands.SHPawnPrisonerBrawlerA", 1 }, { u"enemy.killed.melee.SHPawnPrisonerStabberA", 2 } }, 3 },
                { "TheBiggerTheyAre", { { u"enemy.killed.hands.SHPawnPrisonerJuggernaut", 1 }, { u"enemy.killed.hands.SHPawnPrisonerJuggernautB", 9 }, { u"enemy.instantlykilled.hands.SHPawnPrisonerJuggernautB", 2 } }, 12 },
                { "OfNoKind", { { u"enemy.killed.hands.SHPawnMinerBig", 5 } }, 0 },
            };
            bool right = true;
            state.saved.check_achievements = false;
            for (const Case& one : cases)
            {
                ScriptObject& service = make(u"SHGame.SHAchievements");
                const std::u16string cls = u"SHGame.SHAchievement_" + std::u16string(one.kind, one.kind + std::string(one.kind).size());
                more(service, u"Achievements").Get<ScriptObject*>(u"Type") = kind(cls);
                clear();
                for (const auto& [what, value] : one.counted)
                    count(what, value);
                byte(service, u"OnlineAchievementsState") = 1, state.saved.check_achievements = true, whole(usual(cls), u"Value") = 0, TickAchievements(machine, state, service);
                if (const int32_t now = whole(usual(cls), u"ValueToCheck"); now != one.all + 1)
                    std::printf("%s counts %d, not %d\n", one.kind, now - 1, one.all), right = false;
            }
            Expect(right, "each counts its own");
            ScriptObject& service = make(u"SHGame.SHAchievements");
            more(service, u"Achievements").Get<ScriptObject*>(u"Type") = kind(u"SHGame.SHAchievement_GunControl");
            in(*game, u"GameStats") = nullptr, state.saved.check_achievements = true, TickAchievements(machine, state, service);
            Expect(whole(usual(u"SHGame.SHAchievement_GunControl"), u"ValueToCheck") == 1, "without statistics there is nothing");
            in(*game, u"GameStats") = numbers;
        }

        // The platform
        void Asked()
        {
            ScriptObject& witness = make(u"SHGame.SHAchievements");
            std::vector<std::string> heard;
            machine.Register(u"OurGameOnlineSubsystem.OurAchievements.OnAchievementUnlocked", [&](NativeCall& c) { heard.push_back(c.Get<bool>(0) ? "given" : "refused"); });
            machine.Register(u"OurGameOnlineSubsystem.OurAchievements.OnAchievementsChanged", [&](NativeCall& c) { heard.push_back("read " + std::to_string(c.Get<int32_t>(0))); });
            const Members own(machine, *VariableOf(machine, *online->type, u"PerUserDelegates").structure, online->data + VariableOf(machine, *online->type, u"PerUserDelegates").offset + VariableOf(machine, *online->type, u"PerUserDelegates").element_size);
            for (const auto& [to, function] : { std::pair{ u"AchievementDelegates", u"OnAchievementUnlocked" }, std::pair{ u"AchievementReadDelegates", u"OnAchievementsChanged" } })
            {
                ResizeArray(own.ElementOf(to), own.Get<ScriptArray>(to), 1);
                reinterpret_cast<ScriptDelegate*>(own.Get<ScriptArray>(to).data)[0] = { &witness, machine.NameFrom(function) };
            }
            using Said = std::vector<std::string>;
            const auto said = [&] { return std::exchange(heard, {}); };
            const auto unlock = [&](int user, int32_t id) { return machine.AskWith(*online, u"UnlockAchievement", uint8_t(user), id); };
            const auto read = [&](int user, int32_t title = 0) { return machine.AskWith(*online, u"ReadAchievements", uint8_t(user), title); };
            Expect(!unlock(4, 9) && said().empty() && !unlock(1, 9) && said() == Said{ "refused" }, "nobody keeps achievements");
            std::vector<int32_t> kept;
            state.achievements.give = [&](uint8_t user, int32_t id) { return user == 1 && id != 5 && (kept.push_back(id), true); };
            state.achievements.known = [&](uint8_t) { std::vector<EngineState::KnownAchievement> all; for (const int32_t id : kept) all.push_back({ id, u"Name", u"What", u"How", 20, true, false, true }); return all; };
            Expect(!unlock(1, 5) && said() == Said{ "refused" } && unlock(1, 9) && said().empty() && kept == std::vector<int32_t>{ 9 }, "one is given");
            FinishAchievements(machine, state, *online);
            Expect(said() == Said{ "given" } && (FinishAchievements(machine, state, *online), said().empty()), "which is said later, and once");
            Expect(read(1) && read(1) && said().empty() && state.achievements.waits.size() == 1, "their list is asked for once");
            FinishAchievements(machine, state, *online);
            const Members all = at(*online, u"AchievementList", 0), one = all.InList(u"Achievements", 0);
            Expect(said() == Said{ "read 0" } && all.Get<uint8_t>(u"ReadState") == 2 && one.Get<int32_t>(u"Id") == 9 && one.Get<int32_t>(u"GamerPoints") == 20 && one.Get<std::u16string>(u"HowTo") == u"How" && one.Get<bool>(u"bWasAchievedOffline") && !one.Get<bool>(u"bWasAchievedOnline"), "it comes later");
            Expect(read(1) && said() == Said{ "read 0" } && state.achievements.waits.empty(), "then it is there at once");
            Expect(unlock(1, 10) && list(*online, u"AchievementList").count == 0, "one more makes it old");
            read(1), ResizeArray(ElementOf(machine, *online, u"AchievementList"), list(*online, u"AchievementList"), 0), said(), FinishAchievements(machine, state, *online);
            Expect(said() == Said{ "given" }, "a list that nobody wants any more");
            Expect(fails([&] { read(4); }, "can't have") && fails([&] { read(1, 7); }, "another game"), "only this game's players");
            const auto got = [&](int user) {
                const ScriptFunction& f = *machine.FindFunction(*online, machine.NameFrom(u"GetAchievements"));
                int32_t many = -1;
                uint8_t answer = 9;
                machine.Event(*online, f, [&](std::byte* values) { values[f.parameters[0]->offset] = std::byte(user); }, [&](const std::byte* values) { many = reinterpret_cast<const ScriptArray*>(values + f.parameters[1]->offset)->count; }, reinterpret_cast<std::byte*>(&answer));
                return std::pair<int, int>{ answer, many };
            };
            read(1), FinishAchievements(machine, state, *online);
            Expect(got(1) == std::pair{ 2, 2 } && got(0) == std::pair{ 0, 0 }, "a script gets it");
            state.achievements = {};
        }

        // ---- The gallery ----
        void Pictures()
        {
            ScriptObject& gallery = make(u"SHGame.Gallery");
            BeginGallery(machine, gallery);
            Expect(list(gallery, u"Items").count == 11, "eleven things bring pictures");
            clear(), setting(Setting::Pictures) = 0;
            stored = 0;
            machine.Register(u"SHGame.Profile.SaveProfile", [&](NativeCall& c) { stored++, c.Return(true); });
            TickGallery(machine, state, gallery);
            Expect(setting(Setting::Pictures) == 0 && stored == 0, "none yet");
            count(u"sidequest.gramophone.finished", 1), count(u"something.else", 1), count(u"vatragames", 1), TickGallery(machine, state, gallery);
            Expect(setting(Setting::Pictures) == 6 && stored == 1, "two");
            TickGallery(machine, state, gallery), clear(), TickGallery(machine, state, gallery);
            Expect(setting(Setting::Pictures) == 6 && stored == 1, "which stay");
            in(*info, u"Game") = nullptr, TickGallery(machine, state, gallery), in(*info, u"Game") = game;
            Expect(stored == 1, "without a game none come");
        }

        // ---- Their turn ----
        void Turns()
        {
            ScriptObject& saves = make(u"SHGame.Saves");
            state.saves = &saves, state.playing = true, state.subsystems.clear();
            int listens = 0;
            machine.Register(u"SHGame.SHGameSaveMgr.RegisterOnlineSubsystemDelegates", [&](NativeCall&) { listens++; }), machine.Register(u"SHGame.SHGameSaveMgr.UnregisterOnlineSubsystemDelegates", [&](NativeCall&) { listens = 0; });
            entry(1, u"SHGame.EndSelector", 5, true), entry(1, u"SHGame.Gallery", 3, true, 0.5f), entry(1, u"", 0, false), entry(1, u"SHGame.PuzzleManager", 4, false), entry(1, u"SHGame.SHDiscCacheMgr", 9, true);
            entry(1, u"SHGame.Collectibles", 9, false), entry(2, u"SHGame.Gallery", 0, true).Get<uint8_t>(u"TickGroup") = 1;
            for (int i = 0; i < 10; i++)
                more(make(u"SHGame.Collectibles"), u"Items");
            clear(), count(u"vatragames", 1), setting(Setting::Pictures) = 0, setting(Setting::Collectibles) = 0;
            // Its class says how many things there are; here a list of them is put in by hand
            ScriptArray& things = list(usual(u"SHGame.Collectibles"), u"Items");
            ResizeArray(ElementOf(machine, usual(u"SHGame.Collectibles"), u"Items"), things, 32);
            yes(*engine, u"bShouldCommitPendingMapChange") = true, TickServices(machine, state, 0.1f, kServicesBeforeWorld);
            Expect(state.subsystems.empty(), "nothing while a map changes");
            yes(*engine, u"bShouldCommitPendingMapChange") = false, TickServices(machine, state, 0.1f, 4), TickServices(machine, state, 0.1f, kServicesBeforeWorld);
            const auto kinds = [&] {
                std::u16string all;
                for (const ScriptObject* const one : state.subsystems)
                    all += program.Path(one->type->id).substr(7) + u" ";
                return all;
            };
            Expect(kinds() == u"Gallery PuzzleManager EndSelector Collectibles SHDiscCacheMgr " || kinds() == u"Gallery PuzzleManager EndSelector SHDiscCacheMgr Collectibles ", "they are made, and stand in the order of their priority");
            ScriptObject& gallery = *state.subsystems[0];
            Expect(in(gallery, u"Outer") == manager && Inside(machine, gallery, u"Details").Get<float>(u"TickLatency") == 0.5f && group(1).Get<ScriptArray>(u"Subsystems").count == 5 && !group(1).Get<bool>(u"bDirty"), "each knows what was said of it");
            Expect(list(gallery, u"Items").count == 11 && setting(Setting::Pictures) == 2 && list(saves, u"RegistredEntries").count == 1, "they begin, and have a turn at once");
            count(u"sidequest.gramophone.finished", 1);
            const auto place = [&](const ScriptObject* what) { for (int32_t i = 0;; i++) if (group(1).InList(u"Subsystems", i).Get<ScriptObject*>(u"Instance") == what) return i; };
            TickServices(machine, state, 0.4f, kServicesBeforeWorld);
            Expect(setting(Setting::Pictures) == 2 && delta(1, place(&gallery)) == 0.4f, "then only as often as they want one");
            real(*info, u"TimeDilation") = 9, TickServices(machine, state, 1, kServicesBeforeWorld);
            Expect(setting(Setting::Pictures) == 6 && delta(1, place(&gallery)) == 0, "when their time has come");
            real(*info, u"TimeDilation") = 0, TickServices(machine, state, 1, kServicesBeforeWorld);
            Expect(delta(1, place(&gallery)) == 0.0005f, "the world's time is never still for them");
            real(*info, u"TimeDilation") = 1;

            TickServices(machine, state, 1, kServicesAfterWorld);
            Expect(state.subsystems.size() == 5 && !group(2).InList(u"Subsystems", 0).Get<ScriptObject*>(u"Instance"), "one that belongs to another turn is not made");

            // Around the engine's turn
            int reads = 0;
            machine.Register(u"OurGameOnlineSubsystem.OurSignInManager.RegisterCallbacks", [](NativeCall&) {}), machine.Register(u"OurGameOnlineSubsystem.OurAchievements.ReadOnlineAchievements", [&](NativeCall& c) { reads++, c.Return(true); });
            entry(0, u"OurGameOnlineSubsystem.OurSignInManager", 1, false), entry(0, u"SHGame.SHGameSaveMgr", 2, true), entry(3, u"SHGame.SHAchievements", 1, true);
            state.saved.changes_map = true, state.saved.gives_up_in = 3;
            TickServices(machine, state, 0.1f, kServicesFirst);
            ScriptObject &signs = *group(0).InList(u"Subsystems", 0).Get<ScriptObject*>(u"Instance"), &saver = *group(0).InList(u"Subsystems", 1).Get<ScriptObject*>(u"Instance");
            Expect(state.subsystems.size() == 7 && state.subsystems[0] == &signs && state.subsystems[1] == &saver && listens == 2 && !state.saved.changes_map && state.saved.gives_up_in == 0, "saving begins anew");
            Expect(list(signs, u"SignedInDelegates").count == 1 && list(signs, u"CanSignOutDelegates").count == 1 && reinterpret_cast<ScriptDelegate*>(list(signs, u"CanSignInDelegates").data)[0].object == &saver, "and hears of those who sign in");
            yes(saver, u"SaveIconIsShown") = yes(saver, u"SaveInProgress") = true, TickServices(machine, state, 0.25f, kServicesFirst);
            Expect(real(saver, u"SaveIconShowTime") == 0.25f, "it has its turn");
            in(*player, u"OnlineSub") = nullptr, TickServices(machine, state, 0.1f, kServicesAtEnd);
            Expect(state.subsystems.size() == 8 && delta(3, 0) == 0 && group(3).InList(u"Subsystems", 0).Get<bool>(u"bIsActive"), "one that wants no turn has none");
            in(*player, u"OnlineSub") = online, TickServices(machine, state, 0.1f, kServicesAtEnd);
            Expect(reads == 1, "until it does");

            // One goes
            in(saver, u"Templist") = &make(u"SHGame.PartsOfGame"), more(*in(saver, u"Templist"), u"List");
            group(0).InList(u"Subsystems", 1).Get<ScriptObject*>(u"Class") = nullptr, TickServices(machine, state, 0.1f, kServicesFirst);
            Expect(listens == 0 && list(*in(saver, u"Templist"), u"List").count == 0 && state.subsystems.size() == 7 && list(signs, u"SignedInDelegates").count == 0 && list(signs, u"CanSignOutDelegates").count == 0 && group(0).Get<ScriptArray>(u"Subsystems").count == 1, "one that is taken away ends");
            ScriptObject& discs = *std::ranges::find_if(state.subsystems, [&](ScriptObject* one) { return one->type->id == program.Find(u"SHGame.SHDiscCacheMgr"); })[0];
            Expect(yes(discs, u"bIsPlayedFromHardDrive"), "nothing has to be copied from a disc");
            yes(discs, u"bTickMe") = true;
            real(discs, u"DelayBeforeCaching") = 0.05f, TickServices(machine, state, 0.1f, kServicesBeforeWorld);
            Expect(real(discs, u"DelayBeforeCaching") < 0 && yes(discs, u"bTickMe"), "it waits a while");
            TickServices(machine, state, 0.1f, kServicesBeforeWorld);
            Expect(!yes(discs, u"bTickMe"), "and is done at once");
            yes(discs, u"bTickMe") = true, yes(discs, u"bIsPlayedFromHardDrive") = false;
            Expect(fails([&] { TickServices(machine, state, 0.1f, kServicesBeforeWorld); }, "copying the disc"), "from a disc it can't be");
            in(*engine, u"SubsystemManager") = nullptr, TickServices(machine, state, 0.1f, kServicesFirst);
            Expect(state.subsystems.size() == 7, "an engine without any");
        }

        void Run() { Begin(), Earned(), Counts(), Asked(), Pictures(), Turns(); }
    };
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"GFxUI", Films() }, std::pair{ u"OurGameFramework", Controls() }, std::pair{ u"OnlineSubsystemLive", Platform() }, std::pair{ u"OurGameOnlineSubsystem", Online() }, std::pair{ u"SHGame", Game() } })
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
        Test(program).Run();
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}

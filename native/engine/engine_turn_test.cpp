// The engine's own turn in a frame, with things made here (no game data). The comparison with the original is native/parity/engine_turn_parity.inl.

#include "things_people.h"

#include "engine_turn.h"
#include "player_keys.h"
#include "level_steps.h"
#include "map_changes.h"
#include "player_animations.h"
#include "sequences.h"
#include "settings_files.h"

#include <memory>

namespace
{
    struct Turns : Things
    {
        explicit Turns(ScriptProgram& given) : Things(given)
        {
            machine.Register(u"Engine.GameInfo.Ends", [this](NativeCall&) { said.push_back("ends"); });
            machine.Register(u"Engine.Interaction.Turns", [this](NativeCall& c) { said.push_back("interface"), told = c.Get<float>(0); });
            machine.Register(u"Engine.PlayerController.Causes", [this](NativeCall& c) { said.push_back("event"), caused = c.Get<ScriptName>(0); });
            machine.Register(u"Engine.GameViewportClient.Says", [this](NativeCall& c) { said.push_back("message"), message = c.Get<std::u16string>(1); });
            machine.Register(u"SHGame.SHPlayerController.IsReady", [](NativeCall&) {});
        }

        std::vector<std::unique_ptr<Holder>> kept;
        std::vector<std::string> said;
        float told = 0;
        ScriptName caused;
        std::u16string message;
        ScriptObject *engine = nullptr, *window = nullptr, *local = nullptr, *player = nullptr, *game = nullptr, *saves = nullptr;
        SettingsFiles files;

        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto town() -> EngineState&
        {
            of_kind = u"SHGame.SHPawn", in(*machine.DefaultObject(kind(u"SHGame.SHGameInfo")), u"SHSpecialEffects") = &make(u"SHGame.SHSpecialEffectsManager");
            Person& p = world_of(*kept.emplace_back(std::make_unique<Holder>(holder())));
            EngineState& s = p.state;
            surroundings(p), s.subsystems.clear(), RegisterMapChanges(machine, s);
            engine = s.engine = &make(u"SHGame.SHGameEngine"), window = in(*engine, u"GameViewport") = &make(u"Engine.GameViewportClient");
            s.world = p.info, s.transient = &make(u"Engine.Object"), saves = &make(u"SHGame.SHGameSaveMgr"), in(*saves, u"Templist") = &make(u"SHGame.PartsOfGame"), s.subsystems = { saves };
            local = &make(u"Engine.LocalPlayer"), player = in(*local, u"Actor") = &make(u"SHGame.SHPlayerController"), game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            for (int i = 0; i < 5; i++)
                put(*engine, u"ObjectReferencers", nullptr);
            in(*engine, u"SubsystemManager") = &make(u"OurEngine.SubsystemManager"), put(*engine, u"GamePlayers", local), in(*player, u"Player") = local, in(*player, u"WorldInfo") = in(*game, u"WorldInfo") = p.info, in(*p.info, u"ControllerList") = player;
            real(*p.info, u"TimeDilation") = 1, s.levels[0].graphs = { &make(u"Engine.Sequence") }, s.current = s.levels[0].object;
            KeepAddress(Inside(machine, *engine, u"LastURL"), ReadAddress(nullptr, u"Town?Listen?causeevent=start"));
            auto& turn = s.turn;
            turn.world = [this](float) { said.push_back("world"); };
            turn.keys = [this](float) { said.push_back("keys"); }, turn.still = [this] { said.push_back("still"); }, turn.draw = [this] { said.push_back("draws"); };
            turn.services = [this](float, bool after) { said.push_back(after ? "after" : "before"); }, turn.films = [this](float) { said.push_back("films"); };
            s.sounds_now = [this](bool on) { said.push_back(on ? "sounds" : "quiet"); }, s.load_now = [this](float) { said.push_back("loads"); };
            s.load_package = [this](const std::u16string&, const std::function<void(ScriptObject*)>& then) { said.push_back("reads"), then(nullptr); };
            said.clear();
            return s;
        }
        auto last() { return AddressText(AddressIn(Inside(machine, *engine, u"LastURL"))); }
        using Said = std::vector<std::string>;

        void Usual()
        {
            EngineState& s = town();
            ScriptObject &info = *s.world, &first = make(u"Engine.Interaction"), &second = make(u"SHGame.SHUIInteraction");
            put(*window, u"GlobalInteractions", &first), put(*window, u"GlobalInteractions", &second), yes(*window, u"bUIMouseCaptureOverride") = true, yes(*engine, u"bWorldWasLoadedThisTick") = true;
            s.turn.work = [] { return 0.01f; }, s.turn.saves_on_their_way = 1;
            TickEngine(machine, s, 0.02f);
            Expect(said == Said{ "keys", "loads", "before", "world", "after", "event", "interface", "interface", "films", "draws", "sounds" } && caused == name(u"start") && told == 0.02f, "what comes one after the other in a turn");
            Expect(!yes(*window, u"bUIMouseCaptureOverride") && !yes(*engine, u"bWorldWasLoadedThisTick") && !yes(info, u"bDropDetail") && s.turn.save_shows == 1, "and what is over then");
            ScriptObject& late = make(u"Engine.LocalPlayer");
            said.clear(), s.turn.saves_on_their_way = 0, list(*window, u"GlobalInteractions").count = 0, in(info, u"Pauser") = player, byte(*engine, u"TransitionType") = 0;
            TickEngine(machine, s, 0.035f);
            Expect(said == Said{ "keys", "loads", "before", "world", "after", "draws", "quiet" } && byte(*engine, u"TransitionType") == 1 && s.turn.save_shows == 1 - 0.035f, "a game that waits");
            Expect(yes(info, u"bDropDetail") && !yes(info, u"bAggressiveLOD"), "less is shown"), SetDetail(machine, s, 0.1f), Expect(yes(info, u"bAggressiveLOD"), "and even less");
            byte(*engine, u"TransitionType") = 4, put(*engine, u"GamePlayers", &late), TickEngine(machine, s, 0.01f);
            Expect(byte(*engine, u"TransitionType") == 4, "somebody is on their way in"), in(late, u"Actor") = player, TickEngine(machine, s, 0.01f), Expect(byte(*engine, u"TransitionType") == 0, "and there");
            yes(*engine, u"bAreConstraintsDirty") = true;
            Expect(fails([&] { TickEngine(machine, s, 0.01f); }, "joints"), "nobody moves joints here");
            yes(*engine, u"bAreConstraintsDirty") = false, in(late, u"ViewportClient") = window, in(*local, u"ViewportClient") = nullptr;
            s.turn.window_is_open = [] { return false; }, said.clear(), TickEngine(machine, s, 0.01f);
            Expect(s.turn.ends && said == Said{ "keys" } && !in(*engine, u"GameViewport") && list(*engine, u"GamePlayers").count == 1, "the game ends with its window");
        }

        void Travels()
        {
            EngineState& s = town();
            ScriptObject& info = *s.world;
            RegisterEngineTurn(machine, s), s.saved.go_to(u"Elsewhere?a=1");
            Expect(text(*engine, u"TravelURL") == u"Elsewhere?a=1" && byte(*engine, u"TravelType") == uint8_t(Travel::Relative) && last() == u"Town?causeevent=start", "a map is asked for");
            yes(*saves, u"SaveInProgress") = true, machine.Tell(*player, u"ClientTravel", std::u16string(u"Later"), uint8_t(0), false);
            Expect(yes(*engine, u"PostponedClientTravel") && text(*engine, u"TravelURL") == u"Elsewhere?a=1", "not while the game is saved");
            Expect(fails([&] { machine.Tell(*player, u"ClientTravel", std::u16string(u"Later"), uint8_t(2), true); }, "goes on"), "no map comes while the game goes on");
            Said once{ "keys", "loads", "before", "world", "after", "still", "ends", "reads", "loads" };
            TickEngine(machine, s, 0.01f);
            Expect(said == once && text(*engine, u"TravelURL").empty() && yes(*engine, u"PostponedClientTravel"), "the engine goes there instead of drawing");

            EngineState& leaves = town();
            const auto gamma = [&](const char16_t* text) { return CommandForPlayer(machine, leaves, *player, text), leaves.gamma; };
            Expect(gamma(u"gamma 1") == 1.0f && gamma(u"Gamma 0.1") == 0.5f && gamma(u"GAMMA 9") == 5.0f && !gamma(u"gamma"), "how bright the picture is");
            CommandForPlayer(machine, leaves, *player, u"disconnect local");
            Expect(!std::exchange(leaves.quits, false) && (CommandForPlayer(machine, leaves, *player, u"Quit"), std::exchange(leaves.quits, false)) && (CommandForPlayer(machine, leaves, *player, u"exit"), std::exchange(leaves.quits, false)), "the player leaves the game");
            Expect(text(*engine, u"TravelURL").empty() && last() == u"Town?causeevent=start", "nobody else is asked to the game any more");
            CommandForPlayer(machine, leaves, *player, u"Disconnect");
            Expect(text(*engine, u"TravelURL") == u"?closed" && byte(*engine, u"TravelType") == uint8_t(Travel::Absolute), "and the player leaves it");

            EngineState& t = town();
            yes(*engine, u"PostponedClientTravel") = true, t.turn.travels_later = { u"Later", 0 }, TickEngine(machine, t, 0.01f);
            Expect(said == once && !yes(*engine, u"PostponedClientTravel"), "when the game is saved");

            EngineState& u = town();
            text(*u.world, u"NextURL") = u"Next", real(*u.world, u"NextSwitchCountdown") = 0.015f;
            TickEngine(machine, u, 0.01f), Expect(text(*u.world, u"NextURL") == u"Next" && said.back() == "sounds", "a map that comes some time later");
            said.clear();
            Expect(fails([&] { TickEngine(machine, u, 0.01f); }, "without something") && said == Said{ "keys", "loads", "before", "world", "after", "ends", "reads", "loads" }, "comes now, and there is none");
            (void)info;
        }

        void Goes()
        {
            files.Make(u"..\\..\\Engine\\Localization\\INT\\Engine.int", u"Errors").Add(u"InvalidUrl", u"No `~ here");
            files.Make(u"..\\..\\Engine\\Localization\\INT\\Engine.int", u"Errors").Add(u"ConnectionFailed", u"Lost");
            files.Make(SettingsFiles::FileFor(u"Engine"), u"URL").Add(u"Protocol", u"unreal");
            files.Make(SettingsFiles::FileFor(u"Engine"), u"URL").Add(u"LocalMap", u"Entry.umap");
            files.Make(SettingsFiles::FileFor(u"Engine"), u"URL").Add(u"LocalOptions", u"?quiet");
            world.UseSettings(&files);
            std::u16string error, asked;
            const auto go = [&](const char16_t* where) {
                EngineState& s = town();
                s.language = u"INT", s.clean = [this](bool all) { said.push_back(all ? "cleans" : ""); };
                s.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { asked = package, then(nullptr); };
                return GoTo(machine, s, ReadAddress(nullptr, where), error);
            };
            MapAddress wrong;
            wrong.map = u"Nowhere", wrong.valid = false;
            Expect(!GoTo(machine, town(), wrong, error) && error == u"No Nowhere here", "an address that is none");
            MapAddress link;
            link.map = u"Way.unreal";
            EngineState& linked = town();
            linked.language = u"INT";
            Expect(!GoTo(machine, linked, link, error) && error == u"?INT?Engine.Errors.InvalidLink?", "a file that names another address");
            Expect(!go(u"Village") && asked == u"Village" && error == u"Failed to load package 'Village'", "a map that is not there");
            Expect(go(u"Village?failed") && asked == u"Entry" && said == Said{ "cleans", "loads", "cleans", "message" } && message == u"Lost", "back to the first map");
            Expect(go(u"Village?closed") && said == Said{ "cleans", "loads", "cleans" }, "without a word");
            Expect(!go(u"Village?restart") && asked == u"Town", "the same again");
            Expect(fails([&] { go(u"Village?load=1"); }, "engine's own"), "worlds are not saved whole"), wrong = {}, wrong.host = u"there";
            Expect(fails([&] { GoTo(machine, town(), wrong, error); }, "another computer"), "nobody else plays");
            world.UseSettings(nullptr);
        }

        void Readies()
        {
            SettingsFiles these;
            these.Make(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie").Add(u"bForceStopMovieAtEndOfLoadMap", u"true");
            these.Make(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie").Add(u"bShouldStopMovieAtEndOfLoadMap", u"true");
            EngineState& none = town();
            WatchForReadiness(machine, none, 1), Expect(none.turn.watches == false, "nobody looks");
            world.UseSettings(&these);
            EngineState& s = town();
            ScriptObject &info = *s.world, &graph = *s.levels[0].graphs[0], &event = make(u"SHGame.SeqEvent_GameIsReadyToGo"), &part = make(u"Engine.LevelStreamingKismet"), &level = make(u"Engine.Object"), &unnamed = make(u"Engine.LevelStreamingKismet");
            yes(event, u"bEnabled") = yes(graph, u"bEnabled") = yes(info, u"bBegunPlay") = true, in(event, u"ParentSequence") = &graph, put(graph, u"SequenceObjects", &event), more(event, u"OutputLinks");
            named(part, u"PackageName") = name(u"Part"), yes(part, u"bHasLoadRequestPending") = true, put(info, u"StreamingLevels", nullptr), put(info, u"StreamingLevels", &unnamed), put(info, u"StreamingLevels", &part);
            s.chapter.clock = [] { return 0.0; };
            auto& turn = s.turn;
            s.chapter_was_chosen = true, WatchForReadiness(machine, s, 1), Expect(turn.last_level == 0 && !turn.looks_in, "a chapter that was chosen begins by itself"), s.chapter_was_chosen = false;
            s.chapter.comes = true, WatchForReadiness(machine, s, 0.1f);
            Expect(turn.last_level == 2 && !s.chapter.comes && turn.looks_in == 0.5f, "a level is on its way");
            WatchForReadiness(machine, s, 0.4f), WatchForReadiness(machine, s, 0.2f), Expect(turn.last_level == 2 && !turn.ready_in, "it still is");
            in(part, u"LoadedLevel") = &level, WatchForReadiness(machine, s, 0.6f), Expect(turn.last_level == 3 && turn.stays_hidden < 0 && turn.loaded_is_enough, "it is there and stays hidden");
            WatchForReadiness(machine, s, 0.1f), Expect(turn.ready_in == 2, "so the game can begin soon");
            WatchForReadiness(machine, s, 1), Expect(!yes(*game, u"bGameIsReadyToGo"), "but not yet"), WatchForReadiness(machine, s, 1);
            Expect(yes(*game, u"bGameIsReadyToGo") && count(event, u"TriggerCount") == 1 && !turn.ready_in, "now"), WatchForReadiness(machine, s, 0.1f), Expect(!turn.ready_in, "once");
            s.levels.emplace_back().object = &level, s.levels_to_show = { &level }, Expect(LevelsAreComing(machine, s, true) && turn.last_level == 4, "a level that is being shown");
            s.levels_to_show.clear(), Expect(!LevelsAreComing(machine, s, true) && turn.last_level == 5, "one that is");
            InsertInArray(ElementOf(machine, *engine, u"LevelsToLoadForPendingMapChange"), list(*engine, u"LevelsToLoadForPendingMapChange"), 0, 1), Expect(LevelsAreComing(machine, s, true) && turn.last_level == 6, "the next map's");

            // Another chapter at the end of a turn, and a level that nobody goes on without
            EngineState& t = town();
            const Members next = Inside(machine, *engine, u"PendingChapter");
            next.Get<bool>(u"bIsDirty") = next.Get<bool>(u"bShowLoadingScreen") = true, next.Get<std::u16string>(u"ChapterName") = u"Second";
            std::vector<std::u16string> films;
            t.loading_films.show = [&](const std::u16string& film) { return films.push_back(film), true; }, t.loading_films.break_off = [this] { said.push_back("film ends"); };
            yes(*t.world, u"bRequestedBlockOnAsyncLoading") = true, t.loads = [] { return false; };
            t.load_package = [](const std::u16string&, const std::function<void(ScriptObject*)>&) {};
            t.turn.keys = nullptr, t.turn.draw = nullptr, t.turn.services = nullptr;
            TickEngine(machine, t, 0.01f);
            Expect(!next.Get<bool>(u"bIsDirty") && films == std::vector<std::u16string>{ u"Town.Second" } && said.back() == "film ends" && last() == u"Town?Listen?causeevent=start" && !yes(*t.world, u"bRequestedBlockOnAsyncLoading"), "a chapter that is not there");

            // The next map, which is there only after everybody has waited for it
            EngineState& u = town();
            u.turn.keys = nullptr, u.turn.draw = nullptr, u.turn.services = nullptr;
            InsertInArray(ElementOf(machine, *engine, u"LevelsToLoadForPendingMapChange"), list(*engine, u"LevelsToLoadForPendingMapChange"), 0, 1);
            yes(*engine, u"bShouldCommitPendingMapChange") = true;
            TickEngine(machine, u, 0.01f);
            Expect(said.back() == "loads" && !yes(*engine, u"bShouldCommitPendingMapChange") && text(*engine, u"PendingMapChangeFailureDescription") == u"Map change is not ready yet", "a map that does not come is not waited for again");
            world.UseSettings(nullptr);
        }

        // What friends in the network hear of the player
        void Tells()
        {
            EngineState& s = town();
            ScriptObject& told = make(u"SHGame.RichPresenceManager");
            std::vector<int32_t> heard;
            machine.Register(u"SHGame.RichPresenceManager.UpdateRichPresence", [&](NativeCall& c) { heard.push_back(c.Get<int32_t>(0)); });
            count(*local, u"ControllerId") = 3, s.presence = &told;
            int32_t& does = count(told, u"m_ActivityVal");
            float& left = real(told, u"m_ActivityTime");
            const auto turn = [&](int32_t where, int32_t what, float time, float seconds) { return count(told, u"m_LocationVal") = where, does = what, left = time, TickEngine(machine, s, seconds), left; };
            Expect(turn(0, 2, 0.5f, 1) == 0.5f && turn(4, 11, 0.5f, 1) == 0.5f && turn(4, 2, 0, 1) == 0 && turn(4, 2, 3, 1) == 2 && does == 2 && heard.empty(), "nothing new to tell");
            Expect(turn(4, 2, 0.5f, 1) == 300 && does >= 1 && does <= 10 && heard == std::vector<int32_t>{ 3 }, "something else after some time");
            yes(told, u"m_InCombat") = true;
            Expect(turn(4, 2, 0.5f, 1) == 300 && heard.size() == 1, "but not in a fight");
            s.presence = nullptr;
        }

        void Animates()
        {
            EngineState& s = town();
            ScriptObject &cache = make(u"SHGame.Cache"), &walks = make(u"Engine.Object");
            s.animations = &cache;
            const auto set = [&](const char16_t* of, int32_t needed, uint8_t priority) {
                const Members one = more(cache, u"m_AnimSetRecords");
                one.Get<ScriptName>(u"m_Name") = name(of), one.Get<int32_t>(u"m_RefCount") = needed, one.Get<uint8_t>(u"m_Priority") = priority;
            };
            set(u"Old.Set", 0, 9), set(u"Walk.Slow", 1, 1), set(u"Walk.Fast", 2, 1), set(u"Sit.Down", 7, 0);
            const auto item = more(cache, u"m_ItemRecords");
            item.Get<int32_t>(u"m_RefCount") = 1, item.Get<int32_t>(u"m_ToLoad") = 1;
            ResizeArray(item.ElementOf(u"m_AnimSetNames"), item.Get<ScriptArray>(u"m_AnimSetNames"), 1), ResizeArray(item.ElementOf(u"m_AnimSets"), item.Get<ScriptArray>(u"m_AnimSets"), 1);
            *reinterpret_cast<ScriptName*>(item.Get<ScriptArray>(u"m_AnimSetNames").data) = name(u"Walk.Fast"), more(cache, u"m_ItemRecords");
            std::vector<std::u16string> asked;
            std::function<void(ScriptObject*)> comes;
            s.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { asked.push_back(package), comes = then; };
            s.animations_in_memory = [&](const std::u16string& one) { return one == u"Fast" ? &walks : nullptr; };
            const auto there = [&](int32_t i) { return at(cache, u"m_AnimSetRecords", i); };
            yes(cache, u"m_Dirty") = true, real(cache, u"m_Time2Cleanup") = 0.5f;
            TickEngine(machine, s, 0.1f), Expect(asked == std::vector<std::u16string>{ u"Walk_SF" } && yes(cache, u"m_Loading") && !yes(cache, u"m_Dirty") && list(cache, u"m_AnimSetRecords").count == 4, "the most urgent set comes first");
            TickAnimations(machine, s, 0.5f), Expect(asked.size() == 1 && list(cache, u"m_AnimSetRecords").count == 3 && list(cache, u"m_ItemRecords").count == 1, "what nobody needs goes");
            comes(&walks);
            Expect(there(1).Get<ScriptObject*>(u"m_AnimSet") == &walks && there(0).Get<bool>(u"m_NotFound") && !there(2).Get<bool>(u"m_NotFound") && yes(cache, u"m_Dirty") && !yes(cache, u"m_Loading"), "all from one package");
            Expect(at(cache, u"m_ItemRecords", 0).Get<int32_t>(u"m_ToLoad") == 0, "whoever waits for them has them");
            TickAnimations(machine, s, 0.5f), comes(nullptr), Expect(asked.back() == u"Sit_SF" && yes(cache, u"m_Dirty") && !there(2).Get<bool>(u"m_NotFound"), "a package that does not come is asked for again");
            for (int32_t i = 0; i < 3; i++)
                there(i).Get<int32_t>(u"m_RefCount") = 0;
            real(cache, u"m_Time2Cleanup") = 0.1f, TickAnimations(machine, s, 0.5f), Expect(asked.size() == 2 && !yes(cache, u"m_Dirty") && !list(cache, u"m_AnimSetRecords").count, "nothing is left to load");
            s.animations = nullptr, comes(&walks);
            EngineState& t = town();
            t.animations = &cache, set(u"Walk.Slow", 1, 1), yes(cache, u"m_Dirty") = true, t.load_package = nullptr;
            Expect(fails([&] { TickAnimations(machine, t, 0.1f); }, "not loaded"), "nobody loads them");
        }

        void Run() { Usual(), Travels(), Goes(), Readies(), Tells(), Animates(); }
    };
}

int main() { return RunTest<Turns>(); }

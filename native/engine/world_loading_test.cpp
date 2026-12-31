// The end of a world, the services that hear of it, and the stores of values for menus, made here (no game data). The comparison with the original is
// native/parity/world_loading_parity.inl.

#include "things_people.h"

#include "data_stores.h"
#include "level_steps.h"
#include "sequences.h"
#include "subsystems.h"
#include "world_loading.h"

namespace
{
    struct Worlds : Things
    {
        explicit Worlds(ScriptProgram& given) : Things(given) { RegisterDataStores(machine), RegisterWorldLoading(machine, first); }

        // One more in a list of something else than structures, which nobody looks at
        void longer(ScriptObject& o, const char16_t* n) { InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1); }

        EngineState first;
        std::unique_ptr<Holder> kept;
        ScriptObject *local = nullptr, *player = nullptr, *game = nullptr;
        auto nth(ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? slot_of(o, n, i) : nullptr; }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto world() -> Person&
        {
            of_kind = u"SHGame.SHPawn";
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            ScriptObject& engine = *(p.state.engine = &make(u"Engine.GameEngine"));
            p.state.transient = &make(u"Engine.Object"), in(engine, u"SubsystemManager") = &make(u"OurEngine.SubsystemManager"), in(engine, u"GameViewport") = &make(u"Engine.GameViewportClient");
            local = &make(u"Engine.LocalPlayer"), player = in(*local, u"Actor") = &make(u"SHGame.SHPlayerController"), game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            put(engine, u"GamePlayers", local), put(engine, u"GamePlayers", nullptr);
            byte(*player, u"Role") = 3, in(*player, u"Player") = local, in(*player, u"WorldInfo") = p.info, in(*p.info, u"ControllerList") = player;
            p.state.levels[0].actors.push_back(player), p.state.levels[0].actors.push_back(p.person);
            return p;
        }
        auto service(Person& p, const char16_t* cls, int32_t group, bool again, bool active) -> ScriptObject&
        {
            ScriptObject &manager = *in(*p.state.engine, u"SubsystemManager"), &one = make(cls);
            const ObjectVariable& groups = VariableOf(machine, *manager.type, u"TickGroups");
            const Members first = Inside(machine, manager, u"TickGroups"), of(machine, first.Type(), first.Data() + size_t(group) * groups.element_size);
            ScriptArray& all = of.Get<ScriptArray>(u"Subsystems");
            InsertInArray(of.ElementOf(u"Subsystems"), all, all.count, 1);
            const Members entry = of.InList(u"Subsystems", all.count - 1);
            entry.Get<ScriptObject*>(u"Instance") = &one, entry.Get<bool>(u"bReactivateOnMapChange") = again, entry.Get<bool>(u"bIsActive") = active, entry.Get<float>(u"Delta") = 1;
            p.state.subsystems.push_back(&one);
            return one;
        }

        void Ends()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            Level& level = p.state.levels[0];
            ScriptObject &actor = make(u"Engine.Actor"), &body = make(u"Engine.CylinderComponent"), &hidden = make(u"Engine.Actor"), &point = make(u"Engine.NavigationPoint"), &behind = make(u"Engine.NavigationPoint");
            real(actor, u"DrawScale") = 1, vector(actor, u"DrawScale3D") = { 1, 1, 1 }, real(body, u"Scale") = 1, vector(body, u"Scale3D") = { 1, 1, 1 }, put(actor, u"Components", &body);
            AttachComponent(machine, p.state, body, &actor, ActorToWorld(machine, actor));
            level.actors.push_back(&actor), level.actors.push_back(nullptr), level.marks.first_point = &point, level.marks.last_point = &behind, in(point, u"nextNavigationPoint") = &behind;
            const auto place = [&](ScriptObject& mark) -> int32_t& { return Inside(machine, mark, u"NavOctreeObject").Inside(u"OctreeNode").Get<int32_t>(u"Dummy"); };
            place(point) = place(behind) = 7;
            p.state.hidden_levels.emplace_back().object = &make(u"Engine.Object"), p.state.hidden_levels[0].actors = { &hidden };
            p.state.spare_bodies = { &body }, p.state.spare_joints = { &body };
            ScriptObject& lines = *(p.state.lines = &make(u"Engine.CylinderComponent"));
            real(lines, u"Scale") = 1, vector(lines, u"Scale3D") = { 1, 1, 1 }, AttachComponent(machine, p.state, lines, nullptr, {});

            // Those who keep lists
            ScriptObject &places = make(u"SHGame.Places"), &noises = make(u"SHGame.Noises"), &falls = make(u"SHGame.SHPhysEffectsManager"), &thoughts = make(u"SHGameAI.SHAIManager"), &agent = make(u"SHGameAI.AIAgentPawn");
            p.state.pickups = &places, p.state.noises = &noises, p.state.impacts = &falls, p.state.thoughts = &thoughts;
            more(places, u"m_SpawnRecords"), more(noises, u"m_Records"), more(falls, u"m_Records"), put(falls, u"m_GfxPool", &actor), more(*around.saves, u"RegistredEntries"), more(*around.glows, u"m_Actors"), put(*around.lists, u"m_Pawns", &actor);
            yes(places, u"m_InCutscene") = true, put(thoughts, u"m_ObjectAgents", &agent), put(thoughts, u"m_ObjectAgents", nullptr), in(agent, u"m_WrappedObject") = &actor, p.state.light_environments_seen = 3;

            // The game, and who plays it
            ScriptObject &pawn = *p.person, &bridge = *(in(*player, u"m_GameBridge") = &make(u"SHGame.SHAIGameSpecificBridge")), &alone = *(in(*game, u"LonelyObjectReferencer") = &make(u"OurEngine.LonelyObjectReferencer"));
            in(*player, u"Pawn") = &pawn, byte(pawn, u"Role") = 3, yes(bridge, u"m_Initialized") = true, in(bridge, u"m_Pawn") = &pawn, put(alone, u"References", &actor);
            in(*game, u"SceneInfo") = &actor, longer(*game, u"SceneInfoAddedDelegates");
            const auto asks = [&](ScriptObject* who, const char16_t* function) {
                ScriptArray& all = list(*game, u"CleanRequesters");
                InsertInArray(ElementOf(machine, *game, u"CleanRequesters"), all, all.count, 1);
                reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = { who, name(function) };
            };
            asks(&actor, u"PostBeginPlay"), asks(nullptr, u"PostBeginPlay"), asks(&actor, u"Nothing"), asks(&actor, u"GainedChild");
            const Members seen = Inside(machine, *local, u"CurrentPPInfo"), colours = seen.Inside(u"LastSettings");
            seen.Get<ScriptObject*>(u"LastVolumeUsed") = colours.Get<ScriptObject*>(u"ColorGrading_LookupTable") = &actor, yes(*local, u"bSentSplitJoin") = true;
            const Members mix = colours.Inside(u"ColorGradingLUT");
            ResizeArray(mix.ElementOf(u"LUTTextures"), mix.Get<ScriptArray>(u"LUTTextures"), 3), ResizeArray(mix.ElementOf(u"LUTWeights"), mix.Get<ScriptArray>(u"LUTWeights"), 3);

            ScriptObject& engine = *p.state.engine;
            longer(engine, u"LevelsToLoadForPendingMapChange"), put(engine, u"LoadedLevelsForPendingMapChange", &actor), text(engine, u"PendingMapChangeFailureDescription") = u"no", yes(engine, u"bShouldCommitPendingMapChange") = true, longer(*p.info, u"PreparingLevelNames");
            std::vector<std::u16string> films;
            ScriptObject &music = make(u"Engine.AudioComponent"), &wind = make(u"Engine.AudioComponent");
            yes(music, u"bIgnoreForFlushing") = true, p.state.sounds = { &wind, &music, nullptr }, p.state.audible = true;
            for (ScriptObject* one : { &music, &wind })
                yes(*one, u"bWasPlaying") = true;
            p.state.loading_films.show = [&](const std::u16string& film) { films.push_back(film); return film == u"Mine"; };

            EndWorld(machine, p.state, ReadAddress(nullptr, u"Mine?game=Some.Game?chapter=Two"));
            Expect(films == std::vector<std::u16string>{ u"Mine.Two", u"Mine" } && text(engine, u"TransitionDescription") == u"Mine" && text(engine, u"TransitionGameType") == u"Some.Game", "the film for the map is shown, and it is quiet");
            Expect(p.state.levels.empty() && p.state.hidden_levels.empty() && p.state.spare_bodies.empty() && p.state.spare_joints.empty() && !p.state.lines && !p.state.current && !yes(lines, u"bAttached"), "there are no levels any more");
            Expect(!yes(body, u"bAttached") && place(point) == 0 && place(behind) == 0, "what was in them is nowhere");
            Expect(yes(pawn, u"bDeleteMe") && yes(*player, u"bDeleteMe") && !in(*local, u"Actor"), "the player has left");
            Expect(!seen.Get<ScriptObject*>(u"LastVolumeUsed") && !colours.Get<ScriptObject*>(u"ColorGrading_LookupTable") && mix.Get<ScriptArray>(u"LUTWeights").count == 1 && *reinterpret_cast<float*>(mix.Get<ScriptArray>(u"LUTWeights").data) == 1 && !yes(*local, u"bSentSplitJoin"), "and sees nothing of it");
            bool empty = true;
            for (const auto& [who, what] : { std::pair{ &places, u"m_SpawnRecords" }, std::pair{ &noises, u"m_Records" }, std::pair{ &falls, u"m_Records" }, std::pair{ &falls, u"m_GfxPool" }, std::pair{ around.saves, u"RegistredEntries" }, std::pair{ around.glows, u"m_Actors" }, std::pair{ around.lists, u"m_Pawns" },
                     std::pair{ game, u"CleanRequesters" }, std::pair{ game, u"SceneInfoAddedDelegates" }, std::pair{ &alone, u"References" }, std::pair{ &engine, u"LevelsToLoadForPendingMapChange" }, std::pair{ &engine, u"LoadedLevelsForPendingMapChange" }, std::pair{ p.info, u"PreparingLevelNames" } })
                empty = empty && list(*who, what).count == 0;
            Expect(empty && !yes(places, u"m_InCutscene") && !in(agent, u"m_WrappedObject") && p.state.light_environments_seen == 0 && !in(*game, u"SceneInfo"), "nobody remembers anything of it");
            Expect(!yes(bridge, u"m_Initialized") && !in(bridge, u"m_Pawn") && text(engine, u"PendingMapChangeFailureDescription").empty() && !yes(engine, u"bShouldCommitPendingMapChange"), "nor waits for something in it");
            EndWorld(machine, p.state, {});
            Expect(std::ranges::count(p.state.sounds, &music) == 1 && !std::ranges::count(p.state.sounds, &wind) && yes(wind, u"bFinished"), "only the music goes on");
            Expect(films.size() == 2, "without a world nothing ends");

            Person& q = world();
            text(*q.state.engine, u"TransitionDescription") = u"before", longer(*q.state.engine, u"PackagesToFullyLoad");
            Expect(fails([&] { EndWorld(machine, q.state, {}); }, "loaded with a map"), "packages for a map are not known");
            ResizeArray(ElementOf(machine, *q.state.engine, u"PackagesToFullyLoad"), list(*q.state.engine, u"PackagesToFullyLoad"), 0);
            EndWorld(machine, q.state, ReadAddress(nullptr, u"Mine?quiet"));
            Expect(text(*q.state.engine, u"TransitionDescription") == u"before" && q.state.levels.empty(), "it can end without a word");
        }

        void Services()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            ScriptObject &stays = service(p, u"SHGame.PuzzleManager", 0, false, true), &puzzles = service(p, u"SHGame.PuzzleManager", 3, true, true), &idle = service(p, u"SHGame.PuzzleManager", 3, true, false), &earned = service(p, u"SHGame.SHAchievements", 1, true, true);
            for (ScriptObject* one : { &stays, &puzzles, &idle })
                put(*one, u"Store", &stays), text(*one, u"ActivePuzzle") = u"door";
            for (ScriptObject* one : { &stays, &puzzles })
                more(*around.saves, u"RegistredEntries").Get<ScriptObject*>(u"Registrator") = one, at(*around.saves, u"RegistredEntries", list(*around.saves, u"RegistredEntries").count - 1).Get<ScriptObject*>(u"Container") = kind(u"SHGame.PuzzleSaveData");
            for (const auto& [id, state] : { std::pair{ 1, 0 }, std::pair{ 2, 1 }, std::pair{ 3, 2 }, std::pair{ 4, 1 } })
            {
                const Members one = more(earned, u"Achievements");
                one.Get<int32_t>(u"Id") = id, one.Get<uint8_t>(u"State") = uint8_t(state);
            }
            bool signed_in = true;
            std::vector<int32_t> given;
            int left = 0;
            machine.Register(u"SHGame.SHAchievements.IsPlayerSignedIn", [&](NativeCall& call) { call.Return(signed_in); });
            machine.Register(u"SHGame.SHAchievements.UnlockUsingOnlineSubSystem", [&](NativeCall& call) { given.push_back(call.Get<int32_t>(1)), call.Return(given.back() == 2); });
            machine.Register(u"SHGame.SHAchievements.UnregisterCallbacks", [&](NativeCall& call) { left += call.Get<ScriptObject*>(0) == local; });
            in(*(in(*p.state.engine, u"OnlineSubsystem") = &make(u"Engine.OnlineSubsystem")), u"PlayerInterface") = &earned;
            ServicesBeforeMap(machine, p.state);
            Expect(list(stays, u"Store").count == 0 && text(stays, u"ActivePuzzle").empty() && list(puzzles, u"Store").count == 0 && list(idle, u"Store").count == 1, "those that work hear that the map changes");
            Expect(p.state.subsystems == std::vector<ScriptObject*>{ &stays } && list(*around.saves, u"RegistredEntries").count == 1 && at(*around.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Registrator") == &stays, "those that begin again with each map end");
            Expect(given == std::vector<int32_t>{ 2, 4 } && left == 1 && at(earned, u"Achievements", 1).Get<uint8_t>(u"State") == 2 && at(earned, u"Achievements", 3).Get<uint8_t>(u"State") == 1, "what was earned is told before");
            ServicesBeforeMap(machine, p.state);
            Expect(left == 1, "and only once");
            service(p, u"SHGame.SHAchievements", 1, true, true), signed_in = false, ServicesBeforeMap(machine, p.state);
            Expect(left == 2 && given.size() == 2, "nobody is told of somebody who is not known");
            in(*p.state.engine, u"SubsystemManager") = nullptr;
            Expect(fails([&] { ServicesBeforeMap(machine, p.state); }, "without its services"), "an engine has services");
        }

        void Stores()
        {
            ScriptObject &client = make(u"Engine.DataStoreClient"), &one = make(u"Engine.UIDataStore"), &same = make(u"Engine.UIDataStore"), &pictures = make(u"Engine.UIDataStore_Images"), &nameless = make(u"Engine.UIDataStore"), &first = make(u"Engine.LocalPlayer"), &second = make(u"Engine.LocalPlayer");
            named(one, u"Tag") = named(same, u"Tag") = name(u"Scores");
            const auto adds = [&](ScriptObject* store, ScriptObject* who = nullptr) { return machine.AskWith(client, u"RegisterDataStore", store, who); };
            const auto removes = [&](ScriptObject* store) { return machine.AskWith(client, u"UnregisterDataStore", store); };
            const auto finds = [&](const char16_t* tag, ScriptObject* who = nullptr) { return FindDataStore(machine, client, name(tag), who); };
            Expect(adds(&one) && adds(&one) && !adds(&same) && !adds(&nameless) && !adds(nullptr) && list(client, u"GlobalDataStores").count == 1, "one store of a name");
            Expect(adds(&pictures) && finds(u"Images") == &pictures && finds(u"Scores", &first) == &one && !finds(u"Others") && !finds(u""), "it is found by its name");
            Expect(!adds(&same, &first) && list(client, u"PlayerDataStores").count == 1, "also from a player's own");
            Expect(adds(&one, &first) && list(client, u"GlobalDataStores").count == 2, "one that is there for all is there for a player");
            named(same, u"Tag") = name(u"Settings");
            Expect(adds(&same, &first) && adds(&same, &first) && !finds(u"Settings") && !finds(u"Settings", &second) && finds(u"Settings", &first) == &same, "somebody's own are only theirs");
            Expect(removes(&one) && !finds(u"Scores") && list(client, u"PlayerDataStores").count == 1 && removes(&same) && list(client, u"PlayerDataStores").count == 0 && removes(&nameless) && !removes(nullptr), "they can go");
            put(client, u"GlobalDataStores", nullptr);
            Expect(fails([&] { finds(u"Others"); }, "empty place"), "an empty place among them");
            ScriptObject& resources = make(u"Engine.UIDataStore_GameResource");
            named(resources, u"Tag") = name(u"Images");
            ScriptObject& fresh = make(u"Engine.DataStoreClient");
            Expect(fails([&] { AddDataStore(machine, fresh, &resources, nullptr); }, "looks for its values"), "one kind is not written");

            ScriptObject& provider = make(u"Engine.UIDynamicDataProvider");
            const auto binds = [&](ScriptObject* source) { return machine.AskWith(provider, u"BindProviderInstance", source); };
            in(provider, u"DataClass") = kind(u"Engine.Actor");
            ScriptObject& actor = make(u"Engine.Actor");
            Expect(!binds(nullptr) && !binds(&one) && !in(provider, u"DataSource") && binds(&actor) && in(provider, u"DataSource") == &actor, "values that come from an actor");
            Expect(machine.AskWith(provider, u"UnbindProviderInstance") && !in(provider, u"DataSource") && machine.AskWith(provider, u"UnbindProviderInstance"), "until they do not");
        }

        void Pausers()
        {
            Person& p = world();
            ScriptObject &about = make(u"Engine.Actor"), &other = make(u"SHGame.SHPlayerController"), &about_other = make(u"Engine.Actor");
            in(*player, u"PlayerReplicationInfo") = in(*p.info, u"Pauser") = &about, in(other, u"PlayerReplicationInfo") = &about_other, in(*player, u"NextController") = &other, in(*game, u"WorldInfo") = p.info;
            ScriptArray& all = list(*game, u"Pausers");
            InsertInArray(ElementOf(machine, *game, u"Pausers"), all, 0, 3);
            reinterpret_cast<ScriptDelegate*>(all.data)[0].object = reinterpret_cast<ScriptDelegate*>(all.data)[2].object = player, reinterpret_cast<ScriptDelegate*>(all.data)[1].object = &other;
            const auto goes = [&](ScriptObject* who) { machine.Tell(*game, u"ForceClearUnpauseDelegates", who); };
            goes(nullptr);
            Expect(all.count == 3, "nobody goes");
            goes(player);
            Expect(all.count == 1 && reinterpret_cast<ScriptDelegate*>(all.data)[0].object == &other && in(*p.info, u"Pauser") == &about_other, "somebody who goes holds nobody up; somebody else may");
            yes(*player, u"bDeleteMe") = true, goes(&other);
            Expect(all.count == 0 && !in(*p.info, u"Pauser"), "or nobody");
        }

        void Run() { Stores(), Services(), Pausers(), Ends(); }
    };
}

int main() { return RunTest<Worlds>(); }

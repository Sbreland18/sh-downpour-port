#include "map_changes.h"

#include "chapters.h"
#include "character_parts.h"
#include "game_begins.h"
#include "level_files.h"
#include "level_start.h"
#include "loading_screens.h"
#include "level_streaming.h"
#include "loading_game.h"
#include "player_animations.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "text.h"
#include "world_loading.h"

#include <algorithm>
#include <limits>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a map that takes the place of another one without something that it needs"); }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        std::vector<ScriptName> Names(ScriptMachine& m, ScriptObject& o, const char16_t* list)
        {
            const ScriptArray& all = Field<ScriptArray>(m, o, list);
            const auto* const first = reinterpret_cast<const ScriptName*>(all.data);
            return { first, first + all.count };
        }
        void SetNames(ScriptMachine& m, ScriptObject& o, const char16_t* list, const std::vector<ScriptName>& names)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            ResizeArray(ElementOf(m, o, list), all, int32_t(names.size()));
            std::ranges::copy(names, reinterpret_cast<ScriptName*>(all.data));
        }

        std::u16string& Complaint(ScriptMachine& m, const EngineState& state) { return Field<std::u16string>(m, *state.engine, u"PendingMapChangeFailureDescription"); }

        void Clean(EngineState& state) // 823788C8
        {
            if (state.clean)
                state.clean(true);
        }

        std::vector<ScriptObject*> PartsOf(ScriptMachine& m, ScriptObject& info)
        {
            const ScriptArray& all = Field<ScriptArray>(m, info, u"StreamingLevels");
            return { reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count };
        }

        // What is read with a map: its world and the lasting level of that
        ScriptObject* InPackage(ScriptMachine& m, const std::u16string& package, const std::u16string& what) { return m.World().Find(package + u"." + what); }

        // 825C2EB8
        bool LoadWorld(ScriptMachine& m, EngineState& state, const MapAddress& address, std::u16string& error)
        {
            ScriptObject& engine = Needed(state.engine);
            const bool shows = EndWorld(m, state, address);
            const ScriptArray& kept = Field<ScriptArray>(m, engine, u"ObjectReferencers"); // 825C2B88
            for (int32_t i = 0; i < std::min(kept.count, 4); i++)
                reinterpret_cast<ScriptObject**>(kept.data)[i] = nullptr;
            Clean(state);

            if (!state.load_package)
                throw NotWritten("reading a map");
            bool there = false;
            state.load_package(address.map, [&](ScriptObject* package) { there = package != nullptr; }); // 823738C0 waits for it
            WaitForLoading(state);
            if (!there)
            {
                error = u"Failed to load package '" + address.map + u"'";
                return false;
            }
            EnterWorld(m, state, Needed(InPackage(m, address.map, u"TheWorld")), ReadLevel(m, state, Needed(InPackage(m, address.map, u"TheWorld.PersistentLevel"))));
            SetGame(m, state, address);
            if (!OptionOf(address, u"Mutator=").value_or(std::u16string()).empty())
                throw NotWritten("changes to the rules that the address of a map names");
            BeginWorld(m, state, address);
            KeepAddress(Inside(m, engine, u"LastURL"), address);
            const ScriptArray& players = Field<ScriptArray>(m, engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (!BringPlayer(m, state, Needed(m.Use(At(players, i))), address))
                    m.Warn("a player can't come into the map");
            state.saved.changes_map = false; // event 51
            if (shows)
                EndLoadingScreen(m, state);
            Field<bool>(m, engine, u"bWorldWasLoadedThisTick") = true;
            return true;
        }

        // 82A62310
        bool LoadMapAndChapter(ScriptMachine& m, EngineState& state, const MapAddress& address, std::u16string& error)
        {
            if (ScriptObject* const info = state.levels.empty() ? nullptr : WorldInfo(state))
                if (ScriptObject* const game = As(m, Field<ScriptObject*>(m, *info, u"Game"), u"OurGameFramework.OurGameInfo"))
                    SetReady(m, state, *game, false);
            KeepAddress(Inside(m, *state.engine, u"NextURL"), address);
            if (!LoadWorld(m, state, address, error))
                return false;
            const Level* const present = FindLevel(state, state.current);
            if (!present || present->graphs.empty() || !present->graphs[0])
                m.Warn("a map without an event graph");
            const std::u16string chapter = OptionOf(address, u"chapter=").value_or(std::u16string());
            if (chapter.empty())
                return true;
            Inside(m, *state.engine, u"PendingChapter").Get<bool>(u"bIsDirty") = false;
            return LoadChapter(m, state, chapter, error);
        }
    }

    void KeepAddress(const Members& place, const MapAddress& address) // 823B4878
    {
        place.Get<std::u16string>(u"Protocol") = address.protocol, place.Get<std::u16string>(u"Host") = address.host;
        place.Get<std::u16string>(u"Map") = address.map, place.Get<std::u16string>(u"Portal") = address.portal;
        place.Get<int32_t>(u"Port") = address.port, place.Get<int32_t>(u"Valid") = address.valid;
        ScriptArray& options = place.Get<ScriptArray>(u"Op");
        ResizeArray(place.ElementOf(u"Op"), options, int32_t(address.options.size()));
        std::ranges::copy(address.options, reinterpret_cast<std::u16string*>(options.data));
    }

    MapAddress AddressIn(const Members& place)
    {
        MapAddress a{ place.Get<std::u16string>(u"Protocol"), place.Get<std::u16string>(u"Host"), place.Get<std::u16string>(u"Map"), place.Get<std::u16string>(u"Portal"), place.Get<int32_t>(u"Port"), {}, place.Get<int32_t>(u"Valid") != 0 };
        const ScriptArray& options = place.Get<ScriptArray>(u"Op");
        const auto* const first = reinterpret_cast<const std::u16string*>(options.data);
        a.options.assign(first, first + options.count);
        return a;
    }

    void WaitForLoading(EngineState& state)
    {
        if (state.load_now)
            state.load_now(std::numeric_limits<float>::infinity());
    }

    bool LoadMap(ScriptMachine& m, EngineState& state, const MapAddress& address, std::u16string& error)
    {
        ScriptObject& engine = Needed(state.engine);
        if (Folded(Inside(m, engine, u"LastURL").Get<std::u16string>(u"Map")) == u"shmenu")
            if (ScriptObject* const manager = SaveManager(m, state); manager && !Field<bool>(m, *manager, u"LoadInProgress"))
                if (ScriptObject*& last = Field<ScriptObject*>(m, *manager, u"LastSaveDetails"))
                    KeepObject(m, last, false), last = nullptr;
        if (state.animations)
            RenewAnimations(m, state);
        bool& under_way = Field<bool>(m, engine, u"LoadMapInProgress");
        under_way = true;
        ForgetThings(m, Needed(m.Use(state.saves)));
        state.saved.next_map = address.map;
        const bool done = LoadMapAndChapter(m, state, address, error);
        state.saved.next_map.clear();
        under_way = false;
        state.chapter.level_was_asked_for = false;
        state.chapter.comes = done && !OptionOf(address, u"chapter=").value_or(std::u16string()).empty();
        return done;
    }

    std::u16string PresentMap(ScriptMachine& m, const EngineState& state)
    {
        for (ScriptObject* const part : PartsOf(m, Needed(WorldInfo(state))))
            if (part && Is(m, *m.Use(part), u"Engine.LevelStreamingPersistent"))
                return m.World().Names().Text(Field<ScriptName>(m, *part, u"PackageName"));
        return PackageOf(m, state.levels.at(0).object);
    }

    bool PrepareMapChange(ScriptMachine& m, EngineState& state, const std::vector<ScriptName>& levels)
    {
        ScriptObject& engine = Needed(state.engine);
        if (Field<ScriptArray>(m, engine, u"LevelsToLoadForPendingMapChange").count > 0)
        {
            Complaint(m, state) = u"Current map change still in progress";
            return false;
        }
        SetNames(m, engine, u"LevelsToLoadForPendingMapChange", levels), SetNames(m, Needed(WorldInfo(state)), u"PreparingLevelNames", levels);
        if (!state.load_package && !levels.empty())
            throw NotWritten("reading the levels that come next");
        for (const ScriptName name : levels)
        {
            const std::u16string package = m.World().Names().Text(name);
            if (state.has_package && state.has_package(package + u"_LOC")) // what is spoken in it
                state.load_package(package + u"_LOC", [](ScriptObject*) {});
            state.load_package(package, [&m, &state, package](ScriptObject* there) { // 825C4E68
                ScriptObject* const level = there ? InPackage(m, package, u"TheWorld.PersistentLevel") : nullptr;
                if (there && !level)
                    Complaint(m, state) = u"Couldn't find level in package " + package;
                if (level && !FindLevel(state, level))
                    state.hidden_levels.push_back(ReadLevel(m, state, *level));
                Append(m, *state.engine, u"LoadedLevelsForPendingMapChange", level);
            });
        }
        return true;
    }

    bool CommitMapChange(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& engine = Needed(state.engine);
        const std::vector<ScriptName> coming = Names(m, engine, u"LevelsToLoadForPendingMapChange");
        const ScriptArray& ready = Field<ScriptArray>(m, engine, u"LoadedLevelsForPendingMapChange");
        if (coming.empty())
        {
            Complaint(m, state) = u"No map change is being prepared";
            return false;
        }
        if (int32_t(coming.size()) != ready.count)
        {
            Complaint(m, state) = u"Map change is not ready yet";
            return false;
        }
        ScriptObject& info = Needed(WorldInfo(state));
        if (ScriptObject* const game = Of(m, info, u"Game"))
        {
            const ScriptFunction& f = *m.FindFunction(*game, m.NameFrom(u"PreCommitMapChange"));
            m.Event(*game, f, [&](std::byte* block) {
                const auto set = [&](size_t i, const std::u16string& text) { *reinterpret_cast<std::u16string*>(block + f.parameters.at(i)->offset) = text; };
                set(0, PresentMap(m, state)), set(1, m.World().Names().Text(coming[0]));
            });
        }
        Empty(m, info, u"PreparingLevelNames");
        for (ScriptObject* const part : PartsOf(m, info))
            if (part)
                Field<bool>(m, *m.Use(part), u"bIsRequestingUnloadAndRemoval") = true;
        Clean(state);

        // The new lasting level is a part of the world, and so are the parts that it asks for
        Field<ScriptName>(m, info, u"CommittedPersistentLevelName") = coming[0];
        ScriptObject* level = nullptr;
        for (int32_t i = 0; i < ready.count && !level; i++)
            if (ScriptObject* const one = m.Use(At(ready, i)); one && m.NameFrom(PackageOf(m, one)) == coming[0])
                level = one;
        const std::u16string package = PackageOf(m, &Needed(level));
        if (InPackage(m, package, package + u"_FaceFXAnimSet")) // for everybody's faces (82768FC8). No level of the game has one.
            throw NotWritten("what faces do in a whole level");
        ScriptObject& part = Needed(m.MakeObject(m.Program().Find(u"Engine.LevelStreamingPersistent"), state.transient, u"LevelStreamingPersistent_" + package, nullptr));
        Field<ScriptObject*>(m, part, u"LoadedLevel") = level, Field<ScriptName>(m, part, u"PackageName") = coming[0];
        Append(m, info, u"StreamingLevels", &part);
        const Level& next = *FindLevel(state, level);
        ScriptObject& its_info = Needed(m.Use(next.actors.at(0)));
        if (&its_info != &info)
            for (ScriptObject* const one : PartsOf(m, its_info))
                Append(m, info, u"StreamingLevels", one);
        for (ScriptObject* const one : PartsOf(m, info))
        {
            if (!one || std::ranges::find(coming, Field<ScriptName>(m, *m.Use(one), u"PackageName")) == coming.end())
                continue;
            Field<bool>(m, *one, u"bShouldBeLoaded") = Field<bool>(m, *one, u"bShouldBeVisible") = true;
            for (ScriptObject* who = Of(m, info, u"ControllerList"); who; who = Of(m, *who, u"NextController"))
                if (Is(m, *who, u"Engine.PlayerController")) // 825CC538
                    m.Tell(*who, u"ClientUpdateLevelStreamingStatus", Field<ScriptName>(m, *one, u"PackageName"), true, true, Field<bool>(m, *one, u"bShouldBlockOnLoad"));
        }

        // Who stays in the world's own level, but not from one map to the next
        for (size_t i = 0; i < state.levels.at(0).actors.size(); i++)
            if (ScriptObject* const actor = m.Use(state.levels[0].actors[i]); actor && Field<bool>(m, *actor, u"bKillDuringLevelTransition"))
                RemoveActor(m, state, *actor);
        FinishStreaming(m, state);
        if (state.saved.silence)
            state.saved.silence(false);
        Clean(state);
        if (const ScriptArray& changes = Field<ScriptArray>(m, engine, u"PendingLevelStreamingStatusUpdates"); changes.count > 0)
        {
            for (int32_t i = 0; i < changes.count; i++)
            {
                const Members change = InList(m, engine, u"PendingLevelStreamingStatusUpdates", changes, i);
                for (ScriptObject* const one : PartsOf(m, info))
                    if (one && Field<ScriptName>(m, *one, u"PackageName") == change.Get<ScriptName>(u"PackageName"))
                    {
                        for (const char16_t* const wanted : { u"bShouldBeLoaded", u"bShouldBeVisible" })
                            Field<bool>(m, *one, wanted) = change.Get<bool>(wanted);
                        break;
                    }
            }
            Empty(m, engine, u"PendingLevelStreamingStatusUpdates");
            FinishStreaming(m, state, 1, [&] { WaitForLoading(state); });
            Field<bool>(m, info, u"bRequestedBlockOnAsyncLoading") = false;
        }
        else
            FinishStreaming(m, state);
        state.areas_wait = 3;
        for (int32_t i = 0; i < ready.count; i++)
            if (const ScriptObject* const one = At(ready, i))
                for (const std::vector<ScriptObject*> graphs = FindLevel(state, one)->graphs; ScriptObject* const graph : graphs)
                    if (graph)
                        TellGraph(m, state, *m.Use(graph), { true, true, false });
        Empty(m, engine, u"LevelsToLoadForPendingMapChange"), Empty(m, engine, u"LoadedLevelsForPendingMapChange");
        Complaint(m, state).clear();
        if (ScriptObject* const game = Of(m, info, u"Game"))
            m.Event(*game, u"PostCommitMapChange");
        return true;
    }

    void TellGraph(ScriptMachine& m, EngineState& state, ScriptObject& graph, const Beginning& what)
    {
        if (what.loaded)
            StartSequence(m, graph, &state); // function 464
        const ScriptArray &inside = Field<ScriptArray>(m, graph, u"NestedSequences"), &steps = Field<ScriptArray>(m, graph, u"SequenceObjects");
        for (int32_t i = 0; i < inside.count; i++)
            TellGraph(m, state, Needed(m.Use(At(inside, i))), { what.startup, what.beginning, false });
        const auto happens = [&](int32_t i, const char16_t* kind, int32_t output) {
            ScriptObject* const step = m.Use(At(steps, i));
            if (!step)
                return;
            if (Is(m, *step, kind))
                MayHappen(m, state, *step, WorldInfo(state), nullptr);
            else if (Is(m, *step, u"Engine.SeqEvent_LevelLoaded") && output < Outputs(m, *step) && Output(m, *step, output).Get<ScriptArray>(u"Links").count > 0)
                RaiseEvent(m, state, *step, WorldInfo(state), nullptr, output);
        };
        for (int32_t i = 0; i < steps.count; i++)
        {
            if (what.startup)
                happens(i, u"Engine.SeqEvent_LevelStartup", 0);
            if (what.beginning)
                happens(i, u"Engine.SeqEvent_LevelBeginning", 1);
        }
    }

    void RegisterMapChanges(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.WorldInfo.NotifyMatchStarted", [&state](NativeCall& call) { // 825A8970
            const Beginning what{ call.Get(0, true), call.Get(1, true), call.Get(2, false) };
            for (size_t l = 0; l < state.levels.size(); l++)
                for (size_t i = 0; i < state.levels[l].graphs.size(); i++)
                    if (ScriptObject* const graph = call.machine.Use(state.levels[l].graphs[i]))
                        TellGraph(call.machine, state, *graph, what);
        });
        const auto info = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"Engine.WorldInfo.") + name, [&state, body](NativeCall& call) {
                if (As(call.machine, state.engine, u"Engine.GameEngine"))
                    body(call, call.machine, state);
            });
        };
        const auto coming = [](ScriptMachine& m, EngineState& s) { return Field<ScriptArray>(m, *s.engine, u"LevelsToLoadForPendingMapChange").count; };
        info(u"PrepareMapChange", [](NativeCall& call, ScriptMachine& m, EngineState& s) { // 825A8B28
            const ScriptArray& given = call.Get<ScriptArray>(0);
            const auto* const first = reinterpret_cast<const ScriptName*>(given.data);
            PrepareMapChange(m, s, { first, first + given.count });
        });
        info(u"IsPreparingMapChange", [coming](NativeCall& call, ScriptMachine& m, EngineState& s) { call.Return(coming(m, s) > 0); }); // 825A8C08
        info(u"IsMapChangeReady", [coming](NativeCall& call, ScriptMachine& m, EngineState& s) { // 825A8C48
            const int32_t count = coming(m, s);
            call.Return(count > 0 && count == Field<ScriptArray>(m, *s.engine, u"LoadedLevelsForPendingMapChange").count);
        });
        info(u"CancelPendingMapChange", [](NativeCall&, ScriptMachine& m, EngineState& s) { CancelMapChange(m, s); }); // 825A8CB8
        info(u"CommitMapChange", [coming](NativeCall&, ScriptMachine& m, EngineState& s) { // 825A8CF8: at the end of the engine's turn
            if (coming(m, s) > 0)
                Field<bool>(m, *s.engine, u"bShouldCommitPendingMapChange") = true;
        });
    }
}

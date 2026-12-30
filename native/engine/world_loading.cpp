#include "world_loading.h"

#include "components.h"
#include "game_turn.h"
#include "level_steps.h"
#include "level_streaming.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "meetings.h"
#include "mind_ends.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "subsystems.h"

#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a world that comes or goes without something that it needs"); }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        void Empty(ScriptMachine& m, ScriptObject& o, std::initializer_list<const char16_t*> lists)
        {
            for (const char16_t* const list : lists)
                ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0);
        }
        void EachActor(ScriptMachine& m, const Level& level, const std::function<void(ScriptObject&)>& act)
        {
            for (size_t i = 0; i < level.actors.size(); i++)
                if (ScriptObject* const actor = m.Use(level.actors[i]))
                    act(*actor);
        }
        void EachPlayer(ScriptMachine& m, const EngineState& state, const std::function<void(ScriptObject&)>& act)
        {
            const ScriptArray& players = Field<ScriptArray>(m, Needed(state.engine), u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* const player = m.Use(At(players, i)))
                    act(*player);
        }

        // The tree in which the world finds its marks by their place, and their ways, is given up
        void ForgetPlaces(ScriptMachine& m, const EngineState& state)
        {
            const auto forget = [&](ScriptObject& mark) { Inside(m, mark, u"NavOctreeObject").Inside(u"OctreeNode").Get<int32_t>(u"Dummy") = 0; };
            for (const Level& level : state.levels)
                for (ScriptObject* point = m.Use(level.marks.first_point); point; point = Of(m, *point, u"nextNavigationPoint"))
                    forget(*point);
        }

        // ---- Before the old world ends (event 50) ----

        void ForgetAgents(ScriptMachine& m, EngineState& state) // 82CBAA50, 82CBAA70: whom each of them is
        {
            if (!state.thoughts)
                return;
            const ScriptArray& agents = Field<ScriptArray>(m, *state.thoughts, u"m_ObjectAgents");
            for (int32_t i = 0; i < agents.count; i++)
                if (ScriptObject* const one = m.Use(At(agents, i)))
                    Field<ScriptObject*>(m, *one, u"m_WrappedObject") = nullptr;
        }

        // 82A078C8: those who asked for it are cleaned, the last one first, and may ask for others
        void CleanAll(ScriptMachine& m, ScriptObject& game)
        {
            ScriptArray& all = Field<ScriptArray>(m, game, u"CleanRequesters");
            while (all.count > 0)
            {
                const ScriptDelegate one = reinterpret_cast<const ScriptDelegate*>(all.data)[all.count - 1];
                ResizeArray(ElementOf(m, game, u"CleanRequesters"), all, all.count - 1);
                ScriptObject* const who = m.Use(one.object);
                if (!who || who->pending_kill)
                    continue;
                const ScriptFunction* const f = m.FindFunction(*who, one.function);
                if (!f)
                    m.Warn("something cannot be cleaned: it has no such function");
                else if (!f->parameters.empty())
                    m.Warn("something cannot be cleaned: its function wants to know more");
                else
                    m.Call(*who, *f, nullptr, nullptr);
            }
        }

        void EndGame(ScriptMachine& m, EngineState& state, ScriptObject& game) // 82A07780: what listens in the game itself
        {
            if (Is(m, game, u"SHGame.SHGameInfo")) // 82B66B88
                if (ScriptObject* const player = FirstPlayer(m, state)) // 82B680D8
                    if (ScriptObject* const settings = Of(m, *player, u"ProfileSettings"))
                        Field<ScriptDelegate>(m, *settings, u"__OnSettingsChanged__Delegate") = {};
            if (Is(m, game, u"OurGameFramework.OurGameInfo")) // 82A62B30
            {
                Field<ScriptObject*>(m, game, u"SceneInfo") = nullptr;
                Empty(m, game, { u"SceneInfoAddedDelegates", u"SceneInfoRemovingDelegates" });
            }
            if (Is(m, game, u"OurGameGFx.OurGFxGameInfo"))
                if (ScriptObject* const pictures = Of(m, game, u"AvatarCache")) // 82A36248
                    Empty(m, *pictures, { u"Cache" });
            if (Is(m, game, u"OurEngine.OurEngineGameInfo")) // 82A075E0
            {
                CleanAll(m, game);
                if (ScriptObject* const holder = Of(m, game, u"LonelyObjectReferencer"))
                    Empty(m, *holder, { u"References" });
            }
        }

        // Each controller's part of the object `of` that it has
        void EachOfControllers(ScriptMachine& m, const EngineState& state, const char16_t* cls, const char16_t* part, const std::function<void(ScriptObject&)>& act)
        {
            for (ScriptObject* one = Of(m, Needed(WorldInfo(state)), u"ControllerList"); one; one = Of(m, *one, u"NextController"))
                if (Is(m, *one, cls))
                    if (ScriptObject* const has = Of(m, *one, part))
                        act(*has);
        }

        void TellBefore(ScriptMachine& m, EngineState& state)
        {
            if (state.saves) // 82C5F1A0
                ForgetThings(m, *m.Use(state.saves));
            MapGoes(m, state);
            if (ScriptObject* const game = Of(m, Needed(WorldInfo(state)), u"Game"))
                EndGame(m, state, *game);
            for (const char16_t* const cls : { u"SHGame.SHPlayerController", u"OurGameAICommon.AIControllerCommon" })
                EachOfControllers(m, state, cls, u"m_GameBridge", [&](ScriptObject& bridge) { // 82C683A0
                    if (!Is(m, bridge, u"SHGame.SHAIGameSpecificBridge") || !Field<bool>(m, bridge, u"m_Initialized"))
                        return;
                    Field<bool>(m, bridge, u"m_Initialized") = false;
                    for (const char16_t* const name : { u"m_Controller", u"m_Input", u"m_Pawn" })
                        Field<ScriptObject*>(m, bridge, name) = nullptr;
                });
            ForgetAgents(m, state);
        }

        // 825C63D0: other levels that were to take the place of these
        void CancelChange(ScriptMachine& m, EngineState& state)
        {
            ScriptObject& engine = Needed(state.engine);
            Empty(m, engine, { u"LevelsToLoadForPendingMapChange", u"LoadedLevelsForPendingMapChange" });
            Field<std::u16string>(m, engine, u"PendingMapChangeFailureDescription").clear();
            Field<bool>(m, engine, u"bShouldCommitPendingMapChange") = false;
            Empty(m, Needed(WorldInfo(state)), { u"PreparingLevelNames" });
        }

        // ---- The old world ends ----

        // The levels that are about to enter the world or to leave it get there. 827640A8 as long as 82764A08 finds one
        void FinishStreaming(ScriptMachine& m, EngineState& state)
        {
            const int32_t before = std::exchange(state.level_requests, 0);
            UpdateStreaming(m, state);
            do
                UpdateStreaming(m, state);
            while (!state.levels_to_show.empty());
            UpdateStreaming(m, state);
            state.level_requests = before;
        }

        // 827A5850: also of levels that are loaded, but hidden
        void EndAllBodies(ScriptMachine& m, EngineState& state)
        {
            if (!state.bodies)
                return;
            for (const auto* const levels : { &state.levels, &state.hidden_levels })
                for (const Level& level : *levels)
                    EachActor(m, level, [&](ScriptObject& actor) { EndBodies(m, state, actor); });
            state.solid.reset(), state.bodies = false, state.solid_scene = 0;
        }

        // Event 49 for no level: all of them go
        void TellOfEnd(ScriptMachine& m, EngineState& state)
        {
            if (state.saves) // 82C5F1C8
                ForgetThings(m, *m.Use(state.saves));
            AllLevelsGo(m, state); // 82C590C0
            state.light_environments_seen = 0; // 823E3030
            if (state.touched) // 82B16288
                Empty(m, *state.touched, { u"m_Instigators", u"m_Actors", u"m_Meshes" });
            const auto ends = [&](ScriptObject& mind) { StopMind(m, state, mind), LeaveMind(m, mind); }; // 82A75E00
            if (ScriptObject* const thoughts = state.thoughts)
                ends(*thoughts);
            if (state.pickups) // 82C3B2A8
            {
                Field<bool>(m, *state.pickups, u"m_InCutscene") = false;
                Empty(m, *state.pickups, { u"m_SpawnRecords", u"m_SupplyRecords" });
            }
            if (state.impacts) // 82B95040
                StopAllFalls(m, state, *state.impacts);
            if (state.noises)
                Empty(m, *state.noises, { u"m_Records" });
            if (state.entities) // 82B53248
                Empty(m, *state.entities, { u"m_Packages", u"m_Pawns", u"m_Interactions", u"m_HiddenSounds", u"m_Pickups", u"m_WTTargets" });
            ForgetAgents(m, state);
            for (const char16_t* const cls : { u"SHGame.SHPlayerController", u"OurGameAICommon.AIControllerCommon" })
                EachOfControllers(m, state, cls, u"m_BrainWrapper", ends);
        }

        // What a player's view had of the world, and who they were in it
        void LeavePlayer(ScriptMachine& m, EngineState& state, ScriptObject& player)
        {
            if (ScriptObject* const actor = Of(m, player, u"Actor"))
            {
                if (ScriptObject* const pawn = Of(m, *actor, u"Pawn"))
                    RemoveActor(m, state, *pawn);
                if (ScriptObject* const still = Of(m, player, u"Actor"))
                    RemoveActor(m, state, *still);
                Field<ScriptObject*>(m, player, u"Actor") = nullptr;
            }
            for (const char16_t* const about : { u"CurrentPPInfo", u"LevelPPInfo" })
                Inside(m, player, about).Get<ScriptObject*>(u"LastVolumeUsed") = nullptr;
            const auto colours = [&](const Members& settings) {
                settings.Get<ScriptObject*>(u"ColorGrading_LookupTable") = nullptr;
                const Members blend = settings.Inside(u"ColorGradingLUT"); // 82406B88: only the colours as they are
                for (const char16_t* const list : { u"LUTTextures", u"LUTWeights" })
                    ResizeArray(blend.ElementOf(list), blend.Get<ScriptArray>(list), 0), ResizeArray(blend.ElementOf(list), blend.Get<ScriptArray>(list), 1);
                reinterpret_cast<float*>(blend.Get<ScriptArray>(u"LUTWeights").data)[0] = 1.0f;
            };
            colours(Inside(m, player, u"CurrentPPInfo").Inside(u"LastSettings")), colours(Inside(m, player, u"LevelPPInfo").Inside(u"LastSettings"));
            colours(Inside(m, player, u"OverridePPDeltaSettings")), colours(Inside(m, player, u"PostProcessSettingsOverride"));
            Field<bool>(m, player, u"bSentSplitJoin") = false;
        }
    }

    void RegisterWorldLoading(ScriptMachine& machine)
    {
        machine.Register(u"Engine.GameInfo.ForceClearUnpauseDelegates", [](NativeCall& call) { // 825A9CF8, 826C6550: somebody who goes no longer holds the game up
            ScriptMachine& m = call.machine;
            ScriptObject &game = *call.self, *const who = m.Use(call.Get<ScriptObject*>(0));
            if (!who)
                return;
            ScriptArray& all = Field<ScriptArray>(m, game, u"Pausers");
            const int32_t before = all.count;
            for (int32_t i = all.count; i-- > 0;)
                if (reinterpret_cast<const ScriptDelegate*>(all.data)[i].object == who)
                    RemoveFromArray(ElementOf(m, game, u"Pausers"), all, i, 1);
            if (all.count != before)
                m.Event(game, u"ClearPause");
            ScriptObject *const about = Is(m, *who, u"Engine.PlayerController") ? Of(m, *who, u"PlayerReplicationInfo") : nullptr, *const world = Of(m, game, u"WorldInfo");
            if (!about || !world)
                return;
            ScriptObject*& pauser = Field<ScriptObject*>(m, *world, u"Pauser");
            if (pauser != about)
                return;
            const auto stays = [&](ScriptObject& o) { return !Field<bool>(m, o, u"bDeleteMe") && !o.pending_kill && !Field<bool>(m, o, u"bPendingDelete"); };
            pauser = nullptr;
            for (ScriptObject* one = Of(m, *world, u"ControllerList"); one && !pauser; one = Of(m, *one, u"NextController"))
                if (ScriptObject* const other = Is(m, *one, u"Engine.PlayerController") ? Of(m, *one, u"PlayerReplicationInfo") : nullptr; other && other != about && stays(*one) && stays(*other))
                    pauser = other;
        });
        machine.Register(u"Engine.WorldInfo.IsInSeamlessTravel", [](NativeCall& call) { call.Return(false); }); // 825A8EB8: the game never travels that way, so that its mark stays 0
        machine.Register(u"Engine.PlayerController.HasClientLoadedCurrentWorld", [](NativeCall& call) { // 82599B08, 82547F20
            if (ScriptObject* const player = Of(call.machine, *call.self, u"Player"); player && Is(call.machine, *player, u"Engine.NetConnection"))
                throw NotWritten("a player on another computer");
            call.Return(true);
        });
    }

    void EndWorld(ScriptMachine& m, EngineState& state, const MapAddress& next)
    {
        ScriptObject& engine = Needed(state.engine);
        if (!WorldInfo(state))
            return; // the first map of all
        ForgetPlaces(m, state);
        TellBefore(m, state);
        ServicesBeforeMap(m, state);
        // Pictures that are on their way get there (8248A950); no package is kept for its kind of map (825C8290): the game's settings name none
        if (Field<ScriptArray>(m, engine, u"PackagesToFullyLoad").count > 0)
            throw NotWritten("packages that are loaded with a map");
        CancelChange(m, state);
        if (!OptionOf(next, u"quiet"))
        {
            Field<std::u16string>(m, engine, u"TransitionDescription") = next.map;
            Field<std::u16string>(m, engine, u"TransitionGameType") = OptionOf(next, u"Game=").value_or(std::u16string());
            Field<uint8_t>(m, engine, u"TransitionType") = 0; // it says "loading" only while the screen is painted once more
        }
        ShowLoadingScreen(m, state, next.map, OptionOf(next, u"chapter=").value_or(std::u16string()));
        FinishStreaming(m, state);
        EndAllBodies(m, state);
        // 827663B0
        if (ScriptObject* const window = Of(m, engine, u"GameViewport"))
            m.Event(*window, u"GameSessionEnded");
        for (const Level& level : state.levels) // 82762170; the levels' walls are the renderer's
            EachActor(m, level, [&](ScriptObject& actor) { RemoveComponents(m, state, actor); });
        for (ScriptObject* const lines : { state.brief_lines, state.lines })
            if (lines)
                DetachComponent(m, state, *m.Use(lines));
        TellOfEnd(m, state);
        EachPlayer(m, state, [&](ScriptObject& player) { LeavePlayer(m, state, player); });
        if (state.saved.silence)
            state.saved.silence();
        state.levels.clear(), state.hidden_levels.clear(), state.spare_bodies.clear(), state.spare_joints.clear();
        state.lines = state.brief_lines = state.current = nullptr;
    }
}

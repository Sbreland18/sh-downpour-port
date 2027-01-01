#include "world_frame.h"

#include "frame.h"
#include "cloths.h"
#include "input_rules.h"
#include "level_areas.h"
#include "light_environments.h"
#include "meetings.h"
#include "particles.h"
#include "reach.h"
#include "sequences.h"
#include "solid_bodies.h"

#include <algorithm>

namespace Native
{
    using namespace Steps;
    namespace
    {
        // The one who plays, if they have a body
        ScriptObject* PlayerWithBody(ScriptMachine& m, const EngineState& state)
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* const player = m.Use(At(players, i)))
                    if (ScriptObject* const controller = As(m, Field<ScriptObject*>(m, *player, u"Actor"), u"Engine.PlayerController"); controller && Field<ScriptObject*>(m, *controller, u"Pawn"))
                        return controller;
            return nullptr;
        }

        // While the world waits: only a few have their turns, and the players' keys are looked at so that none of them is still held afterwards
        void TickWaiting(ScriptMachine& m, EngineState& state, ScriptObject& info, float seconds)
        {
            constexpr uint64_t kInput = 4; // a variable that a key or a stick changes
            state.made_meanwhile.clear();
            for (size_t l = 0; l < state.levels.size(); l++)
                for (size_t i = 0; l < state.levels.size() && !state.levels[l].leaving && i < state.levels[l].with_tick.size(); i++)
                {
                    ScriptObject* const actor = m.Use(state.levels[l].with_tick[i]);
                    if (!actor)
                        continue;
                    if (Field<bool>(m, *actor, u"bAlwaysTick") && !Field<bool>(m, *actor, u"bDeleteMe") && !actor->pending_kill)
                    {
                        TickActor(m, state, *actor, seconds);
                        continue;
                    }
                    if (Is(m, *actor, u"Engine.PlayerController"))
                        if (ScriptObject* const input = m.Use(Field<ScriptObject*>(m, *actor, u"PlayerInput")))
                        {
                            m.Event(*input, u"PlayerInput", seconds);
                            for (const ObjectType* type = input->type; type; type = type->parent)
                                for (const ObjectVariable& v : type->variables)
                                    if (v.type == VariableType::Float && v.flags & kInput)
                                        *reinterpret_cast<float*>(input->data + v.offset) = 0.0f;
                        }
                    Field<bool>(m, *actor, u"bTicked") = state.ticked;
                }
            TickNewActors(m, state, seconds);
            float& until = Field<float>(m, info, u"RealTimeToUnPause");
            if (until == 0.0f || !(Field<float>(m, info, u"RealTimeSeconds") > until))
                return;
            if (const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); players.count > 0)
                if (ScriptObject* const player = m.Use(At(players, 0)))
                    if (ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, *player, u"Actor")))
                        m.Tell(*controller, u"ConditionalPause", false);
            until = 0.0f;
        }

        // What has time of its own besides the actors. 837C55F8
        void TickOthers(ScriptMachine& m, EngineState& state, float seconds)
        {
            if (state.tick_services)
                state.tick_services(seconds);
            if (WorldWaits(m, state))
                return;
            RelightNew(m, state);
            for (ScriptObject* const controller : Players(m, state))
                if (ScriptObject* const input = As(m, Field<ScriptObject*>(m, *controller, u"PlayerInput"), u"OurGameInput.OurPlayerInput"))
                    if (ScriptObject* const layers = m.Use(Field<ScriptObject*>(m, *input, u"Layers")))
                    {
                        const ScriptArray& all = Field<ScriptArray>(m, *layers, u"Layers");
                        for (int32_t i = 0; i < all.count; i++)
                            if (ScriptObject* const rules = As(m, At(all, i), u"OurGameInput.InputLayer_Rules"))
                                TickRules(m, *rules, seconds);
                    }
        }

        // What nobody needs any more is removed: at once if somebody asked for it, or else every now and then
        void Clean(ScriptMachine& m, EngineState& state, const ScriptObject* info, float seconds)
        {
            const bool loads = state.loads && state.loads();
            if (state.clear_up && !loads)
            {
                state.clear_up = false, state.unclean = 0.0f;
                if (state.clean)
                    state.clean(true);
            }
            if (!info || !Field<bool>(m, *const_cast<ScriptObject*>(info), u"bBegunPlay"))
                return;
            state.unclean += seconds;
            if (const float longest = Field<float>(m, *state.engine, u"TimeBetweenPurgingPendingKillObjects"); state.unclean > longest && longest > 0.0f && !loads) // 8260CCA8
            {
                state.unclean = 0.0f;
                if (state.clean)
                    state.clean(false);
                for (Level& level : state.levels) // and the places of those who have gone
                    if (!state.levels_to_show.contains(level.object))
                    {
                        const auto close = [](std::vector<ScriptObject*>& list, size_t from) {
                            if (from < list.size())
                                list.erase(std::remove(list.begin() + ptrdiff_t(from), list.end(), nullptr), list.end());
                        };
                        close(level.actors, std::max<size_t>(level.first_dynamic, 2)), close(level.with_tick, 0);
                    }
            }
        }
    }

    void StepBodies(ScriptMachine& m, EngineState& state, float seconds)
    {
        if (state.move_bodies)
            return state.move_bodies(seconds);
        if (!state.solid)
            return;
        ScriptObject& info = *WorldInfo(state);
        const Members scene = Inside(m, info, u"PhysicsProperties").Inside(u"PrimaryScene");
        if (scene.Get<bool>(u"bFixedTimeStep"))
            throw NotWritten("solid bodies that always move in the same steps");
        state.solid->world.SetGravity({ 0.0f, 0.0f, Gravity(m, state, info) * Field<float>(m, info, u"RBPhysicsGravityScaling") }); // 82766B30
        const float longest = Field<float>(m, info, u"MaxPhysicsDeltaTime");
        state.solid->world.Step(seconds > longest ? longest : seconds, scene.Get<float>(u"TimeStep"), std::min(Field<int32_t>(m, info, u"MaxPhysicsSubsteps"), scene.Get<int32_t>(u"MaxSubSteps")));
        ShowCloths(m, state);
    }

    void TickWorld(ScriptMachine& m, EngineState& state, float seconds)
    {
        ScriptObject* const world_info = WorldInfo(state);
        if (!world_info || !state.engine)
            throw ScriptError("a frame of a world that is not there");
        ScriptObject& info = *m.Use(world_info);
        constexpr uint8_t kClient = 3;
        if (Field<uint8_t>(m, info, u"NetMode") == kClient)
            throw NotWritten("a world that another machine leads");
        if (Field<bool>(m, info, u"bPlayersOnly"))
            throw NotWritten("a world in which only the players move");
        if (ScriptObject* const player = PlayerWithBody(m, state))
            ViewpointOf(m, *player); // the original keeps it, for actors that have their turns less often when they are far away
        const auto waits = [&] { return WorldWaits(m, state); };
        state.ticking = true;
        if (state.lines && !waits())
            TickComponent(m, state, *state.lines, seconds);

        Field<float>(m, info, u"RealTimeSeconds") += seconds;
        if (!waits())
            Field<float>(m, info, u"AudioTimeSeconds") += seconds;
        seconds *= Field<float>(m, info, u"TimeDilation");
        constexpr float kShortest = 0.0005f, kLongest = 0.4f;
        seconds = seconds < kShortest ? kShortest : seconds < kLongest ? seconds : kLongest;
        Field<float>(m, info, u"DeltaSeconds") = seconds;
        if (!waits())
            Field<float>(m, info, u"TimeSeconds") += seconds;
        if (state.load_now && (Field<bool>(m, info, u"bHighPriorityLoading") || Field<bool>(m, info, u"bHighPriorityLoadingLocal")))
            state.load_now(0.02f); // 82317150

        state.effects_to_show.clear(); // 828698D0
        BeginFrame(state);
        if (!waits())
        {
            Field<int32_t>(m, info, u"NumFacturedChunksSpawnedThisFrame") = 0;
            if (state.playing)
                for (size_t i = 0; i < state.levels[0].graphs.size(); i++)
                    if (ScriptObject* const graph = state.levels[0].graphs[i])
                        UpdateSequence(m, state, *graph, seconds);
            TickGroup(m, state, TickTurn::Before, seconds);
            StepBodies(m, state, seconds);
            TickGroup(m, state, TickTurn::During, seconds);
            {
                std::vector<Meeting> meetings;
                std::vector<Shove> shoves;
                FindMeetings(m, state, meetings, shoves);
                TellOfMeetings(m, state, meetings, shoves);
            }
            TickGroup(m, state, TickTurn::AfterBodies, seconds);
        }
        else
            TickWaiting(m, state, info, seconds);
        TickOthers(m, state, seconds);
        RenewComponents(m, state);
        if (!waits())
        {
            for (ScriptObject* c = Field<ScriptObject*>(m, info, u"ControllerList"); c; c = Field<ScriptObject*>(m, *c, u"NextController"))
                if (ScriptObject* const camera = Is(m, *m.Use(c), u"Engine.PlayerController") ? Field<ScriptObject*>(m, *c, u"PlayerCamera") : nullptr)
                    m.Event(*m.Use(camera), u"UpdateCamera", seconds);
            if (state.playing)
                AreasDecide(m, state);
        }
        if (!waits())
        {
            TickGroup(m, state, TickTurn::AfterUpdate, seconds);
            TickGroup(m, state, TickTurn::Effects, seconds);
        }

        ShowEffects(m, state);
        if (ScriptArray& asked = Field<ScriptArray>(m, info, u"DeferredExecs"); asked.count > 0) // what is typed into the console
        {
            ScriptArray& all = Field<ScriptArray>(m, *state.engine, u"DeferredCommands");
            for (int32_t i = 0; i < asked.count; i++)
            {
                InsertInArray(ElementOf(m, *state.engine, u"DeferredCommands"), all, all.count, 1);
                reinterpret_cast<std::u16string*>(all.data)[all.count - 1] = reinterpret_cast<std::u16string*>(asked.data)[i];
            }
            ResizeArray(ElementOf(m, info, u"DeferredExecs"), asked, 0);
        }
        for (ScriptObject* const lines : { state.brief_lines, state.lines })
            if (lines)
                RenewComponent(m, state, *lines, nullptr, Matrix{ { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } } });
        EndFrame(state);
        Clean(m, state, WorldInfo(state), seconds);
        if (bool& soon = Field<bool>(m, info, u"bPlayersOnlyPending"))
            Field<bool>(m, info, u"bPlayersOnly") = true, soon = false;
    }
}

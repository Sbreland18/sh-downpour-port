#include "frame.h"

#include "bone_meshes.h"
#include "light_environments.h"
#include "scalar_math.h"
#include "sequences.h"
#include "particles.h"
#include "sounds.h"

#include <algorithm>
#include <functional>

namespace Native
{
    namespace
    {
        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool Leaving(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill; }

        // 82C69110: a sound whose pitch slides from one value to another between two moments
        void SlidePitch(ScriptMachine& m, ScriptObject& c)
        {
            const float until = Field<float>(m, c, u"m_DstPitchTime"), since = Field<float>(m, c, u"m_SrcPitchTime"), from = Field<float>(m, c, u"m_SrcPitchValue");
            if (until == -1.0f)
                return;
            float part = (Field<float>(m, c, u"PlaybackTime") - since) / (until - since);
            if (part < 0.0f)
                part = 0.0f;
            else if (!(part < 1.0f))
                part = 1.0f;
            Field<float>(m, c, u"PitchMultiplier") = MulAdd(Field<float>(m, c, u"m_DstPitchValue") - from, part, from);
        }

        // 82C69A30: a sound on its way to another loudness
        void BlendGrade(ScriptMachine& m, EngineState& state, const Members& grade, float seconds)
        {
            ScriptObject* sound = m.Use(grade.Get<ScriptObject*>(u"Sound"));
            float& left = grade.Get<float>(u"RemainingBlendTime");
            if (!sound || !(left > 0.0f))
                return;
            const float to = grade.Get<float>(u"FinalBlendVolume");
            float& volume = Field<float>(m, *sound, u"VolumeMultiplier");
            if (left < seconds)
            {
                left = 0.0f;
                volume = to;
                if (bool& ends = grade.Get<bool>(u"bFadeOutAnhdStop"); ends) // 82C69AA8, without a time to fade out
                {
                    HaltSound(m, state, *sound);
                    left = 0.0f;
                    ends = false;
                }
                return;
            }
            volume = MulAdd((to - volume) / left, seconds, volume);
            left -= seconds;
        }

        // 82616F38: every actor for which time passes, in the levels that stay. The lists may grow meanwhile.
        void ForActors(EngineState& state, const std::function<void(ScriptObject&)>& what)
        {
            for (size_t l = 0; l < state.levels.size(); l++)
                for (size_t i = 0; l < state.levels.size() && !state.levels[l].leaving && i < state.levels[l].with_tick.size(); i++)
                    if (ScriptObject* actor = state.levels[l].with_tick[i])
                        what(*actor);
        }

        // One actor's turn, or a place among those who wait for theirs
        void Turn(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            if (Leaving(m, actor))
                return;
            if (const uint8_t group = Field<uint8_t>(m, actor, u"TickGroup"); group > state.tick_group && group <= state.later.size())
            {
                state.later[group - 1].actors.push_back(&actor);
                return;
            }
            if (Field<bool>(m, actor, u"bTicked") == state.ticked || TickActor(m, state, actor, Field<float>(m, actor, u"CustomTimeDilation") * seconds))
                TickComponents(m, state, actor, seconds, &state.later);
        }
    }

    void TickNewActors(ScriptMachine& m, EngineState& state, float seconds)
    {
        std::vector<ScriptObject*>& made = state.made_meanwhile;
        const auto waits = [&](ScriptObject* actor) { return actor && Field<bool>(m, *actor, u"bTicked") != state.ticked && !Leaving(m, *actor); };
        for (size_t i = 0; i < made.size(); i++)
        {
            ScriptObject* actor = made[i];
            if (!waits(actor))
                continue;
            if (state.tick_group == uint8_t(TickTurn::During)) // 8260AC18: not while the bodies move
            {
                state.later[1].actors.push_back(actor);
                if (const uint8_t group = Field<uint8_t>(m, *actor, u"TickGroup"); group >= 2 && group <= state.later.size()) // so that some are there twice
                    state.later[group - 1].actors.push_back(actor);
            }
            else // 8260AAE0
            {
                const float own = Field<float>(m, *actor, u"CustomTimeDilation") * seconds;
                if (TickActor(m, state, *actor, own))
                    TickComponents(m, state, *actor, Field<float>(m, *actor, u"CustomTimeDilation") * seconds, nullptr);
            }
        }
        made.clear();
    }

    void TickComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds)
    {
        if (Is(m, c, u"Engine.DynamicLightEnvironmentComponent")) // 823E2768
        {
            TickSurroundings(m, state, c, seconds);
            if (Is(m, c, u"Engine.ParticleLightEnvironmentComponent") && Field<int32_t>(m, c, u"ReferenceCount") == 0) // 823E2BE0
                if (ScriptObject* owner = m.Use(Field<ScriptObject*>(m, c, u"Owner")))
                    DetachFrom(m, state, *owner, c);
        }
        else if (Is(m, c, u"SHGame.SHAudioComponent"))
            SlidePitch(m, c);
        else if (Is(m, c, u"SHGame.SHGradedAudioComponent")) // 82C69B28
        {
            BlendGrade(m, state, Inside(m, c, u"ActualGrade"), seconds);
            BlendGrade(m, state, Inside(m, c, u"LastGrade"), seconds);
        }
        else if (Is(m, c, u"Engine.LineBatchComponent"))
        {
            if (Field<ScriptArray>(m, c, u"BatchedLines").count > 0) // 826028D8
                throw NotWritten("lines that are drawn for a while");
        }
        else if (Is(m, c, u"Engine.SkeletalMeshComponent"))
            TickMesh(m, state, c, seconds);
        else if (Is(m, c, u"Engine.ParticleSystemComponent"))
            TickEffect(m, state, c, seconds);
        else
            for (const auto& [cls, what] : { std::pair(u"Engine.FluidSurfaceComponent", "water"),
                                             std::pair(u"Engine.FluidInfluenceComponent", "what stirs water"), std::pair(u"Engine.ApexStaticDestructibleComponent", "what can be destroyed"),
                                             std::pair(u"SHGame.SHFxSceneRainSurfaceComponent", "rain on surfaces"), std::pair(u"SHGame.SHFxLightningBoltComponent", "lightning") })
                if (Is(m, c, cls))
                    throw NotWritten(std::string("the turn of ") + what);
    }

    void TickComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, std::array<EngineState::Later, 4>* later)
    {
        const ScriptArray& all = Field<ScriptArray>(m, actor, u"AllComponents");
        for (int32_t i = 0; i < all.count; i++)
        {
            ScriptObject* c = m.Use(reinterpret_cast<ScriptObject**>(all.data)[i]);
            if (!c)
                continue;
            if (const uint8_t group = Field<uint8_t>(m, *c, u"TickGroup"); later && group > state.tick_group && group <= later->size())
                (*later)[group - 1].components.push_back(c);
            else if (Field<bool>(m, *c, u"bAttached"))
                TickComponent(m, state, *c, seconds);
        }
    }

    void BeginFrame(EngineState& state)
    {
        state.ticking = true;
        for (EngineState::Later& later : state.later)
            later.actors.clear(), later.components.clear();
    }

    void TickGroup(ScriptMachine& m, EngineState& state, TickTurn turn, float seconds)
    {
        if (Field<bool>(m, *Steps::WorldInfo(state), u"bPlayersOnly"))
            throw NotWritten("a world in which only the players move");
        state.tick_group = uint8_t(turn);
        state.made_meanwhile.clear();
        if (turn == TickTurn::Before)
            ForActors(state, [&](ScriptObject& actor) { Turn(m, state, actor, seconds); });
        else
            for (size_t i = 0; i < state.later[state.tick_group - 1].actors.size(); i++) // which may grow meanwhile
                Turn(m, state, *state.later[state.tick_group - 1].actors[i], seconds);
        TickNewActors(m, state, seconds);
        if (turn == TickTurn::Before)
            return;
        std::vector<ScriptObject*>& components = state.later[state.tick_group - 1].components;
        for (size_t i = 0; i < components.size(); i++)
            if (ScriptObject* c = m.Use(components[i]); c && !c->pending_kill && Field<bool>(m, *c, u"bAttached"))
                TickComponent(m, state, *c, seconds);
    }

    void RenewComponents(ScriptMachine& m, EngineState& state)
    {
        state.ticked_late = true;
        ForActors(state, [&](ScriptObject& actor) {
            if (!Leaving(m, actor) && !actor.is_template)
                UpdateActorComponents(m, state, actor);
        });
        state.ticked_late = false;
    }

    void EndFrame(EngineState& state)
    {
        for (Level& level : state.levels)
        {
            for (ScriptObject* actor : level.without_tick) // 82383DB0: the last one there
                for (size_t i = level.with_tick.size(); i-- > 0;)
                    if (level.with_tick[i] == actor)
                    {
                        level.with_tick.erase(level.with_tick.begin() + ptrdiff_t(i));
                        break;
                    }
            level.without_tick.clear();
        }
        state.ticked = !state.ticked;
        state.ticking = false;
    }
}

#include "special_ticks.h"

#include "components.h"
#include "light_environments.h"
#include "marks.h"
#include "particles.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "teleport.h"
#include "water.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        bool Leaves(ScriptMachine& m, ScriptObject* o) { return m.Use(o)->pending_kill; }

        // 824ACC50: whether an actor had a component in its list
        bool TakeFrom(ScriptMachine& m, ScriptObject& actor, const ScriptObject& component)
        {
            ScriptArray& all = Field<ScriptArray>(m, actor, u"Components");
            bool had = false;
            for (int32_t i = all.count; i-- > 0;)
                if (At(all, i) == &component)
                    RemoveFromArray(ElementOf(m, actor, u"Components"), all, i, 1), had = true;
            return had;
        }

        void Keep(ScriptMachine& m, ScriptObject& manager, const char16_t* pool, ScriptObject& one)
        {
            ScriptArray& all = Field<ScriptArray>(m, manager, pool);
            InsertInArray(ElementOf(m, manager, pool), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = &one;
        }
    }

    void TickFootSteps(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds)
    {
        const auto drop = [&](const char16_t* list, int32_t i) { RemoveFromArray(ElementOf(m, manager, list), Field<ScriptArray>(m, manager, list), i, 1); };
        // 82C36BB8, 82C36EB0, 82C4CF40: the last one comes in its place
        const auto fill = [&](const char16_t* list, int32_t i) {
            ScriptArray& all = Field<ScriptArray>(m, manager, list);
            const ObjectVariable& element = ElementOf(m, manager, list);
            if (i + 1 < all.count)
                CopyValue(element, all.data + size_t(i) * element.element_size, all.data + size_t(all.count - 1) * element.element_size);
            RemoveFromArray(element, all, all.count - 1, 1);
        };
        const ScriptArray& wet = Field<ScriptArray>(m, manager, u"m_WetPawns");
        for (int32_t i = wet.count; i-- > 0;)
            if (!At(wet, i) || Leaves(m, At(wet, i)))
                drop(u"m_WetPawns", i);

        constexpr int32_t kLastTrace = 10;
        const ScriptArray& traces = Field<ScriptArray>(m, manager, u"m_FootStepRecords");
        for (int32_t i = traces.count; i-- > 0;)
        {
            const Members one = InList(m, manager, u"m_FootStepRecords", traces, i);
            ScriptObject* const mesh = one.Get<int32_t>(u"m_Steps") < kLastTrace ? m.Use(one.Get<ScriptObject*>(u"m_Mesh")) : nullptr;
            ScriptObject* const owner = mesh ? Field<ScriptObject*>(m, *mesh, u"Owner") : nullptr;
            if (!owner || Leaves(m, owner))
                fill(u"m_FootStepRecords", i);
        }

        const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
        const ScriptArray& splashes = Field<ScriptArray>(m, manager, u"m_Splashes");
        for (int32_t i = splashes.count; i-- > 0;)
        {
            const Members one = InList(m, manager, u"m_Splashes", splashes, i);
            ScriptObject* const decal = m.Use(one.Get<ScriptObject*>(u"m_Decal"));
            if (decal && !decal->pending_kill)
            {
                float& left = one.Get<float>(u"m_RemainingTime");
                left -= seconds;
                if (left > 0.0f)
                    continue;
                left = 10.0f; // as long as it is seen
                if (!(now - Field<float>(m, *decal, u"LastRenderTime") > 2.0f))
                    continue;
            }
            if (!(one.Get<int32_t>(u"m_Flags") & 1)) // not a puddle of the level
            {
                if (!decal)
                    throw ScriptError("a splash without its mark");
                ResetMark(m, state, *decal);
                if (TakeFrom(m, manager, *decal))
                    DetachComponent(m, state, *decal);
                Keep(m, manager, u"m_DecalsPool", *decal);
            }
            fill(u"m_Splashes", i);
        }

        const ScriptArray& sounds = Field<ScriptArray>(m, manager, u"m_Sounds");
        for (int32_t i = sounds.count; i-- > 0;)
        {
            ScriptObject* const sound = m.Use(At(sounds, i));
            if (!sound)
                throw ScriptError("no sound among those of feet");
            if (!Field<bool>(m, *sound, u"bFinished"))
                continue;
            fill(u"m_Sounds", i);
            if (TakeFrom(m, manager, *sound))
            {
                if (Field<bool>(m, *sound, u"bAttached"))
                    DetachComponent(m, state, *sound);
                Field<uint32_t>(m, *sound, u"Scene") = 0, Field<ScriptObject*>(m, *sound, u"Owner") = nullptr;
            }
            Keep(m, manager, u"m_SoundsPool", *sound);
        }
        if (Field<bool>(m, manager, u"m_DebugDraw") && splashes.count > 0)
            throw NotWritten("lines around splashes, for those who made the game");
    }

    void PushWater(ScriptMachine& m, EngineState& state, ScriptObject& surface)
    {
        const ScriptArray& touching = Field<ScriptArray>(m, surface, u"Touching");
        for (int32_t i = 0; i < touching.count; i++)
        {
            ScriptObject* const actor = m.Use(At(touching, i));
            if (!actor || !Field<bool>(m, *actor, u"bAllowFluidSurfaceInteraction"))
                continue;
            const Vector& v = Field<Vector>(m, *actor, u"Velocity");
            if (!(double(std::sqrt(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)))) > 0.0001))
                continue;
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, *actor, u"CollisionComponent"));
            if (!body)
                continue;
            ScriptObject* const water = m.Use(Field<ScriptObject*>(m, surface, u"FluidComponent"));
            if (!water)
                throw ScriptError("water without its surface");
            StrikeWater(m, state, *water, Vector(Field<Vector>(m, *actor, u"Location")), Field<float>(m, *water, u"ForceContinuous"), Inside(m, *body, u"Bounds").Get<float>(u"SphereRadius") * 0.3f, false);
        }
    }

    void TickNoisyEffect(ScriptMachine& m, EngineState& state, ScriptObject& emitter, float seconds)
    {
        ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, emitter, u"Sound"));
        if (!sound || !Field<bool>(m, emitter, u"bEmitterSoundON"))
            return;
        ScriptObject* const effect = m.Use(Field<ScriptObject*>(m, emitter, u"ParticleSystemComponent"));
        bool &again = Field<bool>(m, emitter, u"bRestartParticle"), &playing = Field<bool>(m, emitter, u"bSoundPlaying");
        if (const float each = Field<float>(m, emitter, u"LoopInterval"); each > 0.0f)
        {
            float& left = Field<float>(m, emitter, u"CurrentTime");
            left -= seconds;
            if (!(left > 0.0f))
                again = true, left = each;
        }
        const auto start = [&] { StartSound(m, state, *sound), playing = true; };  // 82A609B8
        const auto halt = [&] { HaltSound(m, state, *sound), playing = false; };   // 82A60A00
        const auto runs = [&] { return Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"); };
        constexpr uint8_t kAlways = 0, kEachTime = 1, kWithEffect = 2;
        const uint8_t way = Field<uint8_t>(m, emitter, u"LoopType");
        if (way == kWithEffect)
        {
            if (!effect)
                throw ScriptError("a sound for particles that are not there");
            if (EffectHasEnded(m, state, *effect) && runs())
                halt();
            if (again)
                halt(), start();
        }
        else if ((way == kEachTime && again) || way == kAlways)
            if (playing && !runs())
                start();
        if (!again)
            return;
        again = false;
        if (!effect)
            throw ScriptError("particles that are not there start again");
        bool& active = Field<bool>(m, emitter, u"bCurrentlyActive");
        DeactivateEffect(m, state, *effect);
        active = false;
        ActivateEffect(m, state, *effect, false);
        active = true;
        Field<float>(m, *effect, u"LastRenderTime") = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
        m.Event(emitter, u"ForceNetRelevant");
    }

    void LeadPlayer(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        const bool place = Field<bool>(m, actor, u"bCopyLocationToPlayer"), turn = Field<bool>(m, actor, u"bCopyRotationToPlayer");
        if (!Field<bool>(m, actor, u"bActive") || (!place && !turn))
            return;
        ScriptObject* player = Field<ScriptObject*>(m, *WorldInfo(state), u"ControllerList"); // 82C73020
        while (player && !As(m, player, u"Engine.PlayerController"))
            player = Field<ScriptObject*>(m, *player, u"NextController");
        if (!player)
            throw NotWritten("somebody who acts for a player who is not there"); // 82C755B8
        ScriptObject* const body = As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn");
        if (!body)
            return;
        if (place)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"));
            ScriptObject* const cylinder = m.Use(Field<ScriptObject*>(m, *body, u"CylinderComponent"));
            if (!mesh || !cylinder)
                throw ScriptError("somebody who acts for the player without a body");
            const auto& at = Field<Matrix>(m, *mesh, u"LocalToWorld").m[3];
            PutAt(m, state, *body, { at[0], at[1], (Field<float>(m, *cylinder, u"CollisionHeight") + 2.15f) + at[2] });
        }
        if (turn)
            TurnAtOnce(m, state, *body, Field<Rotator>(m, actor, u"Rotation"));
        if (Field<bool>(m, actor, u"bUseDynamicLightEnvironmentSwitch") && !Field<bool>(m, actor, u"bUserEvironmentSettings"))
        {
            ScriptObject* const light = m.Use(Field<ScriptObject*>(m, *body, u"LightEnvironment"));
            if (!light)
                throw ScriptError("a body without the light around it");
            TickSurroundings(m, state, *light, seconds);
        }
    }
}

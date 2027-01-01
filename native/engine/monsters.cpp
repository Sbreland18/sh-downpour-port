#include "monsters.h"

#include "ai_orders.h"
#include "character_parts.h"
#include "mind_body.h"
#include "scalar_math.h"
#include "sequences.h"
#include "socket_effects.h"
#include "solid_bodies.h"
#include "thinking.h"
#include "world_checks.h"

#include <cmath>
#include <cstring>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kNever = -1.0f;
        constexpr int32_t kActive = 2, kKnocksDown = 3; // m_Status of an action, and PawnDamageInfo.m_Reaction

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("a monster without something that it needs"); }

        bool Shorten(Vector& v) // 82343A08: to a length of 1
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (!(square > 1.0e-8f))
                return false;
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { v.x * by, v.y * by, v.z * by };
            return true;
        }

        // The effect that goes with the wave, or 0. The original keeps a pointer to it, here it is its number among those of the person, counted from 1.
        int32_t& WaveOf(ScriptMachine& m, ScriptObject& person) { return Inside(m, person, u"m_EffectInstance").Get<int32_t>(u"Dummy"); }
        EngineState::SocketEffect& EffectOf(ScriptMachine& m, EngineState& state, ScriptObject& person, int32_t number)
        {
            const auto all = state.socket_effects.find(m.Use(Field<ScriptObject*>(m, person, u"SocketDataInstances")));
            if (all == state.socket_effects.end() || number < 1 || size_t(number) > all->second.size())
                throw ScriptError("a wave whose effect is gone");
            return all->second[size_t(number) - 1];
        }

        // 82C37198: events of the level's scripts that wait for the wave at a volume
        void WaveAt(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& volume)
        {
            const std::vector<ScriptObject*> events = AllInside(m, state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0], u"SHGame.SeqEvent_Shockwave");
            for (size_t i = events.size(); i-- > 0;)
                RaiseEvent(m, state, *events[i], &person, &volume, 0);
        }

        // What the wave meets where it is now: people are hurt, things are pushed, volumes tell of it. Each only once.
        void Wave(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& from)
        {
            constexpr uint32_t kFlags = 8347;
            constexpr uint8_t kSolidBody = 10;
            constexpr float kPush = 33.0f;
            const Vector at = Field<Vector>(m, person, u"m_SmashEffectPosition"), way = Field<Vector>(m, person, u"m_SmashEffectVelocity");
            const float radius = Field<float>(m, person, u"m_HammerSmashRadius");
            for (const LineHit& hit : WorldHits(m, state, &person, { from.x, from.y, from.z + 50.0f }, { at.x, at.y, at.z + 50.0f }, { radius, radius, radius }, kFlags))
            {
                const ScriptArray& met = Field<ScriptArray>(m, person, u"m_IgnoreActors");
                bool known = false;
                for (int32_t i = 0; i < met.count && !known; i++)
                    known = At(met, i) == hit.actor;
                if (known)
                    continue;
                if (ScriptObject* const body = As(m, hit.actor, u"SHGame.SHPawn"))
                    Persons::HurtPerson(m, state, *body, [&](const Members& harm) {
                        harm.Get<ScriptObject*>(u"m_Instigator") = &person;
                        harm.Get<int32_t>(u"m_Damage") = Field<int32_t>(m, person, u"m_HammerSmashDamage"), harm.Get<int32_t>(u"m_Reaction") = kKnocksDown;
                        harm.Get<ScriptObject*>(u"m_DamageType") = Persons::ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_BogeymanShockwave"));
                        Vector ahead = way;
                        Shorten(ahead);
                        harm.Get<Vector>(u"m_Location") = at, harm.Get<Vector>(u"m_Normal") = ahead;
                    });
                else if (ScriptObject* const thing = As(m, hit.actor, u"Engine.SkeletalMeshActor"))
                {
                    if (Field<uint8_t>(m, *thing, u"Physics") != kSolidBody || !Field<ScriptObject*>(m, person, u"CollisionComponent"))
                        continue;
                    const Vector there = Field<Vector>(m, *thing, u"Location");
                    Vector to{ way.x + (there.x - at.x), way.y + (there.y - at.y), 0.0f };
                    to.z = std::sqrt(MulAdd(to.y, to.y, to.x * to.x)) * 0.5f;
                    Shorten(to);
                    const float along = MulAdd(to.z, way.z, MulAdd(way.y, to.y, way.x * to.x));
                    ScriptObject& mesh = The(m, Field<ScriptObject*>(m, *thing, u"SkeletalMeshComponent"));
                    PushBody(m, state, mesh, { to.x * along * kPush, to.y * along * kPush, along * to.z * kPush });
                    WakeBodies(m, state, mesh);
                }
                else if (ScriptObject* const volume = As(m, hit.actor, u"Engine.Volume"))
                    WaveAt(m, state, person, *volume);
                else
                    continue;
                Append(m, person, u"m_IgnoreActors", hit.actor);
            }
        }

        void TickHammerWave(ScriptMachine& m, EngineState& state, ScriptObject& person, float seconds)
        {
            constexpr uint32_t kGround = 8406;
            constexpr float kFollows = 10.0f; // how fast it follows the ground
            const int32_t number = WaveOf(m, person);
            if (number == 0)
                return;
            EngineState::SocketEffect& effect = EffectOf(m, state, person, number);
            Vector& at = Field<Vector>(m, person, u"m_SmashEffectPosition");
            const Vector body = Field<Vector>(m, person, u"Location"), from = at;
            const Vector gone{ at.x - body.x, at.y - body.y, at.z - body.z };
            if (!(std::sqrt(MulAdd(gone.y, gone.y, MulAdd(gone.x, gone.x, gone.z * gone.z))) < Field<float>(m, person, u"m_HammerSmashDistance")))
            {
                StopEffect(m, state, effect);
                WaveOf(m, person) = 0;
                return;
            }
            const Vector way = Field<Vector>(m, person, u"m_SmashEffectVelocity");
            at = { way.x * seconds + at.x, at.y + seconds * way.y, at.z + seconds * way.z };
            float& height = Field<float>(m, person, u"m_SmashEffectTargetY");
            const std::vector<LineHit> ground = WorldHits(m, state, &person, { at.x, at.y, at.z + 50.0f }, { at.x, at.y, at.z - 50.0f }, {}, kGround);
            if (ground.empty())
                height = LessMul(seconds, kFollows, height);
            else
            {
                height = ground.front().location.z; // the highest of all
                for (const LineHit& one : ground)
                    if (one.location.z > height)
                        height = one.location.z;
            }
            const float part = seconds * kFollows;
            at.z = MulAdd(1.0f - part, at.z, part * height);
            MoveEffect(m, effect, at);
            Wave(m, state, person, from);
        }

        // The wave around him grows until it reaches the one whom he attacks, who is hurt less the further away they are
        void TickCallWave(ScriptMachine& m, EngineState& state, ScriptObject& person, float seconds)
        {
            constexpr float kEdge = 100.0f;
            float& radius = Field<float>(m, person, u"m_CallShockWaveRadius");
            const float most = Field<float>(m, person, u"m_CallShockWaveMaxRadius");
            if (radius == kNever)
                return;
            if (radius < most + kEdge)
            {
                radius = MulAdd(Field<float>(m, person, u"m_CallShockWaveSpeed"), seconds, radius);
                ScriptObject* const target = As(m, Field<ScriptObject*>(m, person, u"m_TargetActor"), u"SHGame.SHPawn");
                if (!target)
                    return;
                const Vector to = Field<Vector>(m, *target, u"Location"), from = Field<Vector>(m, person, u"Location");
                const Vector way{ to.x - from.x, to.y - from.y, to.z - from.z };
                const float far = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
                if (!(far < radius))
                    return;
                float weaker = far / most;
                weaker = !(weaker >= 0.0f) ? 0.0f : weaker < 1.0f ? weaker : 1.0f;
                Persons::HurtPerson(m, state, *target, [&](const Members& harm) {
                    harm.Get<ScriptObject*>(u"m_Instigator") = &person;
                    harm.Get<int32_t>(u"m_Damage") = WholeNumber((1.0f - weaker) * float(Field<int32_t>(m, person, u"m_CallShockWaveDamage")));
                    harm.Get<int32_t>(u"m_Reaction") = far < most - kEdge ? kKnocksDown : 0;
                    const float by = 1.0f / far;
                    Vector ahead{ by * way.x, way.y * by, way.z * by };
                    Shorten(ahead);
                    harm.Get<Vector>(u"m_Location") = to, harm.Get<Vector>(u"m_Normal") = ahead;
                });
            }
            radius = kNever;
        }

        ScriptObject* AttackOf(ScriptMachine& m, ScriptObject& person) // 82C03460: the attack that goes on
        {
            const ScriptArray& all = Field<ScriptArray>(m, person, u"m_ActiveActions");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = As(m, m.Use(At(all, i)), u"SHGame.PawnActionAttack"); one && Field<int32_t>(m, *one, u"m_Status") == kActive)
                    return one;
            return nullptr;
        }
    }

    void TellBogeyman(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& holder, size_t number)
    {
        ScriptObject* const attack = AttackOf(m, person);
        if (!attack)
            return;
        EngineState::SocketEffect& effect = state.socket_effects.at(&holder).at(number);
        const ScriptName name = Field<ScriptName>(m, The(m, effect.what), u"DataName");
        ScriptObject* const target = Field<ScriptObject*>(m, *attack, u"m_Target");
        if (name == m.NameFrom(u"AttackSlam"))
        {
            Field<ScriptObject*>(m, person, u"m_TargetActor") = target;
            Vector way;
            if (target)
            {
                const Vector to = Persons::AimOf(m, state, *attack), from = Field<Vector>(m, person, u"Location");
                way = { to.x - from.x, to.y - from.y, 0.0f };
            }
            else
                way = Persons::Ahead(Field<Rotator>(m, person, u"Rotation")), way.z = 0.0f;
            Shorten(way);
            const float speed = Field<float>(m, person, u"m_HammerSmashSpeed");
            Field<Vector>(m, person, u"m_SmashEffectVelocity") = { way.x * speed, speed * way.y, speed * way.z };
            const Vector at = PlaceOfEffect(m, state, effect);
            Field<Vector>(m, person, u"m_SmashEffectPosition") = at, Field<float>(m, person, u"m_SmashEffectTargetY") = at.z;
            WaveOf(m, person) = int32_t(number) + 1;
            LeadEffect(m, state, effect);
        }
        else if (name == m.NameFrom(u"CallShade"))
            Field<float>(m, person, u"m_CallShockWaveRadius") = 0.0f, Field<ScriptObject*>(m, person, u"m_TargetActor") = target;
        else
            return;
        ResizeArray(ElementOf(m, person, u"m_IgnoreActors"), Field<ScriptArray>(m, person, u"m_IgnoreActors"), 0);
    }

    void TickBogeyman(ScriptMachine& m, EngineState& state, ScriptObject& person, float seconds)
    {
        TickHammerWave(m, state, person, seconds);
        TickCallWave(m, state, person, seconds);
    }

    // Whoever is in a cone before the mouth, and not behind something, is stunned
    void TickScream(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        constexpr uint32_t kFlags = 0x228BF;
        constexpr Vector kThick{ 14, 14, 14 };
        ScriptObject* const scream = m.Use(Field<ScriptObject*>(m, person, u"m_ScreamAction"));
        if (!scream || Persons::IsOver(m, *scream) || !Field<bool>(m, person, u"m_Screaming"))
            return;
        Vector from;
        Rotator turn;
        const ScriptFunction* const update = m.FindFunction(person, m.NameFrom(u"ScreamUpdate"));
        if (!update)
            throw ScriptError("a scream from nowhere");
        m.Event(person, *update, {}, [&](const std::byte* told) {
            std::memcpy(&from, told, sizeof from);
            std::memcpy(&turn, told + sizeof from, sizeof turn);
        });
        const Vector way = Persons::Ahead(turn);
        const float length = Field<float>(m, person, u"ScreamConeLength"), radius = Field<float>(m, person, u"ScreamConeRadius");
        const Vector tip{ from.x + way.x * length, from.y + way.y * length, from.z + way.z * length };
        ScriptObject& world = The(m, WorldInfo(state));
        for (ScriptObject* one = m.Use(Field<ScriptObject*>(m, world, u"PawnList")); one; one = m.Use(Field<ScriptObject*>(m, *one, u"NextPawn")))
        {
            if (one == &person)
                continue;
            const Vector at = Field<Vector>(m, *one, u"Location");
            const Vector a{ at.x - from.x, at.y - from.y, at.z - from.z }, b{ at.x - tip.x, at.y - tip.y, at.z - tip.z }, all{ tip.x - from.x, tip.y - from.y, tip.z - from.z };
            const auto along = [&](const Vector& v) { return MulAdd(v.y, way.y, MulAdd(v.z, way.z, v.x * way.x)); };
            if (!(along(a) > 0.0f) || !(along(b) < 0.0f))
                continue;
            const Vector cross{ MulSub(a.y, b.z, a.z * b.y), MulSub(a.z, b.x, b.z * a.x), MulSub(b.y, a.x, a.y * b.x) };
            const float off = std::sqrt(MulAdd(cross.y, cross.y, MulAdd(cross.x, cross.x, cross.z * cross.z))) / std::sqrt(MulAdd(all.y, all.y, MulAdd(all.x, all.x, all.z * all.z)));
            if (!(off < radius))
                continue;
            LineHit hit;
            if (Minds::IsFree(m, state, person, from, at, kThick, kFlags, hit) || hit.actor != one)
                continue;
            ScriptObject* const decides = TakesOrders(m, one);
            if (!decides || !Is(m, *one, u"SHGame.SHPawn"))
                continue;
            ScriptObject& until = MakeThought(m, state, u"SHGameAI.SHAIHolderFloat");
            Field<float>(m, until, u"m_Value") = Field<float>(m, world, u"TimeSeconds") + 0.5f;
            PassOrder(m, *decides, MemoryRequest(m, state, m.NameFrom(u"StunStart"), &until));
        }
    }
}

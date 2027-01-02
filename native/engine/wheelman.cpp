#include "wheelman.h"

#include "actions.h"
#include "aims.h"
#include "animation_trees.h"
#include "behaviour_parts.h"
#include "blow_hits.h"
#include "character_parts.h"
#include "components.h"
#include "lightning.h"
#include "mesh_checks.h"
#include "text.h"
#include "monster_parts.h"
#include "pickups.h"
#include "poses.h"
#include "reach.h"
#include "scalar_math.h"
#include "sequences.h"
#include "smashed_things.h"
#include "socket_effects.h"
#include "weapon_breaks.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Native
{
    using namespace Steps;
    using namespace Persons;
    using Monsters::Flag, Monsters::HasFailed, Monsters::Shorten;

    namespace
    {
        constexpr const char16_t *kThrows = u"SHGame.WheelmanActionAttackTelekinetic", *kLightning = u"SHGame.WheelmanActionAttackElectrical", *kBashes = u"SHGame.WheelmanActionAttackBash";
        enum Attack : uint8_t // m_AttackState
        {
            kNone,
            kThrowing,
            kCallingLightning,
            kBashing,
        };
        constexpr int32_t kNoise = 2048; // numbers of m_RotationNoise
        constexpr float kCircle = 0x1.9222dap-13f; // a turn for each number that is drawn
        constexpr float kPart = 0x1.0002p-15f, kFallsFast = 10.0f, kFar = 1200.0f;

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("the big Wheelman without something that he needs"); }
        ScriptObject& One(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }
        ScriptObject* Main(ScriptMachine& m, ScriptObject& boss, const char16_t* cls) { return As(m, Field<ScriptObject*>(m, boss, u"m_MainAttackAction"), cls); }
        ScriptObject& Target(ScriptMachine& m, ScriptObject& boss) { return One(m, boss, u"m_TargetActor"); }

        float Between(ScriptMachine& m, float from, float to) { return MulAdd(float(m.random.Next()) * (to - from), kPart, from); } // 82463C90
        float DrawnValue(ScriptMachine& m, const Members& chance)                                                                 // 82AB24A0, an SRandomFloatValue
        {
            if (!chance.Get<bool>(u"m_TossOnce") || !chance.Get<bool>(u"m_Tossed"))
            {
                const float most = chance.Get<float>(u"m_PM");
                chance.Get<float>(u"m_TossedValue") = Between(m, -most, most) + chance.Get<float>(u"m_Value");
                chance.Get<bool>(u"m_Tossed") = true;
            }
            return chance.Get<float>(u"m_TossedValue");
        }

        // ---- His things ----

        int32_t CountOf(ScriptMachine& m, ScriptObject& boss, const char16_t* list) { return Field<ScriptArray>(m, boss, list).count; }
        Members ThingOf(ScriptMachine& m, ScriptObject& boss, const char16_t* list, int32_t i) { return InList(m, boss, list, Field<ScriptArray>(m, boss, list), i); }
        void Forget(ScriptMachine& m, ScriptObject& boss, const char16_t* list, int32_t i) { RemoveFromArray(ElementOf(m, boss, list), Field<ScriptArray>(m, boss, list), i, 1); } // 82C36B08
        Members AddThing(ScriptMachine& m, ScriptObject& boss, const char16_t* list)
        {
            ScriptArray& all = Field<ScriptArray>(m, boss, list);
            InsertInArray(ElementOf(m, boss, list), all, all.count, 1);
            return InList(m, boss, list, all, all.count - 1);
        }
        void ForgetMissing(ScriptMachine& m, ScriptObject& boss, const char16_t* list)
        {
            for (int32_t i = 0; i < CountOf(m, boss, list);)
                if (ThingOf(m, boss, list, i).Get<ScriptObject*>(u"Object"))
                    i++;
                else
                    Forget(m, boss, list, i);
        }

        void FindThings(ScriptMachine& m, EngineState& state, ScriptObject& boss) // 82C2AE68
        {
            ResizeArray(ElementOf(m, boss, u"m_UsableObjects"), Field<ScriptArray>(m, boss, u"m_UsableObjects"), 0);
            if (!state.entities)
                return;
            constexpr float kEverywhere = 50000.0f;
            const std::vector<ScriptObject*> found = ThingsNear(m, *state.entities, u"m_Pickups", Field<Vector>(m, boss, u"Location"), kEverywhere);
            for (size_t i = found.size(); i-- > 0;)
                if (ScriptObject* const pickup = As(m, found[i], u"SHGame.SHPickup"))
                    AddThing(m, boss, u"m_UsableObjects").Get<ScriptObject*>(u"Object") = pickup;
        }

        // 82C37448: the level hears that there is nothing left to throw
        void TellOutOfThings(ScriptMachine& m, EngineState& state, ScriptObject& boss)
        {
            const std::vector<ScriptObject*> events = EventsOfLevel(m, state, u"SHGame.SeqEvent_Wheelman_OutOfObjects");
            for (size_t i = events.size(); i-- > 0;)
                HappensAnyway(m, state, *events[i], &boss, &boss);
        }

        void LetAllFall(ScriptMachine& m, EngineState& state, ScriptObject& boss)
        {
            for (int32_t i = 0; i < CountOf(m, boss, u"m_ActiveObjects"); i++)
                if (ScriptObject* const thing = m.Use(ThingOf(m, boss, u"m_ActiveObjects", i).Get<ScriptObject*>(u"Object")))
                    LetFall(m, state, *thing, {}, {}, kFallsFast);
        }

        // ---- His actions ----

        ScriptObject& MakeMove(ScriptMachine& m, EngineState& state, ScriptObject& boss, const char16_t* name, bool breakable) // an animation with this name
        {
            ScriptObject& move = The(m, m.MakeObject(m.Program().Find(u"SHGame.PawnActionAttackName"), state.transient, {}, nullptr));
            Flag(m, move, u"m_BreakableByAttack") = breakable;
            Field<ScriptName>(m, move, u"m_AttackName") = m.NameFrom(name);
            Field<ScriptObject*>(m, move, u"m_Target") = Field<ScriptObject*>(m, boss, u"m_TargetActor");
            return move;
        }
        void Do(ScriptMachine& m, ScriptObject& boss, ScriptObject& move) // function 1228
        {
            Append(m, boss, u"m_NewActions", &move);
            Field<ScriptObject*>(m, boss, u"m_SubAttackAction") = &move;
        }
        uint8_t& StateOf(ScriptMachine& m, ScriptObject& boss) { return Field<uint8_t>(m, boss, u"m_AttackState"); }

        ScriptObject* NodeNamed(ScriptMachine& m, ScriptObject& boss, const char16_t* name, const char16_t* cls) // 824E9ED0
        {
            for (ScriptObject* one : NodesBelow(m, &One(m, One(m, boss, u"Mesh"), u"Animations")))
                if (Monsters::IsNamed(m, *one, name))
                    return As(m, one, cls);
            return nullptr;
        }

        // 82C2B4C8: whatever he was about to do comes to nothing. `shows`: one sees that in an animation
        void BreakOff(ScriptMachine& m, EngineState& state, ScriptObject& boss, bool shows)
        {
            bool& breaking = Flag(m, boss, u"m_IsBreakingAttack");
            if (breaking)
                return;
            breaking = true;
            for (const char16_t* effect : { u"TAParticles", u"TABlast", u"LightningEff", u"LoopingElectric" })
                StopSocketEffects(m, state, One(m, boss, u"SocketDataInstances"), m.NameFrom(effect), false);
            ScriptObject* move = nullptr;
            const auto stop = [&](const char16_t* name) { StopAnimation(m, state, The(m, NodeNamed(m, boss, name, u"OurGameAnim.AnimNodeCustomSequence"))); };
            switch (StateOf(m, boss))
            {
                case kThrowing:
                    LetAllFall(m, state, boss);
                    if (shows)
                        stop(u"Tele1"), move = &MakeMove(m, state, boss, u"TeleInterrupt", false);
                    break;
                case kCallingLightning:
                    if (shows)
                        move = &MakeMove(m, state, boss, u"ElectricInterrupt", false);
                    break;
                case kBashing:
                    if (shows)
                        stop(u"Bash1"), stop(u"Bash2"), move = &MakeMove(m, state, boss, u"BashInterrupt", false);
                    SwitchAll(m, state, boss, u"m_RHandVolDamage", false);
                    break;
                default: return;
            }
            StateOf(m, boss) = kNone;
            for (const char16_t* which : { u"m_MainAttackAction", u"m_SubAttackAction" })
                if (ScriptObject*& one = Field<ScriptObject*>(m, boss, which))
                    Finish(m, one, false), one = nullptr;
            const ScriptArray& doing = Field<ScriptArray>(m, boss, u"m_ActiveActions");
            for (int32_t i = 0; i < doing.count; i++)
                if (ScriptObject* const one = As(m, At(doing, i), u"SHGame.PawnActionAttack"); one && Field<int32_t>(m, *one, u"m_Status") <= 2 && Field<int32_t>(m, *one, u"m_Status") >= 0)
                    Finish(m, one, false);
            if (move)
                Append(m, boss, u"m_NewActions", move);
        }

        void Shuffle(ScriptMachine& m, ScriptObject& boss)
        {
            const int32_t count = CountOf(m, boss, u"m_UsableObjects");
            const ObjectVariable& element = ElementOf(m, boss, u"m_UsableObjects");
            std::byte* const all = Field<ScriptArray>(m, boss, u"m_UsableObjects").data;
            for (int32_t i = 0; i < count; i++)
                if (const int32_t other = m.random.Next() % count; other != i)
                    std::swap_ranges(all + size_t(i) * element.element_size, all + size_t(i + 1) * element.element_size, all + size_t(other) * element.element_size);
        }

        bool BeginThrowing(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& action)
        {
            ScriptObject*& target = Field<ScriptObject*>(m, boss, u"m_TargetActor");
            target = As(m, Field<ScriptObject*>(m, action, u"m_Target"), u"SHGame.SHPawn");
            if (!target)
                return Finish(m, &action, false), true;
            Field<ScriptObject*>(m, boss, u"m_MainAttackAction") = &action;
            Field<float>(m, boss, u"m_RotationSpeed") = DrawnValue(m, Inside(m, action, u"m_RotationSpeedCentre"));
            Field<Vector>(m, boss, u"m_RotationOffset") = Field<Vector>(m, action, u"m_CentreOffset");
            Field<float>(m, boss, u"m_RotationRadius") = DrawnValue(m, Inside(m, action, u"m_DistanceFromCentre"));
            Flag(m, boss, u"m_IsBreakingAttack") = false;
            Shuffle(m, boss);
            LetAllFall(m, state, boss);
            ResizeArray(ElementOf(m, boss, u"m_ActiveObjects"), Field<ScriptArray>(m, boss, u"m_ActiveObjects"), 0);
            Field<int32_t>(m, action, u"m_Status") = 2; // function 320
            Do(m, boss, MakeMove(m, state, boss, u"TeleCharge", true));
            Flag(m, boss, u"m_AttackTrigger") = Flag(m, boss, u"m_CanBreakAttack") = false;
            StateOf(m, boss) = kThrowing;
            return true;
        }
        bool BeginLightning(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& action)
        {
            Field<ScriptObject*>(m, boss, u"m_MainAttackAction") = &action;
            ScriptObject*& target = Field<ScriptObject*>(m, boss, u"m_TargetActor");
            target = As(m, Field<ScriptObject*>(m, action, u"m_Target"), u"SHGame.SHPawn");
            if (!target)
                return Finish(m, &action, false), true;
            Field<int32_t>(m, action, u"m_Status") = 2;
            ScriptObject& move = MakeMove(m, state, boss, u"ElectricCharge", true);
            Flag(m, move, u"m_BreakableByDamage") = false, Flag(m, move, u"m_ShouldIgnoreDamageAction") = true;
            Do(m, boss, move);
            Field<float>(m, boss, u"m_ElectricAttackTimer") = DrawnValue(m, Inside(m, action, u"m_TotalAttackTime"));
            StateOf(m, boss) = kCallingLightning;
            for (const char16_t* not_now : { u"m_AttackTrigger", u"m_IsBreakingAttack", u"m_CanBreakAttack" })
                Flag(m, boss, not_now) = false;
            float* const noise = &Field<float>(m, boss, u"m_RotationNoise"); // he sways
            std::fill(noise, noise + kNoise, 0.0f);
            Field<float>(m, boss, u"m_RotationNoiseTimer") = 0.0f;
            for (int32_t i = 0; i < Field<ScriptArray>(m, action, u"m_NoiseLayers").count; i++)
            {
                const Members layer = InList(m, action, u"m_NoiseLayers", Field<ScriptArray>(m, action, u"m_NoiseLayers"), i);
                const int32_t least = layer.Get<int32_t>(u"mMinTime"), most = layer.Get<int32_t>(u"mMaxTime");
                if (most == least)
                    throw ScriptError("the big Wheelman sways without a time for it");
                float value = 0.0f;
                for (int32_t k = 1, left = 0; k < kNoise; k++, left--)
                {
                    if (!left)
                    {
                        left = m.random.Next() % (most - least) + least;
                        value = MulSub(float(m.random.Next()), 0x1.0002p-14f, 1.0f) * layer.Get<float>(u"mAplitude");
                    }
                    noise[k] += value;
                }
            }
            Field<float>(m, boss, u"m_RotationNoiseSpeed") = Field<float>(m, action, u"m_NoisePlaybackSpeed");
            return true;
        }
        bool BeginBash(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& action)
        {
            ScriptObject*& target = Field<ScriptObject*>(m, boss, u"m_TargetActor");
            target = As(m, Field<ScriptObject*>(m, action, u"m_Target"), u"SHGame.SHPawn");
            if (!target || StateOf(m, boss) != kNone)
                return Finish(m, &action, false), true;
            Field<ScriptObject*>(m, boss, u"m_MainAttackAction") = &action;
            Flag(m, boss, u"m_BashAttackCanShift") = Flag(m, boss, u"m_AttackTrigger") = true;
            Field<ScriptObject*>(m, boss, u"m_BashAttackBlendNode") = NodeNamed(m, boss, u"BashAttackBlend", u"Engine.AnimNodeBlend");
            Flag(m, boss, u"m_IsBreakingAttack") = Flag(m, boss, u"m_CanBreakAttack") = false;
            StateOf(m, boss) = kBashing;
            ScriptObject& move = MakeMove(m, state, boss, u"Bash", true);
            Field<float>(m, move, u"m_PredictionTime") = Field<float>(m, action, u"m_PredictionTime");
            Do(m, boss, move);
            return true;
        }

        // ---- What flies ----

        void Turned(ScriptMachine& m, EngineState& state, ScriptObject& thing, const Members& one) // around itself
        {
            const float angle = Field<float>(m, *WorldInfo(state), u"TimeSeconds") * one.Get<float>(u"RotationSpeed");
            TurnTo(m, state, thing, ToMatrix(TurnAbout(one.Get<Vector>(u"RotationAxis"), angle), {}).ToRotator());
        }

        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }

        // 82C29638: a thing goes on around him, or towards the player. Where it is then
        Vector GoOn(ScriptMachine& m, EngineState& state, ScriptObject& boss, const Members& one, float seconds, float speed, const Matrix& around, const Vector& offset)
        {
            ScriptObject& thing = The(m, one.Get<ScriptObject*>(u"Object"));
            const Vector at = Field<Vector>(m, thing, u"Location");
            Vector& velocity = one.Get<Vector>(u"Velocity");
            if (!one.Get<bool>(u"Thrown"))
            {
                Matrix axes = around; // without its size
                for (size_t i = 0; i < 3; i++)
                {
                    const auto& axis = around.m[i]; // 8272B990
                    const float squared = MulAdd(axis[2], axis[2], MulAdd(axis[0], axis[0], axis[1] * axis[1])), by = 1.0f / (squared > 0x1.5798eep-27f ? std::sqrt(squared) : 1.0f);
                    for (size_t k = 0; k < 3; k++)
                        axes.m[i][k] = by * axis[k];
                }
                const float shift = one.Get<float>(u"TimeOffset"), turns = Field<float>(m, boss, u"m_RotationSpeed"), radius = Field<float>(m, boss, u"m_RotationRadius");
                const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
                const float up = float(Cos(double(MulAdd(now, turns, shift * 345.0f)))), side = float(Cos(double(MulAdd(now, turns, shift)))), ahead = float(Sin(double(MulAdd(now, turns, shift))));
                const Vector p{ offset.x + ahead * radius, offset.y + side * radius, offset.z + up * radius * 0.7f };
                const auto along = [&](size_t k) { return MulAdd(axes.m[0][k], p.x, MulAdd(axes.m[2][k], p.z, axes.m[1][k] * p.y)) + axes.m[3][k]; };
                const Vector to{ MulAdd(axes.m[1][0], p.y, MulAdd(axes.m[0][0], p.x, axes.m[2][0] * p.z)) + axes.m[3][0], along(1), along(2) };
                velocity = { to.x - at.x, to.y - at.y, to.z - at.z };
                if (const float squared = MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y)); squared > speed * speed)
                    velocity = Times(Times(velocity, float(1.0 / std::sqrt(double(squared)))), speed);
                Vector there{ velocity.x * seconds + at.x, velocity.y * seconds + at.y, velocity.z * seconds + at.z };
                constexpr float kBelow = 1000.0f;
                if (to.z - there.z > kBelow)
                    there.z = to.z - kBelow;
                PutActor(m, state, thing, there, false, false);
                Turned(m, state, thing, one);
                return there;
            }
            const Vector there{ velocity.x * seconds + at.x, velocity.y * seconds + at.y, velocity.z * seconds + at.z };
            constexpr uint32_t kInTheWay = 0x24DE;
            const LineHit hit = WorldLine(m, state, &thing, at, there, { 50.0f, 50.0f, 50.0f }, kInTheWay);
            if (!hit.actor)
            {
                if (PutActor(m, state, thing, there, false, false))
                    Turned(m, state, thing, one);
                return there;
            }
            ShowBlow(m, state, thing, Field<uint8_t>(m, One(m, thing, u"m_Item"), u"m_MaterialID"), hit, hit.location, 0.0f);
            LetFall(m, state, thing, Times(velocity, -1.0f), {}, kFallsFast);
            one.Get<bool>(u"Thrown") = one.Get<bool>(u"Activated") = false;
            return there;
        }

        // The end of 82C2B038: one of them hits the player
        void Hits(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& thing, const LineHit& hit, const Vector& way)
        {
            ScriptObject &weapon = One(m, thing, u"m_Item"), &spec = One(m, weapon, u"m_WeaponSpec"), &definition = The(m, Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"));
            const Members how = Inside(m, spec, u"m_30Throw"), throws = Inside(m, definition, u"m_XThrow");
            constexpr uint8_t kThrown = 2;
            Harm harm;
            harm.person = &boss, harm.type = how.Get<ScriptObject*>(u"m_DamageType"), harm.motion = kThrown, harm.character = Inside(m, spec, u"m_30Melee").Get<uint8_t>(u"m_WpnCharacter");
            harm.amount = WholeNumber(float(Floor(double(float(throws.Get<int32_t>(u"m_HitDamage")) * how.Get<float>(u"m_DamageCoef") + 0.5f))));
            harm.reaction = Field<int32_t>(m, The(m, m.DefaultObject(&The(m, harm.type))), u"HitReaction");
            harm.speed = way;
            HurtSomething(m, state, Target(m, boss), harm, hit);
            Vector ahead = way;
            Shorten(ahead);
            std::vector<ScriptObject*> rest;
            BreakThrown(m, state, thing, float(throws.Get<int32_t>(u"m_WearOut")), ahead, &rest);
            for (ScriptObject* const one : rest)
                AddThing(m, boss, u"m_UsableObjects").Get<ScriptObject*>(u"Object") = one;
        }

        int32_t Fly(ScriptMachine& m, EngineState& state, ScriptObject& boss, float seconds) // 82C2B038: how many there are
        {
            int32_t flying = 0;
            for (int32_t i = 0; i < CountOf(m, boss, u"m_ActiveObjects"); i++)
            {
                const Members one = ThingOf(m, boss, u"m_ActiveObjects", i);
                if (!one.Get<bool>(u"Activated"))
                    continue;
                flying++;
                ScriptObject& thing = The(m, one.Get<ScriptObject*>(u"Object"));
                const Vector before = Field<Vector>(m, thing, u"Location");
                ScriptObject* const attack = Main(m, boss, kThrows);
                const float speed = attack ? Field<float>(m, *attack, u"m_ItemCollectionSpeed") : kFar;
                Vector now;
                if (const int32_t number = Inside(m, boss, u"m_TAEffect").Get<int32_t>(u"Dummy")) // the original keeps a pointer, here it is a number counted from 1
                {
                    Matrix still;
                    for (size_t k = 0; k < 4; k++)
                        still.m[k][k] = 1.0f;
                    const auto effects = state.socket_effects.find(&One(m, boss, u"SocketDataInstances"));
                    if (effects == state.socket_effects.end() || size_t(number) > effects->second.size())
                        throw ScriptError("the big Wheelman's things fly around an effect that is gone");
                    now = GoOn(m, state, boss, one, seconds, speed, still, PlaceOfEffect(m, state, effects->second[size_t(number) - 1]));
                }
                else
                    now = GoOn(m, state, boss, one, seconds, speed, Field<Matrix>(m, One(m, boss, u"Mesh"), u"LocalToWorld"), Field<Vector>(m, boss, u"m_RotationOffset"));
                ScriptObject* const target = m.Use(Field<ScriptObject*>(m, boss, u"m_TargetActor"));
                if (!target || !one.Get<bool>(u"Thrown"))
                    continue;
                const float radius = Field<float>(m, One(m, *target, u"CylinderComponent"), u"CollisionRadius") + 100.0f;
                ShapeHit met;
                if (!LineToBall(AimOf(m, state, One(m, boss, u"m_MainAttackAction")), radius, now, before, met)) // from where it is to where it was
                    continue;
                PutActor(m, state, thing, before, false, false);
                LetFall(m, state, thing, Times(one.Get<Vector>(u"Velocity"), -1.0f), {}, kFallsFast);
                one.Get<bool>(u"Thrown") = one.Get<bool>(u"Activated") = false;
                LineHit hit;
                hit.location = met.place, hit.normal = met.normal, hit.time = met.time;
                Hits(m, state, boss, thing, hit, { now.x - before.x, now.y - before.y, now.z - before.z });
            }
            return flying;
        }

        void RaiseNext(ScriptMachine& m, EngineState& state, ScriptObject& boss) // 82C2AF40
        {
            for (int32_t i = 0; i < CountOf(m, boss, u"m_ActiveObjects"); i++)
            {
                const Members one = ThingOf(m, boss, u"m_ActiveObjects", i);
                if (one.Get<bool>(u"Activated"))
                    continue;
                ScriptObject& thing = The(m, one.Get<ScriptObject*>(u"Object"));
                SetCollision(m, state, thing, true, false, false);
                SetPhysics(m, state, thing, 0);
                one.Get<bool>(u"Activated") = true;
                one.Get<float>(u"TimeOffset") = float(m.random.Next()) * kCircle;
                Field<int32_t>(m, boss, u"m_NumActiveObjects")++;
                return;
            }
        }

        bool ThrowAll(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& attack)
        {
            bool any = false;
            for (int32_t i = 0; i < CountOf(m, boss, u"m_ActiveObjects"); i++)
            {
                const Members one = ThingOf(m, boss, u"m_ActiveObjects", i);
                if (one.Get<bool>(u"Thrown") || !one.Get<bool>(u"Activated"))
                    continue;
                one.Get<bool>(u"Thrown") = any = true;
                const Vector to = AimOf(m, state, attack), at = Field<Vector>(m, The(m, one.Get<ScriptObject*>(u"Object")), u"Location");
                Vector way{ to.x - at.x, to.y - at.y, to.z + 100.0f - at.z };
                Shorten(way);
                one.Get<Vector>(u"Velocity") = Times(way, DrawnValue(m, Inside(m, attack, u"m_ThrowingSpeed")));
            }
            return any;
        }

        void GoOnThrowing(ScriptMachine& m, EngineState& state, ScriptObject& boss, float seconds)
        {
            ScriptObject& attack = The(m, Main(m, boss, kThrows));
            float& delay = Field<float>(m, boss, u"m_NextObjectDelay");
            delay -= seconds;
            if (Field<int32_t>(m, boss, u"m_NumActiveObjects") < CountOf(m, boss, u"m_ActiveObjects"))
            {
                if (!(delay > 0.0f))
                {
                    RaiseNext(m, state, boss);
                    const int32_t count = CountOf(m, boss, u"m_ActiveObjects");
                    delay = DrawnValue(m, Inside(m, attack, u"m_TimeForItemReadying")) / float(count);
                }
            }
            else if (!(delay > -Field<float>(m, boss, u"m_TelekeneticTimeout")) && ThrowAll(m, state, boss, attack))
            {
                Do(m, boss, MakeMove(m, state, boss, u"TeleDischarge", false));
                delay = 0.0f;
            }
            if (Fly(m, state, boss, seconds) && !(delay < -Field<float>(m, boss, u"m_TelekeneticTimeout")))
                return;
            Finish(m, &attack);
            StateOf(m, boss) = kNone;
        }

        // ---- Lightning ----

        void StrikeNear(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& attack)
        {
            ScriptObject* const info = WorldInfo(state);
            ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
            if (!game)
                return;
            ScriptObject &target = Target(m, boss), &effects = One(m, *game, u"SHSpecialEffects");
            const auto number = [&](const char16_t* name) { return Field<float>(m, attack, name); };
            const int32_t angle = Field<int32_t>(m, attack, u"m_Angle");
            if (!angle)
                throw ScriptError("lightning in no direction");
            const auto strike = [&](const Vector& at) { StrikeAt(m, state, effects, at, number(u"m_DamageRadius"), number(u"m_MaximumDamage"), number(u"m_MinimumDamage")); };
            const auto foot = [&] { // where the player will be soon
                const Vector at = Field<Vector>(m, target, u"Location"), v = Field<Vector>(m, target, u"Velocity");
                const float soon = Field<float>(m, One(m, boss, u"m_MainAttackAction"), u"m_PredictionTime"), high = Field<float>(m, One(m, target, u"CylinderComponent"), u"CollisionHeight");
                return Vector{ v.x * soon + at.x, v.y * soon + at.y, v.z * soon + (at.z - high) };
            };
            const auto drawn = [&] { return float(m.random.Next()); };
            for (int32_t tries = 5; tries > 0; tries--)
            {
                constexpr int32_t kDegree = 91; // half of one, as a rotation has it
                const int32_t turn = (m.random.Next() % angle - angle / 2) * kDegree;
                ScriptObject* const player = As(m, Field<ScriptObject*>(m, target, u"Controller"), u"SHGame.SHPlayerController");
                const Rotator looks = Field<Rotator>(m, player ? One(m, *player, u"PlayerCamera") : target, u"Rotation");
                const Vector middle = foot(), way = Ahead({ 0, looks.yaw + turn, 0 });
                const float far_away = drawn(), distance = number(u"m_Distance"), feather = number(u"m_PositionFeather"), high = number(u"m_HeightFeather");
                const auto out = [&](float one) { return one * far_away * kPart * distance; };
                const Vector there{ out(way.x) + middle.x, out(way.y) + middle.y, out(way.z) + middle.z };
                const float y = MulSub(drawn(), kPart, 0.5f) * feather * 2.0f + there.y, x = MulSub(drawn(), kPart, 0.5f) * feather * 2.0f + there.x, z = feather * 0.0f * 2.0f + there.z;
                if (const auto hit = FirstBlocker(m, state, { x, y, z + high }, { x, y, z - high }, { 1.0f, 1.0f, 1.0f }); hit && hit->time > 0.0f && hit->time < 1.0f)
                    return strike(hit->location);
            }
            strike(foot());
        }

        void Sway(ScriptMachine& m, EngineState& state, ScriptObject& boss, float seconds) // he turns to the player, but not quite
        {
            float& time = Field<float>(m, boss, u"m_RotationNoiseTimer");
            const auto whole = float(Floor(double(time)));
            const float part = time - whole;
            const int32_t i = WholeNumber(whole);
            if (i < 0 || i + 1 >= kNoise)
                throw ScriptError("the big Wheelman sways for too long");
            const float* const noise = &Field<float>(m, boss, u"m_RotationNoise");
            const int32_t aside = WholeNumber(MulAdd(noise[i], 1.0f - part, noise[i + 1] * part) * 20000.0f);
            const Vector &at = Field<Vector>(m, boss, u"Location"), &to = Field<Vector>(m, Target(m, boss), u"Location");
            Rotator turn = ToRotator(Vector{ to.x - at.x, to.y - at.y, 0.0f });
            turn.yaw += aside;
            TurnTo(m, state, boss, turn);
            time = MulAdd(Field<float>(m, boss, u"m_RotationNoiseSpeed"), seconds, time);
        }

        void GoOnWithLightning(ScriptMachine& m, EngineState& state, ScriptObject& boss, float seconds)
        {
            ScriptObject& attack = The(m, Main(m, boss, kLightning));
            float& timer = Field<float>(m, boss, u"m_ElectricAttackTimer");
            const float often = Field<float>(m, attack, u"m_AttackBoltsPerSecond");
            const auto bolts = [&] { return float(Floor(double(often * timer))); };
            const float before = bolts();
            timer -= seconds;
            const bool strikes = before != bolts();
            if (timer < 0.0f)
            {
                Do(m, boss, MakeMove(m, state, boss, u"ElectricDischarge", false));
                StateOf(m, boss) = kNone;
                Finish(m, &attack);
            }
            if (strikes)
                StrikeNear(m, state, boss, attack);
            Sway(m, state, boss, seconds);
        }

        // ---- The hand ----

        void GoOnBashing(ScriptMachine& m, EngineState& state, ScriptObject& boss) // it reaches as far as the player is
        {
            ScriptObject* const blend = m.Use(Field<ScriptObject*>(m, boss, u"m_BashAttackBlendNode"));
            if (!Flag(m, boss, u"m_BashAttackCanShift") || !blend)
                return;
            const Vector to = AimOf(m, state, One(m, boss, u"m_MainAttackAction")), at = Field<Vector>(m, boss, u"Location");
            const float x = at.x - to.x, y = at.y - to.y, least = Field<float>(m, boss, u"m_BashAttackMin");
            SetBlendTarget(m, *blend, (std::sqrt(MulAdd(y, y, x * x)) - least) / (Field<float>(m, boss, u"m_BashAttackMax") - least), 0.5f);
        }

        void HandLands(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& attack)
        {
            ScriptObject &mesh = One(m, boss, u"Mesh"), &target = Target(m, boss);
            const Vector at = Field<Vector>(m, target, u"Location");
            struct Way
            {
                Vector from, way;
                float distance = 0.0f;
            };
            const auto from = [&](const char16_t* name) {
                Way one;
                if (Matrix place; SocketOnMesh(m, state, mesh, name, place))
                    one.from = { place.m[3][0], place.m[3][1], place.m[3][2] };
                one.way = { at.x - one.from.x, at.y - one.from.y, at.z - one.from.z };
                one.distance = std::sqrt(MulAdd(one.way.y, one.way.y, one.way.x * one.way.x));
                Shorten(one.way);
                return one;
            };
            const Way first = from(u"BashAttackDamage1"), second = from(u"BashAttackDamage2"), third = from(u"BashAttackDamage3");
            const Way& next = first.distance < second.distance ? (first.distance < third.distance ? first : third) : second.distance < third.distance ? second : third;
            const float knocks = Field<float>(m, attack, u"m_KnockDownRadius"), hurts = Field<float>(m, attack, u"m_SmallDamageRadius");
            const auto hurt = [&](int32_t amount, int32_t reaction, ScriptObject* type) {
                HurtPerson(m, state, target, [&](const Members& news) {
                    news.Get<int32_t>(u"m_Damage") = amount, news.Get<int32_t>(u"m_Reaction") = reaction, news.Get<ScriptObject*>(u"m_DamageType") = type;
                    news.Get<Vector>(u"m_Location") = at, news.Get<Vector>(u"m_Normal") = next.way;
                });
            };
            if (next.distance < knocks)
                hurt(WholeNumber(Field<float>(m, attack, u"m_Damage")), 3, ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_WheelmanBash")));
            else if (next.distance < hurts)
                hurt(1, 2, nullptr);
            constexpr int32_t kWhatever = 100'000;
            for (ScriptObject* const thing : ActorsNear(m, state, third.from, hurts))
                if (Is(m, *thing, u"SHGame.SmashableActor"))
                    Smash(m, state, *thing, kWhatever, nullptr);
            StateOf(m, boss) = kNone;
            Finish(m, Field<ScriptObject*>(m, boss, u"m_MainAttackAction"));
        }

        // The things that fit the attack begin to fly, until there are enough
        void ChooseThings(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& attack, int32_t effect)
        {
            const int32_t wanted = Behaviours::DrawnNumber(m, Inside(m, attack, u"m_NumberOfItems"));
            const ScriptArray& kinds = Field<ScriptArray>(m, attack, u"m_ItemIDs");
            for (int32_t i = 0; i < CountOf(m, boss, u"m_UsableObjects") && wanted > CountOf(m, boss, u"m_ActiveObjects");)
            {
                ScriptObject* const thing = ThingOf(m, boss, u"m_UsableObjects", i).Get<ScriptObject*>(u"Object");
                bool fits = false;
                for (int32_t k = 0; k < kinds.count && !fits; k++)
                    fits = Folded(Inside(m, One(m, One(m, The(m, thing), u"m_Item"), u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID")) == Folded(reinterpret_cast<const std::u16string*>(kinds.data)[k]);
                if (!fits)
                {
                    Forget(m, boss, u"m_UsableObjects", i);
                    continue;
                }
                const Members one = AddThing(m, boss, u"m_ActiveObjects");
                CopyValues(*ElementOf(m, boss, u"m_ActiveObjects").structure, one.Data(), ThingOf(m, boss, u"m_UsableObjects", i).Data());
                one.Get<float>(u"RotationSpeed") = DrawnValue(m, Inside(m, attack, u"m_RotationSpeedAxis"));
                Vector axis;
                axis.z = Between(m, -1.0f, 1.0f), axis.y = Between(m, -1.0f, 1.0f), axis.x = Between(m, -1.0f, 1.0f);
                Shorten(axis);
                one.Get<Vector>(u"RotationAxis") = axis;
                i++;
            }
            if (CountOf(m, boss, u"m_ActiveObjects") < wanted)
                TellOutOfThings(m, state, boss);
            Field<float>(m, boss, u"m_NextObjectDelay") = 0.0f, Field<int32_t>(m, boss, u"m_NumActiveObjects") = 0;
            Inside(m, boss, u"m_TAEffect").Get<int32_t>(u"Dummy") = effect;
            Flag(m, boss, u"m_AttackTrigger") = true;
        }
    }

    bool WheelmanDoes(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& action)
    {
        if (Is(m, action, kThrows))
            return BeginThrowing(m, state, boss, action);
        if (Is(m, action, kLightning))
            return BeginLightning(m, state, boss, action);
        if (Is(m, action, kBashes))
            return BeginBash(m, state, boss, action);
        const bool blinded = Is(m, action, u"SHGame.PawnActionBlindedStart"), hurt = Is(m, action, u"SHGame.PawnActionDamage");
        if (!blinded && !hurt)
            return false;
        if (Flag(m, boss, u"m_CanBreakAttack"))
            BreakOff(m, state, boss, hurt);
        ScriptObject*& blend = Field<ScriptObject*>(m, boss, u"m_BlindedReactionBlend");
        if (!blend)
            blend = NodeNamed(m, boss, u"BlindedReactionBlend", u"Engine.AnimNodeBlend");
        if (blend)
            SetBlendTarget(m, *m.Use(blend), blinded ? 1.0f : 0.0f, 0.0f);
        if (!hurt)
            return false;
        Finish(m, &action, false);
        ShowHurt(m, state, boss, action);
        return true;
    }

    void TellWheelman(ScriptMachine& m, EngineState& state, ScriptObject& boss, ScriptObject& holder, size_t effect, bool started)
    {
        if (!started)
            return;
        const ScriptName name = Field<ScriptName>(m, The(m, state.socket_effects.at(&holder).at(effect).what), u"DataName");
        if (name == m.NameFrom(u"TAParticles") && !Flag(m, boss, u"m_AttackTrigger"))
            if (ScriptObject* const attack = Main(m, boss, kThrows))
                ChooseThings(m, state, boss, *attack, int32_t(effect) + 1);
        if (name == m.NameFrom(u"LightningEff") && !Flag(m, boss, u"m_AttackTrigger") && Main(m, boss, kLightning))
            Flag(m, boss, u"m_AttackTrigger") = true;
        if (StateOf(m, boss) == kBashing && name == m.NameFrom(u"Attack"))
            if (ScriptObject* const attack = Main(m, boss, kBashes))
                HandLands(m, state, boss, *attack);
    }

    void TickWheelman(ScriptMachine& m, EngineState& state, ScriptObject& boss, float seconds)
    {
        ForgetMissing(m, boss, u"m_ActiveObjects"), ForgetMissing(m, boss, u"m_UsableObjects");
        constexpr int32_t kEnough = 15;
        if (CountOf(m, boss, u"m_UsableObjects") <= kEnough)
            FindThings(m, state, boss);
        if (CountOf(m, boss, u"m_UsableObjects") <= kEnough)
            TellOutOfThings(m, state, boss);
        ScriptObject *&sub = Field<ScriptObject*>(m, boss, u"m_SubAttackAction"), *const main = Field<ScriptObject*>(m, boss, u"m_MainAttackAction");
        if (sub && HasFailed(m, *m.Use(sub)))
        {
            Finish(m, &The(m, main), false);
            sub = nullptr, StateOf(m, boss) = kNone;
        }
        if (main && HasFailed(m, *m.Use(main)))
            BreakOff(m, state, boss, false);
        if (!Flag(m, boss, u"m_AttackTrigger"))
            return;
        switch (StateOf(m, boss))
        {
            case kThrowing: return GoOnThrowing(m, state, boss, seconds);
            case kCallingLightning: return GoOnWithLightning(m, state, boss, seconds);
            case kBashing: return GoOnBashing(m, state, boss);
            default: return;
        }
    }
}

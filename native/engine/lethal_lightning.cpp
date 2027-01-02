// Lightning that strikes the ground around the player, or where somebody wants it: SHGame.SHFxLethalLightning.

#include "lightning.h"

#include "animation_trees.h"
#include "animations.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "engine.h"
#include "level_steps.h"
#include "particles.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Phase : uint8_t // LethalLightningInfo.State
        {
            kBegins,
            kWarns, // sparks where it will strike
            kStrikes,
        };
        constexpr float kPart = 0x1.0002p-15f, kALittle = 0.001f;

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("deadly lightning without something that it needs"); }

        // The effects' own object for it. Functions 340 and 412, 82C4AD28: it is made when it is needed
        ScriptObject& LethalOf(ScriptMachine& m, ScriptObject& effects)
        {
            ScriptObject*& own = Field<ScriptObject*>(m, effects, u"LethalLightning");
            if (int32_t& known = Field<int32_t>(m, effects, u"EnabledEffectsMask"); !(known & 4))
            {
                own = m.MakeObject(m.Program().Find(u"SHGame.SHFxLethalLightning"), &effects, {}, nullptr);
                known |= 4;
            }
            return The(m, own);
        }

        float Drawn(ScriptMachine& m) // where in a list: from 0 to nearly 1
        {
            const float r = MulSub(float(m.random.Next()), kPart, kALittle);
            return r >= 0.0f ? r : 0.0f;
        }
        int32_t OneOf(int32_t count, float drawn) { return WholeNumber(float(Floor(double(float(count) * drawn)))); }

        ScriptObject* WaveLike(ScriptMachine& m, EngineState& state, ScriptObject* pattern) // how the controller shakes
        {
            return m.MakeObject(m.Program().Find(u"Engine.ForceFeedbackWaveform"), state.transient, {}, m.Use(pattern));
        }

        struct Strike
        {
            Vector at;
            Rotator turned;
            int32_t type = 0;
            float radius = 0.0f, most = 0.0f, least = 0.0f;
        };
        void Add(ScriptMachine& m, EngineState& state, ScriptObject& own, const Strike& how, float drawn)
        {
            ScriptObject* const wave = WaveLike(m, state, Field<ScriptObject*>(m, own, u"RumbleWaveTemplate"));
            const ScriptArray& sounds = Field<ScriptArray>(m, own, u"AvailableSoundCues");
            const int32_t sound = OneOf(sounds.count, drawn);
            if (sound >= sounds.count)
                throw ScriptError("deadly lightning without a sound");
            ScriptArray& all = Field<ScriptArray>(m, own, u"ActiveLightnings");
            InsertInArray(ElementOf(m, own, u"ActiveLightnings"), all, all.count, 1);
            const Members one = InList(m, own, u"ActiveLightnings", all, all.count - 1);
            one.Get<Vector>(u"Position") = how.at, one.Get<Rotator>(u"HitNormalDir") = how.turned;
            one.Get<float>(u"Time_Spawned") = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
            one.Get<int32_t>(u"LightningTypeIdx") = how.type, one.Get<ScriptObject*>(u"RumbleWave") = wave, one.Get<ScriptObject*>(u"ImpactSound") = At(sounds, sound);
            one.Get<float>(u"MinimumDamage") = how.least, one.Get<float>(u"MaximumDamage") = how.most, one.Get<float>(u"DamageRadius") = how.radius;
        }

        // Function 284, 82C415A8
        void StrikeThere(ScriptMachine& m, EngineState& state, ScriptObject& own, const Vector& at, float radius, float most, float least)
        {
            const float drawn = Drawn(m);
            if (const int32_t types = Field<ScriptArray>(m, own, u"AvailableLightningTypes").count)
                Add(m, state, own, { at, {}, OneOf(types, drawn), radius, most, least }, drawn);
        }

        ScriptObject* PlayerHere(ScriptMachine& m, EngineState& state) // 826C3D38, 82ADA658
        {
            return Field<ScriptObject*>(m, *WorldInfo(state), u"Game") ? As(m, FirstPlayer(m, state), u"SHGame.SHPlayerController") : nullptr;
        }
        Vector PlaceOf(ScriptMachine& m, ScriptObject& actor)
        {
            const Matrix at = ActorToWorld(m, actor); // function 408
            return { at.m[3][0], at.m[3][1], at.m[3][2] };
        }

        // Function 308, 82C41860: somewhere around the player
        void StrikeSomewhere(ScriptMachine& m, EngineState& state, ScriptObject& own)
        {
            const float drawn = Drawn(m);
            const int32_t types = Field<ScriptArray>(m, own, u"AvailableLightningTypes").count;
            if (!types)
                return;
            ScriptObject* const player = PlayerHere(m, state);
            ScriptObject* const person = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn") : nullptr;
            if (!person)
                return;
            const Vector middle = PlaceOf(m, *person);
            const float second = float(m.random.Next()) * 0x1.0002p-15f - kALittle; // 8230EFF8
            const float x = (drawn - 0.5f) * 2.0f, y = ((second >= 0.0f ? second : 0.0f) - 0.5f) * 2.0f;
            if (Field<bool>(m, own, u"bAlwaysVisible")) // the original then looks along a line that it has given no ends
                throw NotWritten("deadly lightning where the player can always see it");
            const float range = Field<float>(m, own, u"RangeAroundPlayer");
            const Vector from{ range * x + middle.x, range * y + middle.y, middle.z + 50.0f }, to{ from.x, from.y, from.z - 400.0f };
            constexpr uint32_t kGround = 0x2097;
            const LineHit hit = WorldLine(m, state, nullptr, from, to, {}, kGround);
            const auto number = [&](const char16_t* name) { return Field<float>(m, own, name); };
            Add(m, state, own, { { from.x, from.y, hit.location.z }, ToRotator(hit.normal), OneOf(types, drawn), number(u"MaximumPlayerDamageDistance"), number(u"MaximumPlayerDamage"), number(u"MinimumPlayerDamage") }, drawn);
        }

        ScriptObject* Sparks(ScriptMachine& m, EngineState& state, ScriptObject* system, const Vector& at) // 82BA0CD0
        {
            ScriptObject* const pool = system ? As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool"), u"SHGame.SHEmitterPool") : nullptr;
            return pool ? SpawnEffect(m, state, *pool, system, at, {}) : nullptr;
        }

        // 82C41CF0: the bolt is seen
        void ShowBolt(ScriptMachine& m, EngineState& state, const Members& type, ScriptObject& bolt)
        {
            ScriptObject& mesh = The(m, Field<ScriptObject*>(m, bolt, u"SkeletalMeshComponent"));
            ChangeBoneMesh(m, state, mesh, type.Get<ScriptObject*>(u"SkelMesh"), false);
            Append(m, mesh, u"AnimSets", type.Get<ScriptObject*>(u"AnimSet"));
            if (ScriptObject* const sequence = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimNodeSequence"))
            {
                SetSequence(m, state, *sequence, m.NameFrom(type.Get<std::u16string>(u"AnimName")));
                PlayAnimation(m, state, *sequence, true, 1.0f, 0.0f);
            }
        }

        float Apart(const Vector& a, const Vector& b) // squared
        {
            const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
            return MulAdd(x, x, MulAdd(z, z, y * y));
        }

        // Function 312, 82C41EC8
        void GoOnStriking(ScriptMachine& m, EngineState& state, ScriptObject& own)
        {
            ScriptObject* const player = PlayerHere(m, state);
            ScriptArray& all = Field<ScriptArray>(m, own, u"ActiveLightnings");
            const auto now = [&] { return Field<float>(m, *WorldInfo(state), u"TimeSeconds"); };
            const auto number = [&](const char16_t* name) { return Field<float>(m, own, name); };
            float strongest = 0.0f;
            ScriptObject *shakes = nullptr, *wave = nullptr;
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, own, u"ActiveLightnings", all, i);
                const auto type = [&] {
                    const ScriptArray& types = Field<ScriptArray>(m, own, u"AvailableLightningTypes");
                    const int32_t which = one.Get<int32_t>(u"LightningTypeIdx");
                    if (which < 0 || which >= types.count)
                        throw ScriptError("deadly lightning of no kind");
                    return InList(m, own, u"AvailableLightningTypes", types, which);
                };
                ScriptObject *const bolt = m.Use(one.Get<ScriptObject*>(u"SpawnedLightning")), *const shaking = m.Use(one.Get<ScriptObject*>(u"RumbleWave"));
                if (bolt && player && shaking)
                {
                    ScriptObject* const person = Field<ScriptObject*>(m, *player, u"Pawn");
                    const float apart = Apart(Field<Vector>(m, *bolt, u"Location"), Field<Vector>(m, person ? *m.Use(person) : *player, u"Location"));
                    const float near_by = Field<float>(m, *shaking, u"WaveformFalloffStartDistance"), far_away = Field<float>(m, *shaking, u"MaxWaveformDistance");
                    const float inside = near_by * near_by;
                    float strength = 1.0f;
                    if (apart > inside)
                    {
                        strength = 1.0f - (apart - inside) / MulSub(far_away, far_away, inside);
                        strength = !(strength >= 0.0f) ? 0.0f : strength < 1.0f ? strength : 1.0f;
                    }
                    if (strength > strongest)
                        strongest = strength, shakes = bolt, wave = shaking;
                }
                uint8_t& phase = one.Get<uint8_t>(u"State");
                if (phase == kBegins)
                {
                    Sparks(m, state, Field<ScriptObject*>(m, own, u"PreParticleSystem"), one.Get<Vector>(u"Position"));
                    // 82C41BF0
                    ScriptObject& made = The(m, MakeActor(m, state, Persons::ClassObject(m, m.Program().Find(u"Engine.SkeletalMeshActorSpawnable")), nullptr, {}, {}, {}, nullptr, false, nullptr));
                    PutActor(m, state, made, one.Get<Vector>(u"Position"), false, false);
                    one.Get<ScriptObject*>(u"SpawnedLightning") = &made;
                    phase = kWarns;
                }
                else if (phase == kWarns)
                {
                    if (!(one.Get<float>(u"Time_Spawned") + number(u"LightningPrePhaseDuration") < now()))
                        continue;
                    Sparks(m, state, type().Get<ScriptObject*>(u"ParSystem"), one.Get<Vector>(u"Position"));
                    phase = kStrikes;
                    one.Get<ScriptObject*>(u"RumbleWave") = WaveLike(m, state, Field<ScriptObject*>(m, own, u"StrikeWaveTemplate"));
                    ScriptObject *const cue = one.Get<ScriptObject*>(u"ImpactSound"), *const game = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game"));
                    if (cue && game)
                        PlayFor(m, state, *game, cue, one.Get<Vector>(u"Position"), false, false);
                    ShowBolt(m, state, type(), The(m, bolt));
                }
                else if (phase == kStrikes)
                {
                    if (type().Get<float>(u"Time_DurationVisible") + one.Get<float>(u"Time_Spawned") + number(u"LightningPrePhaseDuration") < now())
                    {
                        RemoveActor(m, state, The(m, bolt));
                        const ObjectVariable& element = ElementOf(m, own, u"ActiveLightnings");
                        if (i != all.count - 1) // the last takes its place
                            CopyValue(element, all.data + size_t(i) * element.element_size, all.data + size_t(all.count - 1) * element.element_size);
                        RemoveFromArray(element, all, all.count - 1, 1);
                        i--;
                        continue;
                    }
                    ScriptObject* const person = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn") : nullptr;
                    if (!person)
                        continue;
                    const float distance = std::sqrt(Apart(one.Get<Vector>(u"Position"), PlaceOf(m, *person))), radius = one.Get<float>(u"DamageRadius");
                    if (!(distance < radius) || one.Get<bool>(u"DamageDelt"))
                        continue;
                    const float least = one.Get<float>(u"MinimumDamage"), harm = MulAdd(1.0f - distance / radius, one.Get<float>(u"MaximumDamage") - least, least);
                    Persons::HurtPerson(m, state, *person, [&](const Members& news) { news.Get<int32_t>(u"m_Damage") = WholeNumber(float(Floor(double(harm)))); });
                    if (i < all.count)
                        InList(m, own, u"ActiveLightnings", all, i).Get<bool>(u"DamageDelt") = true;
                }
            }
            if (!player)
                return;
            ScriptObject& controller = The(m, Field<ScriptObject*>(m, *player, u"ForceFeedbackManager"));
            ScriptObject *&plays = Field<ScriptObject*>(m, controller, u"FFWaveform"), *&by = Field<ScriptObject*>(m, controller, u"WaveformInstigator");
            if (strongest == 0.0f)
                plays = by = nullptr;
            else if (plays != wave)
            {
                Field<int32_t>(m, controller, u"CurrentSample") = 0, Field<float>(m, controller, u"ElapsedTime") = 0.0f, Field<bool>(m, controller, u"bIsPaused") = false;
                plays = wave, by = shakes;
            }
        }
    }

    void StartLethalLightning(ScriptMachine& m, ScriptObject& effects, const Strikes& how)
    {
        ScriptObject& own = LethalOf(m, effects); // its function 288, 82C41750
        Field<float>(m, own, u"RangeAroundPlayer") = how.range;
        Field<float>(m, own, u"Time_AverageLightningDuration") = how.lasts;
        Field<float>(m, own, u"AverageDamage") = how.damage;
        Field<float>(m, own, u"Time_AverageLightningDelay") = how.delay;
        Field<bool>(m, own, u"bGenerateRandomLightning") = true;
        Field<bool>(m, own, u"bAlwaysVisible") = how.always_seen;
    }

    void StrikeAt(ScriptMachine& m, EngineState& state, ScriptObject& effects, const Vector& at, float radius, float most, float least) { StrikeThere(m, state, LethalOf(m, effects), at, radius, most, least); }

    void StrikeDeadly(ScriptMachine& m, EngineState& state, ScriptObject& lightning, const Vector& at, float radius, float most, float least) { StrikeThere(m, state, lightning, at, radius, most, least); }

    void TickLethalLightning(ScriptMachine& m, EngineState& state, ScriptObject& lightning)
    {
        if (Field<bool>(m, lightning, u"bGenerateRandomLightning"))
        {
            const float part = float(m.random.Next()) * kPart + 0.5f, now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
            if (float& last = Field<float>(m, lightning, u"Time_LastLightningGenerated"); MulAdd(part, Field<float>(m, lightning, u"Time_AverageLightningDelay"), last) < now)
            {
                last = now;
                StrikeSomewhere(m, state, lightning);
            }
        }
        GoOnStriking(m, state, lightning);
    }

    void RegisterLethalLightning(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHFxLethalLightning.SpawnLightning", [&state](NativeCall& call) { // 82B826E8
            StrikeThere(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<float>(3));
        });
        machine.Register(u"SHGame.SHFxLethalLightning.ForceRandomLightning", [&state](NativeCall& call) { StrikeSomewhere(call.machine, state, *call.self); }); // 82B904E0, 82C41790
        machine.Register(u"SHGame.SHSpecialEffectsManager.ForceSpawnLethalLightning", [&state](NativeCall& call) {                                          // 82B8CEE8
            StrikeAt(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<float>(3));
        });
    }
}

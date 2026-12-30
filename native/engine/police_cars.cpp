#include "police_cars.h"

#include "character_parts.h"
#include "components.h"
#include "level_steps.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "socket_effects.h"
#include "thinking.h"
#include "world_checks.h"

#include <cmath>
#include <utility>

namespace Native
{
    using namespace Steps;
    namespace
    {
        enum LampState : uint8_t { kLooksLeft = 0, kLooksRight = 1, kSees = 2, kLooksWhereItWas = 3 }; // SearchLightState
        enum Harm : int32_t { kTouched = 0, kRunOver = 3 };                                            // PawnDamageInfo.m_Reaction

        ScriptObject* Thing(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        ScriptObject& Needs(ScriptMachine& m, ScriptObject& o, const char16_t* name)
        {
            ScriptObject* const one = Thing(m, o, name);
            return one ? *one : throw ScriptError("a police car without one of its parts");
        }
        ScriptName Word(ScriptMachine& m, const char16_t* word) { return { m.World().Names().Index(word), 0 }; }

        bool Shorten(Vector& v) // 82343A08: to a length of 1
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (!(square > 1.0e-8f))
                return false;
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { v.x * by, v.y * by, v.z * by };
            return true;
        }

        // 82C3F4F0: which of its materials is made from the one with which cars fade away
        void FindPaint(ScriptMachine& m, ScriptObject& car)
        {
            const ScriptArray& materials = Field<ScriptArray>(m, Needs(m, car, u"SkeletalMeshComponent"), u"Materials");
            ScriptObject* const base = Field<ScriptObject*>(m, car, u"CarMaterialBase");
            for (int32_t i = 0; i < materials.count; i++)
            {
                ScriptObject* const material = As(m, At(materials, i), u"Engine.MaterialInstanceConstant");
                for (ScriptObject* one = material; one;)
                {
                    if (one == base)
                    {
                        Field<int32_t>(m, car, u"CarMaterialInstanceIdx") = i, Field<ScriptName>(m, car, u"CarMaterialInstanceName") = Field<ScriptName>(m, *material, u"Name");
                        return;
                    }
                    ScriptObject* const instance = As(m, one, u"Engine.MaterialInstance");
                    one = instance ? Thing(m, *instance, u"Parent") : nullptr;
                }
            }
        }

        // Whether so much of it is there that it does something
        bool IsThere(ScriptMachine& m, EngineState& state, ScriptObject& car)
        {
            const int32_t& paint = Field<int32_t>(m, car, u"CarMaterialInstanceIdx");
            if (paint == -1)
                FindPaint(m, car);
            if (paint == -1)
                return true;
            const ScriptArray& materials = Field<ScriptArray>(m, Needs(m, car, u"SkeletalMeshComponent"), u"Materials");
            ScriptObject* const material = paint >= 0 && paint < materials.count ? m.Use(At(materials, paint)) : nullptr;
            if (!material)
                throw ScriptError("a police car without its paint");
            if (!(Field<ScriptName>(m, *material, u"Name") == Field<ScriptName>(m, car, u"CarMaterialInstanceName")))
            {
                FindPaint(m, car);
                return true;
            }
            const std::optional<float> gone = MaterialNumber(m, *material, Word(m, u"codeDissolveRatio"));
            if (!gone)
                return true;
            ScriptObject& noises = Needs(m, car, u"SocketDataInstances");
            bool& visible = Field<bool>(m, car, u"CarIsVisible");
            const bool fades = double(*gone) > 1e-4;
            if (!fades && !visible)
                StartSocketEffects(m, state, noises, Word(m, u"Driving")), visible = true;
            else if (fades && visible)
            {
                for (const char16_t* one : { u"Idling", u"Siren", u"Driving" })
                    StopSocketEffects(m, state, noises, Word(m, one), false);
                visible = false;
            }
            return !(*gone > 0.0f);
        }

        // Function 1448 of whoever is in its way
        void RunOver(ScriptMachine& m, EngineState& state, ScriptObject& car, ScriptObject& person, Harm how)
        {
            const Vector at = Field<Vector>(m, person, u"Location"), from = Field<Vector>(m, car, u"Location");
            Vector away{ at.x - from.x, at.y - from.y, at.z - from.z };
            Shorten(away);
            Persons::HurtPerson(m, state, person, [&](const Members& harm) {
                harm.Get<ScriptObject*>(u"m_Instigator") = &car;
                harm.Get<int32_t>(u"m_Reaction") = how;
                harm.Get<Vector>(u"m_Location") = at, harm.Get<Vector>(u"m_Normal") = away;
            });
        }

        // Whether it sees the player now, or has hit them. `wanted` becomes the way to the player, as the car sees it
        bool Looks(ScriptMachine& m, EngineState& state, ScriptObject& car, ScriptObject& player, float seconds, Vector& wanted)
        {
            const Matrix body = BoneInWorld(m, Needs(m, car, u"SkeletalMeshComponent"), 0);
            const Vector lamp{ body.m[3][0], body.m[3][1], body.m[3][2] + 200.0f };
            ScriptObject& around = Needs(m, player, u"CylinderComponent");
            const Vector at = Field<Vector>(m, player, u"Location");
            const float radius = Field<float>(m, around, u"CollisionRadius");
            bool& hit = Field<bool>(m, car, u"PlayerCollision");
            float& seen = Field<float>(m, car, u"CurrentPlayerVisibility");
            const float speed = Field<float>(m, car, u"MatinePlayRate");
            if (speed > 0.1f)
            {
                constexpr uint32_t kFlags = 8339;
                const float wide = radius * 2.5f;
                LineHit found;
                if (ComponentLine(m, state, Needs(m, car, u"CollisionComponent"), { at.x, at.y, at.z + 300.0f }, { at.x, at.y, at.z - 300.0f }, { wide, wide, wide }, kFlags, found))
                {
                    if (!hit)
                        RunOver(m, state, car, player, double(speed) > 0.3 ? kRunOver : kTouched), hit = true;
                    seen = 100.0f;
                    return true;
                }
            }
            hit = false;

            Vector to{ at.x - lamp.x, at.y - lamp.y, at.z - lamp.z };
            const float far = std::sqrt(MulAdd(to.y, to.y, to.x * to.x));
            Shorten(to);
            const Quaternion turn = ToQuaternion(Matrix::FromRotationAndOrigin(body.ToRotator(), {}));
            wanted = Turned({ -turn.x, -turn.y, -turn.z, turn.w }, to);
            const Vector light = Field<Vector>(m, car, u"CurrentLightVector");
            const float along = MulAdd(wanted.x, light.x, MulAdd(light.z, wanted.z, light.y * wanted.y));
            const float angle = float(double(float(Acos(along < -1.0f ? -1.0f : along < 1.0f ? along : 1.0f)) * 180.0f) * 0x1.45f306dc9c883p-2);
            if (!(far < Field<float>(m, car, u"MinPlayerDistance")) && (!(far < Field<float>(m, car, u"SearchConeRadius")) || !(angle < Field<float>(m, car, u"SearchConeAngle"))))
                return false;

            // Some part of the player, another each time
            constexpr uint32_t kFlags = 9438;
            const auto part = [&] { return MulAdd(float(m.random.Next()) * 2.0f, 0x1.0002p-15f, -1.0f); };
            const float up = part(), y = part(), x = part();
            const Vector there{ at.x + x * radius, at.y + radius * y, at.z + Field<float>(m, around, u"CollisionHeight") * up };
            if (WorldLine(m, state, &car, lamp, there, { 1, 1, 1 }, kFlags).actor)
                return false;
            const float by = Field<float>(m, car, u"PlayerVisibilitySmoothRate") * seconds;
            seen = MulAdd(1.0f - by, seen, by * 100.0f);
            return seen > Field<float>(m, car, u"PlayerVisibilityThreshold");
        }
    }

    void TickPoliceCar(ScriptMachine& m, EngineState& state, ScriptObject& car, float seconds)
    {
        ScriptObject* const mesh = Thing(m, car, u"SkeletalMeshComponent");
        if (!mesh || !Field<ScriptObject*>(m, *mesh, u"SkeletalMesh") || !IsThere(m, state, car))
            return;
        ScriptObject& noises = Needs(m, car, u"SocketDataInstances");
        TickSocketEffects(m, state, noises, seconds);
        if (Field<ScriptArray>(m, car, u"ControlTargets").count > 0) // 8271BAA0
            throw NotWritten("a skeleton that turns towards something");
        ScriptObject*& player = Field<ScriptObject*>(m, car, u"PlayerPawn");
        if (!player)
            if (ScriptObject* const controller = FirstPlayer(m, state))
                player = As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPawn");

        Vector& desired = Field<Vector>(m, car, u"DesiredLightVector");
        Vector there = desired;
        const bool sees = m.Use(player) && Looks(m, state, car, *player, seconds, there);
        float& left = Field<float>(m, car, u"SearchLightStateTimer");
        left -= seconds;
        uint8_t& lamp = Field<uint8_t>(m, car, u"SearchLightState");
        bool& drives = Field<bool>(m, car, u"InterpActionPlay");
        const auto lasts = [&](const char16_t* what) { left = Draw(m, Inside(m, car, what)); };
        const auto tell = [&](int32_t what) { RaiseEvents(m, state, car, u"SHGame.SeqEvent_PoliceCar_PlayerLocked", &car, what); }; // 82C4D268
        const auto start = [&](const char16_t* what) { StartSocketEffects(m, state, noises, Word(m, what)); };
        const auto stop = [&](const char16_t* what) { StopSocketEffects(m, state, noises, Word(m, what), false); };
        switch (lamp)
        {
        case kLooksLeft:
        case kLooksRight:
            drives = true;
            if (sees)
            {
                tell(0);
                left = 0.0f, lamp = kSees;
                stop(u"Driving"), start(u"Idling"), start(u"Siren");
            }
            else if (!(left > 0.0f))
            {
                const bool to_right = lamp == kLooksLeft;
                lamp = to_right ? kLooksRight : kLooksLeft;
                desired = Persons::Ahead({ 0, WholeNumber(Field<float>(m, car, u"SideAngle") * (to_right ? 0x1.6c1556p+7f : -0x1.6c1556p+7f)), 0 });
                lasts(u"SideSearchTime");
            }
            break;
        case kSees:
            desired = there, drives = false;
            if (!sees)
                lamp = kLooksWhereItWas, lasts(u"LastSearchTime");
            break;
        case kLooksWhereItWas:
            drives = false;
            if (sees)
                left = 0.0f, lamp = kSees;
            else if (!(left > 0.0f))
            {
                lamp = kLooksRight;
                tell(1);
                lasts(u"SideSearchTime");
                stop(u"Idling"), stop(u"Siren"), start(u"Driving");
            }
            break;
        default: break;
        }

        float& speed = Field<float>(m, car, u"MatinePlayRate");
        const float change = Field<float>(m, car, u"InterpActionStopRate");
        if (drives)
        {
            const float faster = MulAdd(change, seconds, speed);
            speed = faster - 1.0f >= 0.0f ? 1.0f : faster;
        }
        else
        {
            const float slower = LessMul(change, seconds, speed);
            speed = slower >= 0.0f ? slower : 0.0f;
        }
        if (ScriptObject* const film = Thing(m, car, u"InterpAction"))
            Field<float>(m, *film, u"PlayRate") = speed;

        const float follows = Field<float>(m, car, u"TargetFollowRate") * seconds, by = 1.0f - follows >= 0.0f ? follows : 1.0f, stays = 1.0f - by;
        Vector& light = Field<Vector>(m, car, u"CurrentLightVector");
        light = { stays * light.x + desired.x * by, light.y * stays + desired.y * by, light.z * stays + desired.z * by };
        Shorten(light);
    }

    void PoliceCarMeets(ScriptMachine& m, EngineState& state, ScriptObject& car, const SolidSide& other)
    {
        ScriptObject* const player = Thing(m, car, u"PlayerPawn");
        if (other.actor != player || !(Field<float>(m, car, u"MatinePlayRate") > 0.01f))
            return;
        if (!player)
            throw ScriptError("a police car that runs over nobody");
        RunOver(m, state, car, *player, kRunOver);
    }

    void PreparePoliceCar(ScriptMachine& m, EngineState& state, ScriptObject& car)
    {
        ScriptObject* const mesh = Thing(m, car, u"SkeletalMeshComponent");
        ScriptObject* const shape = mesh ? Thing(m, *mesh, u"SkeletalMesh") : nullptr;
        if (!shape)
            return;
        const ScriptArray& sockets = Field<ScriptArray>(m, *shape, u"Sockets");
        for (int32_t i = 0; i < sockets.count; i++)
            if (ScriptObject* const socket = As(m, At(sockets, i), u"SHGame.SHSkeletalMeshDataSocket"))
                AttachSocketEffects(m, state, Needs(m, car, u"SocketDataInstances"), *socket);
        const auto ahead = Matrix::FromRotationAndOrigin({}, {}).m[0];
        Field<Vector>(m, car, u"CurrentLightVector") = Field<Vector>(m, car, u"DesiredLightVector") = { ahead[0], ahead[1], ahead[2] };
        FindPaint(m, car);
    }

    void PoliceCarInFilm(ScriptMachine& m, ScriptObject& car, ScriptObject& film)
    {
        ScriptObject* const data = Thing(m, film, u"InterpData");
        if (!data)
            throw ScriptError("a film without anything in it");
        const ScriptArray& groups = Field<ScriptArray>(m, *data, u"InterpGroups");
        for (int32_t i = 0; i < groups.count; i++)
        {
            ScriptObject* const group = m.Use(At(groups, i));
            if (!group)
                throw ScriptError("a film without one of its groups");
            const ScriptArray& tracks = Field<ScriptArray>(m, *group, u"InterpTracks");
            for (int32_t k = 0; k < tracks.count; k++)
                if (As(m, At(tracks, k), u"Engine.InterpTrackAnimControl")) // 825D3590
                {
                    Field<ScriptObject*>(m, car, u"InterpAction") = &film;
                    Field<float>(m, film, u"PlayRate") = 1.0f;
                    return;
                }
        }
    }

    void PoliceCarLeftFilm(ScriptMachine& m, ScriptObject& car, const ScriptObject* film)
    {
        if (ScriptObject*& mine = Field<ScriptObject*>(m, car, u"InterpAction"); mine == film)
            mine = nullptr;
    }

    void RegisterPoliceCars(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHPoliceCarBase.AttachSocketDataInstances", [&state](NativeCall& call) { PreparePoliceCar(call.machine, state, *call.self); }); // 82B59568
        machine.Register(u"SHGame.SHPoliceCarBase.InternalInterpolationStarted", [](NativeCall& call) {
            ScriptObject* const film = call.machine.Use(call.Get<ScriptObject*>(0));
            PoliceCarInFilm(call.machine, *call.self, film ? *film : throw ScriptError("a police car in no film"));
        });
        machine.Register(u"SHGame.SHPoliceCarBase.InternalInterpolationFinished", [](NativeCall& call) { PoliceCarLeftFilm(call.machine, *call.self, call.Get<ScriptObject*>(0)); });
    }
}

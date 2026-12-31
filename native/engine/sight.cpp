#include "sight.h"

#include "reach.h"
#include "scalar_math.h"
#include "sequences.h"
#include "world_checks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f;
        constexpr uint32_t kSight = 0x22286; // what is in the way of looks

        // Function 992: 82545E88, 82BF8C08
        ScriptObject& WatchedBy(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* seen = nullptr;
            if (Is(m, controller, u"SHGame.SHPlayerController"))
            {
                ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, controller, u"PlayerCamera"));
                if (!camera)
                    return controller;
                seen = m.Use(Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target"));
                return seen ? *seen : throw ScriptError("a camera that shows nobody");
            }
            if (Is(m, controller, u"Engine.PlayerController"))
                throw NotWritten("what another kind of player sees"); // 82545F78
            seen = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            return seen ? *seen : controller;
        }

        // Function 932, 82546BC8: whether somebody pays attention to a player now
        bool Heeds(ScriptMachine& m, ScriptObject& one, ScriptObject& player)
        {
            if (Is(m, one, u"Engine.PlayerController")) // 82882AD0
                return false;
            const bool shows_player = Field<bool>(m, player, u"bIsPlayer");
            if ((!Field<bool>(m, one, u"bIsPlayer") && !shows_player) || Field<float>(m, one, u"SightCounter") >= 0.0f || !m.IsProbing(one, m.NameFrom(shows_player ? u"SeePlayer" : u"SeeMonster")))
                return false;
            if (Field<bool>(m, one, u"bSeeFriendly"))
                return true;
            ScriptObject& world = *m.Use(Field<ScriptObject*>(m, one, u"WorldInfo"));
            if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, world, u"Game")); game && !Field<bool>(m, *game, u"bTeamGame"))
                return true;
            const auto team = [&](ScriptObject& who) {
                ScriptObject* const known = m.Use(Field<ScriptObject*>(m, who, u"PlayerReplicationInfo"));
                return known ? Field<ScriptObject*>(m, *known, u"Team") : nullptr;
            };
            ScriptObject *const own = team(one), *const other = own ? team(player) : nullptr;
            return !other || own != other;
        }
    }

    bool SeesActor(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject* other, bool quick, const Vector* from)
    {
        if (!other)
            return false;
        ScriptObject* const pawn = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
        Vector eyes;
        if (from)
            eyes = *from;
        else
        {
            ScriptObject& watched = WatchedBy(m, controller);
            eyes = Field<Vector>(m, watched, u"Location");
            if (&watched == pawn)
                eyes.z += Field<float>(m, watched, u"BaseEyeHeight");
        }
        float radius = 0, height = 0;
        BoundingCylinder(m, *other, radius, height);
        const auto free = [&](const Vector& to) {
            const LineHit hit = WorldLine(m, state, &controller, eyes, to, {}, kSight);
            return !hit.actor || hit.actor == other;
        };
        const Vector at = Field<Vector>(m, *other, u"Location");
        const auto squared = [&](const Vector& to) {
            const float x = to.x - eyes.x, y = to.y - eyes.y, z = to.z - eyes.z;
            return MulAdd(y, y, MulAdd(x, x, z * z));
        };
        if (ScriptObject* const enemy = m.Use(Field<ScriptObject*>(m, controller, u"Enemy")); other == enemy)
        {
            if (free(at) || free({ at.x, at.y, at.z + Field<float>(m, *enemy, u"BaseEyeHeight") }))
                return true;
            if (!(radius * radius / squared(at) >= 0x1.a36e2ep-14f))
                return false;
        }
        else
        {
            if (Is(m, *other, u"Engine.Vehicle"))
                throw NotWritten("whether somebody sees a vehicle"); // function 336, 82760988
            if (free(at)) // 824A9C68
                return true;
            const bool is_pawn = Is(m, *other, u"Engine.Pawn"); // function 740
            if (!is_pawn)
                if (ScriptObject* const body = m.Use(Field<ScriptObject*>(m, *other, u"CollisionComponent")); !body || !Is(m, *body, u"Engine.CylinderComponent"))
                    return false;
            const float distance = squared(at);
            if (distance > 64000000.0f || (!(Field<bool>(m, controller, u"bIsPlayer") && is_pawn) && distance > 4000000.0f))
                return false;
            const bool in_turn = Field<bool>(m, controller, u"bLOSflag");
            if (!(quick && in_turn) && free({ at.x, at.y, at.z + height }))
                return true;
            if ((quick && !in_turn) || radius / distance * radius < 0x1.3a92a4p-13f)
                return false;
        }
        if (Field<bool>(m, controller, u"bSkipExtraLOSChecks"))
            return false;

        // Its sides: of four corners the two that are neither the nearest nor the farthest
        const std::array<Vector, 4> corners{ { { at.x - radius, at.y + radius, at.z }, { at.x + radius, at.y + radius, at.z }, { at.x - radius, at.y - radius, at.z }, { at.x + radius, at.y - radius, at.z } } };
        size_t nearest = 0, farthest = 0;
        for (size_t i = 1; i < corners.size(); i++)
            if (squared(corners[i]) > squared(corners[farthest]))
                farthest = i;
            else if (squared(corners[i]) < squared(corners[nearest]))
                nearest = i;
        for (size_t i = 0; i < corners.size(); i++)
            if (i != nearest && i != farthest && free(corners[i]))
                return true;
        return false;
    }

    bool SeesPawn(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject* other, bool may_miss)
    {
        ScriptObject* const pawn = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
        if (!other || !pawn)
            return false;
        if (other == Field<ScriptObject*>(m, controller, u"Enemy"))
            return SeesActor(m, state, controller, other, false, nullptr);
        bool& in_turn = Field<bool>(m, controller, u"bLOSflag");
        in_turn = !in_turn;
        const Vector here = Field<Vector>(m, *pawn, u"Location"), there = Field<Vector>(m, *other, u"Location");
        const float x = there.x - here.x, y = there.y - here.y, z = there.z - here.z, squared = MulAdd(x, x, MulAdd(z, z, y * y));
        const float radius = Field<float>(m, *pawn, u"SightRadius"), sideways = Field<float>(m, *pawn, u"PeripheralVision");
        if (squared > radius * radius)
            return false;
        const float distance = std::sqrt(squared);
        const auto chance = [&] { return float(m.random.Next()) * 0x1.0002p-15f * distance; }; // 8230EFF8
        if (may_miss && chance() > radius * 0.1f)
            return false;
        Vector way{ x, y, z };
        if (const float s = MulAdd(x, x, MulAdd(z, z, y * y)); s < kSmall)
            way = {};
        else if (s != 1.0f)
        {
            const float by = float(1.0 / std::sqrt(double(s)));
            way = { way.x * by, way.y * by, way.z * by };
        }
        const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, controller, u"Rotation"), {});
        const auto ahead = [&] { return MulAdd(axes.m[0][2], way.z, MulAdd(axes.m[0][1], way.y, way.x * axes.m[0][0])); };
        if (ahead() < sideways)
            return false;
        if (may_miss && Field<bool>(m, controller, u"bSlowerZAcquire") && chance() > radius * 0.1f)
        {
            way.z *= 2.0f;
            const float s = MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y));
            if (s > kSmall)
            {
                const float by = float(1.0 / std::sqrt(double(s)));
                way = { way.x * by, way.y * by, way.z * by };
            }
            if (ahead() < sideways || chance() < std::fabs(there.z - here.z))
                return false;
        }
        return SeesActor(m, state, controller, other, may_miss, nullptr);
    }

    void ShowPawn(ScriptMachine& m, EngineState& state, ScriptObject& controller)
    {
        ScriptObject* const pawn = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
        if (!pawn)
            return;
        for (ScriptObject* one = Field<ScriptObject*>(m, *WorldInfo(state), u"ControllerList"); one; one = Field<ScriptObject*>(m, *one, u"NextController"))
        {
            if (one == &controller || !Heeds(m, *m.Use(one), controller) || !SeesPawn(m, state, *one, pawn, true))
                continue;
            m.Event(*one, Field<bool>(m, controller, u"bIsPlayer") ? u"SeePlayer" : u"SeeMonster", pawn); // 825B1A20
        }
    }

    namespace
    {
        // Function 924, 825468F8: whether a noise reaches somebody
        bool Hears(ScriptMachine& m, EngineState& state, ScriptObject& controller, const Vector& place, ScriptObject& maker, float loudness)
        {
            ScriptObject *const by = m.Use(Field<ScriptObject*>(m, maker, u"Instigator")), *const pawn = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            if (!by || !Field<ScriptObject*>(m, *by, u"Controller") || !pawn)
                return false;
            const Vector here = Field<Vector>(m, *pawn, u"Location");
            const float x = here.x - place.x, y = here.y - place.y, z = here.z - place.z, threshold = Field<float>(m, *pawn, u"HearingThreshold"), alert = Field<float>(m, *pawn, u"Alertness") + 1.0f;
            const float reaches = threshold * threshold * loudness * (-alert >= 0.0f ? 0.0f : alert), away = MulAdd(x, x, MulAdd(y, y, z * z));
            if (reaches < away)
                return false;
            if (!Field<bool>(m, *pawn, u"bLOSHearing") || (Field<bool>(m, *pawn, u"bMuffledHearing") && reaches > away * 4.0f))
                return true;
            constexpr uint32_t kBuilding = 4;
            return WorldLine(m, state, &controller, { here.x, here.y, here.z + Field<float>(m, *pawn, u"BaseEyeHeight") }, place, {}, kBuilding).time == 1.0f;
        }

        // 82C681C0: the title's own minds must also have nothing between them and the noise
        bool HearsOfTitle(ScriptMachine& m, EngineState& state, ScriptObject& controller, const Vector& place, ScriptObject& maker, float loudness)
        {
            if (!Hears(m, state, controller, place, maker, loudness))
                return false;
            constexpr uint32_t kSeen = 0x2097;
            ScriptObject& pawn = *m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            Vector eyes = Field<Vector>(m, pawn, u"Location");
            if (Is(m, pawn, u"SHGame.SHPawn"))
                eyes = EyesOf(m, pawn);
            else
                eyes.z += Field<float>(m, pawn, u"BaseEyeHeight");
            ScriptObject* const who = Is(m, maker, u"Engine.Controller") ? m.Use(Field<ScriptObject*>(m, maker, u"Pawn")) : &maker;
            return Sees(m, state, controller, eyes, As(m, who, u"SHGame.SHPawn"), place, kSeen);
        }
    }

    void HearNoise(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject& maker, float loudness, ScriptName kind)
    {
        const ScriptName event = m.NameFrom(u"HearNoise");
        const Vector place = Field<Vector>(m, maker, u"Location");
        const bool own = Is(m, controller, u"SHGame.SHAIController");
        if (!m.IsProbing(controller, event) || !(own ? HearsOfTitle(m, state, controller, place, maker, loudness) : Hears(m, state, controller, place, maker, loudness)) || !m.IsProbing(controller, event))
            return;
        if (const ScriptFunction* const hears = m.FindFunction(controller, event))
            m.Event(controller, *hears, [&](std::byte* block) {
                const auto set = [&](size_t which, const auto& value) {
                    if (which >= hears->parameters.size() || hears->parameters[which]->element_size != sizeof(value))
                        throw ScriptError("a noise with other parameters");
                    std::memcpy(block + hears->parameters[which]->offset, &value, sizeof(value));
                };
                ScriptObject* const from = &maker;
                set(0, loudness), set(1, from), set(2, kind);
            });
    }

    void RegisterSight(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Controller.CanSee", [&state](NativeCall& call) { call.Return(SeesPawn(call.machine, state, *call.self, call.Get<ScriptObject*>(0), false)); }); // 8259ADB0
        machine.Register(u"Engine.Controller.LineOfSightTo", [&state](NativeCall& call) { // 82543A08
            const Vector from = call.Get<Vector>(1);
            const bool given = from.x != 0.0f || from.y != 0.0f || from.z != 0.0f;
            call.Return(SeesActor(call.machine, state, *call.self, call.Get<ScriptObject*>(0), false, given ? &from : nullptr));
        });
    }
}

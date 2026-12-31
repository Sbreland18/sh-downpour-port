#include "controller_turn.h"

#include "aims.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sight.h"

#include <cmath>

namespace Native
{
    using namespace Steps;

    Vector BasedPlace(ScriptMachine& m, const Members& place)
    {
        ScriptObject* const base = m.Use(place.Get<ScriptObject*>(u"Base"));
        const Vector p = place.Get<Vector>(u"Position");
        if (!base)
            return p;
        const Vector at = Field<Vector>(m, *base, u"Location");
        const Rotator turned = Field<Rotator>(m, *base, u"Rotation");
        Vector &known = place.Get<Vector>(u"CachedBaseLocation"), &result = place.Get<Vector>(u"CachedTransPosition");
        Rotator& known_turn = place.Get<Rotator>(u"CachedBaseRotation");
        if (known.x == at.x && known.y == at.y && known.z == at.z && known_turn == turned)
            return result;
        known = at, known_turn = turned;
        const Matrix t = Matrix::FromRotationAndOrigin(turned, {});
        result = { at.x + (MulAdd(t.m[0][0], p.x, MulAdd(t.m[2][0], p.z, t.m[1][0] * p.y)) + t.m[3][0]), at.y + (MulAdd(t.m[1][1], p.y, MulAdd(t.m[0][1], p.x, t.m[2][1] * p.z)) + t.m[3][1]),
                   at.z + (MulAdd(t.m[1][2], p.y, MulAdd(t.m[0][2], p.x, t.m[2][2] * p.z)) + t.m[3][2]) };
        return result;
    }

    void SetBasedPlace(ScriptMachine& m, const Members& place, ScriptObject* on, const Vector& to)
    {
        constexpr float kNothing = 0x1.a36e2ep-14f;
        ScriptObject*& base = place.Get<ScriptObject*>(u"Base");
        base = on;
        const auto none = [](float v) { return std::fabs(v) < kNothing; };
        if (none(to.x) && none(to.y) && none(to.z))
        {
            base = nullptr;
            place.Get<Vector>(u"Position") = {};
            return;
        }
        if (base && Field<bool>(m, *m.Use(base), u"bStatic"))
            base = nullptr;
        if (!base)
        {
            place.Get<Vector>(u"Position") = to;
            return;
        }
        const Vector at = Field<Vector>(m, *base, u"Location");
        const Rotator turn = Field<Rotator>(m, *base, u"Rotation");
        const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
        const float x = to.x - at.x - axes.m[3][0], y = to.y - at.y - axes.m[3][1], z = to.z - at.z - axes.m[3][2];
        const auto along = [&](size_t i) { return MulAdd(axes.m[i][0], x, MulAdd(axes.m[i][2], z, axes.m[i][1] * y)); };
        place.Get<Vector>(u"Position") = { along(0), along(1), along(2) };
        place.Get<Vector>(u"CachedBaseLocation") = at, place.Get<Rotator>(u"CachedBaseRotation") = turn;
        place.Get<Vector>(u"CachedTransPosition") = to;
    }

    namespace
    {
        constexpr uint8_t kAuthority = 3;
        constexpr uint8_t kWalking = 1, kSwimming = 3, kFlying = 4, kSpider = 8, kOnMesh = 12; // Engine.Actor.EPhysics

        // Function 1052 of a body, 8267FA00: it swims or flies only to where it looks
        bool LooksWhereItGoes(ScriptMachine& m, ScriptObject& body)
        {
            const uint8_t physics = Field<uint8_t>(m, body, u"Physics");
            return !Field<bool>(m, body, u"bCanStrafe") && (physics == kFlying || physics == kSwimming);
        }

        bool Nowhere(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

        // Function 1004, 82547870: what the controller looks at, and its body with it
        void Look(ScriptMachine& m, ScriptObject& controller, ScriptObject& body)
        {
            const Members looks = Inside(m, controller, u"FocalPosition");
            if (ScriptObject* const focus = m.Use(Field<ScriptObject*>(m, controller, u"Focus")))
            {
                ScriptObject* const with = Field<ScriptObject*>(m, body, u"Base");
                bool same = Field<ScriptObject*>(m, *focus, u"Base") == with;
                Vector at = Field<Vector>(m, *focus, u"Location");
                ScriptObject* const path = Is(m, *focus, u"Engine.NavigationPoint") ? m.Use(Field<ScriptObject*>(m, controller, u"CurrentPath")) : nullptr;
                ScriptObject* const start = path ? m.Use(Field<ScriptObject*>(m, *path, u"Start")) : nullptr;
                if (start && Field<ScriptObject*>(m, controller, u"MoveTarget") == focus && !Nowhere(Field<Vector>(m, body, u"Velocity")))
                {
                    if (!LooksWhereItGoes(m, body)) // along the way, not at its end
                    {
                        const Vector from = Field<Vector>(m, *start, u"Location"), here = Field<Vector>(m, body, u"Location");
                        at = { here.x + (at.x - from.x), here.y + (at.y - from.y), here.z + (at.z - from.z) };
                    }
                    else if (Field<bool>(m, controller, u"bAdjusting"))
                    {
                        at = BasedPlace(m, Inside(m, controller, u"AdjustPosition"));
                        same = true;
                    }
                }
                SetBasedPlace(m, looks, same ? with : nullptr, at);
            }
            const Vector to = BasedPlace(m, looks);
            if (Nowhere(to))
                return;
            TurnBodyTo(m, body, to);
            Field<Rotator>(m, controller, u"Rotation") = Field<Rotator>(m, body, u"Rotation");
        }
    }

    void TurnBodyTo(ScriptMachine& m, ScriptObject& body, const Vector& to)
    {
        const uint8_t physics = Field<uint8_t>(m, body, u"Physics");
        if (Field<bool>(m, body, u"bRollToDesired") || physics == kSpider)
            return;
        if (LooksWhereItGoes(m, body))
        {
            const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, body, u"Rotation"), {});
            const float rate = Field<float>(m, body, u"AccelRate");
            Field<Vector>(m, body, u"Acceleration") = { axes.m[0][0] * rate, axes.m[0][1] * rate, axes.m[0][2] * rate };
        }
        const Vector at = Field<Vector>(m, body, u"Location");
        ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, body, u"Controller"));
        ScriptObject* const goal = controller ? m.Use(Field<ScriptObject*>(m, *controller, u"MoveTarget")) : nullptr;
        if (physics == kFlying && goal && goal != Field<ScriptObject*>(m, *controller, u"Focus"))
            throw NotWritten("somebody who flies to one thing and looks at another");
        if (Field<bool>(m, body, u"bDesiredRotationSet"))
            return;
        if (physics == kOnMesh && controller && Field<ScriptObject*>(m, *controller, u"NavigationHandle"))
            throw NotWritten("somebody who walks on a mesh of ways");
        Rotator turned = ToRotator(Vector{ to.x - at.x, to.y - at.y, to.z - at.z });
        if (physics == kWalking && (!goal || !Is(m, *goal, u"Engine.Pawn"))) // function 744
            turned.pitch = 0;
        turned.yaw &= 0xFFFF;
        Field<Rotator>(m, body, u"DesiredRotation") = turned;
    }

    void WatchAndTurn(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds)
    {
        if (Field<uint8_t>(m, controller, u"Role") == kAuthority)
        {
            float& sight = Field<float>(m, controller, u"SightCounter");
            if (sight < 0.0f)
            {
                if (ScriptObject* const enemy = m.Use(Field<ScriptObject*>(m, controller, u"Enemy")); m.IsProbing(controller, m.NameFrom(u"EnemyNotVisible")) && enemy && !SeesActor(m, state, controller, enemy, false, nullptr))
                    m.Event(controller, u"EnemyNotVisible");
                sight = MulAdd(MulAdd(NextFraction(state.light_seed), 0.5f, 0.75f), Field<float>(m, controller, u"SightCounterInterval"), sight);
            }
            sight -= seconds;
            if (ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn")); body && !Field<bool>(m, *body, u"bHidden") && !Field<bool>(m, *body, u"bAmbientCreature"))
                ShowPawn(m, state, controller);
        }
        if (ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn")))
            Look(m, controller, *body);
    }
}

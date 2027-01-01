// What pushes the solid bodies around a place (forces.h), with balls that float in nothing and no game data.

#include "forces.h"

#include "mind_world.h"
#include "solid_bodies.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        static constexpr float kStep = 1.0f / 60;
        enum Channel : uint8_t { kDefault = 0, kNothing = 1, kPawn = 2, kBlocks = 15, kUnknown = 40 };

        Test()
        {
            state.solid = std::make_shared<SolidBodies>();
            Solid().SetGravity({});
            RegisterForces(machine, state);
        }
        SolidWorld& Solid() { return state.solid->world; }

        ScriptObject& Floating(const Vector& at, float mass = 1)
        {
            ScriptObject &thing = Make(u"Engine.Actor"), &shape = Make(u"Engine.StaticMeshComponent"), &body = Make(u"Engine.RB_BodyInstance");
            In(shape, u"Owner") = &thing, In(shape, u"BodyInstance") = &body, Byte(shape, u"RBChannel") = kPawn, Inside(machine, body, u"BodyData").Get<int32_t>(u"Dummy") = 1;
            Inside(machine, shape, u"Bounds").Get<Vector>(u"Origin") = at, Inside(machine, shape, u"Bounds").Get<Vector>(u"BoxExtent") = { 1, 1, 1 };
            SolidBody solid;
            solid.shape.balls.push_back({ {}, 1 }), solid.place = Matrix::FromRotationAndOrigin({}, at), solid.kind = SolidBody::Kind::Free, solid.mass = mass;
            state.solid->of[&body] = *Solid().Add(solid), state.tree.Add(shape, { at, { 1, 1, 1 } }, true);
            return shape;
        }
        Vector Speed(ScriptObject& shape) { return Solid().VelocityOf(state.solid->of.at(In(shape, u"BodyInstance"))); }
        void Stop(ScriptObject& shape) // heavier or not, as it was
        {
            const SolidWorld::Id id = state.solid->of.at(In(shape, u"BodyInstance"));
            const Vector v = Solid().VelocityOf(id);
            const float mass = Solid().MassOf(id);
            Solid().Push(id, { -v.x * mass, -v.y * mass, -v.z * mass });
        }
        static bool Is(const Vector& v, const Vector& like, float by = 0.01f) { return std::fabs(v.x - like.x) < by && std::fabs(v.y - like.y) < by && std::fabs(v.z - like.z) < by; }

        void Once()
        {
            ScriptObject &light = Floating({ 10, 0, 0 }), &heavy = Floating({ 0, 5, 0 }, 4), &away = Floating({ 0, 0, 30 });
            for (ScriptObject* const one : { &light, &heavy, &away })
                PushFrom(machine, state, *one, {}, 20, 8, false, false);
            Expect(Is(Speed(light), { 8, 0, 0 }) && Is(Speed(heavy), { 0, 2, 0 }) && Is(Speed(away), {}), "a push, which moves what is heavy less");
            for (ScriptObject* const one : { &light, &heavy })
                Stop(*one), PushFrom(machine, state, *one, {}, 20, 8, true, true);
            Expect(Is(Speed(light), { 4, 0, 0 }) && Is(Speed(heavy), { 0, 6, 0 }), "one that grows weaker, and makes all equally fast");
            Yes(light, u"bIgnoreRadialImpulse") = true, Stop(light), Stop(heavy), PushFrom(machine, state, light, {}, 20, 8, false, false);
            Expect(Is(Speed(light), {}), "what does not mind it");

            ScriptObject &impulse = Make(u"Engine.RB_RadialImpulseComponent"), &holder = Make(u"Engine.Actor");
            Real(impulse, u"ImpulseRadius") = 20, Real(impulse, u"ImpulseStrength") = 8;
            FireImpulse(machine, state, impulse, {});
            Expect(Is(Speed(heavy), {}), "nothing from a part of nothing");
            In(impulse, u"Owner") = &holder, FireImpulse(machine, state, impulse, {});
            Expect(Is(Speed(heavy), { 0, 2, 0 }) && Is(Speed(light), {}) && Is(Speed(away), {}), "all around a place");
            Stop(heavy), Yes(*In(heavy, u"Owner"), u"bStatic") = true, FireImpulse(machine, state, impulse, {});
            Expect(Is(Speed(heavy), {}), "but not what never moves");
            for (ScriptObject* const one : { &light, &heavy, &away })
                state.tree.Remove(*one);
        }

        void Always()
        {
            ScriptObject &ball = Floating({ 10, 0, 0 }), &force = Make(u"Engine.RB_RadialForceActor");
            Real(force, u"ForceRadius") = 20, Real(force, u"ForceStrength") = 60, Yes(force, u"bForceApplyToRigidBodies") = true;
            const auto pushes = [&](ScriptObject& by) {
                Stop(ball), PushAround(machine, state, by), Solid().Step(kStep, kStep, 1);
                return Speed(ball);
            };
            Expect(Is(pushes(force), {}), "a force that is off");
            Yes(force, u"bForceActive") = true;
            Expect(Is(pushes(force), {}), "one for other kinds of things");
            Inside(machine, force, u"CollideWithChannels").Get<bool>(u"Pawn") = true;
            const Vector out = pushes(force);
            Byte(force, u"ForceFalloff") = 1;
            const Vector weaker = pushes(force);
            std::printf("      %g, then %g\n", double(out.x), double(weaker.x));
            Expect(out.x > 0 && std::fabs(out.y) < 0.001f && std::fabs(weaker.x - out.x / 2) < out.x * 0.05f, "one that pushes away from it, the weaker the farther away");
            Real(force, u"ForceStrength") = 0, Real(force, u"SwirlStrength") = 60;
            const Vector round = pushes(force);
            Expect(round.y > 0 && std::fabs(round.x) < 0.001f, "one that turns things around it");
            Yes(ball, u"bIgnoreRadialForce") = true;
            Expect(Is(pushes(force), {}, 0.001f), "what does not mind it");
            Yes(ball, u"bIgnoreRadialForce") = false;
            for (const auto& [channel, moves] : { std::pair(kDefault, false), std::pair(kNothing, false), std::pair(kBlocks, true), std::pair(kUnknown, true) })
                Byte(ball, u"RBChannel") = channel, Expect((pushes(force).y > 0) == moves, "a kind of things");
            Byte(ball, u"RBChannel") = kPawn, Byte(force, u"RadialForceMode") = 1, pushes(force);
            Expect(!Yes(force, u"bForceActive"), "one that pushes only once");

            ScriptObject& whirl = Make(u"Engine.RB_CylindricalForceActor");
            Yes(whirl, u"bForceActive") = true, Real(whirl, u"DrawScale") = 1, Way(whirl, u"DrawScale3D") = { 1, 1, 1 };
            Inside(machine, whirl, u"CollideWithChannels").Get<bool>(u"Pawn") = true;
            Real(whirl, u"ForceRadius") = 20, Real(whirl, u"ForceTopRadius") = 40, Real(whirl, u"ForceHeight") = 100, Real(whirl, u"LiftStrength") = 60, Real(whirl, u"LiftFalloffHeight") = 1;
            Expect(Is(pushes(whirl), {}, 0.001f), "a whirlwind that moves nothing");
            Yes(whirl, u"bForceApplyToRigidBodies") = Yes(whirl, u"bForceApplyToProjectiles") = true;
            const Vector up = pushes(whirl);
            Real(whirl, u"LiftStrength") = 0, Real(whirl, u"RotationalStrength") = 60;
            const Vector turns = pushes(whirl);
            Real(whirl, u"RotationalStrength") = 0, Real(whirl, u"RadialStrength") = 60;
            const Vector goes = pushes(whirl);
            Yes(whirl, u"bForceApplyToProjectiles") = false;
            const Vector slow = pushes(whirl);
            std::printf("      up %g, around %g, outward %g, or only what goes there already %g\n", double(up.z), double(turns.y), double(goes.x), double(slow.x));
            Expect(up.z > 0 && std::fabs(up.x) < 0.001f && std::fabs(turns.y) > 0 && goes.x > 0 && std::fabs(slow.x) < 0.001f, "one that lifts, turns or scatters things");
            Real(whirl, u"ForceHeight") = 0;
            Expect(Is(pushes(whirl), {}, 0.001f), "one without any height");
        }
    };
}

int main()
{
    Test t;
    try
    {
        t.Once(), t.Always();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}

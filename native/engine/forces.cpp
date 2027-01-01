#include "forces.h"

#include "components.h"
#include "scalar_math.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f; // 1e-8
        constexpr double kNothing = 0.0001;

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }

        // Engine.RB_RadialForceActor, 82775900. Its force grows weaker from its centre on if it says so.
        struct Ball
        {
            Vector place;
            float radius = 0, strength = 0, around = 0, spin = 0;
            bool weaker = false;

            std::optional<BodyForce> At(const Vector& at, const Vector&) const
            {
                Vector to = at - place;
                const float far = std::sqrt(MulAdd(to.y, to.y, MulAdd(to.z, to.z, to.x * to.x)));
                if (far > radius)
                    return {};
                to.Normalize(kSmall);
                const float by = weaker ? (1.0f - far / radius) * strength : strength;
                BodyForce r{ { to.x * by, to.y * by, to.z * by }, { 0.0f, 0.0f, spin } };
                r.push.x += (to.z * 0.0f - to.y) * around; // around the upright axis
                r.push.y += (to.x - to.z * 0.0f) * around;
                r.push.z += MulSub(to.y, 0.0f, to.x * 0.0f) * around;
                return r;
            }
        };

        // Engine.RB_CylindricalForceActor, 82776200: a whirlwind
        struct Whirl
        {
            Vector foot, up; // `up` as long as it is high
            float radius = 0, top_radius = 0, outward = 0, around = 0, lift = 0, fastest = 0, weaker_from = 0;
            bool only_slow = false; // it pushes out what already goes out, and not so fast

            std::optional<BodyForce> At(const Vector& at, const Vector& speed) const
            {
                const float height = std::sqrt(MulAdd(up.z, up.z, MulAdd(up.x, up.x, up.y * up.y)));
                if (height < kNothing)
                    return {};
                const float per = 1.0f / height;
                const Vector n{ up.x * per, up.y * per, up.z * per }, to = at - foot;
                const float along = MulAdd(to.x, n.x, MulAdd(to.z, n.z, to.y * n.y));
                if (along < 0.0f || along > height)
                    return {};
                const float share = per * along, wide = MulAdd(top_radius - radius, share, radius);
                const Vector off = at - Vector{ n.x * along + foot.x, n.y * along + foot.y, n.z * along + foot.z };
                const float far = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)));
                if (far > wide)
                    return {};
                BodyForce r;
                if (far > kNothing)
                {
                    const float one = 1.0f / far, out = far / wide, near = 1.0f - out;
                    const Vector u{ one * off.x, off.y * one, off.z * one };
                    r.push.x += near * MulSub(u.y, n.z, u.z * n.y) * around;
                    r.push.y += near * MulSub(u.z, n.x, n.z * u.x) * around;
                    r.push.z += near * MulSub(n.y, u.x, u.y * n.x) * around;
                    if (!only_slow)
                        r.push.x += near * u.x * outward, r.push.y += near * u.y * outward, r.push.z += near * u.z * outward;
                    else if (MulAdd(u.y, speed.y, MulAdd(speed.x, u.x, u.z * speed.z)) > kNothing && std::sqrt(MulAdd(speed.x, speed.x, MulAdd(speed.y, speed.y, speed.z * speed.z))) < fastest)
                        r.push.x += u.x * out * outward, r.push.y += u.y * out * outward, r.push.z += u.z * out * outward;
                }
                const float less = share > weaker_from ? 1.0f - (share - weaker_from) / (1.0f - weaker_from) : 1.0f;
                r.push.x += lift * n.x * less, r.push.y += n.y * lift * less, r.push.z += n.z * lift * less;
                return r;
            }
        };

        // 827757C0: whether a channel (an Engine.PrimitiveComponent.ERBCollisionChannel) is among these
        bool Has(const Members& channels, uint8_t channel)
        {
            static constexpr const char16_t* kNames[] = { u"Default", nullptr, u"Pawn", u"Vehicle", u"Water", u"GameplayPhysics", u"EffectPhysics", u"Untitled1", u"Untitled2", u"Untitled3", u"Untitled4", u"Cloth", u"FluidDrain", u"SoftBody", u"FracturedMeshPart", u"", u"", u"Clothing", u"ClothingCollision" };
            if (channel >= std::size(kNames) || (kNames[channel] && !*kNames[channel]))
                return true;
            return kNames[channel] && channels.Get<bool>(kNames[channel]);
        }

        // Function 644 of a still mesh: 827451B8
        bool CanComeLoose(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            const auto mesh = state.meshes.find(Field<ScriptObject*>(m, c, u"StaticMesh"));
            return mesh != state.meshes.end() && mesh->second.can_come_loose && !Field<bool>(m, c, u"bNeverBecomeDynamic") && Field<bool>(m, c, u"BlockRigidBody") && !Field<bool>(m, c, u"bDisableAllRigidBody");
        }

        // For each of the components that an actor's force can move: 8278F6E0, 82795B80
        template <typename Force> void PushAll(ScriptMachine& m, EngineState& state, ScriptObject& actor, const std::vector<ScriptObject*>& all, const Force& force)
        {
            const Members channels = Inside(m, actor, u"CollideWithChannels");
            const bool solid = Field<bool>(m, actor, u"bForceApplyToRigidBodies");
            for (ScriptObject* const c : all)
                if (solid && !Field<bool>(m, *c, u"bIgnoreForceField") && Has(channels, Field<uint8_t>(m, *c, u"RBChannel")))
                    PushBodies(m, state, *c, [&](const Vector& at, const Vector& speed) { return force.At(at, speed); });
        }
        bool PushesAnything(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bForceApplyToCloth") || Field<bool>(m, actor, u"bForceApplyToRigidBodies"); }
    }

    void PushAround(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (!Field<bool>(m, actor, u"bForceActive"))
            return;
        const auto number = [&](const char16_t* name) { return Field<float>(m, actor, name); };
        const Vector place = Field<Vector>(m, actor, u"Location");
        if (Is(m, actor, u"Engine.RB_RadialForceActor"))
        {
            constexpr uint8_t kWeaker = 1, kImpulse = 1;
            const Ball ball{ place, number(u"ForceRadius"), number(u"ForceStrength"), number(u"SwirlStrength"), number(u"SpinTorque"), Field<uint8_t>(m, actor, u"ForceFalloff") == kWeaker };
            if (PushesAnything(m, actor))
            {
                std::vector<ScriptObject*> near = ComponentsAround(m, state, place, ball.radius);
                std::erase_if(near, [&](ScriptObject* c) { return Field<bool>(m, *c, u"bIgnoreRadialForce"); });
                PushAll(m, state, actor, near, ball);
            }
            if (Field<uint8_t>(m, actor, u"RadialForceMode") == kImpulse)
                Field<bool>(m, actor, u"bForceActive") = false;
            return;
        }

        const Matrix world = ActorToWorld(m, actor);
        const float high = number(u"ForceHeight"), from = number(u"HeightOffset"), widest = std::max(number(u"ForceRadius"), number(u"ForceTopRadius"));
        Whirl whirl;
        whirl.up = { world.m[2][0] * high, world.m[2][1] * high, world.m[2][2] * high };
        whirl.foot = Vector{ place.x + world.m[2][0] * from, place.y + world.m[2][1] * from, place.z + world.m[2][2] * from } - Vector{ whirl.up.x * 0.5f, whirl.up.y * 0.5f, whirl.up.z * 0.5f };
        whirl.radius = number(u"ForceRadius"), whirl.top_radius = number(u"ForceTopRadius"), whirl.outward = number(u"RadialStrength"), whirl.around = number(u"RotationalStrength"), whirl.lift = number(u"LiftStrength");
        whirl.fastest = number(u"EscapeVelocity"), whirl.weaker_from = number(u"LiftFalloffHeight"), whirl.only_slow = !Field<bool>(m, actor, u"bForceApplyToProjectiles");
        if (!PushesAnything(m, actor))
            return;
        const float half = high * 0.5f, low = -half + from, top = from + half, middle = (top - low) * 0.5f;
        const Box box = BoxMoved({ { 0.0f, 0.0f, low + middle }, { widest, widest, middle } }, world);
        PushAll(m, state, actor, ComponentsIn(state, box), whirl);
    }

    void PushFrom(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& from, float radius, float strength, bool weaker, bool speed)
    {
        if (Field<bool>(m, c, u"bIgnoreRadialImpulse"))
            return;
        if (Is(m, c, u"Engine.StaticMeshComponent") && !HasFreeBody(m, state, c)) // 8278F050
            if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner")); owner && Field<bool>(m, *owner, u"bWorldGeometry") && CanComeLoose(m, state, c))
                throw NotWritten("a still mesh that a push makes loose");
        PushBodiesFrom(m, state, c, from, radius, strength, weaker, speed); // 8278D430
    }

    void FireImpulse(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& at)
    {
        if (!Field<ScriptObject*>(m, c, u"Owner"))
            return;
        const float radius = Field<float>(m, c, u"ImpulseRadius"), strength = Field<float>(m, c, u"ImpulseStrength");
        for (ScriptObject* const near : ComponentsAround(m, state, at, radius))
        {
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, *near, u"Owner"));
            const bool rests = owner && Field<bool>(m, *owner, u"bStatic"); // function 396: 82799FA8, 82799FD0
            if (!rests || (Is(m, *near, u"Engine.StaticMeshComponent") && CanComeLoose(m, state, *near)))
                PushFrom(m, state, *near, at, radius, strength, Field<uint8_t>(m, c, u"ImpulseFalloff") == 1, Field<bool>(m, c, u"bVelChange"));
            if (owner && Field<bool>(m, c, u"bCauseFracture") && Is(m, *owner, u"Engine.FracturedStaticMeshActor"))
                m.Tell(*owner, u"BreakOffPartsInRadius", at, radius, strength, true);
        }
    }

    void RegisterForces(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.PrimitiveComponent.AddRadialImpulse", [&state](NativeCall& call) { // 8278F250
            PushFrom(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<uint8_t>(3) == 1, call.Get(4, false));
        });
        machine.Register(u"Engine.RB_RadialImpulseComponent.FireImpulse", [&state](NativeCall& call) { FireImpulse(call.machine, state, *call.self, call.Get<Vector>(0)); }); // 8255AA40
    }
}

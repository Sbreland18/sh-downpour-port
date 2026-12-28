#include "bone_meshes.h"
#include "components.h"
#include "pawn_moves.h"
#include "scalar_math.h"
#include "solid_bodies.h"
#include "world_checks.h"

#include <cmath>

// How an actor goes where its solid body has fallen, and what else than the gravity of the world pulls such bodies.

namespace Native
{
    namespace
    {
        constexpr uint8_t kRigidBody = 10;
        constexpr float kMetre = 50.0f, kInMetres = 0.02f;
        constexpr double kAlmostNothing = 0.0001;

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float by) { return { a.x * by, a.y * by, a.z * by }; }

        ScriptObject* ObjectAt(const ScriptArray& list, int32_t i) { return i >= 0 && i < list.count ? reinterpret_cast<ScriptObject**>(list.data)[i] : nullptr; }
        bool HasBones(ScriptMachine& m, ScriptObject& c) { return m.Program().IsA(m.Use(&c)->type->id, m.Program().Find(u"Engine.SkeletalMeshComponent")) && !Field<int32_t>(m, c, u"bUseSingleBodyPhysics"); }
    }

    // 82771DE0
    void FollowBody(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"CollisionComponent"));
        if (!c)
            return;
        Vector &velocity = Field<Vector>(m, actor, u"Velocity"), &spin = Field<Vector>(m, actor, u"AngularVelocity");
        const bool bones = HasBones(m, *c);
        ScriptObject* instance = nullptr;
        if (!bones)
            instance = Field<ScriptObject*>(m, *c, u"BodyInstance");
        else if (!Field<bool>(m, *c, u"bSyncActorLocationToRootRigidBody"))
        {
            velocity = spin = {};
            return;
        }
        else if (ScriptObject* const all = Field<ScriptObject*>(m, *c, u"PhysicsAssetInstance"))
            instance = ObjectAt(Field<ScriptArray>(m, *all, u"Bodies"), Field<int32_t>(m, *all, u"RootBodyIndex"));
        const SolidWorld::Id id = BodyOf(m, state, instance);
        if (!id)
            return;
        const SolidWorld& world = state.solid->world;
        Matrix body = world.PlaceOf(id);
        if (bones) // only where it is; its bones turn by themselves
            body = Matrix::FromRotationAndOrigin({}, { body.m[3][0], body.m[3][1], body.m[3][2] });

        const bool moves = !world.IsStill(id);
        Vector& speed = Field<Vector>(m, *instance, u"Velocity");
        Field<Vector>(m, *instance, u"PreviousVelocity") = speed;
        velocity = speed = moves ? world.VelocityOf(id) : Vector{};
        spin = moves ? world.SpinOf(id) : Vector{};

        // The actor stays where it is in relation to its component
        const Matrix to = (Field<Matrix>(m, *c, u"LocalToWorld") * ActorToWorld(m, actor).Inverse()).Inverse() * body;
        const Vector start = Field<Vector>(m, actor, u"Location"), end{ to.m[3][0], to.m[3][1], to.m[3][2] }, way = end - start;
        const auto stays = [&] { return !Field<bool>(m, actor, u"bDeleteMe") && Field<uint8_t>(m, actor, u"Physics") == kRigidBody; };
        CheckInWorld(m, state, actor);
        if (!stays())
            return;
        if (Field<bool>(m, actor, u"bPhysRigidBodyOutOfWorldCheck") && WorldLine(m, state, &actor, start, end, {}, kTraceMovers | kTraceLevel | kTraceLevelGeometry | kTraceTerrain).actor) // it went through a wall
        {
            m.Tell(actor, u"FellOutOfWorld", Field<ScriptObject*>(m, *m.Use(Field<ScriptObject*>(m, actor, u"WorldInfo")), u"KillZDamageType"));
            if (!stays())
                return;
        }
        const Rotator turned = to.ToRotator();
        bool& moving = Field<bool>(m, actor, u"bIsMoving");
        if (!Field<bool>(m, actor, u"bAlwaysEncroachCheck") && !(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) > 0.0001f) && turned == Field<Rotator>(m, actor, u"Rotation"))
        {
            if (moving)
                FollowActor(m, state, actor), moving = false;
            return;
        }
        MoveActor(m, state, actor, way, turned);
        moving = true;
    }

    // 82772470
    void PullBody(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        ScriptObject* const volume = m.Use(Field<ScriptObject*>(m, actor, u"PhysicsVolume"));
        const float damping = volume ? Field<float>(m, *volume, u"RigidBodyDamping") : 0.0f, slows = damping >= 0.0f ? damping : 0.0f, gravity = Gravity(m, state, actor);
        ScriptObject& info = *state.levels[0].actors[0]; // 82766B30
        const float usual = Gravity(m, state, info) * Field<float>(m, info, u"RBPhysicsGravityScaling");
        ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"CollisionComponent"));
        if (!c)
            return;
        const bool parts = HasBones(m, *c) && Field<bool>(m, *c, u"bPerBoneVolumeEffects") && volume && Field<ScriptObject*>(m, *volume, u"BrushComponent");
        const auto pull = [&](ScriptObject& instance) {
            const float more = MulSub(Field<float>(m, instance, u"CustomGravityFactor"), gravity, usual);
            if (!(std::fabs(more) > kAlmostNothing) && !(slows > 0.0f))
                return;
            const SolidWorld::Id id = BodyOf(m, state, &instance);
            if (!id || !state.solid->world.IsFree(id))
                return;
            if (parts)
                throw NotWritten("a body of which only some bones are in a volume");
            SolidWorld& world = state.solid->world;
            const float mass = world.MassOf(id);
            const Vector speed = world.VelocityOf(id);
            if (world.IsAwake(id))
                world.Push(id, { 0.0f, 0.0f, more * mass * seconds }); // the original gives forces, which last until the next frame
            if (!(slows > 0.0f))
                return;
            const Vector stream = Field<Vector>(m, *volume, u"ZoneVelocity");
            Vector force = (speed - stream) * (kInMetres * -slows * mass);
            const float most = Field<float>(m, *volume, u"MaxDampingForce"), square = MulAdd(force.y, force.y, MulAdd(force.x, force.x, force.z * force.z));
            if (square > most * most)
                force = force * (most / std::sqrt(square));
            if (std::fabs(force.x) > kAlmostNothing || std::fabs(force.y) > kAlmostNothing || std::fabs(force.z) > kAlmostNothing)
                world.Push(id, force * (kMetre * seconds)), world.Wake(id);
        };
        if (!HasBones(m, *c))
        {
            if (ScriptObject* const instance = Field<ScriptObject*>(m, *c, u"BodyInstance"))
                pull(*instance);
        }
        else if (ScriptObject* const all = Field<ScriptObject*>(m, *c, u"PhysicsAssetInstance"))
        {
            const ScriptArray& bodies = Field<ScriptArray>(m, *all, u"Bodies");
            for (int32_t i = 0; i < bodies.count; i++)
                if (ScriptObject* const instance = ObjectAt(bodies, i))
                    pull(*instance);
        }
    }

    // 82772A28
    void MoveWithBody(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        FollowBody(m, state, actor);
        if (!IsLeaving(m, actor))
            PullBody(m, state, actor, seconds);
    }
}

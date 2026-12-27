#include "teleport.h"
#include "ai_orders.h"
#include "character_parts.h"
#include "components.h"
#include "player_camera.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kRigidBody = 10;

        Rotator NearTurn(const Rotator& to, const Rotator& from) // 823438B8
        {
            const auto one = [](int32_t a, int32_t b) { return int32_t(int16_t(uint16_t(uint32_t(a) - uint32_t(b)))); };
            return { one(to.pitch, from.pitch), one(to.yaw, from.yaw), one(to.roll, from.roll) };
        }

        // The object of the first variable on a link with this title: the first link that has one of that kind
        ScriptObject* Linked(ScriptMachine& m, EngineState& state, ScriptObject& op, std::u16string_view title, const char16_t* kind)
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                if (Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(std::u16string(title)))
                    continue;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                ScriptObject* const variable = variables.count ? At(variables, 0) : nullptr;
                ScriptObject** const value = variable ? ObjectOf(m, state, *variable, 0) : nullptr;
                if (ScriptObject* found = value ? As(m, *value, kind) : nullptr)
                    return found;
            }
            return nullptr;
        }

        template <typename F> void EachComponent(ScriptMachine& m, ScriptObject& actor, const F& what)
        {
            const ScriptArray& all = Field<ScriptArray>(m, actor, u"Components");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* c = At(all, i))
                    what(*c);
        }

        // Function 732 of a character's mesh: 82BAE7C8
        void MeshTeleported(ScriptMachine& m, ScriptObject& mesh, const Vector& by, bool stops)
        {
            Field<bool>(m, mesh, u"bIsTeleport") = true;
            Field<float>(m, mesh, u"TargetMeshZLocation") = by.z + Field<float>(m, mesh, u"TargetMeshZLocation");
            Field<float>(m, mesh, u"MeshZLocation") = by.z + Field<float>(m, mesh, u"MeshZLocation");
            Vector& before = Field<Vector>(m, mesh, u"PreviousPawnLocation");
            before = before + by;
            // The stages of its animations, each inside the one before
            ScriptObject* tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"OurGameAnim.CustomAnimTree");
            const auto child = [&](ScriptObject& node, bool last) -> ScriptObject* {
                const ScriptArray& all = Field<ScriptArray>(m, node, u"Children");
                return all.count ? As(m, InList(m, node, u"Children", all, last ? all.count - 1 : 0).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode") : nullptr;
            };
            for (ScriptObject* stage = tree ? child(*tree, false) : nullptr; stage; stage = child(*stage, true))
            {
                ScriptObject* now = Field<ScriptObject*>(m, *stage, u"m_TransitionState");
                if (!now)
                    now = Field<ScriptObject*>(m, *stage, u"m_ActiveState");
                if (now && Is(m, *now, u"SHGame.AnimStateTrajectory"))
                    throw NotWritten("teleporting someone in the middle of an action");
                if (now && Is(m, *now, u"SHGame.AnimStateActionPoint"))
                    Persons::TeleportActionPoint(m, *now, stops);
            }
        }

        // 82C0ECE8: what has to know that an actor was somewhere else, and the same for what stands on it
        void Tell(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& by, const Rotator& turn, bool halt, bool stops)
        {
            if (halt)
                for (const char16_t* name : { u"Velocity", u"Acceleration", u"AngularVelocity" })
                    Field<Vector>(m, actor, name) = {};
            if (Is(m, actor, u"SHGame.SHPawn"))
            {
                if (ScriptObject* player = As(m, Field<ScriptObject*>(m, actor, u"Controller"), u"Engine.PlayerController"))
                    if (ScriptObject* camera = As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera"))
                        CameraTeleported(m, *camera, by, turn);
                if (ScriptObject* mesh = As(m, Field<ScriptObject*>(m, actor, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent"))
                    MeshTeleported(m, *mesh, by, stops);
                ScriptObject& request = MakeThought(m, state, u"SHGame.SHAIServiceRequestInput"); // 82BF7060
                Field<ScriptName>(m, request, u"m_ID") = m.NameFrom(u"Teleported");
                Field<std::u16string>(m, request, u"m_Detail").clear();
                Inside(m, request, u"m_ContextDependentVariable").Get<ScriptObject*>(u"Object") = nullptr;
                GiveOrder(m, actor, request);
            }
            if (Field<uint8_t>(m, actor, u"Physics") == kRigidBody)
                EachComponent(m, actor, [&](ScriptObject& c) {
                    if (Is(m, c, u"SHGame.SHAnimSkelMeshComponent")) // function 736: 82BB41F0
                        PutInPlace(m, state, c), LeadBones(m, state, c, true, true);
                    if (Is(m, c, u"Engine.SkeletalMeshComponent"))
                        CarryBodies(m, state, c, by, turn);
                });
            const ScriptArray& attached = Field<ScriptArray>(m, actor, u"Attached");
            for (int32_t i = 0; i < attached.count; i++)
                if (ScriptObject* other = At(attached, i))
                    Tell(m, state, *other, by, turn, halt, stops);
        }

        // 82B360A0 and 82B35FC8: and a pawn's mesh is there at once
        void MeshFollows(ScriptMachine& m, const EngineState& state, ScriptObject& actor)
        {
            if (ScriptObject* mesh = Is(m, actor, u"Engine.Pawn") ? As(m, Field<ScriptObject*>(m, actor, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr)
                PutInPlace(m, state, *mesh);
        }

        // 82C0EF40: the solid bodies that are in a volume go along with it
        void BringAlong(ScriptMachine& m, EngineState& state, ScriptObject& volume, const Vector& by, const Rotator& turn)
        {
            const Rotator was = Field<Rotator>(m, volume, u"Rotation");
            const Vector at = Field<Vector>(m, volume, u"Location");
            const auto sum = [](int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); };
            const Matrix way = Matrix::FromRotationAndOrigin(was, at).Inverse() *
                               Matrix::FromRotationAndOrigin({ sum(was.pitch, turn.pitch), sum(was.yaw, turn.yaw), sum(was.roll, turn.roll) }, at + by);
            const ScriptArray& touching = Field<ScriptArray>(m, volume, u"Touching");
            for (int32_t i = 0; i < touching.count; i++)
            {
                ScriptObject* const actor = At(touching, i);
                if (!actor || Field<uint8_t>(m, *actor, u"Physics") != kRigidBody)
                    continue;
                bool on_it = false; // what stands on the volume goes along anyway
                for (ScriptObject* base = actor; base && !on_it; base = Field<ScriptObject*>(m, *base, u"Base"))
                    on_it = base == &volume;
                if (on_it)
                    continue;
                const Matrix there = ActorToWorld(m, *actor) * way;
                PutAt(m, state, *actor, { there.m[3][0], there.m[3][1], there.m[3][2] });
                TurnAtOnce(m, state, *actor, there.ToRotator());
                EachComponent(m, *actor, [&](ScriptObject& c) {
                    if (Is(m, c, u"Engine.SkeletalMeshComponent"))
                        CarryBodies(m, state, c, by, turn);
                });
            }
        }

        // 82C0F928
        void Teleport(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& place, const Rotator& turned, bool halt, bool stops, ScriptObject* volume)
        {
            const Vector at = Field<Vector>(m, actor, u"Location"), by{ place.x - at.x, place.y - at.y, place.z - at.z };
            const Rotator turn = NearTurn(turned, Field<Rotator>(m, actor, u"Rotation"));
            if (volume)
                BringAlong(m, state, *volume, by, turn);
            PutAt(m, state, actor, place);
            TurnAtOnce(m, state, actor, turned);
            if (turn.pitch || turn.yaw || turn.roll)
            {
                const Matrix a = Matrix::FromRotationAndOrigin(turn, {});
                for (const char16_t* name : { u"Velocity", u"AngularVelocity", u"Acceleration" }) // as directions
                {
                    Vector& v = Field<Vector>(m, actor, name);
                    const auto one = [&](size_t i) { return MulAdd(a.m[0][i], v.x, MulAdd(a.m[2][i], v.z, a.m[1][i] * v.y)) + a.m[3][i] * 0.0f; };
                    v = { one(0), one(1), one(2) };
                }
            }
            Tell(m, state, actor, by, turn, halt, stops);
        }
    }

    Vector OnGround(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& place, float down)
    {
        ScriptObject* const shape = Field<ScriptObject*>(m, person, u"CylinderComponent");
        if (!shape)
            return place;
        const float radius = Field<float>(m, *shape, u"CollisionRadius");
        const Vector start{ place.x, place.y, place.z + 50.0f }, end{ place.x, place.y, place.z - (-down >= 0.0f ? 0.0f : down) };
        bool &collides = Field<bool>(m, person, u"bCollideActors"), &in_world = Field<bool>(m, person, u"bCollideWorld");
        const bool before = collides, before_in_world = in_world;
        collides = in_world = true;
        constexpr uint32_t kGround = 8351;
        Vector at = place;
        try
        {
            const std::vector<LineHit> hits = WorldHits(m, state, &person, start, end, { radius, radius, 0.0f }, kGround);
            const auto hit = std::ranges::find_if(hits, [&](const LineHit& one) { return !one.actor || Stops(m, person, *one.actor, one.component); }); // 82C217D0
            if (hit != hits.end() && hit->time < 1.0f)
                at = { (end.x - start.x) * hit->time + start.x, (end.y - start.y) * hit->time + start.y, (end.z - start.z) * hit->time + start.z };
        }
        catch (...)
        {
            collides = before, in_world = before_in_world;
            throw;
        }
        collides = before, in_world = before_in_world;
        return at;
    }

    void TurnAtOnce(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Rotator& to)
    {
        MoveActor(m, state, actor, {}, to);
        MeshFollows(m, state, actor);
    }

    void PutAt(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& place)
    {
        PutActor(m, state, actor, place, true, true); // 82B360A0: li r7,1 / li r8,1. Whatever is there, and with what it stands on.
        MeshFollows(m, state, actor);
    }

    void TeleportActors(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (Links(m, op, u"InputLinks").count <= 0 || !HasImpulse(m, op, 0))
            return;
        const auto flag = [&](const char16_t* name) { return Field<bool>(m, op, name); };
        const Matrix own = Matrix::FromRotationAndOrigin(Field<Rotator>(m, op, u"Rotation"), Field<Vector>(m, op, u"Translation"));
        ScriptObject* const destination = Linked(m, state, op, u"Destination", u"Engine.Actor");
        ScriptObject* const volume = Linked(m, state, op, u"CheckVolume", u"Engine.Volume");
        const ScriptArray& links = Links(m, op, u"VariableLinks");
        for (int32_t i = 0; i < links.count; i++)
        {
            const Members link = InList(m, op, u"VariableLinks", links, i);
            if (Folded(link.Get<std::u16string>(u"LinkDesc")) != u"target")
                continue;
            const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
            for (int32_t k = 0; k < variables.count; k++)
            {
                ScriptObject** const value = At(variables, k) ? ObjectOf(m, state, *At(variables, k), 0) : nullptr;
                ScriptObject* actor = value ? As(m, *value, u"Engine.Actor") : nullptr;
                if (actor && Is(m, *actor, u"Engine.Controller"))
                    actor = Field<ScriptObject*>(m, *actor, u"Pawn");
                if (!actor)
                    continue;
                const bool relative = flag(u"bRelativeTransformation");
                ScriptObject* const from = destination ? destination : relative ? actor : nullptr;
                const Matrix there = !from ? own : relative ? own * ActorToWorld(m, *from) : ActorToWorld(m, *from);
                Vector place{ there.m[3][0], there.m[3][1], there.m[3][2] };
                if (flag(u"bSnapToTerrain") && Is(m, *actor, u"Engine.Pawn"))
                {
                    ScriptObject* const shape = Field<ScriptObject*>(m, *actor, u"CylinderComponent");
                    if (!shape)
                        throw ScriptError("a person without a shape on the ground");
                    place = OnGround(m, state, *actor, place, 200.0f);
                    place.z += Field<float>(m, *shape, u"CollisionHeight") + 0x1.133334p+1f;
                }
                Teleport(m, state, *actor, place, flag(u"bUpdateRotation") ? there.ToRotator() : Field<Rotator>(m, *actor, u"Rotation"), flag(u"bZeroVelocity"), flag(u"bStopActionPointAnimation"), volume);
            }
        }
        if (flag(u"bForceGC"))
            state.clear_up = true;
    }
}

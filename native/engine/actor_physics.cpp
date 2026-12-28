// How an actor moves by itself, and the actor that it stands on or is fastened to.

#include "components.h"
#include "poses.h"
#include "world_checks.h"
#include "solid_bodies.h"

namespace Native
{
    namespace
    {
        enum Physics : uint8_t
        {
            kNone = 0,
            kWalking = 1,
            kRotating = 5,
            kInterpolating = 7,
            kSpider = 8,
            kRigidBody = 10,
        };

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
    }

    // Function 300 of an actor: 8268A130, and for the marks of the ways 82673D08, 82674070
    void FindBase(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (Is(m, actor, u"Engine.NavigationPoint") && !Is(m, actor, u"SHGame.SHNavigationPointDoor") && !Is(m, actor, u"Engine.DoorMarker"))
        {
            ScriptObject* world = state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0];
            if (world && Field<bool>(m, *world, u"bBegunPlay"))
                return;
        }
        if (Is(m, actor, u"Engine.NavigationPoint"))
            throw NotWritten("what a mark of the ways stands on");
        Vector at = Field<Vector>(m, actor, u"Location");
        if (ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent"))
        {
            const Vector by = Field<Vector>(m, *c, u"Translation");
            at = { at.x + by.x, at.y + by.y, at.z + by.z };
        }
        const LineHit hit = WorldLine(m, state, &actor, at, { at.x, at.y, at.z - 8.0f }, ActorExtent(m, actor), 0x20DF);
        if (hit.actor != Field<ScriptObject*>(m, actor, u"Base"))
            SetBase(m, state, actor, hit.actor, hit.normal, nullptr, {}, true);
    }

    namespace
    {
    }

    // 8268A2E0, 8268AA88, 8275AB10
    void SetPhysics(ScriptMachine& m, EngineState& state, ScriptObject& actor, uint8_t to, ScriptObject* floor, const Vector& normal)
    {
        uint8_t& physics = Field<uint8_t>(m, actor, u"Physics");
        const uint8_t before = physics;
        if (Is(m, actor, u"Engine.ApexDestructibleActor")) // 82A0BD40
            return;
        if (Is(m, actor, u"Engine.SVehicle") && to != kRigidBody && to != kNone && to != kInterpolating)
            return;
        if (Is(m, actor, u"Engine.Pawn") && before != kWalking && to == kWalking)
            Field<bool>(m, actor, u"bForceFloorCheck") = true;
        if (before == to)
            return;
        physics = to;
        if (to == kNone || to == kWalking || to == kRotating || to == kSpider)
        {
            if (!floor || Ignores(m, *floor, actor))
                FindBase(m, state, actor);
            else if (Field<ScriptObject*>(m, actor, u"Base") != floor)
                SetBase(m, state, actor, floor, normal, nullptr, {}, true);
        }
        else if (to != kInterpolating && Field<ScriptObject*>(m, actor, u"Base"))
            SetBase(m, state, actor, nullptr, { 0.0f, 0.0f, 1.0f }, nullptr, {}, true);
        if (physics == kNone || physics == kRotating)
            Field<Vector>(m, actor, u"Velocity") = Field<Vector>(m, actor, u"Acceleration") = {};
        if (ScriptObject* volume = Field<ScriptObject*>(m, actor, u"PhysicsVolume"))
            m.Event(*volume, u"PhysicsChangedFor", &actor);
        // Its solid body moves with the actor, or the actor with it.
        if (physics == kRigidBody || before == kRigidBody)
            if (ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent"))
            {
                HoldBody(m, state, *c, physics != kRigidBody);
                if (physics == kRigidBody)
                    WakeBodies(m, state, *c);
            }
    }

    namespace
    {
        void RemoveAttached(ScriptMachine& m, ScriptObject& base, const ScriptObject* actor)
        {
            ScriptArray& list = Field<ScriptArray>(m, base, u"Attached");
            for (int32_t i = list.count; i-- > 0;)
                if (reinterpret_cast<ScriptObject**>(list.data)[i] == actor)
                    RemoveFromArray(ElementOf(m, base, u"Attached"), list, i, 1);
        }
    }

    // The actor goes along with a bone or a named point of a mesh, if that has it.
    static bool StandOnBone(ScriptMachine& m, const EngineState& state, ScriptObject& actor, ScriptObject& mesh, ScriptName name)
    {
        ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        ScriptObject* const socket = SocketNamed(m, shape, m.World().Names().Text(name).c_str());
        if (socket)
            name = Field<ScriptName>(m, *socket, u"BoneName");
        const bool follows_another = Field<ScriptObject*>(m, mesh, u"ParentAnimComponent");
        const int32_t bone = shape && !(name == ScriptName{}) && !follows_another ? BoneNamed(state, shape, name) : -1;
        if (bone == -1 || !Field<bool>(m, mesh, u"bAttached") || !Field<ScriptObject*>(m, mesh, u"Owner"))
            return false;
        if (socket)
        {
            Field<Vector>(m, actor, u"RelativeLocation") = Field<Vector>(m, *socket, u"RelativeLocation");
            Field<Rotator>(m, actor, u"RelativeRotation") = Field<Rotator>(m, *socket, u"RelativeRotation");
        }
        else
        {
            Matrix at = BoneInWorld(m, mesh, bone);
            at.NormalizeAxes();
            const Matrix relative = Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), Field<Vector>(m, actor, u"Location")) * at.Inverse();
            Field<Vector>(m, actor, u"RelativeLocation") = { relative.m[3][0], relative.m[3][1], relative.m[3][2] };
            Field<Rotator>(m, actor, u"RelativeRotation") = relative.ToRotator();
        }
        Field<ScriptObject*>(m, actor, u"BaseSkelComponent") = &mesh;
        Field<ScriptName>(m, actor, u"BaseBoneName") = name;
        return true;
    }

    // 824A80E8, 824A8CB0, 82744838
    void TurnRelative(ScriptMachine& m, ScriptObject& actor, ScriptObject& base)
    {
        const Matrix turned = Matrix::FromRotationAndOrigin(Field<Rotator>(m, base, u"Rotation"), {}).Transposed();
        Field<Rotator>(m, actor, u"RelativeRotation") = (Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), {}) * turned).ToRotator();
    }

    void SetBase(ScriptMachine& m, const EngineState& state, ScriptObject& actor, ScriptObject* base, const Vector& floor, ScriptObject* bones, ScriptName bone, bool notify)
    {
        if (Is(m, actor, u"Engine.ProcBuilding")) // 82453938
            throw NotWritten("the base of a building");
        if (Is(m, actor, u"Engine.Pawn"))
            Field<Vector>(m, actor, u"Floor") = floor;
        if (Is(m, actor, u"Engine.StaticMeshActor") || Is(m, actor, u"Engine.InteractiveFoliageActor") || Is(m, actor, u"Engine.ProcBuilding_SimpleLODActor"))
            if (ScriptObject* mesh = Field<ScriptObject*>(m, actor, u"StaticMeshComponent"); !mesh || Field<ScriptObject*>(m, *mesh, u"ReplacementPrimitive"))
                throw NotWritten("the base of an actor with a stand-in");

        for (ScriptObject* o = base; o; o = Field<ScriptObject*>(m, *o, u"Base"))
            if (o == &actor)
                return;
        const auto fixed = [&](ScriptObject& o) { return Field<bool>(m, o, u"bStatic") || !Field<bool>(m, o, u"bMovable"); };
        if (base && fixed(actor) && (!fixed(*base) || Field<bool>(m, *base, u"bDeleteMe")))
            return;
        if (bones && Field<ScriptObject*>(m, *bones, u"Owner") != base)
            return;
        ScriptObject*& current = Field<ScriptObject*>(m, actor, u"Base");
        if (base == current && Field<ScriptObject*>(m, actor, u"BaseSkelComponent") == bones && Field<ScriptName>(m, actor, u"BaseBoneName") == bone)
            return;

        if (current && !Field<bool>(m, *current, u"bWorldGeometry"))
        {
            RemoveAttached(m, *current, &actor);
            m.Event(*current, u"Detach", &actor);
        }
        current = base;
        Field<ScriptObject*>(m, actor, u"BaseSkelComponent") = nullptr;
        Field<ScriptName>(m, actor, u"BaseBoneName") = {};
        if (base && !Field<bool>(m, *base, u"bWorldGeometry"))
        {
            constexpr uint8_t kSimulated = 1, kInCharge = 3; // whether this machine decides about it
            const uint8_t role = Field<uint8_t>(m, actor, u"Role");
            const bool fast = Field<bool>(m, actor, u"bHardAttach"); // it turns with the base, and not only its way
            const Vector at = Field<Vector>(m, actor, u"Location"), from = Field<Vector>(m, *base, u"Location");
            if (!fast || role == kInCharge)
            {
                Field<Vector>(m, actor, u"RelativeLocation") = { at.x - from.x, at.y - from.y, at.z - from.z };
                TurnRelative(m, actor, *base);
            }
            const bool on_bone = bones && StandOnBone(m, state, actor, *bones, bone);
            if (!on_bone && fast && role != kSimulated)
            {
                const Matrix back = Matrix::FromRotationAndOrigin({}, { -from.x, -from.y, -from.z }) * TurnBack(Field<Rotator>(m, *base, u"Rotation"));
                const Matrix relative = Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), at) * back;
                Field<Vector>(m, actor, u"RelativeLocation") = { relative.m[3][0], relative.m[3][1], relative.m[3][2] };
                Field<Rotator>(m, actor, u"RelativeRotation") = relative.ToRotator();
            }
        }
        if (current && !Field<bool>(m, *current, u"bWorldGeometry"))
        {
            ScriptArray& list = Field<ScriptArray>(m, *current, u"Attached");
            InsertInArray(ElementOf(m, *current, u"Attached"), list, list.count, 1);
            reinterpret_cast<ScriptObject**>(list.data)[list.count - 1] = &actor;
            m.Event(*current, u"Attach", &actor);
        }
        if (notify)
            m.Event(actor, u"BaseChange");
    }

    void RegisterPhysics(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.SetPhysics", [&state](NativeCall& call) { SetPhysics(call.machine, state, *call.self, call.Get<uint8_t>(0)); }); // 82689910
        machine.Register(u"Engine.Actor.SetNetUpdateTime", [](NativeCall& call) { Field<float>(call.machine, *call.self, u"NetUpdateTime") = call.Get<float>(0); }); // 825AF038
        machine.Register(u"Engine.FluidSurfaceComponent.ApplyForce", [&state](NativeCall& call) { // 828F17D0 keeps it for the waves, which are not written yet
            state.water_pushes.push_back({ call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<bool>(3) });
        });
        machine.Register(u"Engine.Actor.SetBase", [&state](NativeCall& call) { // 826BEAB8
            SetBase(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get(1, Vector{ 0.0f, 0.0f, 1.0f }), call.Get<ScriptObject*>(2), call.Get<ScriptName>(3), true);
        });
    }
}

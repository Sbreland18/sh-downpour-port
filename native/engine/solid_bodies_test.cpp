// The solid bodies of things on small packages made here (no game data): which are made and of what, how they follow their components, and
// that nothing is left of them. The comparison with the original is native/parity/script_test.cpp.

#include "solid_bodies.h"
#include "test_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const auto with = [&](std::vector<Member> all, std::initializer_list<const char*> flags, std::initializer_list<const char*> reals = {}, std::initializer_list<const char*> ones = {}) {
            for (const char* n : flags)
                all.push_back(Flag(n));
            for (const char* n : reals)
                all.push_back(Real(n));
            for (const char* n : ones)
                all.push_back(One(n, root));
            return all;
        };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", plane), Of("Translation", place), Real("Scale") }), number = t.Structure("QWord", { Whole("A"), Whole("B") }), pointer = t.Structure("Pointer", { Whole("Dummy") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", number) }, root);

        const int32_t sphere = t.Structure("KSphereElem", { Of("TM", matrix), Real("Radius"), Flag("bNoRBCollision") }), box = t.Structure("KBoxElem", { Of("TM", matrix), Real("X"), Real("Y"), Real("Z"), Flag("bNoRBCollision") });
        const int32_t capsule = t.Structure("KSphylElem", { Of("TM", matrix), Real("Radius"), Real("Length"), Flag("bNoRBCollision") }), hull = t.Structure("KConvexElem", { t.List("VertexData", "StructProperty", place) });
        const int32_t geometry = t.Structure("KAggregateGeom", { t.List("SphereElems", "StructProperty", sphere), t.List("BoxElems", "StructProperty", box), t.List("SphylElems", "StructProperty", capsule), t.List("ConvexElems", "StructProperty", hull) });
        const int32_t channels = t.Structure("RBCollisionChannelContainer", { Flag("Default"), Flag("Nothing"), Flag("Pawn"), Flag("Vehicle") });

        const int32_t actor = t.Class("Actor", root, with({ Of("DrawScale3D", place), Of("Velocity", place), t.Things("Components"), Byte("Physics") }, { "bStatic", "bMovable", "bDeleteMe" }, { "DrawScale" }, { "Owner", "CollisionComponent" }));
        t.Class("Pawn", actor, with({}, { "bPushesRigidBodies" }, { "MaxStepHeight", "RBPushRadius" }, { "Mesh", "PhysicsPushBody" }));
        t.Class("PhysicsVolume", actor, { Flag("bWaterVolume") }), t.Class("Terrain", actor, { t.Things("TerrainComponents"), t.Things("DecoLayers") });

        const int32_t primitive = t.Class("PrimitiveComponent", t.Class("ActorComponent", root, { One("Owner", root), Flag("bAttached") }),
                                          with({ Of("LocalToWorld", matrix), Of("Scale3D", place), Of("RBCollideWithChannels", channels), Byte("RBChannel") }, { "AbsoluteScale", "BlockRigidBody", "bDisableAllRigidBody" }, { "Scale" }, { "PhysMaterialOverride", "BodyInstance" }));
        const int32_t still = t.Class("StaticMeshComponent", primitive, { One("StaticMesh", root) });
        t.Class("InstancedStaticMeshComponent", still, {}), t.Class("TerrainComponent", primitive, {}), t.Class("PhysXDestructibleComponent", primitive, {});
        t.Class("CylinderComponent", primitive, { Real("CollisionRadius"), Real("CollisionHeight") }), t.Class("BrushComponent", primitive, { One("Brush", root), Of("BrushAggGeom", geometry), Flag("bFluidDrain") });
        const int32_t hangs = t.Structure("Attachment", { One("Component", root) });
        t.Class("SkeletalMeshComponent", primitive, with({ t.List("SpaceBases", "StructProperty", atom), t.List("ParentBoneMap", "IntProperty"), t.List("Attachments", "StructProperty", hangs), Whole("bUseSingleBodyPhysics") },
                                                         { "bSkelCompFixed", "bHasPhysicsAssetInstance", "bEnableClothSimulation", "bEnableFullAnimWeightBodies", "bNotUpdatingKinematicDueToDistance" }, { "PhysicsWeight" },
                                                         { "SkeletalMesh", "PhysicsAsset", "PhysicsAssetInstance", "ParentAnimComponent" }));
        t.Class("StaticMesh", root, {}), t.Class("SkeletalMesh", root, {}), t.Class("Model", root, {}), t.Class("World", root, {}), t.Class("GameEngine", root, { One("DefaultPhysMaterial", root) });

        t.Class("RB_BodySetup", root, with({ Of("COMNudge", place), Of("AggGeom", geometry), Named("BoneName") }, { "bFixed", "bNoCollision", "bAlwaysFullAnimWeight", "bEnableContinuousCollisionDetection" }, { "MassScale" }, { "PhysMaterial" }));
        t.Class("PhysicalMaterial", root, with({}, {}, { "Friction", "Restitution", "Density", "LinearDamping", "AngularDamping" }));
        t.Class("RB_BodyInstance", root,
                with({ Whole("BodyIndex"), Whole("SceneIndex"), Of("Velocity", place), Of("PreviousVelocity", place), Of("BodyData", pointer), Of("BoneSpring", pointer), Of("BoneSpringKinActor", pointer) },
                     { "bEnableCollisionResponse", "bPushBody", "bForceUnfixed", "bEnableBoneSpringLinear", "bEnableBoneSpringAngular", "bInstanceAlwaysFullAnimWeight" }, { "ContactReportForceThreshold", "InstanceMassScale", "InstanceDampingScale" },
                     { "OwnerComponent", "PhysMaterialOverride" }));
        t.Class("RB_ConstraintInstance", root, with({ Whole("ConstraintIndex"), Whole("SceneIndex"), Of("ConstraintData", pointer), Of("DummyKinActor", pointer) }, { "bTerminated" }, {}, { "Owner", "OwnerComponent" }));
        t.Class("RB_ConstraintSetup", root, { Named("ConstraintBone1"), Named("ConstraintBone2") });
        t.Class("PhysicsAssetInstance", root, with({ t.Things("Bodies"), t.Things("Constraints"), Whole("RootBodyIndex") }, { "bInitBodies" },
                                                   { "LinearSpringScale", "LinearDampingScale", "LinearForceLimitScale", "AngularSpringScale", "AngularDampingScale", "AngularForceLimitScale" }, { "Owner" }));
        t.Class("PhysicsAsset", root, { t.Things("BodySetup"), t.Things("ConstraintSetup"), One("DefaultInstance", root) });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("SHPawn", m.Import("Engine", "Pawn"), {}), t.Class("SHAnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), { Flag("bPhysicsAssetFixed") });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(list(o, n).data));
        };
        const auto one_of = [&](ScriptObject& o, const char16_t* n, int32_t i) { return reinterpret_cast<ScriptObject**>(list(o, n).data)[i]; };
        const auto more = [&](const Members& of, const char16_t* n) {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            return of.InList(n, all.count - 1);
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto place = [](const Vector& where, const Rotator& turn = {}) { return Matrix::FromRotationAndOrigin(turn, where); };
        const auto actor = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& o = make(kind);
            real(o, u"DrawScale") = 1, at(o, u"DrawScale3D") = { 1, 1, 1 }, yes(o, u"bMovable") = true;
            return o;
        };
        const auto component = [&](const char16_t* kind, ScriptObject& owner, const Vector& where) -> ScriptObject& {
            ScriptObject& o = make(kind);
            real(o, u"Scale") = 1, at(o, u"Scale3D") = { 1, 1, 1 }, in(o, u"Owner") = &owner, yes(o, u"bAttached") = yes(o, u"BlockRigidBody") = true;
            Field<Matrix>(machine, o, u"LocalToWorld") = place(where);
            Inside(machine, o, u"RBCollideWithChannels").Get<bool>(u"Default") = true;
            put(owner, u"Components", { &o });
            return o;
        };
        const auto setup = [&](float size) -> ScriptObject& { // a box
            ScriptObject& o = make(u"Engine.RB_BodySetup");
            real(o, u"MassScale") = 1;
            const Members box = more(Inside(machine, o, u"AggGeom"), u"BoxElems");
            box.Get<Matrix>(u"TM") = place({ 0, 0, 5 }), box.Get<float>(u"X") = box.Get<float>(u"Y") = box.Get<float>(u"Z") = size;
            return o;
        };
        const auto refused = [](const std::function<void()>& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        const auto id = [&](ScriptObject& o, const char16_t* n = u"BodyInstance") { return in(o, n) ? BodyOf(machine, state, in(o, n)) : 0; };
        const auto solid = [&]() -> SolidWorld& { return state.solid->world; };
        const auto near = [&](const Matrix& m, const Vector& b) { return std::fabs(m.m[3][0] - b.x) + std::fabs(m.m[3][1] - b.y) + std::fabs(m.m[3][2] - b.z) < 0.05f; };
        const auto is_at = [&](SolidWorld::Id of, const Vector& b) { return near(solid().PlaceOf(of), b); };
        const auto led_to = [&](SolidWorld::Id of, const Vector& b) {
            const std::optional<Matrix> goal = solid().GoalOf(of);
            return goal && near(*goal, b);
        };
        const auto to = [&](ScriptObject& c, const Vector& where) { Field<Matrix>(machine, c, u"LocalToWorld") = place(where); };

        const auto pushes = [&](const Vector& where) { // whether something that is put there has to go
            SolidBody ball;
            ball.shape.balls.push_back({ {}, 5 }), ball.place = place(where), ball.kind = SolidBody::Kind::Free, ball.is = ball.meets = ~0u;
            const SolidWorld::Id it = *solid().Add(ball);
            for (int i = 0; i < 10; i++)
                solid().Step(1.0f / 60, 1.0f / 60, 4);
            const bool gone = !is_at(it, where);
            solid().Remove(it);
            return gone;
        };

        ScriptObject &engine = make(u"Engine.GameEngine"), &usual = make(u"Engine.PhysicalMaterial"), &heavy = make(u"Engine.PhysicalMaterial"), &scene = make(u"Engine.World");
        real(usual, u"Density") = 1, real(heavy, u"Density") = 16, real(usual, u"Friction") = real(heavy, u"Friction") = 0.7f;
        in(engine, u"DefaultPhysMaterial") = &usual, state.engine = &engine, state.world = &scene, state.solid_scene = 3;

        // A crate made of one box
        ScriptObject &crate = actor(u"Engine.Actor"), &wood = component(u"Engine.StaticMeshComponent", crate, { 100, 0, 0 }), &shape = make(u"Engine.StaticMesh"), &box = setup(97.5f);
        in(wood, u"StaticMesh") = &shape, byte(wood, u"RBChannel") = 3;
        MeshShape& facts = state.meshes[&shape];
        facts.bodies = &box, facts.simple_for_solids = true;
        MakeBodies(machine, state, crate);
        Expect(!in(wood, u"BodyInstance") && !state.solid, "nothing without a world of solid bodies");
        state.bodies = true;
        ScriptObject& pattern = *machine.DefaultObject(world.Refer(program.Find(u"Engine.RB_BodyInstance").package, program.Find(u"Engine.RB_BodyInstance").object));
        yes(pattern, u"bEnableCollisionResponse") = true, real(pattern, u"InstanceMassScale") = 1;
        MakeBodies(machine, state, crate);
        const SolidWorld::Id first = id(wood);
        ScriptObject* const body = in(wood, u"BodyInstance");
        Expect(first && solid().Count() == 1 && in(*body, u"OwnerComponent") == &wood && whole(*body, u"SceneIndex") == 3 && !solid().IsStill(first) && !solid().IsFree(first) && !solid().IsAwake(first), "a body that the game leads");
        Expect(is_at(first, { 100, 0, 0 }) && solid().KindOf(first) == std::pair(1u << 28, 1u << 31) && solid().IsSolid(first) && std::fabs(solid().MassOf(first) - std::pow(8.0f, 0.75f)) < 0.05f, "where it is, whom it meets and what it weighs");
        Expect(in(*body, u"Outer") == &scene && pushes({ 130, 0, 5 }), "it belongs to the world, and nothing else can be where it is");
        MakeBodies(machine, state, crate);
        Expect(solid().Count() == 1 && in(wood, u"BodyInstance") == body, "only once");
        to(wood, { 130, 0, 0 }), LeadBody(machine, state, wood);
        Expect(is_at(first, { 100, 0, 0 }) && led_to(first, { 130, 0, 0 }), "it is led to where its component goes");
        solid().Step(0.02f, 0.02f, 4);
        LeadBody(machine, state, wood);
        Expect(is_at(first, { 130, 0, 0 }) && !solid().GoalOf(first), "and is there after the next step");
        HoldBody(machine, state, wood, false), to(wood, { 160, 0, 0 }), LeadBody(machine, state, wood);
        const bool alone = solid().IsFree(first) && is_at(first, { 130, 0, 0 }) && !solid().GoalOf(first);
        WakeBodies(machine, state, wood);
        Expect(alone && solid().IsAwake(first), "a free one goes its own way");
        yes(*body, u"bForceUnfixed") = true, HoldBody(machine, state, wood, true);
        const bool still_free = solid().IsFree(first);
        yes(*body, u"bForceUnfixed") = false, HoldBody(machine, state, wood, true);
        Expect(still_free && !solid().IsFree(first), "until it is held, unless it must be free");
        SetBlockBodies(machine, state, wood, false);
        const bool passed = !solid().IsSolid(first) && !yes(wood, u"BlockRigidBody");
        SetBlockBodies(machine, state, wood, true);
        const bool blocks = solid().IsSolid(first);
        yes(box, u"bNoCollision") = true, SetBlockBodies(machine, state, wood, true);
        Expect(passed && blocks && !solid().IsSolid(first), "whether it blocks");
        yes(box, u"bNoCollision") = false, byte(wood, u"RBChannel") = 1, Inside(machine, wood, u"RBCollideWithChannels").Get<bool>(u"Pawn") = true;
        RenewBodyKind(machine, state, wood);
        Expect(solid().KindOf(first) == std::pair(1u << 30, 1u << 31 | 1u << 29), "another kind");
        byte(wood, u"RBChannel") = 81, RenewBodyKind(machine, state, wood);
        const uint32_t odd = solid().KindOf(first).first;
        byte(wood, u"RBChannel") = 32, RenewBodyKind(machine, state, wood);
        Expect(odd == 0x4000 && solid().KindOf(first).first == 0, "kinds that do not exist");
        byte(wood, u"RBChannel") = 1, RenewBodyKind(machine, state, wood);
        real(*body, u"InstanceMassScale") = 2;
        EndBodies(machine, state, crate);
        Expect(solid().Count() == 0 && !in(wood, u"BodyInstance") && state.spare_bodies == std::vector{ body } && !in(*body, u"OwnerComponent") && !BodyOf(machine, state, body), "it is gone, and its object waits for another use");
        in(box, u"PhysMaterial") = &heavy, byte(crate, u"Physics") = 10, at(crate, u"Velocity") = { 0, 7, 0 }, in(crate, u"CollisionComponent") = &wood;
        real(crate, u"DrawScale") = 2, Field<Matrix>(machine, wood, u"LocalToWorld").m[0][0] = Field<Matrix>(machine, wood, u"LocalToWorld").m[1][1] = Field<Matrix>(machine, wood, u"LocalToWorld").m[2][2] = 2;
        MakeBodies(machine, state, crate);
        const SolidWorld::Id second = id(wood);
        const float weight = 2 * std::pow(16.0f * std::pow(3.95f, 3.0f), 0.75f);
        Expect(second && in(wood, u"BodyInstance") == body && state.spare_bodies.empty() && solid().IsFree(second) && solid().IsAwake(second) && solid().VelocityOf(second).y == 7.0f && at(*body, u"Velocity").y == 7.0f && std::fabs(solid().MassOf(second) - weight) < weight * 0.01f,
               "used again: a larger one of something heavy that falls, with the speed of its actor");
        Vector scale;
        Expect(WithoutScale(machine, wood, scale).m[1][1] == 1.0f && scale.x == 2.0f && scale.z == 2.0f, "its size is that of the shape");
        EndBodies(machine, state, crate);
        in(crate, u"CollisionComponent") = nullptr, MakeBodies(machine, state, crate);
        Expect(!in(wood, u"BodyInstance"), "only its main component falls");
        byte(crate, u"Physics") = 0, yes(crate, u"bMovable") = false, at(crate, u"Velocity") = {}, MakeBodies(machine, state, crate);
        to(wood, { 500, 0, 0 }), LeadBody(machine, state, wood), HoldBody(machine, state, wood, false);
        Expect(solid().IsStill(id(wood)) && !solid().GoalOf(id(wood)), "what never moves is not led");
        EndBodies(machine, state, crate);
        for (const char16_t* flag : { u"bDisableAllRigidBody", u"bAttached" })
        {
            yes(wood, flag) = !yes(wood, flag), MakeBodies(machine, state, crate);
            Expect(!in(wood, u"BodyInstance"), "none for what has none, or is not in the world");
            yes(wood, flag) = !yes(wood, flag);
        }
        yes(crate, u"bDeleteMe") = true, MakeBodies(machine, state, crate);
        Expect(!in(wood, u"BodyInstance"), "nor for what goes away");
        yes(crate, u"bDeleteMe") = false, yes(crate, u"bMovable") = true, real(crate, u"DrawScale") = 1, to(wood, {});

        // The other shapes, without those that solid bodies ignore; one that is not scaled evenly has its hulls only
        const Members parts = Inside(machine, box, u"AggGeom");
        parts.InList(u"BoxElems", 0).Get<bool>(u"bNoRBCollision") = true;
        MakeBodies(machine, state, crate);
        Expect(in(wood, u"BodyInstance") && !id(wood), "a body of nothing is none");
        EndBodies(machine, state, crate);
        in(box, u"PhysMaterial") = nullptr, facts.bodies = &box;
        const auto mass = [&] {
            MakeBodies(machine, state, crate);
            const SolidWorld::Id of = id(wood);
            const float r = of ? std::pow(solid().MassOf(of), 4.0f / 3.0f) : 0.0f; // the volume
            EndBodies(machine, state, crate);
            return r;
        };
        const Members ball = more(parts, u"SphereElems");
        real(*state.spare_bodies.back(), u"InstanceMassScale") = 1;
        ball.Get<Matrix>(u"TM") = place({}), ball.Get<float>(u"Radius") = 48.75f;
        const float round = mass();
        ball.Get<bool>(u"bNoRBCollision") = true;
        const Members capsule = more(parts, u"SphylElems");
        capsule.Get<Matrix>(u"TM") = place({}), capsule.Get<float>(u"Radius") = 48.75f, capsule.Get<float>(u"Length") = 50;
        const float longer = mass();
        const float pi = 3.14159265f;
        Expect(std::fabs(round - pi * 4 / 3) < 0.05f && std::fabs(longer - pi * 7 / 3) < 0.08f, "balls and capsules");
        const Members hull = more(parts, u"ConvexElems");
        ResizeArray(hull.ElementOf(u"VertexData"), hull.Get<ScriptArray>(u"VertexData"), 8);
        for (int32_t i = 0; i < 8; i++)
            reinterpret_cast<Vector*>(hull.Get<ScriptArray>(u"VertexData").data)[i] = { i & 1 ? 48.75f : -48.75f, i & 2 ? 48.75f : -48.75f, i & 4 ? 48.75f : -48.75f };
        at(crate, u"DrawScale3D") = { 1, 1, 2 };
        Expect(std::fabs(mass() - 2 * 2 * 3.95f) < 0.15f, "a hull is scaled each way for itself");
        yes(wood, u"AbsoluteScale") = true, capsule.Get<bool>(u"bNoRBCollision") = true;
        Expect(std::fabs(mass() - 8) < 0.1f, "or without its actor's scale");
        yes(wood, u"AbsoluteScale") = false, at(crate, u"DrawScale3D") = {};
        Expect(mass() == 0.0f, "and nothing is made without a size");
        at(crate, u"DrawScale3D") = { 1, 1, 1 };

        // A mesh's own triangles: never free, and turned over by a mirror
        facts.simple_for_solids = false;
        MakeBodies(machine, state, crate);
        Expect(!in(wood, u"BodyInstance") && state.spare_bodies.size() == 1, "no triangles, no body");
        facts.points = { { -50, -50, 0 }, { 50, -50, 0 }, { 50, 50, 0 }, { -50, 50, 0 } };
        facts.triangles.resize(2);
        facts.triangles[0].corners = { 0, 2, 1 }, facts.triangles[1].corners = { 0, 3, 2 };
        const auto holds = [&](float from) { // whether something that falls there stays above
            SolidBody drop;
            drop.shape.balls.push_back({ {}, 10 }), drop.place = place({ 10, 5, from }), drop.kind = SolidBody::Kind::Free, drop.is = drop.meets = ~0u;
            const SolidWorld::Id it = *solid().Add(drop);
            solid().SetGravity({ 0, 0, from > 0 ? -520.0f : 520.0f });
            for (int i = 0; i < 60; i++)
                solid().Step(1.0f / 60, 1.0f / 60, 4);
            const float z = solid().PlaceOf(it).m[3][2];
            solid().Remove(it), solid().SetGravity({});
            return (z > 0) == (from > 0);
        };
        MakeBodies(machine, state, crate);
        Expect(solid().IsStill(id(wood)) && holds(30) && !holds(-30), "a mesh's triangles, from one side");
        EndBodies(machine, state, crate);
        at(crate, u"DrawScale3D").x = -1, Field<Matrix>(machine, wood, u"LocalToWorld").m[0][0] = -1;
        MakeBodies(machine, state, crate);
        Expect(holds(30) && !holds(-30), "also when it is mirrored");
        EndBodies(machine, state, crate);
        at(crate, u"DrawScale3D").x = 1, to(wood, {});
        MakeBody(machine, state, wood, false);
        const bool free_mesh = in(wood, u"BodyInstance");
        yes(crate, u"bStatic") = true, yes(wood, u"BlockRigidBody") = false, MakeBodies(machine, state, crate);
        Expect(!free_mesh && !in(wood, u"BodyInstance"), "triangles do not fall, and scenery that blocks nothing has none");
        yes(crate, u"bStatic") = false, yes(wood, u"BlockRigidBody") = true, in(wood, u"StaticMesh") = nullptr, MakeBodies(machine, state, crate);
        Expect(!in(wood, u"BodyInstance"), "a component without a mesh");
        in(wood, u"StaticMesh") = &make(u"Engine.StaticMesh");
        Expect(refused([&] { MakeBodies(machine, state, crate); }), "a mesh that nobody knows");
        in(wood, u"StaticMesh") = &shape;

        // Brushes
        {
            ScriptObject &volume = actor(u"Engine.PhysicsVolume"), &brush = component(u"Engine.BrushComponent", volume, { 0, 900, 0 });
            const Members room = more(Inside(machine, brush, u"BrushAggGeom"), u"BoxElems");
            room.Get<Matrix>(u"TM") = place({}), room.Get<float>(u"X") = room.Get<float>(u"Y") = room.Get<float>(u"Z") = 100;
            yes(volume, u"bStatic") = true, yes(brush, u"BlockRigidBody") = false;
            MakeBodies(machine, state, volume);
            const bool without = !in(brush, u"BodyInstance");
            in(brush, u"Brush") = &make(u"Engine.Model"), MakeBodies(machine, state, volume);
            Expect(without && !in(brush, u"BodyInstance"), "a volume that blocks nothing");
            yes(volume, u"bWaterVolume") = yes(brush, u"bFluidDrain") = true, MakeBodies(machine, state, volume);
            Expect(solid().IsStill(id(brush)) && solid().IsSolid(id(brush)) && solid().KindOf(id(brush)).first == 1u << 19 && is_at(id(brush), { 0, 900, 0 }), "water is there, also as a drain");
            EndBodies(machine, state, volume);
            yes(volume, u"bStatic") = yes(volume, u"bWaterVolume") = yes(brush, u"bFluidDrain") = false, MakeBodies(machine, state, volume);
            Expect(!solid().IsStill(id(brush)) && !solid().IsSolid(id(brush)) && solid().KindOf(id(brush)).first == 1u << 31, "a brush that moves");
            EndBodies(machine, state, volume);
        }

        // Ground: two squares, one of them a hole
        {
            ScriptObject &land = actor(u"Engine.Terrain"), &piece = component(u"Engine.TerrainComponent", land, { 1000, 0, 0 });
            put(land, u"Components", {}), put(land, u"TerrainComponents", { &piece, nullptr });
            Expect(refused([&] { MakeBodies(machine, state, land); }), "ground that nobody knows");
            Ground& ground = state.grounds[&land];
            ground.width = 3, ground.height = 2, ground.places = { 2, 1, 0, 0, 0, 0 };
            GroundPart& part = state.ground_parts[&piece];
            part.ground = &ground, part.width = 2;
            for (const float y : { 0.0f, 100.0f })
                for (const float x : { 1000.0f, 1100.0f, 1200.0f })
                    part.points.push_back({ x, y, 40 });
            MakeBodies(machine, state, land);
            Expect(!in(piece, u"BodyInstance"), "ground without boxes");
            part.nodes.resize(1), MakeBodies(machine, state, land);
            const auto stays = [&](float x) {
                SolidBody drop;
                drop.shape.balls.push_back({ {}, 10 }), drop.place = place({ x, 30, 80 }), drop.kind = SolidBody::Kind::Free, drop.is = drop.meets = ~0u;
                const SolidWorld::Id it = *solid().Add(drop);
                solid().SetGravity({ 0, 0, -520 });
                for (int i = 0; i < 60; i++)
                    solid().Step(1.0f / 60, 1.0f / 60, 4);
                const float z = solid().PlaceOf(it).m[3][2];
                solid().Remove(it), solid().SetGravity({});
                return std::fabs(z - 50) < 2;
            };
            Expect(solid().IsStill(id(piece)) && is_at(id(piece), { 1000, 0, 0 }) && stays(1040) && !stays(1150), "ground holds, but not where it has a hole");
            EndBodies(machine, state, land);
            Expect(!in(piece, u"BodyInstance"), "and goes");
            put(land, u"DecoLayers", { &engine });
            Expect(refused([&] { MakeBodies(machine, state, land); }), "what grows on it is not written");
            EndBodies(machine, state, land);
        }

        // A person: three bones with two bodies and a joint, and something in the hand
        ScriptObject &person = actor(u"SHGame.SHPawn"), &mesh = component(u"SHGame.SHAnimSkelMeshComponent", person, { 0, 2000, 0 }), &skin = make(u"Engine.SkeletalMesh"), &asset = make(u"Engine.PhysicsAsset"), &like = make(u"Engine.PhysicsAssetInstance");
        const auto name = [&](const char16_t* n) { return machine.NameFrom(n); };
        state.skeletons[&skin].bones = { name(u"root"), name(u"spine"), name(u"hand") }, state.skeletons[&skin].parents = { 0, 0, 1 };
        in(mesh, u"SkeletalMesh") = &skin, in(mesh, u"PhysicsAsset") = &asset, in(person, u"Mesh") = &mesh, yes(mesh, u"bHasPhysicsAssetInstance") = true;
        ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 3);
        const auto bone = [&](ScriptObject& of, int32_t i, const Vector& where) {
            const Members one = InList(machine, of, u"SpaceBases", list(of, u"SpaceBases"), i);
            one.Get<std::array<float, 4>>(u"Rotation") = { 0, 0, 0, 1 }, one.Get<Vector>(u"Translation") = where, one.Get<float>(u"Scale") = 1;
        };
        bone(mesh, 0, {}), bone(mesh, 1, { 0, 0, 100 }), bone(mesh, 2, { 50, 0, 100 });
        ScriptObject &hand = setup(20), &spine = setup(40), &joint = make(u"Engine.RB_ConstraintSetup");
        Field<ScriptName>(machine, hand, u"BoneName") = name(u"hand"), Field<ScriptName>(machine, spine, u"BoneName") = name(u"spine");
        Field<ScriptName>(machine, joint, u"ConstraintBone1") = name(u"hand"), Field<ScriptName>(machine, joint, u"ConstraintBone2") = name(u"spine");
        put(asset, u"BodySetup", { &hand, &spine }), put(asset, u"ConstraintSetup", { &joint });
        ScriptObject &as_hand = make(u"Engine.RB_BodyInstance"), &as_spine = make(u"Engine.RB_BodyInstance"), &as_joint = make(u"Engine.RB_ConstraintInstance");
        yes(as_hand, u"bEnableCollisionResponse") = true, whole(as_joint, u"SceneIndex") = 9;
        put(like, u"Bodies", { &as_hand, &as_spine }), put(like, u"Constraints", { &as_joint }), yes(like, u"bInitBodies") = true, real(like, u"AngularSpringScale") = 5;
        Expect(refused([&] { MakeBodies(machine, state, person); }), "a mesh without a pattern for its bodies");
        in(asset, u"DefaultInstance") = &like;
        Expect(refused([&] { MakeBodies(machine, state, person); }), "bodies of which nobody knows whether they ignore each other");
        EndBodies(machine, state, person);
        state.apart[&asset] = { { 0, 1 } };
        const size_t spares = state.spare_bodies.size();
        ScriptObject &tool = component(u"Engine.StaticMeshComponent", person, { 60, 2000, 100 }), &other_shape = make(u"Engine.StaticMesh");
        put(person, u"Components", { &mesh }), in(tool, u"StaticMesh") = &other_shape;
        state.meshes[&other_shape].bodies = &setup(10), state.meshes[&other_shape].simple_for_solids = true;
        const auto hang = [&](ScriptObject* what) {
            ResizeArray(ElementOf(machine, mesh, u"Attachments"), list(mesh, u"Attachments"), 1);
            InList(machine, mesh, u"Attachments", list(mesh, u"Attachments"), 0).Get<ScriptObject*>(u"Component") = what;
        };
        hang(&tool), MakeBodies(machine, state, person);
        ScriptObject* const all = in(mesh, u"PhysicsAssetInstance");
        const auto part = [&](int32_t i) { return BodyOf(machine, state, one_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies", i)); };
        const auto tie = [&]() -> ScriptObject& { return *one_of(*in(mesh, u"PhysicsAssetInstance"), u"Constraints", 0); };
        Expect(all && state.spare_bodies.size() == (spares > 3 ? spares - 3 : 0) && in(*all, u"Owner") == &person && real(*all, u"AngularSpringScale") == 5 && whole(*all, u"RootBodyIndex") == 1, "a person's bones have their bodies");
        Expect(is_at(part(0), { 50, 2000, 100 }) && is_at(part(1), { 0, 2000, 100 }) && whole(*one_of(*all, u"Bodies", 1), u"BodyIndex") == 1 && solid().KindOf(part(0)).first == 1u << 29 && !solid().IsFree(part(0)) && yes(mesh, u"bSkelCompFixed") &&
                   yes(mesh, u"bPhysicsAssetFixed"),
               "where the bones are, as a pawn's");
        Expect(in(tie(), u"Owner") == &person && in(tie(), u"OwnerComponent") == &mesh && whole(tie(), u"SceneIndex") == 3, "and a joint");
        Expect(id(tool) && is_at(id(tool), { 60, 2000, 100 }), "what is in the hand has one too");
        bone(mesh, 2, { 50, 0, 130 }), LeadBones(machine, state, mesh, false, false);
        Expect(led_to(part(0), { 50, 2000, 130 }) && !solid().GoalOf(part(1)), "a body follows its bone, and one that is there already does not");
        LeadBones(machine, state, mesh, true, true);
        Expect(is_at(part(0), { 50, 2000, 130 }), "or is there at once");
        ScriptObject& leader = component(u"Engine.SkeletalMeshComponent", person, {});
        put(person, u"Components", { &mesh });
        in(mesh, u"ParentAnimComponent") = &leader, bone(mesh, 2, { 50, 0, 90 }), LeadBones(machine, state, mesh, true, true);
        Expect(is_at(part(0), { 50, 2000, 90 }), "its own bones, also when another mesh moves them");
        in(mesh, u"ParentAnimComponent") = nullptr;
        Field<Matrix>(machine, mesh, u"LocalToWorld").m[0][0] = -1, bone(mesh, 2, { 50, 0, 10 }), LeadBones(machine, state, mesh, true, true);
        const bool mirror = is_at(part(0), { 50, 2000, 90 });
        Field<Matrix>(machine, mesh, u"LocalToWorld").m[3][0] = INFINITY, LeadBones(machine, state, mesh, true, true);
        Expect(mirror && is_at(part(0), { 50, 2000, 90 }), "not into a mirror, or to nowhere");
        to(mesh, { 0, 2000, 0 });
        const Vector away{ 5, 0, 0 };
        CarryBodies(machine, state, mesh, away, {});
        Expect(is_at(part(0), { 50, 2000, 90 }), "led bodies are not carried");
        SetBlockBodies(machine, state, mesh, true);
        const bool firm = solid().IsSolid(part(0));
        yes(mesh, u"bNotUpdatingKinematicDueToDistance") = true, SetBlockBodies(machine, state, mesh, true);
        Expect(firm && !solid().IsSolid(part(0)) && !solid().IsSolid(part(1)), "far away it blocks nothing");
        yes(mesh, u"bNotUpdatingKinematicDueToDistance") = false;
        Expect(refused([&] { HoldBody(machine, state, mesh, false); }), "falling with joints is not written");
        ScriptObject& kept = tie();
        EndBodies(machine, state, person);
        Expect(!in(mesh, u"PhysicsAssetInstance") && !in(tool, u"BodyInstance") && solid().Count() == 0 && state.spare_joints == std::vector{ &kept } && yes(kept, u"bTerminated") && !in(kept, u"Owner") && state.solid->families.empty(), "all of it goes");
        hang(nullptr);

        // Free ones, without joints
        put(asset, u"ConstraintSetup", {}), put(like, u"Constraints", {}), MakeBodies(machine, state, person);
        yes(spine, u"bFixed") = true, HoldBody(machine, state, mesh, false);
        Expect(solid().IsFree(part(0)) && !solid().IsFree(part(1)) && !yes(mesh, u"bSkelCompFixed"), "some bodies are always held");
        solid().Wake(part(0), false), WakeBodies(machine, state, mesh);
        Expect(solid().IsAwake(part(0)), "the free ones wake");
        bone(mesh, 2, { 50, 0, 200 }), LeadBones(machine, state, mesh, false, true);
        const bool own_way = is_at(part(0), { 50, 2000, 10 });
        LeadBones(machine, state, mesh, true, false);
        Expect(own_way && is_at(part(0), { 50, 2000, 200 }), "free bodies follow only when all have to");
        CarryBodies(machine, state, mesh, away, {});
        Expect(is_at(part(0), { 55, 2000, 200 }) && is_at(part(1), { 0, 2000, 100 }), "and are carried with their actor");
        Expect(refused([&] { CarryBodies(machine, state, mesh, away, { 0, 100, 0 }); }), "a turn is not written");
        EndBodies(machine, state, person);
        yes(hand, u"bAlwaysFullAnimWeight") = true;
        Expect(refused([&] { MakeBodies(machine, state, person); }) && yes(mesh, u"bEnableFullAnimWeightBodies"), "bones that follow their bodies are noticed");
        Expect(refused([&] { BlendBones(machine, mesh); }), "but not written");
        EndBodies(machine, state, person), yes(hand, u"bAlwaysFullAnimWeight") = yes(mesh, u"bEnableFullAnimWeightBodies") = false;
        BlendBones(machine, mesh);
        const Members corner = more(Inside(machine, hand, u"AggGeom"), u"ConvexElems");
        ResizeArray(corner.ElementOf(u"VertexData"), corner.Get<ScriptArray>(u"VertexData"), 4);
        for (int32_t i = 0; i < 4; i++)
            reinterpret_cast<Vector*>(corner.Get<ScriptArray>(u"VertexData").data)[i] = { i == 1 ? 30.0f : 0.0f, i == 2 ? 30.0f : 0.0f, i == 3 ? 30.0f : 0.0f };
        at(mesh, u"Scale3D") = { 1, 1, 2 }, MakeBodies(machine, state, person);
        Expect(in(mesh, u"PhysicsAssetInstance") && !part(0), "no bodies for a stretched mesh");
        EndBodies(machine, state, person), at(mesh, u"Scale3D") = { 1, 1, 1 };
        const Members of_hand = Inside(machine, hand, u"AggGeom");
        ResizeArray(of_hand.ElementOf(u"ConvexElems"), of_hand.Get<ScriptArray>(u"ConvexElems"), 0);

        // The two parts in one place
        yes(as_spine, u"bEnableCollisionResponse") = Inside(machine, mesh, u"RBCollideWithChannels").Get<bool>(u"Pawn") = true, bone(mesh, 2, { 5, 0, 100 });
        for (const bool ignore : { true, false })
        {
            if (!ignore)
                state.apart[&asset].clear();
            MakeBodies(machine, state, person), HoldBody(machine, state, mesh, false), solid().Wake(part(0));
            for (int i = 0; i < 10; i++)
                solid().Step(1.0f / 60, 1.0f / 60, 4);
            Expect(is_at(part(0), { 5, 2000, 100 }) == ignore, ignore ? "parts of one mesh that ignore each other" : "or do not");
            EndBodies(machine, state, person);
        }
        whole(mesh, u"bUseSingleBodyPhysics") = 1, MakeBodies(machine, state, person);
        Expect(!in(mesh, u"PhysicsAssetInstance") && std::fabs(std::pow(solid().MassOf(id(mesh)), 4.0f / 3.0f) - 0.85f * 0.85f * 0.85f) < 0.03f, "one body for the whole mesh, that of the first bone with one");
        to(mesh, { 0, 2100, 0 }), LeadBody(machine, state, mesh);
        Expect(led_to(id(mesh), { 0, 2100, 0 }), "which follows the mesh");
        HoldBody(machine, state, mesh, false);
        Expect(solid().IsFree(id(mesh)) && !yes(mesh, u"bSkelCompFixed"), "or falls");
        EndBodies(machine, state, person), whole(mesh, u"bUseSingleBodyPhysics") = 0, yes(mesh, u"bEnableClothSimulation") = true;
        Expect(refused([&] { MakeBodies(machine, state, person); }), "cloth is not written");
        EndBodies(machine, state, person);

        // With what people push things
        for (ScriptObject* pawn : { &person, &actor(u"Engine.Pawn") })
        {
            const bool of_game = pawn == &person;
            in(*pawn, u"Mesh") = nullptr;
            ScriptObject& main = component(u"Engine.CylinderComponent", *pawn, { 0, 3000, 0 });
            real(main, u"CollisionRadius") = 40, real(main, u"CollisionHeight") = 80, in(*pawn, u"CollisionComponent") = &main, yes(*pawn, u"bPushesRigidBodies") = true;
            real(*pawn, u"MaxStepHeight") = 15, real(*pawn, u"RBPushRadius") = 10;
            MakeBodies(machine, state, *pawn);
            const SolidWorld::Id push = id(*pawn, u"PhysicsPushBody");
            ScriptObject* const of = in(*pawn, u"PhysicsPushBody");
            const float volume = of_game ? 60 * 76 * (76 - 12.5f) * 2 : 100 * 100 * 140.0f;
            Expect(push && yes(*of, u"bPushBody") && !yes(*of, u"bEnableCollisionResponse") && solid().KindOf(push) == std::pair(1u << 30, of_game ? 0x86040000u : 0x86000000u) && std::fabs(solid().MassOf(push) - volume / 125000) < 0.01f, "with what a person pushes things");
            Expect(!pushes({ 0, 3000, 20 }), "which only notices them");
            Field<Matrix>(machine, main, u"LocalToWorld") = place({ 0, 3050, 0 }, { 0, 16384, 0 });
            LeadPushBody(machine, state, *pawn);
            Expect(led_to(push, { 0, 3050, 0 }) && std::fabs(solid().GoalOf(push)->m[0][0] - (of_game ? 0.0f : 1.0f)) < 0.001f, "it goes along, and turns only with the game's own");
            solid().Step(0.02f, 0.02f, 4);
            Field<Matrix>(machine, main, u"LocalToWorld").m[3][1] = NAN, LeadPushBody(machine, state, *pawn);
            yes(main, u"bAttached") = false, Field<Matrix>(machine, main, u"LocalToWorld") = place({}), LeadPushBody(machine, state, *pawn);
            Expect(!solid().GoalOf(push), "not to nowhere, or when it is not in the world");
            const size_t before = state.spare_bodies.size();
            MakePushBody(machine, state, *pawn, false);
            Expect(!in(*pawn, u"PhysicsPushBody") && !yes(*pawn, u"bPushesRigidBodies") && state.spare_bodies.size() == before && !solid().Has(push), "without it");
            MakePushBody(machine, state, *pawn, true);
            Expect(!in(*pawn, u"PhysicsPushBody") && yes(*pawn, u"bPushesRigidBodies"), "none for one who is not in the world");
            yes(main, u"bAttached") = true, MakePushBody(machine, state, *pawn, true);
            const bool there = in(*pawn, u"PhysicsPushBody");
            EndBodies(machine, state, *pawn);
            Expect(there && !in(*pawn, u"PhysicsPushBody") && !yes(*pawn, u"bPushesRigidBodies"), "gone with the others");
        }

        // Special ones, and bodies that something else made
        ScriptObject& special = component(u"Engine.PhysXDestructibleComponent", crate, {});
        Expect(refused([&] { MakeBody(machine, state, special, true); }), "a special component");
        ScriptObject& many = component(u"Engine.InstancedStaticMeshComponent", crate, {});
        in(many, u"StaticMesh") = &shape, MakeBody(machine, state, many, true), MakeBody(machine, state, component(u"Engine.CylinderComponent", crate, {}), true);
        Expect(!in(many, u"BodyInstance"), "many meshes in one have none");
        put(crate, u"Components", { &wood }), facts.simple_for_solids = true, parts.InList(u"BoxElems", 0).Get<bool>(u"bNoRBCollision") = false, ResizeArray(parts.ElementOf(u"ConvexElems"), parts.Get<ScriptArray>(u"ConvexElems"), 0), to(wood, { 9, 9, 9 });
        MakeBodies(machine, state, crate);
        state.solid = nullptr;
        Expect(refused([&] { id(wood); }), "a body from before is refused");
        state.solid->adopt = [&](const ScriptObject& instance, SolidBody& found) {
            if (&instance == in(wood, u"BodyInstance"))
                found.velocity = { 0, 0, 11 }, found.kind = SolidBody::Kind::Free;
        };
        Expect(is_at(id(wood), { 9, 9, 9 }) && solid().VelocityOf(id(wood)).z == 11.0f && solid().Count() == 1 && id(wood) == id(wood), "or made again, once");
        EndBodies(machine, state, crate);
        Expect(solid().Count() == 0, "and removed");
    }
    catch (const std::exception& e)
    {
        if (std::string_view(e.what()).starts_with("built without"))
            return std::puts(e.what()), 77; // left out
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}

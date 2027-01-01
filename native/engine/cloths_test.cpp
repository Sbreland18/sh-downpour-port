// Cloth on a mesh with bones, made here (no game data): a curtain of three by three corners whose upper row the bones hold. No saved state of the
// game has a cloth, so nothing of this is compared with the original.

#include "solid_people.h"

#include "cloths.h"
#include "frame.h"

#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <vector>

namespace
{
    struct ClothTests : Solids
    {
        using Solids::Solids;

        struct Curtain
        {
            ScriptObject &owner, &mesh, &skin;
        };
        void numbers(ScriptObject& o, const char16_t* n, std::initializer_list<int32_t> all)
        {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<int32_t*>(list(o, n).data));
        }
        auto points(ScriptObject& o, const char16_t* n) { return std::span(reinterpret_cast<const Vector*>(list(o, n).data), size_t(list(o, n).count)); }
        auto& cloth(ScriptObject& mesh) { return Inside(machine, mesh, u"ClothSim").Get<int32_t>(u"Dummy"); }

        // Corner 0 to 5 are free, 6 to 8 are held: 20 units apart, the held ones at the top
        auto curtain(Person& p) -> Curtain
        {
            Curtain c{ make(u"Engine.SkeletalMeshActor"), make(u"Engine.SkeletalMeshComponent"), make(u"Engine.SkeletalMesh") };
            in(c.mesh, u"Owner") = &c.owner, in(c.mesh, u"SkeletalMesh") = &c.skin, real(c.owner, u"DrawScale") = 1, vector(c.owner, u"DrawScale3D") = { 1, 1, 1 };
            yes(c.owner, u"bStatic") = false, real(c.mesh, u"Scale") = 1, vector(c.mesh, u"Scale3D") = { 1, 1, 1 };
            matrix(c.mesh, u"LocalToWorld") = place({ 1000, 0, 100 }), vector(c.owner, u"Location") = { 1000, 0, 100 };
            real(c.mesh, u"ClothBlendWeight") = 1, real(c.mesh, u"ClothBlendMinDistanceFactor") = -1, real(c.mesh, u"ClothImpulseScale") = 1, real(c.mesh, u"MinDistanceForClothReset") = 200, count(c.mesh, u"MeshObject") = 1;
            Skeleton& bones = p.state.skeletons[&c.skin];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { {} };
            for (const float z : { 0.0f, 20.0f, 40.0f })
                for (const float x : { 0.0f, 20.0f, 40.0f })
                {
                    MeshCorner corner;
                    corner.place = { x, 0, z }, corner.bones = { 0, 0, 0, 0 }, corner.weights = { 255, 0, 0, 0 };
                    bones.corners.push_back(corner);
                }
            numbers(c.skin, u"ClothToGraphicsVertMap", { 0, 1, 2, 3, 4, 5, 6, 7, 8 }), count(c.skin, u"NumFreeClothVerts") = 6;
            numbers(c.skin, u"ClothIndexBuffer", { 0, 1, 3, 1, 4, 3, 1, 2, 4, 2, 5, 4, 3, 4, 6, 4, 7, 6, 4, 5, 7, 5, 8, 7 });
            real(c.skin, u"ClothDensity") = real(c.skin, u"ClothStretchStiffness") = 1, real(c.skin, u"ClothThickness") = 0.5f, count(c.skin, u"ClothIterations") = 5;
            const Members atom = more(c.mesh, u"SpaceBases");
            atom.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, atom.Get<float>(u"Scale") = 1;
            return c;
        }
        void pass(Person& p, ScriptObject& mesh, float seconds)
        {
            for (int i = 0; i < int(seconds * 60 + 0.5f); i++)
                HoldCloth(machine, p.state, mesh), TickCloth(machine, p.state, mesh, 1.0f / 60), solid(p).Step(1.0f / 60, 1.0f / 60, 4), ShowCloths(machine, p.state);
        }
        auto at(Person& p, ScriptObject& mesh, size_t i) { return solid(p).PointsOf(SolidWorld::Id(cloth(mesh)))[i]; }
        auto fast(Person& p, ScriptObject& mesh, size_t i) { return solid(p).SpeedsOf(SolidWorld::Id(cloth(mesh)))[i]; }

        void Run()
        {
            auto kept = born();
            Person& p = *kept;
            with_bones(p); // somebody, and with them the world of solid bodies
            RegisterCloths(machine, p.state), solid(p).SetGravity({ 0, 0, -520 });
            Begins(p), Moves(p), Winds(p), Pushed(p), Refusals(p), Sewn(p);
        }

        void Begins(Person& p)
        {
            Curtain c = curtain(p);
            BeginCloth(machine, p.state, c.mesh);
            Expect(HasCloth(machine, c.mesh) && solid(p).Cloths() == 1 && count(c.mesh, u"NumClothMeshVerts") == 9 && count(c.mesh, u"NumClothMeshIndices") == 24 && count(c.mesh, u"SceneIndex") == 1, "a mesh gets its cloth");
            Expect(Near(at(p, c.mesh, 8), { 1040, 0, 140 }) && Near(vector(c.mesh, u"FrozenLocalToWorldPos"), { 1000, 0, 100 }) && real(c.mesh, u"ClothDynamicBlendWeight") == 1, "where the mesh is");
            Expect(points(c.mesh, u"ClothMeshPosData").size() == 9 && Near(points(c.mesh, u"ClothMeshPosData")[8], { 0.8f, 0, 0.8f }) && list(c.mesh, u"ClothMeshIndexData").count == 24, "and what is drawn of it");
            Expect(yes(c.mesh, u"bUpdatedFixedClothVerts") && solid(p).ClothSleeps(SolidWorld::Id(cloth(c.mesh))), "its bones hold it, and it sleeps");
            const int32_t before = cloth(c.mesh);
            BeginCloth(machine, p.state, c.mesh);
            Expect(cloth(c.mesh) == before && solid(p).Cloths() == 1, "only once");
            EndCloth(machine, p.state, c.mesh), EndCloth(machine, p.state, c.mesh);
            Expect(!HasCloth(machine, c.mesh) && !solid(p).Cloths() && p.state.solid->cloths.empty(), "and it ends");

            vector(c.owner, u"DrawScale3D") = { 1, 1, 2 }, BeginCloth(machine, p.state, c.mesh);
            Expect(!HasCloth(machine, c.mesh), "none for a mesh that is longer one way"), vector(c.owner, u"DrawScale3D") = { 1, 1, 1 };
            p.state.bodies = false, BeginCloth(machine, p.state, c.mesh);
            Expect(!HasCloth(machine, c.mesh), "nor without solid bodies"), p.state.bodies = true;
            in(c.mesh, u"SkeletalMesh") = nullptr, BeginCloth(machine, p.state, c.mesh);
            Expect(!HasCloth(machine, c.mesh), "nor without a mesh"), in(c.mesh, u"SkeletalMesh") = &c.skin;

            yes(c.mesh, u"bClothAwakeOnStartup") = true;
            machine.Tell(c.mesh, u"SetEnableClothSimulation", true);
            Expect(HasCloth(machine, c.mesh) && yes(c.mesh, u"bEnableClothSimulation") && !solid(p).ClothSleeps(SolidWorld::Id(cloth(c.mesh))), "a script gives it one, which is awake");
            machine.Tell(c.mesh, u"SetEnableClothSimulation", false);
            Expect(!HasCloth(machine, c.mesh) && !yes(c.mesh, u"bEnableClothSimulation"), "and takes it");
        }

        void Moves(Person& p)
        {
            Curtain c = curtain(p);
            BeginCloth(machine, p.state, c.mesh);
            machine.Tell(c.mesh, u"SetClothVelocity", Vector{ 0, 100, 0 });
            Expect(Near(fast(p, c.mesh, 0), { 0, 100, 0 }, 0.01f), "a script makes it faster");
            pass(p, c.mesh, 0.1f);
            const Vector moved = at(p, c.mesh, 0);
            Expect(moved.y > 1 && Near(at(p, c.mesh, 7), { 1020, 0, 140 }, 0.01f), "it swings, and is held at the top");
            const auto shown = points(c.mesh, u"ClothMeshPosData"), away = points(c.mesh, u"ClothMeshNormalData");
            Expect(Near(shown[0], { moved.x * 0.02f, moved.y * 0.02f, moved.z * 0.02f }) && Near(std::sqrt(away[0].x * away[0].x + away[0].y * away[0].y + away[0].z * away[0].z), 1), "what is drawn goes along");

            // The bones
            reinterpret_cast<BoneAtom*>(list(c.mesh, u"SpaceBases").data)[0].place = { 0, 30, 0 }, pass(p, c.mesh, 0.1f);
            Expect(Near(at(p, c.mesh, 7), { 1020, 30, 140 }, 0.01f), "the bones take it along");
            ScriptObject& leads = make(u"Engine.SkeletalMeshComponent");
            for (const float y : { 0.0f, 60.0f })
            {
                const Members atom = more(leads, u"SpaceBases");
                atom.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, atom.Get<float>(u"Scale") = 1, atom.Get<Vector>(u"Translation") = { 0, y, 0 };
            }
            in(c.mesh, u"ParentAnimComponent") = &leads, numbers(c.mesh, u"ParentBoneMap", { 1 }), pass(p, c.mesh, 0.1f);
            Expect(Near(at(p, c.mesh, 7), { 1020, 60, 140 }, 0.01f), "also those of another mesh");
            in(c.mesh, u"ParentAnimComponent") = nullptr, yes(c.mesh, u"bIsClothOnStaticObject") = true, pass(p, c.mesh, 0.1f);
            Expect(Near(at(p, c.mesh, 7), { 1020, 60, 140 }, 0.01f), "unless it is on something that never moves"), yes(c.mesh, u"bIsClothOnStaticObject") = false;

            MeshBounds bounds;
            bounds.box.centre = { 1020, 0, 120 }, bounds.box.extent = { 1, 1, 1 }, bounds.radius = 2;
            MeasureCloth(machine, p.state, c.mesh, bounds);
            Expect(bounds.box.centre.y + bounds.box.extent.y >= 60 && bounds.box.centre.x + bounds.box.extent.x > 1039 && bounds.radius > 20, "how far it reaches");

            // Not seen from far away
            real(c.mesh, u"ClothBlendMinDistanceFactor") = 0.2f, real(c.mesh, u"ClothBlendMaxDistanceFactor") = 0.6f;
            const auto seen = [&](float size) { return real(c.mesh, u"MaxDistanceFactor") = size, BlendCloth(machine, c.mesh), real(c.mesh, u"ClothDynamicBlendWeight"); };
            Expect(seen(0.1f) == 0 && Near(seen(0.4f), 0.5f) && seen(1) == 1, "how much of it is seen");

            // Frozen
            yes(c.mesh, u"bAutoFreezeClothWhenNotRendered") = true, TickCloth(machine, p.state, c.mesh, 0.1f);
            Expect(yes(c.mesh, u"bClothFrozen"), "nobody sees it: it freezes");
            const Vector here = at(p, c.mesh, 0), pictured = points(c.mesh, u"ClothMeshPosData")[0];
            solid(p).Step(0.1f, 0.02f, 4), ShowCloths(machine, p.state);
            Expect(at(p, c.mesh, 0) == here && points(c.mesh, u"ClothMeshPosData")[0] == pictured, "and stays");
            yes(c.mesh, u"bRecentlyRendered") = true, TickCloth(machine, p.state, c.mesh, 0.1f);
            Expect(!yes(c.mesh, u"bClothFrozen") && at(p, c.mesh, 0) == here, "until it is seen");
            machine.Tell(c.mesh, u"SetClothFrozen", true), yes(c.mesh, u"bAutoFreezeClothWhenNotRendered") = false;
            matrix(c.mesh, u"LocalToWorld") = place({ 2000, 0, 100 }), machine.Tell(c.mesh, u"SetClothFrozen", false);
            Expect(Near(at(p, c.mesh, 0), { 2000, 0, 100 }, 0.01f), "one whose mesh has moved meanwhile begins anew");
            EndCloth(machine, p.state, c.mesh);
        }

        void Winds(Person& p)
        {
            Curtain c = curtain(p);
            BeginCloth(machine, p.state, c.mesh), pass(p, c.mesh, 1.0f / 60);
            Expect(Near(vector(c.mesh, u"LastClothLocation"), { 1000, 0, 100 }), "where it was");
            const auto tick = [&] { TickCloth(machine, p.state, c.mesh, 0.1f); };
            const auto starts = [&](const Vector& v) { solid(p).SetSpeeds(SolidWorld::Id(cloth(c.mesh)), std::vector<Vector>(9, v)); };

            vector(c.mesh, u"ClothWind") = { 0, 10, 0 }, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), { 0, 5, 0 }, 0.05f), "a wind that meets it");
            vector(c.mesh, u"ClothWind") = { 10, 0, 0 }, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), {}, 0.1f), "and one that goes past");
            Field<Rotator>(machine, c.owner, u"Rotation").yaw = 16384, yes(c.mesh, u"bClothWindRelativeToOwner") = true, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), { 0, 5, 0 }, 0.1f), "or one that turns with its owner");
            vector(c.mesh, u"ClothWind") = {}, Field<Rotator>(machine, c.owner, u"Rotation").yaw = 0;

            // No faster than what it is on
            vector(c.owner, u"Velocity") = { 100, 0, 0 }, vector(c.mesh, u"ClothBaseVelClampRange") = { 10, 10, 10 };
            yes(c.mesh, u"bClothBaseVelClamp") = true, starts({ 0, 50, -5 }), tick();
            Expect(Near(fast(p, c.mesh, 0), { 90, 10, -5 }, 0.01f), "about as fast as its owner");
            ScriptObject& cart = make(u"Engine.Actor");
            yes(cart, u"bStatic") = false, vector(cart, u"Velocity") = { 0, 200, 0 }, in(c.owner, u"Base") = &cart, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), { 0, 190, 0 }, 0.01f), "or as what that is on");
            yes(cart, u"bStatic") = true, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), { 90, 0, 0 }, 0.01f), "if it can move"), in(c.owner, u"Base") = nullptr;
            yes(c.mesh, u"bClothBaseVelClamp") = false, yes(c.mesh, u"bClothBaseVelInterp") = yes(c.mesh, u"bClothPositionalDampening") = true, vector(c.mesh, u"ClothBaseVelClampRange") = { 5, 5, 5 }, starts({}), tick();
            Expect(Near(fast(p, c.mesh, 0), { 50, 0, 0 }, 0.01f), "or bit by bit"), yes(c.mesh, u"bClothBaseVelInterp") = false;

            // Slower the further it is away. Corner 2 is 40 to the side
            vector(c.mesh, u"MinPosDampRange") = { 50, 0, 0 }, vector(c.mesh, u"MaxPosDampRange") = { 50, 0, 0 };
            vector(c.mesh, u"MinPosDampScale") = { 1, 1, 1 }, vector(c.mesh, u"MaxPosDampScale") = { 0, 0, 0 };
            starts({ 10, 0, 0 }), tick();
            const float from = at(p, c.mesh, 2).x - 1000;
            Expect(Near(fast(p, c.mesh, 2).x, 10 * (1 - from / 50), 0.1f) && from > 30, "what goes away slows down");
            starts({ -10, 0, 0 }), tick();
            Expect(Near(fast(p, c.mesh, 2).x, -10, 0.01f), "what comes back does not"), yes(c.mesh, u"bClothPositionalDampening") = false;

            vector(c.owner, u"Location") = { 1500, 0, 100 }, matrix(c.mesh, u"LocalToWorld") = place({ 1500, 0, 100 }), tick();
            Expect(Near(at(p, c.mesh, 0), { 1500, 0, 100 }, 0.01f), "one whose owner is suddenly elsewhere begins anew there");
            EndCloth(machine, p.state, c.mesh);
        }

        void Pushed(Person& p)
        {
            Curtain c = curtain(p);
            const auto push = [&](const Vector& way, const Vector& where, bool speed) { PushCloth(machine, p.state, c.mesh, way, where, speed); };
            push({ 0, 10, 0 }, { 1002, 0, 102 }, true); // without one
            BeginCloth(machine, p.state, c.mesh);
            push({ 0, 10, 0 }, { 1002, 0, 102 }, true);
            Expect(fast(p, c.mesh, 0) == Vector{}, "not if it is switched off");
            yes(c.mesh, u"bEnableClothSimulation") = true, push({}, { 1002, 0, 102 }, true), push({ 0, 10, 0 }, { 900, 0, 102 }, true), push({ 10, 0, 0 }, { 1002, 0, 102 }, true);
            Expect(fast(p, c.mesh, 0) == Vector{}, "nor with a push that is none, or that meets nothing");
            push({ 0, 10, 0 }, { 1002, 0, 102 }, true);
            Expect(Near(fast(p, c.mesh, 0), { 0, 10, 0 }, 0.01f) && fast(p, c.mesh, 1) == Vector{}, "a push on the nearest corner");
            push({ 0, 10, 0 }, { 1018, 0, 102 }, false);
            Expect(fast(p, c.mesh, 1).y > 0, "with its weight");

            machine.Tell(c.mesh, u"ResetClothVertsToRefPose");
            Expect(fast(p, c.mesh, 0) == Vector{} && Near(at(p, c.mesh, 0), { 1000, 0, 100 }, 0.001f), "a script begins it anew");
            machine.Tell(c.mesh, u"SetClothPosition", Vector{ 0, 5, 0 });
            Expect(Near(at(p, c.mesh, 0), { 1000, 5, 100 }, 0.001f), "or moves it");
            machine.Tell(c.mesh, u"SetClothSleep", true);
            const bool sleeps = solid(p).ClothSleeps(SolidWorld::Id(cloth(c.mesh)));
            machine.Tell(c.mesh, u"SetClothSleep", false);
            Expect(sleeps && !solid(p).ClothSleeps(SolidWorld::Id(cloth(c.mesh))), "or sends it to sleep, and wakes it");
            solid(p).SetGravity({}), machine.Tell(c.mesh, u"SetClothExternalForce", Vector{ 0, 300, 0 }), pass(p, c.mesh, 0.05f);
            Expect(at(p, c.mesh, 0).y > 5 && vector(c.mesh, u"ClothExternalForce").y == 300, "or pulls at it"), solid(p).SetGravity({ 0, 0, -520 });
            EndCloth(machine, p.state, c.mesh);
        }

        void Refusals(Person& p)
        {
            Curtain c = curtain(p);
            const auto begins = [&] { BeginCloth(machine, p.state, c.mesh); };
            yes(c.skin, u"bEnableClothTearing") = true;
            Expect(fails(begins, "more than threads"), "cloth that tears is not written"), yes(c.skin, u"bEnableClothTearing") = false;
            put(c.skin, u"ClothSpecialBones", nullptr);
            Expect(fails(begins, "carries bones"), "nor one that carries bones"), ResizeArray(ElementOf(machine, c.skin, u"ClothSpecialBones"), list(c.skin, u"ClothSpecialBones"), 0);
            numbers(c.skin, u"ClothToGraphicsVertMap", { 0, 1, 2, 9 });
            Expect(fails(begins, "that its mesh does not have"), "a corner that is not there");
            numbers(c.skin, u"ClothToGraphicsVertMap", { 0, 1, 2 });
            Expect(fails(begins, "whose corners it does not have"), "nor that of a triangle");
            Expect(!solid(p).Cloths() && p.state.solid->cloths.empty(), "and nothing is left");
            numbers(c.skin, u"ClothToGraphicsVertMap", { 0, 1, 2, 3, 4, 5, 6, 7, 8 }), begins();
            Expect(fails([&] { machine.Tell(c.mesh, u"SetClothThickness", 2.0f); }, "another one"), "one that becomes another is not written");
            EndCloth(machine, p.state, c.mesh), machine.Tell(c.mesh, u"SetClothThickness", 2.0f);
        }

        void Sewn(Person& p)
        {
            // Two corners of the mesh, 1 and 2, are one of the cloth
            Curtain c = curtain(p);
            numbers(c.skin, u"ClothWeldingMap", { 0, 1, 1, 2, 3, 4, 5, 6, 7 }), count(c.skin, u"ClothWeldingDomain") = 8;
            numbers(c.skin, u"ClothWeldedIndices", { 0, 1, 2, 1, 3, 2, 1, 4, 3, 2, 3, 5, 3, 6, 5, 3, 4, 6, 4, 7, 6 });
            BeginCloth(machine, p.state, c.mesh);
            Expect(count(c.mesh, u"NumClothMeshVerts") == 8 && count(c.mesh, u"NumClothMeshIndices") == 21 && points(c.mesh, u"ClothMeshPosData").size() == 9 && points(c.mesh, u"ClothMeshWeldedPosData").size() == 8, "cloth that is sewn together has fewer corners");
            pass(p, c.mesh, 0.5f);
            Expect(Near(at(p, c.mesh, 7), { 1040, 0, 140 }, 0.01f) && Near(points(c.mesh, u"ClothMeshWeldedPosData")[7], { 20.8f, 0, 2.8f }), "and is held by the right ones");
            count(c.skin, u"ClothWeldingDomain") = 7, EndCloth(machine, p.state, c.mesh);
            Expect(fails([&] { BeginCloth(machine, p.state, c.mesh); }, "that is not in it"), "a seam to a corner that is not there");
        }
    };
}

int main() { return RunTest<ClothTests>(); }

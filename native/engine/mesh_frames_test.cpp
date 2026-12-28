// A frame of the world for the meshes of people, with people made here (no game data).

#include "character_states_people.h"

#include "frame.h"

namespace
{
    struct MeshFramesTests : People
    {
        using People::People;

        ScriptObject& form = make(u"Engine.SkeletalMesh");

        auto form_of(Person& p, ScriptObject& mesh)
        {
            in(mesh, u"SkeletalMesh") = &form, real(mesh, u"Scale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            Skeleton& bones = p.state.skeletons[&form];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { { { 0, 0, 0, 1 }, { 1, 2, 3 }, 1 } }, bones.details = { { { 0 }, {}, false }, { { 0 }, {}, false } };
            count(mesh, u"bForceRefpose") = count(mesh, u"bIgnoreControllers") = 1, real(mesh, u"GlobalAnimRateScale") = 1;
            if (program.IsA(mesh.type->id, program.Find(u"SHGame.SHAnimSkelMeshComponent")))
                real(mesh, u"AnimRateScale") = 1;
            yes(mesh, u"bAttached") = true, count(mesh, u"InitTag") = 1;
        }
        auto somebody()
        {
            auto kept = born();
            Person& p = *kept;
            form_of(p, *p.mesh), real(*p.person, u"CustomTimeDilation") = 1, real(*p.info, u"TimeSeconds") = 5, real(*p.info, u"DeltaSeconds") = 0.1f, StartTree(machine, p.state, *p.mesh, false);
            return kept;
        }
        auto goes(Person& p, ScriptObject& mesh, float seconds = 0.1f) { p.state.search++, TickComponent(machine, p.state, mesh, seconds); }

        void Run()
        {
            {
                auto p = somebody();
                ScriptObject& mesh = *p->mesh;
                Inside(machine, mesh, u"RootMotionDelta").Get<Vector>(u"Translation") = { 1, 2, 3 }, yes(mesh, u"bMeshTraslationUpdated") = true;
                goes(*p, mesh);
                Expect(Inside(machine, mesh, u"RootMotionDelta").Get<Vector>(u"Translation") == Vector{} && !yes(mesh, u"bMeshTraslationUpdated") && !yes(mesh, u"bRecentlyRendered"), "a person's mesh has its turn");
                Expect(list(mesh, u"SpaceBases").count == 1 && Near(reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data)[0].place, { 1, 2, 3 }) && count(mesh, u"bOldForceRefPose") == 1 && count(mesh, u"OldPredictedLODLevel") == 1, "and gets its pose");

                // Not seen, and at rest
                reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data)[0].place.x = 9;
                const auto x = [&] { return reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data)[0].place.x; };
                yes(mesh, u"bUpdateSkelWhenNotRendered") = true, goes(*p, mesh);
                Expect(x() == 9, "one that rests keeps it");
                count(mesh, u"bOldForceRefPose") = 0, yes(mesh, u"bUpdateSkelWhenNotRendered") = false, goes(*p, mesh);
                Expect(x() == 9 && count(mesh, u"bOldForceRefPose") == 1, "and one that nobody sees");
                count(mesh, u"bOldForceRefPose") = 0, real(mesh, u"LastRenderTime") = 4.5f, goes(*p, mesh);
                Expect(x() == 1 && yes(mesh, u"bRecentlyRendered"), "one that somebody sees does not");
                real(mesh, u"LastRenderTime") = 0;
                const auto again = [&] { reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data)[0].place.x = 9, count(mesh, u"bOldForceRefPose") = 0; };
                again(), yes(mesh, u"bUpdateSkelWhenNotRendered") = true, goes(*p, mesh);
                Expect(x() == 1, "nor one that always moves"), yes(mesh, u"bUpdateSkelWhenNotRendered") = false;
                again(), count(mesh, u"ForcedLodModel") = 1, goes(*p, mesh);
                Expect(x() == 1 && count(mesh, u"OldPredictedLODLevel") == 0, "nor one with more or fewer bones than before");
                again(), count(mesh, u"ForcedLodModel") = 0, yes(mesh, u"bNoSkeletonUpdate") = true, goes(*p, mesh);
                Expect(x() == 9, "unless its bones stay"), yes(mesh, u"bNoSkeletonUpdate") = false;
                again(), count(mesh, u"ForcedLodModel") = 1, in(mesh, u"ParentAnimComponent") = &make(u"SHGame.SHAnimSkelMeshComponent"), goes(*p, mesh);
                Expect(x() == 9, "or are those of another mesh"), in(mesh, u"ParentAnimComponent") = nullptr;

                // Where it is
                yes(mesh, u"bUpdateSkelWhenNotRendered") = true;
                vector(*p->person, u"Location") = { 100, 0, 42.19f }, yes(mesh, u"bNeedsUpdateTransform") = true, again(), goes(*p, mesh);
                const auto& in_world = Field<Matrix>(machine, mesh, u"LocalToWorld").m[3];
                Expect(std::abs(in_world[0] - 100) < 0.01f && yes(mesh, u"bNeedsUpdateTransform"), "it goes with its person, and what depends on it will");
                vector(*p->person, u"Location").x = 120, yes(mesh, u"bForceUpdateAttachmentsInTick") = true, again(), goes(*p, mesh);
                Expect(std::abs(in_world[0] - 120) < 0.01f && !yes(mesh, u"bNeedsUpdateTransform"), "at once if somebody wants it");
                again(), goes(*p, mesh);
                Expect(std::abs(in_world[0] - 120) < 0.01f && x() == 1, "also when it has not moved"), yes(mesh, u"bForceUpdateAttachmentsInTick") = false;

                // Its details
                count(mesh, u"MeshObject") = 1, more(mesh, u"LODInfo"), at(mesh, u"LODInfo", 0).Get<bool>(u"bNeedsInstanceWeightUpdate") = true, goes(*p, mesh);
                Expect(!at(mesh, u"LODInfo", 0).Get<bool>(u"bNeedsInstanceWeightUpdate"), "the weights of its bones are as they should be"), count(mesh, u"MeshObject") = 0;

                // How long a doll lies still
                in(mesh, u"PhysicsAssetInstance") = &make(u"Engine.PhysicsAssetInstance"), byte(*p->person, u"Physics") = 10, goes(*p, mesh), goes(*p, mesh);
                Expect(count(mesh, u"FramesPhysicsAsleep") == 2, "a body that lies still rests"), byte(*p->person, u"Physics") = 1, goes(*p, mesh);
                Expect(count(mesh, u"FramesPhysicsAsleep") == 0, "until it is none"), in(mesh, u"PhysicsAssetInstance") = nullptr;

                // What it is and holds
                in(mesh, u"WantedLocomotionStyle") = nullptr, real(mesh, u"ForcedDeltaTime") = 0.5f, goes(*p, mesh);
                Expect(real(mesh, u"ForcedDeltaTime") == 0, "somebody may say how long a frame is, once");
                ScriptObject &other = make(u"SHGame.SHAnimSkelMeshComponent"), &nobodys = make(u"SHGame.SHAnimSkelMeshComponent");
                form_of(*p, other), form_of(*p, nobodys), in(other, u"Owner") = p->person;
                for (ScriptObject* one : { &nobodys, &other })
                    put(mesh, u"MeshesToTick", one), count(*one, u"bOldForceRefPose") = 5, yes(*one, u"bStopAnimate") = true;
                goes(*p, mesh);
                Expect(count(other, u"bOldForceRefPose") == 1 && count(nobodys, u"bOldForceRefPose") == 5, "meshes that go along have their turn with it");
                yes(other, u"bStopAnimate") = false, yes(mesh, u"bStopAnimate") = true, count(mesh, u"bOldForceRefPose") = count(other, u"bOldForceRefPose") = 5, goes(*p, mesh);
                Expect(count(mesh, u"bOldForceRefPose") == 5 && count(other, u"bOldForceRefPose") == 5, "and one that has stopped has none");
            }
            {
                // Something that is a mesh, and is moved while all have their turns
                auto p = somebody();
                ScriptObject &thing = make(u"SHGame.SHSkeletalMeshActor"), &mesh = make(u"Engine.SkeletalMeshComponent");
                form_of(*p, mesh), in(mesh, u"Owner") = &thing, in(thing, u"SkeletalMeshComponent") = in(thing, u"CollisionComponent") = &mesh, in(thing, u"WorldInfo") = p->info;
                real(thing, u"DrawScale") = 1, vector(thing, u"DrawScale3D") = { 1, 1, 1 }, put(thing, u"Components", &mesh), put(thing, u"AllComponents", &mesh);
                const auto goes_to = [&](float x, bool later) { vector(thing, u"Location").x = x, FollowActor(machine, p->state, thing, later); return Field<Matrix>(machine, mesh, u"LocalToWorld").m[3][0]; };
                Expect(goes_to(10, false) == 10 && goes_to(20, true) == 20, "the mesh of something goes along with it");
                yes(mesh, u"bHasPhysicsAssetInstance") = true;
                Expect(goes_to(30, true) == 20 && yes(mesh, u"bNeedsUpdateTransform"), "one with solid bodies waits");
                Expect(goes_to(40, false) == 40, "unless it need not");
                yes(mesh, u"bEnableClothSimulation") = true;
                Expect(goes_to(50, true) == 50, "or has cloth");
            }
            {
                // Other meshes
                auto p = somebody();
                for (const char16_t* cls : { u"OurGameAnim.AnimSkelMeshComponent", u"Engine.SkeletalMeshComponent" })
                {
                    ScriptObject& mesh = make(cls);
                    form_of(*p, mesh), real(mesh, u"LastRenderTime") = 5, goes(*p, mesh);
                    Expect(yes(mesh, u"bRecentlyRendered") && list(mesh, u"SpaceBases").count == 1 && count(mesh, u"bOldForceRefPose") == 1, "a mesh of another kind");
                    count(mesh, u"ClothSim") = 1;
                    Expect(fails([&] { goes(*p, mesh); }, "cloth"), "cloth is not written");
                }
            }
        }
    };
}

int main() { return RunTest<MeshFramesTests>(); }

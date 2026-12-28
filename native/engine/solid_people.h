// People whose bones have solid bodies, for the tests of falling down and dying (no game data).
#pragma once

#include "character_states_people.h"

#include "ragdolls.h"

namespace
{
    struct Solids : People
    {
        using People::People;

        static constexpr float kHipsUp = 60; // above the mesh
        static Matrix place(const Vector& where, const Rotator& turn = {}) { return Matrix::FromRotationAndOrigin(turn, where); }
        auto matrix(ScriptObject& o, const char16_t* n) -> Matrix& { return Field<Matrix>(machine, o, n); }
        auto solid(Person& p) -> SolidWorld& { return p.state.solid->world; }

        // Gives somebody's mesh a root, hips and a head on them, both with a box, and a joint between these
        ScriptObject &hips_setup = box(40, u"Hips"), &head_setup = box(20, u"Head"), &neck = make(u"Engine.RB_ConstraintSetup"), &matter = make(u"Engine.PhysicalMaterial");
        auto box(float size, const char16_t* bone) -> ScriptObject&
        {
            ScriptObject& o = make(u"Engine.RB_BodySetup");
            real(o, u"MassScale") = 1, named(o, u"BoneName") = name(bone);
            const Members shapes = Inside(machine, o, u"AggGeom");
            ScriptArray& all = shapes.Get<ScriptArray>(u"BoxElems");
            InsertInArray(shapes.ElementOf(u"BoxElems"), all, 0, 1);
            const Members one = shapes.InList(u"BoxElems", 0);
            one.Get<Matrix>(u"TM") = place({}), one.Get<float>(u"X") = one.Get<float>(u"Y") = one.Get<float>(u"Z") = size;
            return o;
        }
        auto local(ScriptObject& mesh, int32_t bone) { return at(mesh, u"LocalAtoms", bone); }
        auto with_bones(Person& p, bool with_head = true) -> ScriptObject&
        {
            ScriptObject &mesh = *p.mesh, &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), &asset = *(in(mesh, u"PhysicsAsset") = &make(u"Engine.PhysicsAsset")), &like = *(in(asset, u"DefaultInstance") = &make(u"Engine.PhysicsAssetInstance"));
            Skeleton& bones = p.state.skeletons[&skin];
            bones.bones = { name(u"root"), name(u"Hips"), name(u"Head") }, bones.parents = { 0, 0, 1 }, bones.rest = { {}, {}, {} };
            ResizeArray(ElementOf(machine, mesh, u"RequiredBones"), list(mesh, u"RequiredBones"), 3);
            for (int32_t i = 0; i < 3; i++)
            {
                reinterpret_cast<uint8_t*>(list(mesh, u"RequiredBones").data)[i] = uint8_t(i);
                for (const char16_t* n : { u"SpaceBases", u"LocalAtoms" })
                {
                    const Members one = more(mesh, n);
                    one.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, one.Get<float>(u"Scale") = 1;
                    one.Get<Vector>(u"Translation") = i == 0 ? Vector{} : i == 1 ? Vector{ 0, 0, kHipsUp } : n[0] == u'S' ? Vector{ 0, 0, kHipsUp + 50 } : Vector{ 0, 0, 50 };
                }
            }
            vector(mesh, u"Scale3D") = { 1, 1, 1 }, real(mesh, u"Scale") = 1, matrix(mesh, u"LocalToWorld") = place({ 0, 0, 42.19f });
            put(asset, u"BodySetup", &hips_setup);
            if (with_head)
                put(asset, u"BodySetup", &head_setup), put(asset, u"ConstraintSetup", &neck);
            named(neck, u"ConstraintBone1") = name(u"Head"), named(neck, u"ConstraintBone2") = name(u"Hips");
            for (const char16_t* n : { u"PriAxis1", u"PriAxis2" })
                vector(neck, n) = { 1, 0, 0 };
            for (const char16_t* n : { u"SecAxis1", u"SecAxis2" })
                vector(neck, n) = { 0, 1, 0 };
            vector(neck, u"Pos1") = { 0, 0, -0.5f }, vector(neck, u"Pos2") = { 0, 0, 0.5f };
            for (const char16_t* n : { u"LinearXSetup", u"LinearYSetup", u"LinearZSetup" })
                Inside(machine, neck, n).Get<uint8_t>(u"bLimited") = 1;
            for (int i = 0; i < (with_head ? 2 : 1); i++)
            {
                ScriptObject& one = make(u"Engine.RB_BodyInstance");
                yes(one, u"bEnableCollisionResponse") = true, put(like, u"Bodies", &one);
            }
            ScriptObject& joint = make(u"Engine.RB_ConstraintInstance");
            real(joint, u"AngularDriveSpring") = 50, real(joint, u"AngularDriveDamping") = 1;
            if (with_head)
                put(like, u"Constraints", &joint);
            for (const char16_t* n : { u"AngularSpringScale", u"AngularDampingScale" })
                real(like, n) = 1;
            p.state.apart[&asset] = { { 0, 1 } };
            yes(mesh, u"bHasPhysicsAssetInstance") = yes(mesh, u"BlockRigidBody") = yes(mesh, u"bAttached") = yes(mesh, u"bSyncActorLocationToRootRigidBody") = true, byte(mesh, u"RBChannel") = 2;
            Inside(machine, mesh, u"RBCollideWithChannels").Get<bool>(u"Vehicle") = true;
            in(*(p.state.engine = &make(u"Engine.GameEngine")), u"DefaultPhysMaterial") = &matter, real(matter, u"Density") = 1, p.state.bodies = true, p.state.world = &make(u"Engine.Object");
            yes(like, u"bInitBodies") = true, real(*machine.DefaultObject(kind(u"Engine.RB_BodyInstance")), u"InstanceMassScale") = 1;
            RegisterRagdolls(machine, p.state), MakeBody(machine, p.state, mesh, true);
            return mesh;
        }
        auto bones(Person& p) -> ScriptObject& { return *in(*p.mesh, u"PhysicsAssetInstance"); }
        auto part(Person& p, int32_t i) -> ScriptObject& { return *reinterpret_cast<ScriptObject**>(list(bones(p), u"Bodies").data)[i]; }
        auto body(Person& p, int32_t i) { return BodyOf(machine, p.state, &part(p, i)); }
        auto free(Person& p) { return solid(p).IsFree(body(p, 0)) && solid(p).IsFree(body(p, 1)); }
        auto held_fast(Person& p) { return !solid(p).IsFree(body(p, 0)) && !solid(p).IsFree(body(p, 1)); }
    };
}

// Things that can lie in the level, with bodies and sockets, for the tests of what becomes of them (no game data).
#pragma once

#include "hands_people.h"

#include "pickups.h"

namespace
{
    struct Things : Holders
    {
        using Holders::Holders;

        Person* here = nullptr;
        auto world_of(Holder& h) -> Person& // one in which actors can be made
        {
            Person& p = h.p();
            p.state.levels[0].object = p.state.current = &make(u"Engine.Object");
            for (const char16_t* one : { u"SHGame.SHPickup", u"Engine.Actor" })
                byte(*machine.DefaultObject(kind(one)), u"Role") = 3;
            falls.clear(), here = &p;
            return p;
        }
        auto post(Person& p, float x, float y) -> ScriptObject& { return thing(p, u"Engine.Actor", { x, y, 42 }, 5, 30); }
        auto blocks(ScriptObject& o, bool on) { yes(o, u"bBlockActors") = on; }

        // One solid body for a bone of a thing's mesh
        auto body(Person& p, ScriptObject& item, const Vector& at_bone = {}, float scale = 1) -> ScriptObject&
        {
            ScriptObject &mesh = *in(item, u"m_Mesh"), &asset = *(in(mesh, u"PhysicsAsset") = &make(u"Engine.PhysicsAsset")), &setup = make(u"Engine.RB_BodySetup");
            p.state.skeletons[in(mesh, u"SkeletalMesh")].bones = { name(u"root"), name(u"blade") };
            named(setup, u"BoneName") = name(u"blade"), put(asset, u"BodySetup", &setup);
            real(mesh, u"Scale") = scale, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 2);
            for (int32_t i = 0; i < 2; i++)
                at(mesh, u"SpaceBases", i).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", i).Get<float>(u"Scale") = 1;
            at(mesh, u"SpaceBases", 1).Get<Vector>(u"Translation") = at_bone;
            return setup;
        }
        auto part(ScriptObject& setup, const char16_t* of, const Vector& where) // another shape of a body
        {
            const Members all = Inside(machine, setup, u"AggGeom");
            ScriptArray& some = all.Get<ScriptArray>(of);
            InsertInArray(all.ElementOf(of), some, some.count, 1);
            const Members one = all.InList(of, some.count - 1);
            one.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, where);
            return one;
        }
        auto box(ScriptObject& setup, float x, float y, float z, const Vector& where = {})
        {
            const Members one = part(setup, u"BoxElems", where);
            one.Get<float>(u"X") = x, one.Get<float>(u"Y") = y, one.Get<float>(u"Z") = z;
        }
        auto put_at(ScriptObject& item, const Vector& where, const Rotator& turned = {}) { Field<Matrix>(machine, *in(item, u"m_Mesh"), u"LocalToWorld") = Matrix::FromRotationAndOrigin(turned, where); }

        struct Around_
        {
            ScriptObject *lists = nullptr, *glows = nullptr, *saves = nullptr;
        };
        auto surroundings(Person& p)
        {
            Around_ all{ p.state.entities = &make(u"SHGame.Lists"), p.state.touched = &make(u"SHGame.Glows"), p.state.saves = &make(u"SHGame.Saves") };
            real(*all.lists, u"m_TimeToUpdate") = 5;
            return all;
        }
        auto found_thing(const char16_t* id) -> ScriptObject&
        {
            ScriptObject& one = weapon(id);
            in(one, u"m_Mesh") = &form(u"SHGame.SHAnimSkelMeshComponent");
            Skeleton& bones = here->state.skeletons[in(*in(one, u"m_Mesh"), u"SkeletalMesh")];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { {} }, bones.details = { { { 0 }, {}, false } };
            in(*in(one, u"m_Mesh"), u"Outer") = &one, real(*in(one, u"m_Mesh"), u"Scale") = real(*in(one, u"m_Mesh"), u"BoundsScale") = 1, vector(*in(one, u"m_Mesh"), u"Scale3D") = { 1, 1, 1 };
            return one;
        }
        auto timer(ScriptObject& o, int32_t i) { return at(o, u"Timers", i); }
    };
}

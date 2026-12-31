// Marks on surfaces, with a wall and people made here (no game data): where they are, on what they lie, how long, and what becomes of them when that
// goes away. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "components.h"
#include "drawn_marks.h"
#include "marks.h"
#include "surfaces.h"

#include <array>
#include <cmath>

namespace
{
    struct Marks : Things
    {
        using Things::Things;

        struct Scene_
        {
            std::unique_ptr<Person> kept;
            ScriptObject *keeper = nullptr, *pattern = nullptr, *wall = nullptr, *plate = nullptr, *paint = nullptr;
            Person& p() const { return *kept; }
        };
        // A plate 20 deep, 400 wide and high, around a place
        auto plate(Person& p, const Vector& where) -> ScriptObject&
        {
            ScriptObject &post = make(u"Engine.Actor"), &c = make(u"Engine.StaticMeshComponent"), &shape_of = make(u"Engine.Object");
            yes(post, u"bMovable") = yes(post, u"bCollideActors") = yes(c, u"CollideActors") = true, real(post, u"DrawScale") = 1, vector(post, u"DrawScale3D") = { 1, 1, 1 }, in(post, u"WorldInfo") = p.info, vector(post, u"Location") = where;
            MeshShape& facts = p.state.meshes[&shape_of];
            facts.can_be_drawn = true, facts.bounds = { { { 0, 0, 0 }, { 10, 200, 200 } }, 300 };
            in(c, u"StaticMesh") = &shape_of, vector(c, u"Scale3D") = { 1, 1, 1 }, real(c, u"Scale") = real(c, u"BoundsScale") = 1, yes(c, u"bAcceptsDynamicDecals") = true;
            put(post, u"Components", &c), AttachComponent(machine, p.state, c, &post, ActorToWorld(machine, post));
            return c;
        }
        auto scene() -> Scene_
        {
            Scene_ s{ born() };
            Person& p = s.p();
            p.state.levels[0].object = p.state.current = &make(u"Engine.Object");
            s.keeper = in(*p.info, u"MyDecalManager") = &make(u"SHGame.SHDecalManager");
            real(*s.keeper, u"DrawScale") = 1, vector(*s.keeper, u"DrawScale3D") = { 1, 1, 1 }, in(*s.keeper, u"WorldInfo") = p.info, real(*s.keeper, u"DecalDepthBias") = -0.5f;
            s.pattern = in(*s.keeper, u"DecalTemplate") = &make(u"SHGame.SHDecalComponent");
            s.pattern->is_template = true, byte(*machine.DefaultObject(kind(u"SHGame.SHDecalComponent")), u"DecalTransform") = 2;
            s.paint = in(*s.keeper, u"m_DecalMaterialTemplateFire") = &make(u"Engine.MaterialInstanceConstant");
            in(*s.keeper, u"m_DecalMaterialTemplateMelee") = &make(u"Engine.MaterialInstanceConstant");
            for (int i = 0; i < 16; i++)
                put(*s.keeper, u"m_DecalMaterialsFire", nullptr), put(*s.keeper, u"m_DecalMaterialsMelee", nullptr);
            s.plate = &plate(p, { 210, 0, 50 }), s.wall = in(*s.plate, u"Owner");
            return s;
        }
        auto hit(Scene_& s) -> LineHit
        {
            LineHit h{};
            h.location = { 200, 0, 50 }, h.normal = { -1, 0, 0 }, h.component = s.plate, h.bone = name(u"root"), h.level = 3;
            return h;
        }
        auto active(Scene_& s) -> int32_t { return list(*s.keeper, u"ActiveDecals").count; }
        auto shown(Scene_& s, int32_t i) -> ScriptObject& { return *at(*s.keeper, u"ActiveDecals", i).Get<ScriptObject*>(u"Decal"); }
        auto lies_on(ScriptObject& mark) -> std::vector<ScriptObject*>
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < list(mark, u"DecalReceivers").count; i++)
                all.push_back(at(mark, u"DecalReceivers", i).Get<ScriptObject*>(u"Component"));
            return all;
        }
        auto shoot(Scene_& s, int32_t which = 6) -> ScriptObject&
        {
            LeaveMark(machine, s.p().state, MarkKind::Bullet, which, 10, 10, hit(s));
            return shown(s, active(s) - 1);
        }
        // One that nobody told what it hit
        auto lone(Scene_& s) -> ScriptObject&
        {
            ScriptObject& mark = make(u"Engine.DecalComponent");
            vector(mark, u"Location") = { 196, 0, 50 }, real(mark, u"Width") = 10, real(mark, u"Height") = 20, real(mark, u"NearPlane") = -7.5f, real(mark, u"FarPlane") = 7.5f;
            in(mark, u"DecalMaterial") = s.paint, byte(mark, u"DecalTransform") = 2, yes(mark, u"bProjectOnStaticMeshes") = true;
            return mark;
        }
        auto enters(Scene_& s, ScriptObject& mark) { AttachToActor(machine, s.p().state, *s.keeper, &mark); }

        void Sides()
        {
            Scene_ s = scene();
            ScriptObject& mark = lone(s);
            vector(mark, u"Location") = { 100, 0, 50 };
            const auto side = [&](int32_t i, float x, float y, float z, float w) {
                const Members one = at(mark, u"Planes", i);
                return Near({ one.Get<float>(u"X"), one.Get<float>(u"Y"), one.Get<float>(u"Z") }, { x, y, z }) && std::abs(one.Get<float>(u"W") - w) < 0.001f;
            };
            for (int32_t had : { 0, 9 })
            {
                ResizeArray(ElementOf(machine, mark, u"Planes"), list(mark, u"Planes"), had);
                yes(mark, u"bFlipBackfaceDirection") = true, BeforeMarkEnters(machine, mark);
                Expect(list(mark, u"Planes").count == 6 && side(0, 0, 1, 0, 5) && side(1, 0, -1, 0, 5) && side(2, 0, 0, -1, -40) && side(3, 0, 0, 1, 60) && side(4, -1, 0, 0, -92.5f) && side(5, 1, 0, 0, 107.5f), "a mark has six sides");
            }
            Expect(!yes(mark, u"bFlipBackfaceDirection") && vector(mark, u"HitLocation") == Vector{ 100, 0, 50 } && Near(vector(mark, u"HitNormal"), { -1, 0, 0 }) && Near(vector(mark, u"HitTangent"), { 0, -1, 0 }) && Near(vector(mark, u"HitBinormal"), { 0, 0, 1 }), "and directions");
            const auto around = MeasureMark(machine, mark);
            const float wanted[] = { 100, 0, 50, 9.35f, 6.6f, 12.1f, 15.90915f };
            bool same = true;
            for (size_t i = 0; i < 7; i++)
                same &= std::abs(around[i] - wanted[i]) < 0.001f;
            Expect(same, "the box around it is a little larger");
            real(mark, u"DecalRotation") = 90, BeforeMarkEnters(machine, mark);
            Expect(Near(vector(mark, u"HitTangent"), { 0, 0, -1 }) && Near(vector(mark, u"HitBinormal"), { 0, -1, 0 }) && side(0, 0, 0, 1, 55) && side(3, 0, -1, 0, 10), "it can be turned");
            const auto turned = MeasureMark(machine, mark);
            Expect(std::abs(turned[4] - 12.1f) < 0.001f && std::abs(turned[5] - 6.6f) < 0.001f, "and its box with it");
        }

        void Leaving()
        {
            Scene_ s = scene();
            Person& p = s.p();
            ScriptObject& first = shoot(s);
            Expect(active(s) == 1 && at(*s.keeper, u"ActiveDecals", 0).Get<float>(u"LifetimeRemaining") == 120 && in(first, u"Owner") == s.keeper && yes(first, u"bAttached") && yes(first, u"bHasBeenAttached"), "a bullet leaves a mark");
            Expect(lies_on(first) == std::vector{ s.plate } && p.state.marks_on.at(s.plate) == std::vector{ &first }, "on what it hit");
            Expect(Near(vector(first, u"Location"), { 204, 0, 50 }) && Near(vector(first, u"HitNormal"), { -1, 0, 0 }) && real(first, u"Width") == 10 && real(first, u"Height") == 10 && real(first, u"FarPlane") == 7.5f && real(first, u"NearPlane") == -7.5f, "there, and that large");
            const float turn = real(first, u"DecalRotation");
            Expect(turn >= 0 && turn <= 360 && real(first, u"DepthBias") == -0.5f && real(first, u"BackfaceAngle") == 0.01f && Field<std::array<float, 2>>(machine, first, u"BlendRange") == std::array{ 50.0f, 89.5f } && named(first, u"HitBone") == name(u"root") && count(first, u"HitLevelIndex") == 3 &&
                       count(first, u"HitNodeIndex") == -1 && count(first, u"FracturedStaticMeshComponentIndex") == -1 && in(first, u"HitComponent") == s.plate,
                   "with all that belongs to it");
            Expect(yes(first, u"bProjectOnBSP") && yes(first, u"bProjectOnTerrain") && yes(first, u"bProjectOnStaticMeshes") && yes(first, u"bProjectOnSkeletalMeshes") && !yes(first, u"bNoClip") && !yes(first, u"bProjectOnBackfaces"), "it may lie on all kinds of things");

            ScriptObject& paint = *in(first, u"DecalMaterial");
            const auto number = [&](int32_t i) { return at(paint, u"ScalarParameterValues", i).Get<float>(u"ParameterValue"); };
            Expect(in(paint, u"Parent") == s.paint && slot_of(*s.keeper, u"m_DecalMaterialsFire", 6) == &paint && list(paint, u"ScalarParameterValues").count == 2 && at(paint, u"ScalarParameterValues", 0).Get<ScriptName>(u"ParameterName") == name(u"UOffset") && number(0) == 0.5f && number(1) == 0.25f, "one of sixteen pictures");
            ScriptObject& second = shoot(s);
            Expect(&second != &first && in(second, u"DecalMaterial") == &paint && count(second, u"SortOrder") == count(first, u"SortOrder") + 1 && real(second, u"DecalRotation") != turn, "the next one lies above it");

            LeaveMark(machine, p.state, MarkKind::Blow, 1, 0, 0, hit(s));
            ScriptObject& blow = shown(s, 2);
            Expect(real(blow, u"Width") == 5 && real(blow, u"Height") == 5 && in(*in(blow, u"DecalMaterial"), u"Parent") == in(*s.keeper, u"m_DecalMaterialTemplateMelee") && slot_of(*s.keeper, u"m_DecalMaterialsMelee", 1) == in(blow, u"DecalMaterial"), "blows have their own, and none is tiny");
            LeaveMark(machine, p.state, MarkKind::Bullet, -1, 1, 1, hit(s)), LeaveMark(machine, p.state, MarkKind::Bullet, 16, 1, 1, hit(s));
            Expect(active(s) == 3, "some things show no marks");
            in(*p.info, u"MyDecalManager") = nullptr;
            Expect(fails([&] { shoot(s); }, "anybody who keeps"), "somebody has to keep them");
        }

        void Surfaces()
        {
            Scene_ s = scene();
            Person& p = s.p();
            ScriptObject& other = plate(p, { 200, 0, 500 }); // higher
            const auto found = [&](const auto& change) {
                ScriptObject& mark = lone(s);
                change(mark), enters(s, mark);
                const auto on = lies_on(mark);
                DetachFromAny(machine, p.state, mark);
                return on;
            };
            const std::vector<ScriptObject*> none, usual{ s.plate };
            Expect(found([](ScriptObject&) {}) == usual && p.state.marks_on.empty(), "a mark finds what is there");
            Expect(found([&](ScriptObject& m) { vector(m, u"Location").z = 275; real(m, u"Height") = 100; }) == std::vector<ScriptObject*>{ &other, s.plate } || found([&](ScriptObject& m) { vector(m, u"Location").z = 275; real(m, u"Height") = 100; }) == std::vector<ScriptObject*>{ s.plate, &other }, "all of it");
            Expect(found([&](ScriptObject& m) { vector(m, u"Location").x = 100; }) == none, "or nothing");
            Expect(found([&](ScriptObject& m) { in(m, u"HitComponent") = &other; }) == std::vector<ScriptObject*>{ &other }, "what it hit is all that counts");
            Expect(found([&](ScriptObject& m) { in(m, u"HitComponent") = &other, yes(m, u"bProjectOnStaticMeshes") = false; }) == none, "if it may lie on things");
            Expect(found([&](ScriptObject& m) { yes(m, u"bProjectOnStaticMeshes") = false, yes(m, u"bProjectOnTerrain") = true; }) == usual, "of any kind");
            Expect(found([&](ScriptObject& m) { in(m, u"DecalMaterial") = nullptr; }) == none && found([&](ScriptObject& m) { yes(m, u"HiddenGame") = true; }) == none, "it has to be seen");
            Expect(found([&](ScriptObject& m) { byte(m, u"DetailMode") = 3; }) == none, "with these settings");
            Expect(found([&](ScriptObject& m) { put(m, u"Filter", s.wall), byte(m, u"FilterMode") = 1; }) == none && found([&](ScriptObject& m) { put(m, u"Filter", s.keeper), byte(m, u"FilterMode") = 1; }) == usual && found([&](ScriptObject& m) { put(m, u"Filter", s.wall), byte(m, u"FilterMode") = 2; }) == usual &&
                       found([&](ScriptObject& m) { put(m, u"Filter", s.keeper), byte(m, u"FilterMode") = 2; }) == none && found([&](ScriptObject& m) { put(m, u"Filter", s.wall); }) == usual,
                   "some actors can be left out");

            yes(*s.plate, u"bAcceptsDynamicDecals") = false;
            const bool refuses = found([](ScriptObject&) {}) == none;
            yes(*s.plate, u"bAcceptsStaticDecals") = true;
            const bool only_moving = found([](ScriptObject&) {}) == none && found([&](ScriptObject& m) { yes(m, u"bMovableDecal") = true; }) == usual;
            yes(*s.plate, u"bAcceptsDynamicDecals") = true;
            Expect(refuses && only_moving, "not everything takes marks");
            yes(*s.wall, u"bHidden") = true;
            Expect(found([](ScriptObject&) {}) == none && found([&](ScriptObject& m) { yes(m, u"bProjectOnHidden") = true; }) == usual, "what is not seen bears none, usually"), yes(*s.wall, u"bHidden") = false;
            yes(*s.plate, u"HiddenGame") = true;
            Expect(found([](ScriptObject&) {}) == none, "nor a part that is not"), yes(*s.plate, u"HiddenGame") = false;
            Expect(found([&](ScriptObject& m) { in(m, u"HitComponent") = in(*p.person, u"CylinderComponent"), yes(*in(*p.person, u"CylinderComponent"), u"bAcceptsDynamicDecals") = true; }) == none, "and nothing without a surface");
            Expect(fails([&] { found([&](ScriptObject& m) { put(m, u"ReceiverImages", s.plate); }); }, "knows beforehand"), "one that brings what it lies on is not written");

            // The level's own marks
            ScriptObject& own = lone(s);
            yes(own, u"bStaticDecal") = true, enters(s, own);
            const int32_t order = count(own, u"SortOrder");
            const auto begins = [&] { BeginMark(machine, p.state, own); const auto on = lies_on(own); TakeOffSurfaces(machine, p.state, own); return on; };
            Expect(lies_on(own).empty() && !yes(own, u"bHasBeenAttached"), "a mark of the level waits until play begins");
            yes(*s.plate, u"bAcceptsStaticDecals") = false;
            Expect(begins().empty(), "and lies only on what takes such marks");
            yes(*s.plate, u"bAcceptsStaticDecals") = true;
            ScriptObject &here = make(u"Engine.Object"), &there = make(u"Engine.Object");
            in(*s.keeper, u"Outer") = &here, in(*s.wall, u"Outer") = &there;
            Expect(begins().empty(), "in its own part of the level");
            in(*s.wall, u"Outer") = &here;
            Expect(begins() == std::vector{ s.plate } && yes(own, u"bHasBeenAttached") && count(own, u"SortOrder") == order, "then it is there");
            vector(*s.keeper, u"DrawScale3D").x = -1, BeforeMarkEnters(machine, own);
            Expect(yes(own, u"bFlipBackfaceDirection"), "in a mirror it is inside out"), vector(*s.keeper, u"DrawScale3D").x = 1;
            put(own, u"StaticReceivers", s.plate);
            Expect(fails([&] { BeginMark(machine, p.state, own); }, "brings its triangles"), "one with triangles of its own is not written");
        }

        void Going()
        {
            Scene_ s = scene();
            Person& p = s.p();
            ScriptObject &one = shoot(s), &two = shoot(s);
            // The surface goes for a moment, or for good
            yes(*s.plate, u"bAllowDecalAutomaticReAttach") = true;
            SurfaceLeaves(machine, p.state, *s.plate, true);
            const bool gone = lies_on(one).empty() && lies_on(two).empty() && p.state.marks_on.empty() && list(*s.plate, u"DecalsToReattach").count == 2;
            SurfaceReturns(machine, p.state, *s.plate);
            Expect(gone && lies_on(one) == std::vector{ s.plate } && lies_on(two) == std::vector{ s.plate } && list(*s.plate, u"DecalsToReattach").count == 0, "marks come back with a surface");
            SurfaceLeaves(machine, p.state, *s.plate, false);
            Expect(lies_on(one).empty() && list(*s.plate, u"DecalsToReattach").count == 0, "but not if it goes for good");
            PutOnAgain(s, one), PutOnAgain(s, two);
            yes(*s.plate, u"bAllowDecalAutomaticReAttach") = false, SurfaceLeaves(machine, p.state, *s.plate, true);
            Expect(lies_on(two).empty() && list(*s.plate, u"DecalsToReattach").count == 0, "or does not want them");
            PutOnAgain(s, one), PutOnAgain(s, two);
            DetachFromAny(machine, p.state, *s.plate);
            Expect(lies_on(one).empty() && lies_on(two).empty(), "a surface that leaves the world loses them");
            AttachComponent(machine, p.state, *s.plate, s.wall, ActorToWorld(machine, *s.wall));
            PutOnAgain(s, one), PutOnAgain(s, two);
            DetachFromAny(machine, p.state, one);
            Expect(p.state.marks_on.at(s.plate) == std::vector{ &two }, "and it loses a mark that leaves"), enters(s, one);

            // Moving
            vector(two, u"Location").x = 100;
            AfterMarkMoved(machine, p.state, two);
            const bool stays = lies_on(two).size() == 1 && vector(two, u"HitLocation").x == 100;
            yes(two, u"bMovableDecal") = true, in(two, u"HitComponent") = nullptr, AfterMarkMoved(machine, p.state, two);
            const bool still = lies_on(two).size() == 1;
            yes(*s.keeper, u"bMovable") = true, AfterMarkMoved(machine, p.state, two);
            Expect(stays && still && lies_on(two).empty(), "one that can move looks again on what it lies");
            vector(two, u"Location") = { 196, 0, 50 }, AfterMarkMoved(machine, p.state, two);
            Expect(lies_on(two) == std::vector{ s.plate } && vector(two, u"HitLocation").x == 196, "and finds it");
            vector(two, u"Location").x = 100, AfterMarkEntered(machine, p.state, two);
            Expect(lies_on(two).empty(), "as when it enters again");
        }
        void PutOnAgain(Scene_& s, ScriptObject& mark) { AfterMarkEntered(machine, s.p().state, mark); }

        void Time()
        {
            Scene_ s = scene();
            Person& p = s.p();
            ScriptObject &one = shoot(s), &two = shoot(s), &three = shoot(s);
            const auto left = [&](int32_t i) -> float& { return at(*s.keeper, u"ActiveDecals", i).Get<float>(u"LifetimeRemaining"); };
            ScriptObject*& finished = in(*s.keeper, u"Finished");
            left(1) = 0.5f, TickMarks(machine, p.state, *s.keeper, 0.25f);
            const bool all = active(s) == 3 && left(0) == 119.75f && left(1) == 0.25f && !finished;
            TickMarks(machine, p.state, *s.keeper, 0.25f);
            Expect(all && active(s) == 2 && finished == &two && &shown(s, 1) == &three && left(1) == 119.5f, "marks last for a time");
            finished = nullptr, TakeOffSurfaces(machine, p.state, three), TickMarks(machine, p.state, *s.keeper, 0.25f);
            Expect(active(s) == 1 && finished == &three, "one that lies on nothing is over");
            finished = nullptr, one.pending_kill = true, TickMarks(machine, p.state, *s.keeper, 0.25f);
            Expect(active(s) == 0 && !finished, "one that is gone is forgotten"), one.pending_kill = false;

            // Used again
            put(*s.keeper, u"PoolDecals", &two), put(*s.keeper, u"PoolDecals", &three), put(*s.keeper, u"PoolDecals", nullptr);
            three.pending_kill = true;
            ScriptObject& again = shoot(s);
            Expect(&again == &two && list(*s.keeper, u"PoolDecals").count == 0, "old ones are used again"), three.pending_kill = false;
            count(*s.keeper, u"MaxActiveDecals") = 2;
            ScriptObject& fresh = shoot(s);
            finished = nullptr, yes(two, u"bProjectOnHidden") = true;
            ScriptObject& oldest = shoot(s);
            Expect(&fresh != &two && &oldest == &two && active(s) == 2 && &shown(s, 0) == &fresh && &shown(s, 1) == &two && !finished && lies_on(two).size() == 1 && !yes(two, u"bProjectOnHidden"), "the oldest makes room");
        }

        void Resetting()
        {
            Scene_ s = scene();
            Person& p = s.p();
            ScriptObject& mark = shoot(s);
            Expect(in(mark, u"ObjectArchetype") != nullptr, "a mark knows its pattern");
            in(mark, u"ObjectArchetype") = s.pattern, real(*s.pattern, u"Width") = 77, in(*s.pattern, u"Outer") = s.wall;
            ResetMark(machine, p.state, mark);
            Expect(list(*s.keeper, u"Components").count == 0, "a mark that is reset has no owner");
            Expect(real(mark, u"Width") == 77 && !yes(mark, u"bAttached") && !yes(mark, u"bHasBeenAttached") && lies_on(mark).empty() && p.state.marks_on.empty() && !in(mark, u"DecalMaterial") && in(mark, u"Outer") != s.wall, "it becomes as its pattern is");
            real(mark, u"Width") = 3, mark.is_template = true, ResetMark(machine, p.state, mark), mark.is_template = false;
            Expect(real(mark, u"Width") == 3, "a pattern stays as it is");
            ScriptObject& around = make(u"Engine.Object");
            around.is_template = true, in(mark, u"Outer") = &around, ResetMark(machine, p.state, mark);
            Expect(real(mark, u"Width") == 3, "and so does a part of one"), in(mark, u"Outer") = s.keeper;
            in(mark, u"ObjectArchetype") = nullptr;
            Expect(fails([&] { ResetMark(machine, p.state, mark); }, "without a pattern"), "there has to be one");
            in(mark, u"ObjectArchetype") = s.pattern, put(mark, u"StaticReceivers", s.plate);
            Expect(fails([&] { ResetMark(machine, p.state, mark); }, "part of a level"), "the level's own marks are not written");
        }

        void Parents()
        {
            Scene_ s = scene();
            ScriptObject &mark = lone(s), &post = *s.wall;
            const auto turned = [&](ScriptObject& m) -> Rotator& { return Field<Rotator>(machine, m, u"Orientation"); };
            const Matrix from = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 10, 20, 30 }), to = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
            in(mark, u"Owner") = &post, vector(mark, u"Location") = { 10, 25, 31 }, turned(mark) = { 0, 16384, 0 };
            SetMarkParent(machine, mark, from);
            Expect(Near(vector(mark, u"OriginalParentRelativeLocation"), { 5, 0, 1 }) && Near(vector(mark, u"OriginalParentRelativeOrientationVec"), { 1, 0, 0 }) && Near(vector(mark, u"Location"), { 10, 25, 31 }) && std::abs(turned(mark).yaw - 16384) < 3 && Field<Matrix>(machine, mark, u"CachedParentToWorld").m == from.m, "a mark remembers where it is on its owner");
            yes(mark, u"bHasBeenAttached") = true, SetMarkParent(machine, mark, to);
            Expect(Near(vector(mark, u"Location"), { 105, 0, 1 }) && std::abs(turned(mark).yaw) < 3, "and goes with them");
            in(mark, u"Owner") = s.keeper, SetMarkParent(machine, mark, from);
            Expect(Near(vector(mark, u"Location"), { 105, 0, 1 }), "but not with who only keeps it");
            in(mark, u"Owner") = &post, yes(mark, u"bHasBeenAttached") = false, byte(mark, u"DecalTransform") = 1, vector(mark, u"ParentRelativeLocation") = { 0, 7, 0 }, Field<Rotator>(machine, mark, u"ParentRelativeOrientation") = { 16384, 0, 0 };
            SetMarkParent(machine, mark, to);
            Expect(Near(vector(mark, u"Location"), { 100, 7, 0 }) && std::abs(turned(mark).pitch - 16384) < 3, "one can be given its place there");
            // Any parent: the place and the way there, turned by hand
            const Matrix oblique = Matrix::FromRotationAndOrigin({ 3000, 7000, 11000 }, { 5, -6, 7 });
            const Vector own_way = Persons::Ahead({ 5000, -9000, 0 }), own_place{ 3, -4, 9 };
            const auto by = [&](const Vector& v) { return Vector{ v.x * oblique.m[0][0] + v.y * oblique.m[1][0] + v.z * oblique.m[2][0], v.x * oblique.m[0][1] + v.y * oblique.m[1][1] + v.z * oblique.m[2][1], v.x * oblique.m[0][2] + v.y * oblique.m[1][2] + v.z * oblique.m[2][2] }; };
            vector(mark, u"ParentRelativeLocation") = own_place, Field<Rotator>(machine, mark, u"ParentRelativeOrientation") = { 5000, -9000, 0 }, SetMarkParent(machine, mark, oblique);
            Expect(Near(vector(mark, u"Location"), by(own_place) + Vector{ 5, -6, 7 }, 0.001f) && Near(Persons::Ahead(turned(mark)), by(own_way), 0.001f), "wherever the parent looks");
            byte(mark, u"DecalTransform") = 2, SetMarkParent(machine, mark, oblique);
            const Vector there = vector(mark, u"Location"), looks = Persons::Ahead(turned(mark));
            const Vector goal = by(own_place) + Vector{ 5, -6, 7 }, wanted = by(own_way);
            Expect(Near(there, goal, 0.001f) && Near(looks, wanted, 0.001f) && Near(vector(mark, u"OriginalParentRelativeOrientationVec"), own_way, 0.001f), "and back");
            byte(mark, u"DecalTransform") = 0, Field<Rotator>(machine, post, u"Rotation") = { 1, 2, 3 }, SetMarkParent(machine, mark, to);
            Expect(vector(mark, u"Location") == vector(post, u"Location") && turned(mark).yaw == 2, "or be where they are");
            vector(mark, u"ParentRelativeLocation") = { 0, 7, 0 }, Field<Rotator>(machine, mark, u"ParentRelativeOrientation") = {}, yes(mark, u"bHasBeenAttached") = false, SetMarkParent(machine, mark, to);
            Expect(vector(mark, u"Location") == vector(post, u"Location") && vector(mark, u"OriginalParentRelativeLocation") == Vector{ 0, 7, 0 } && Near(vector(mark, u"OriginalParentRelativeOrientationVec"), { 1, 0, 0 }),
                   "which notes the place that they were given all the same");
            in(mark, u"Owner") = nullptr;
            Expect(fails([&] { SetMarkParent(machine, mark, to); }, "with nobody"), "if there is an owner");

            ScriptObject& own = make(u"SHGame.SHDecalComponent");
            byte(own, u"DecalTransform") = 2, in(own, u"Owner") = &post, vector(own, u"Location") = { 1, 2, 3 }, yes(own, u"bKeepOriginalTransformation") = true;
            SetMarkParent(machine, own, from), yes(own, u"bHasBeenAttached") = true, SetMarkParent(machine, own, to);
            const bool stays = vector(own, u"Location") == Vector{ 1, 2, 3 };
            yes(own, u"bKeepOriginalTransformation") = false, SetMarkParent(machine, own, to);
            Expect(stays && !(vector(own, u"Location") == Vector{ 1, 2, 3 }), "the title's own can stay where they are");
        }

        // What is drawn of the wall under a mark
        void Cut()
        {
            using namespace Native::Scene;
            Scene_ s = scene();
            EngineState& state = s.p().state;
            ScriptObject &mark = lone(s), &paint = make(u"Engine.Material"), &dressed = make(u"Engine.MaterialInstanceConstant");
            in(dressed, u"Parent") = &paint, in(mark, u"DecalMaterial") = &dressed;
            real(mark, u"TileX") = real(mark, u"TileY") = 1, yes(mark, u"bStaticDecal") = true, BeforeMarkEnters(machine, mark);
            MeshShape& shape = state.meshes[in(*s.plate, u"StaticMesh")];
            DrawnLevel level;
            level.places = { { -10, -200, -200 }, { -10, 200, -200 }, { -10, 200, 200 }, { -10, -200, 200 } }, level.picture_sets = 2;
            level.picture_places = { { 9, 9 }, { 0, 0 }, { 9, 9 }, { 1, 0 }, { 9, 9 }, { 1, 1 }, { 9, 9 }, { 0, 1 } };
            const auto facing = [&](bool turned) {
                shape.triangles = turned ? std::vector<MeshTriangle>{ { { 0, 2, 1 } }, { { 0, 3, 2 } } } : std::vector<MeshTriangle>{ { { 0, 1, 2 } }, { { 0, 2, 3 } } };
            };
            const MeshNode all{ { -10, -200, -200 }, { -10, 200, 200 }, true, 2, 0 };
            shape.nodes = { all };
            const auto cut = [&](Scene::StoredLight::Kind light = Scene::StoredLight::Pictures) { return CutMark(machine, state, mark, *s.plate, level, 1, light); };
            const auto area = [](const DrawnMark& d) {
                float sum = 0;
                for (size_t i = 0; i + 2 < d.order.size(); i += 3)
                {
                    const Vector &a = d.corners.at(d.order[i]).place, &b = d.corners.at(d.order[i + 1]).place, &c = d.corners.at(d.order[i + 2]).place;
                    sum += std::abs((b.y - a.y) * (c.z - a.z) - (c.y - a.y) * (b.z - a.z)) / 2;
                }
                return sum;
            };
            facing(false);
            const size_t plain = cut().order.size();
            facing(true);
            const size_t turned = cut().order.size();
            Expect((plain == 0) != (turned == 0), "only the side that looks towards the mark has it");
            yes(mark, u"bProjectOnBackfaces") = true;
            facing(false);
            const bool one = !cut().order.empty();
            facing(true);
            Expect(one && !cut().order.empty(), "or both");
            yes(mark, u"bProjectOnBackfaces") = false, facing(plain == 0);

            const DrawnMark made = cut();
            bool inside = true, lit = true;
            for (const MarkCorner& c : made.corners)
                inside &= c.place.x == -10 && std::abs(c.place.y) < 5.3f && std::abs(c.place.z) < 10.3f,
                    lit &= std::abs(c.place_of_light[0] - (c.place.y + 200) / 400) < 0.001f && std::abs(c.place_of_light[1] - (c.place.z + 200) / 400) < 0.001f;
            Expect(inside && std::abs(area(made) - 200) < 0.5f, "cut to its size");
            Expect(lit, "the light on what is left");
            Expect(Near(made.place, { -14, 0, 0 }) && Near(made.across, { 0, -1, 0 }) && Near(made.up, { 0, 0, 1 }) && std::abs(std::abs(made.away.x) - 1) < 0.001f && std::abs(made.far_side - 7.5f) < 0.001f, "seen from the wall");
            const auto onto = [&](const Vector& v, size_t i) { return v.x * made.onto.m[0][i] + v.y * made.onto.m[1][i] + v.z * made.onto.m[2][i] + made.onto.m[3][i]; };
            Expect(std::abs(std::abs(onto({ -10, 5, 0 }, 0) - onto({ -10, -5, 0 }, 0)) - 1) < 0.001f && std::abs(std::abs(onto({ -10, 0, 10 }, 1) - onto({ -10, 0, -10 }, 1)) - 1) < 0.001f, "its picture lies on it once");

            byte(paint, u"LightingModel") = 2;
            Expect(cut().corners.at(0).place_of_light == std::array{ 0.0f, 0.0f }, "a material that shines by itself needs no stored light");
            byte(paint, u"LightingModel") = 0;
            Expect(area(cut(Scene::StoredLight::OnCorners)) == 160000, "whole triangles where the light is stored for corners");
            yes(mark, u"bNoClip") = true;
            Expect(area(cut()) == 160000 && cut().corners.size() == 6, "or where it says so");
            yes(mark, u"bNoClip") = false;

            const Vector beside{ -10, 100, 100 };
            shape.nodes = { { all.low, all.high, false, 1, 2 }, { all.low, all.high, false, 3, 0xFFFF }, { beside, all.high, false, 4, 0xFFFF }, all, { beside, all.high, true, 2, 0 } };
            Expect(cut().order == made.order, "boxes that it does not reach are left out");
            shape.nodes = { all };
            vector(mark, u"Location") = { 150, 0, 50 }, BeforeMarkEnters(machine, mark);
            Expect(cut().order.empty() && cut().corners.empty(), "nothing where it does not reach");
            vector(mark, u"Location") = { 196, 0, 50 }, BeforeMarkEnters(machine, mark);
            yes(mark, u"bProjectOnStaticMeshes") = false;
            Expect(cut().order.empty(), "not on meshes");
            yes(mark, u"bProjectOnStaticMeshes") = true;
            const auto refuses = [&] {
                try
                {
                    cut();
                }
                catch (const ScriptError&)
                {
                    return true;
                }
                return false;
            };
            shape.nodes[0].first = 3;
            const bool few = refuses();
            shape.nodes[0].first = 2, level.places.pop_back();
            Expect(few && refuses(), "a mesh that does not fit together is refused");
        }

        void Run()
        {
            Cut(), Sides(), Leaving(), Surfaces(), Going(), Time(), Resetting(), Parents();
        }
    };
}

int main() { return RunTest<Marks>(); }

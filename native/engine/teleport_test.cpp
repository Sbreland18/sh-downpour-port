// Moving someone to another place at once. On small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "level_steps.h"
#include "sequences.h"
#include "special_ticks.h"
#include "test_types.h"

#include <cmath>
#include <cstdio>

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
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), bits = t.Structure("QWord", { Whole("A"), Whole("B") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", bits) }, root);

        const int32_t object = m.Add("Class", "Actor", 0);
        std::vector<Member> own{ One("Owner", root), One("Base", root), One("BaseSkelComponent", root), One("CollisionComponent", root), One("PhysicsVolume", root), One("PendingTouch", root), One("WorldInfo", root), Named("BaseBoneName"), t.Things("Attached"),
            t.Things("Components"), t.Things("AllComponents"), t.Things("Touching"), t.Things("Children"), t.Things("GeneratedEvents"), t.Things("LatentActions"), Of("Location", place), Of("RelativeLocation", place), Of("Velocity", place), Of("AngularVelocity", place),
            Of("Acceleration", place), Of("Floor", place), Of("DrawScale3D", place), Of("PrePivot", place), Of("Rotation", turns), Of("RelativeRotation", turns), Byte("Physics"), Byte("RemoteRole"), Byte("Role"), Byte("CollisionType"), Real("DrawScale"), Real("LastRenderTime") };
        for (const char* name : { "bStatic", "bHidden", "bDeleteMe", "bNoDelete", "bNetDirty", "bMovable", "bCollideComplex", "bWorldGeometry", "bHardAttach", "bIgnoreBaseRotation", "bCollideActors", "bCollideWorld", "bCollideWhenPlacing", "bBlockActors", "bNoEncroachCheck",
                 "bCollideAsEncroacher", "bIgnoreEncroachers", "bJustTeleported", "bTearOff", "bPendingDelete", "bIsMoving", "bTickIsDisabled", "bShadowParented", "bAlwaysEncroachCheck", "bForceNetUpdate", "bStationary", "bProjTarget" })
            own.push_back(Flag(name));
        std::vector<std::pair<const char*, int32_t>> events;
        const int32_t note = build.Add(object, "Note", 0, kDefined | kNative, { { "What", "ObjectProperty", kParameter, root } }, nullptr).object;
        const auto tells = [&](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, note).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters); };
        events.push_back({ "Note", note });
        for (const char* name : { "Attach", "Detach", "BaseChange", "ActorEnteredVolume", "ActorLeavingVolume", "PhysicsVolumeChange", "PawnEnteredVolume", "PawnLeavingVolume", "HeadVolumeChange" })
        {
            std::vector<Member> given;
            if (std::string_view(name) != "BaseChange")
                given.push_back({ "Other", "ObjectProperty", kParameter, root });
            events.push_back({ name, build.Add(object, name, 0, kDefined, given, [&](Code& c, const std::vector<Member>& v) { if (std::string_view(name).find("Volume") != std::string_view::npos) tells(c, v); c.Do(Op::Return).Do(Op::Nothing); }).object });
        }
        m.PutName(m.Data(build.AddClass("Actor", root, own, events, 0, "None", object).defaults), "None");
        t.Class("WorldInfo", object, { Byte("NetMode"), Real("TimeSeconds"), Flag("bBegunPlay"), One("ControllerList", root) }), t.Class("Volume", object, {});
        t.Class("Pawn", object, { One("Controller", root), One("Mesh", root), One("CylinderComponent", root), One("HeadVolume", root), One("PhysicsPushBody", root), One("LightEnvironment", root), Real("BaseEyeHeight") });
        t.Class("RB_BodyInstance", root, { Of("BodyData", t.Structure("Pointer", { Whole("Dummy") })) });
        const int32_t controller = m.Add("Class", "Controller", 0);
        std::vector<Member> of_controller{ One("Pawn", root), One("NextController", root) };
        std::vector<std::pair<const char*, int32_t>> of_controllers;
        for (const char* name : { "NotifyPhysicsVolumeChange", "NotifyHeadVolumeChange" })
        {
            const bool answers = std::string_view(name) == "NotifyHeadVolumeChange";
            std::vector<Member> given{ { "Other", "ObjectProperty", kParameter, root } };
            if (answers)
                given.push_back({ "ReturnValue", "BoolProperty", kParameter | kResult });
            of_controllers.push_back({ name, build.Add(controller, name, 0, kDefined, given, [&](Code& c, const std::vector<Member>& v) { tells(c, v); answers ? c.Do(Op::Return).Do(Op::False) : c.Do(Op::Return).Do(Op::Nothing); }).object });
        }
        m.PutName(m.Data(build.AddClass("Controller", object, of_controller, of_controllers, 0, "None", controller).defaults), "None");
        t.Class("PlayerController", controller, { One("PlayerCamera", root) }), t.Class("Camera", object, {});
        const int32_t component = t.Class("ActorComponent", root, { One("Owner", root) });
        t.Class("CylinderComponent", component, { Real("CollisionRadius"), Real("CollisionHeight") });
        t.Class("SkeletalMeshComponent", component, { One("PhysicsAssetInstance", root), One("Animations", root), Of("LocalToWorld", t.Structure("Matrix", { { "A", "FloatProperty", 0, 0, 0, 16 } })) });
        t.Class("DynamicLightEnvironmentComponent", component, { Flag("bEnabled") });

        const int32_t link = t.Structure("SeqVarLink", { t.Things("LinkedVariables"), { "LinkDesc", "StrProperty" } }), input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse") });
        t.Class("GameEngine", root, { Real("TimeBetweenPurgingPendingKillObjects") });
        t.Class("SequenceOp", root, { t.List("InputLinks", "StructProperty", input), t.List("VariableLinks", "StructProperty", link) });
        t.Class("SeqVar_Object", t.Class("SequenceVariable", root, {}), { One("ObjValue", root) });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), matrix = t.Structure("Matrix", { { "A", "FloatProperty", 0, 0, 0, 16 } });
        t.Class("SHPawn", m.Import("Engine", "Pawn"), {});
        t.Class("PlayerSkeletalMeshActor", m.Import("Engine", "Actor"), { One("SkeletalMeshComponent", anything), Flag("bActive"), Flag("bCopyLocationToPlayer"), Flag("bCopyRotationToPlayer"), Flag("bUseDynamicLightEnvironmentSwitch"), Flag("bUserEvironmentSettings") });
        t.Class("SHPlayerCamera", m.Import("Engine", "Camera"), { One("PCOwner", anything), Of("PawnMatrix", matrix), t.List("CameraBlendList", "StructProperty", t.Structure("CameraBlend", { One("CameraMode", anything) })) });
        t.Class("CameraMode", anything, { Of("Rotation", turns) });
        t.Class("SHAnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), { Flag("bIsTeleport"), Real("TargetMeshZLocation"), Real("MeshZLocation"), Of("PreviousPawnLocation", place) });
        t.Class("SHAIServiceRequestInput", anything, { Named("m_ID"), { "m_Detail", "StrProperty" }, One("m_ContextDependentVariable", anything), Byte("m_Status") });
        t.Class("AnimStateTrajectory", anything, {}), t.Class("AnimStateActionPoint", anything, {});
        t.Class("SeqAct_SHTeleport", m.Import("Engine", "SequenceOp"), { Flag("bUpdateRotation"), Flag("bRelativeTransformation"), Flag("bZeroVelocity"), Flag("bStopActionPointAnimation"), Flag("bSnapToTerrain"), Flag("bForceGC"), Of("Translation", place), Of("Rotation", turns) });
        return m.Finish();
    }

    std::vector<uint8_t> Animations()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        const int32_t child = t.Structure("AnimBlendChild", { One("Anim", anything) });
        t.Class("CustomAnimTree", anything, { t.List("Children", "StructProperty", child) });
        t.Class("AnimStageNode", anything, { t.List("Children", "StructProperty", child), One("m_TransitionState", anything), One("m_ActiveState", anything) });
        return m.Finish();
    }

    bool Near(float a, float b) { return std::fabs(a - b) < 0.05f; }
    bool Near(const Vector& a, const Vector& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() }, std::pair{ u"OurGameAnim", Animations() } })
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
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto turned = [&](ScriptObject& o) -> Rotator& { return Field<Rotator>(machine, o, u"Rotation"); };
        const auto at = [&](ScriptObject& o) -> Vector& { return vector(o, u"Location"); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return a.data + size_t(a.count - 1) * ElementOf(machine, o, n).element_size;
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, ScriptObject& what) { *reinterpret_cast<ScriptObject**>(one_more(o, n)) = &what; };
        const auto refused = [](const auto& what) {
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
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        std::vector<std::pair<ScriptObject*, ScriptObject*>> heard;
        machine.Register(u"Engine.Actor.Note", [&](NativeCall& call) { heard.push_back({ call.self, call.Get<ScriptObject*>(0) }); });
        ScriptObject& info = make(u"Engine.WorldInfo");
        state.levels.resize(1), state.levels[0].actors = { &info }, state.playing = true;
        in(info, u"PhysicsVolume") = &info;
        const auto actor = [&](const char16_t* kind, const Vector& where) -> ScriptObject& {
            ScriptObject& o = make(kind);
            yes(o, u"bMovable") = true, real(o, u"DrawScale") = 1, vector(o, u"DrawScale3D") = { 1, 1, 1 }, in(o, u"WorldInfo") = in(o, u"PhysicsVolume") = &info, at(o) = where;
            return o;
        };
        const auto step = [&](std::initializer_list<std::pair<const char16_t*, std::vector<ScriptObject*>>> links) -> ScriptObject& {
            ScriptObject& op = make(u"SHGame.SeqAct_SHTeleport");
            one_more(op, u"InputLinks"), Steps::Input(machine, op, 0).Get<bool>(u"bHasImpulse") = true;
            for (const auto& [title, objects] : links)
            {
                one_more(op, u"VariableLinks");
                const ScriptArray& all = Field<ScriptArray>(machine, op, u"VariableLinks");
                const Members link = InList(machine, op, u"VariableLinks", all, all.count - 1);
                link.Get<std::u16string>(u"LinkDesc") = title;
                const ObjectVariable& list = *link.Type().by_name.at({ world.Names().Index(u"LinkedVariables"), 0 });
                ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (ScriptObject* o : objects)
                {
                    ScriptObject& variable = make(u"Engine.SeqVar_Object");
                    in(variable, u"ObjValue") = o;
                    InsertInArray(*list.element, variables, variables.count, 1), reinterpret_cast<ScriptObject**>(variables.data)[variables.count - 1] = &variable;
                }
            }
            return op;
        };
        const auto go = [&](ScriptObject& op) { return ActivateLevelStep(machine, state, op, 0x82C0F290); };

        // A thing
        {
            ScriptObject &box = actor(u"Engine.Actor", { 1, 2, 3 }), &mark = actor(u"Engine.Actor", { 100, 200, 300 });
            turned(mark) = { 0, 16384, 0 }, vector(box, u"Velocity") = { 10, 0, 1 }, vector(box, u"Acceleration") = { 0, 5, 0 };
            ScriptObject &here = step({ { u"target", { &box, nullptr } } }), &there = step({ { u"Target", { &box } }, { u"Destination", { nullptr } }, { u"DESTINATION", { &mark } } });
            vector(here, u"Translation") = { 7, 8, 9 };
            Steps::Input(machine, here, 0).Get<bool>(u"bHasImpulse") = false;
            const bool known = go(here);
            Expect(known && Near(at(box), { 1, 2, 3 }), "nothing without an impulse");
            Steps::Input(machine, here, 0).Get<bool>(u"bHasImpulse") = true, go(here);
            Expect(Near(at(box), { 7, 8, 9 }) && turned(box).yaw == 0 && Near(vector(box, u"Velocity"), { 10, 0, 1 }), "to a place");
            yes(here, u"bRelativeTransformation") = true, go(here);
            Expect(Near(at(box), { 14, 16, 18 }), "or from where it is");
            go(there);
            const bool kept = Near(at(box), { 100, 200, 300 }) && turned(box).yaw == 0;
            yes(there, u"bUpdateRotation") = true, go(there);
            Expect(kept && turned(box).yaw == 16384 && Near(vector(box, u"Velocity"), { 0, 10, 1 }) && Near(vector(box, u"Acceleration"), { -5, 0, 0 }), "to a mark, and turned like it, with its motion");
            yes(there, u"bRelativeTransformation") = true, vector(there, u"Translation") = { 10, 0, 0 }, yes(there, u"bZeroVelocity") = yes(there, u"bForceGC") = true;
            const bool before = state.clear_up;
            state.engine = &make(u"Engine.GameEngine");
            go(there);
            Expect(!before && state.clear_up && Near(at(box), { 100, 210, 300 }) && Near(vector(box, u"Velocity"), {}) && Near(vector(box, u"Acceleration"), {}), "beside a mark, and it stops");
        }

        // A person
        ScriptObject &person = actor(u"SHGame.SHPawn", {}), &player = actor(u"Engine.PlayerController", {}), &camera = actor(u"SHGame.SHPlayerCamera", {}), &mode = make(u"SHGame.CameraMode"), &mesh = make(u"SHGame.SHAnimSkelMeshComponent");
        in(person, u"Controller") = &player, in(player, u"Pawn") = &person, in(player, u"PlayerCamera") = &camera, in(camera, u"PCOwner") = &player, in(person, u"Mesh") = &mesh;
        Field<Matrix>(machine, camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, { 1, 1, 1 });
        one_more(camera, u"CameraBlendList"), one_more(camera, u"CameraBlendList");
        InList(machine, camera, u"CameraBlendList", Field<ScriptArray>(machine, camera, u"CameraBlendList"), 1).Get<ScriptObject*>(u"CameraMode") = &mode;
        turned(mode) = { 5, 1000, 0 }, real(mesh, u"MeshZLocation") = 1, real(mesh, u"TargetMeshZLocation") = 2;
        {
            ScriptObject& op = step({ { u"Target", { &player } } });
            vector(op, u"Translation") = { 0, 0, 50 }, turned(op) = { 0, 32000, 0 }, yes(op, u"bUpdateRotation") = true;
            go(op);
            using Heard = std::vector<std::pair<ScriptObject*, ScriptObject*>>;
            Expect(heard == Heard{ { &player, &info }, { &person, &info } } && in(person, u"HeadVolume") == &info, "where their head is, is new to them");
            heard.clear(), in(person, u"PhysicsVolume") = &player, in(person, u"Controller") = nullptr, in(person, u"HeadVolume") = nullptr, go(op);
            Expect(heard == Heard{ { &player, &person }, { &person, &info }, { &info, &person }, { &person, &info } }, "and so is where they stand");
            heard.clear(), in(person, u"PhysicsVolume") = nullptr, in(person, u"Controller") = &player, go(op);
            Expect(heard == Heard{ { &player, &info }, { &info, &person } } && in(person, u"PhysicsVolume") == &info, "from nowhere too");
            Expect(Near(at(person), { 0, 0, 50 }) && Near(at(player), {}) && turned(person).yaw == 32000, "a player's person goes, not the player");
            Expect(turned(mode).yaw == 33000 - 65536 && turned(mode).pitch == 5 && Near(Field<Matrix>(machine, camera, u"PawnMatrix").m[3][2], 51), "the camera goes along");
            Expect(yes(mesh, u"bIsTeleport") && real(mesh, u"MeshZLocation") == 51 && real(mesh, u"TargetMeshZLocation") == 52 && Near(vector(mesh, u"PreviousPawnLocation"), { 0, 0, 50 }), "and what draws them");
            ScriptObject* told = nullptr;
            for (const ScriptObject& o : world.Made())
                if (o.type->id == program.Find(u"SHGame.SHAIServiceRequestInput"))
                    told = const_cast<ScriptObject*>(&o);
            Expect(told && Field<ScriptName>(machine, *told, u"m_ID") == machine.NameFrom(u"Teleported") && Field<uint8_t>(machine, *told, u"m_Status") == 2, "their brain would be told, if they had one");

            ScriptObject &tree = make(u"OurGameAnim.CustomAnimTree"), &stage = make(u"OurGameAnim.AnimStageNode"), &inner = make(u"OurGameAnim.AnimStageNode");
            in(mesh, u"Animations") = &tree;
            *reinterpret_cast<ScriptObject**>(one_more(tree, u"Children")) = &stage, one_more(stage, u"Children"), *reinterpret_cast<ScriptObject**>(one_more(stage, u"Children")) = &inner;
            in(stage, u"m_ActiveState") = &mode, in(inner, u"m_ActiveState") = &make(u"SHGame.AnimStateActionPoint"), in(inner, u"m_TransitionState") = &mode;
            const bool other = !refused([&] { go(op); });
            in(inner, u"m_TransitionState") = nullptr;
            Expect(other && refused([&] { go(op); }), "in the middle of an action is not written, and says so");
            in(mesh, u"Animations") = nullptr;
        }

        // Somebody who acts for the player in a film
        {
            ScriptObject &star = actor(u"SHGame.PlayerSkeletalMeshActor", {}), &body = make(u"SHGame.SHAnimSkelMeshComponent"), &round = make(u"Engine.CylinderComponent"), &light = make(u"Engine.DynamicLightEnvironmentComponent"), &other = actor(u"Engine.Controller", {});
            const auto wrong = [&](const auto& what) {
                try
                {
                    what();
                }
                catch (const ScriptError&)
                {
                    return true;
                }
                return false;
            };
            const auto lead = [&] { LeadPlayer(machine, state, star, 0.1f); };
            const Vector was = at(person);
            Field<Matrix>(machine, body, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 300, 400, 500 }), real(round, u"CollisionHeight") = 80, turned(star) = { 0, 8000, 0 };
            yes(star, u"bCopyLocationToPlayer") = yes(star, u"bCopyRotationToPlayer") = true, lead();
            yes(star, u"bActive") = true, yes(star, u"bCopyLocationToPlayer") = yes(star, u"bCopyRotationToPlayer") = false, lead();
            Expect(Near(at(person), was), "the player stays while nobody acts for them");
            yes(star, u"bCopyRotationToPlayer") = true;
            lead();
            Expect(Near(at(person), was) && turned(person).yaw != 8000, "or when there is no player");
            in(info, u"ControllerList") = &other, in(other, u"NextController") = &player, in(player, u"Pawn") = nullptr, lead();
            in(player, u"Pawn") = &person, lead();
            Expect(Near(at(person), was) && turned(person).yaw == 8000, "or turns with them");
            yes(star, u"bCopyLocationToPlayer") = true;
            Expect(wrong(lead), "without a body there is no place");
            in(star, u"SkeletalMeshComponent") = &body, in(person, u"CylinderComponent") = &round, lead();
            Expect(Near(at(person), { 300, 400, 582.15f }), "and goes where they go");
            yes(star, u"bUseDynamicLightEnvironmentSwitch") = true;
            Expect(wrong(lead), "a body without its light");
            in(person, u"LightEnvironment") = &light, lead(), yes(star, u"bUserEvironmentSettings") = true, in(person, u"LightEnvironment") = nullptr, lead();
            in(person, u"CylinderComponent") = nullptr, in(info, u"ControllerList") = nullptr;
        }

        // Onto the ground
        {
            ScriptObject &shape = make(u"Engine.CylinderComponent"), &op = step({ { u"Target", { &person } } });
            in(person, u"CylinderComponent") = &shape, real(shape, u"CollisionRadius") = 20, real(shape, u"CollisionHeight") = 80;
            vector(op, u"Translation") = { 0, 0, 10 }, yes(op, u"bSnapToTerrain") = true;
            go(op);
            Expect(Near(at(person), { 0, 0, 92.15f }) && !yes(person, u"bCollideActors") && !yes(person, u"bCollideWorld"), "where nothing is below, their feet are there");
        }

        // What is in a room, and what stands on something
        {
            ScriptObject &room = actor(u"Engine.Volume", { 1000, 0, 0 }), &loose = actor(u"Engine.Actor", { 1010, 0, 0 }), &still = actor(u"Engine.Actor", { 1020, 0, 0 }), &cart = actor(u"Engine.Actor", { 0, 0, 0 }), &on_cart = actor(u"Engine.Actor", { 5, 0, 0 });
            ScriptObject &fixed = actor(u"Engine.Actor", { 1030, 0, 0 });
            constexpr uint8_t kSolid = 10;
            Field<uint8_t>(machine, loose, u"Physics") = Field<uint8_t>(machine, fixed, u"Physics") = kSolid, in(fixed, u"Base") = &room;
            for (ScriptObject* o : { &loose, &still, &fixed })
                put(room, u"Touching", *o);
            put(cart, u"Attached", on_cart), in(on_cart, u"Base") = &cart, vector(on_cart, u"Velocity") = { 1, 1, 1 }, vector(on_cart, u"RelativeLocation") = { 5, 0, 0 };
            ScriptObject& op = step({ { u"Target", { &cart } }, { u"CheckVolume", { &room } } });
            vector(op, u"Translation") = { 0, 100, 0 }, yes(op, u"bZeroVelocity") = true;
            go(op);
            Expect(Near(at(loose), { 1010, 100, 0 }) && Near(at(still), { 1020, 0, 0 }) && Near(at(fixed), { 1030, 0, 0 }) && Near(at(room), { 1000, 0, 0 }), "loose things in a room go along");
            Expect(Near(at(on_cart), { 5, 100, 0 }) && Near(vector(on_cart, u"Velocity"), {}), "and what stands on it");
            turned(op) = { 0, 16384, 0 }, yes(op, u"bUpdateRotation") = true, vector(op, u"Translation") = { 0, 100, 0 }, go(op);
            Expect(Near(at(loose), { 900, 10, 0 }) && turned(loose).yaw == 16384, "round the middle of the room");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

// Going, being put somewhere, pushing, touching and finding a free place. On a small package made here (no game data), where all
// things are upright cylinders. The comparison with the original is native/parity/script_test.cpp.

#include "components.h"
#include "test_types.h"
#include "world_checks.h"

#include <cmath>
#include <cstdio>
#include <functional>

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
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t four = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", four), Of("YPlane", four), Of("ZPlane", four), Of("WPlane", four) }), bounds = t.Structure("BoxSphereBounds", { Of("Origin", place), Of("BoxExtent", place), Real("SphereRadius") });
        const int32_t channels = t.Structure("LightingChannelContainer", { Flag("bInitialized"), Flag("Static"), Flag("Dynamic"), Flag("CompositeDynamic") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root) }, root);

        const int32_t object = m.Add("Class", "Actor", 0);
        std::vector<Member> own;
        for (const char* name : { "Owner", "Base", "BaseSkelComponent", "CollisionComponent", "PhysicsVolume", "PendingTouch", "WorldInfo", "Instigator" })
            own.push_back(One(name, root));
        for (const char* name : { "Attached", "Components", "AllComponents", "Touching", "Children", "GeneratedEvents", "LatentActions" })
            own.push_back(t.Things(name));
        for (const char* name : { "Location", "RelativeLocation", "Velocity", "Acceleration", "AngularVelocity", "Floor", "DrawScale3D", "PrePivot" })
            own.push_back(Of(name, place));
        for (const char* name : { "bStatic", "bHidden", "bDeleteMe", "bNoDelete", "bNetDirty", "bMovable", "bWorldGeometry", "bHardAttach", "bIgnoreBaseRotation", "bCollideActors", "bCollideWorld", "bCollideWhenPlacing", "bBlockActors", "bNoEncroachCheck",
                 "bCollideAsEncroacher", "bIgnoreEncroachers", "bPushedByEncroachers", "bJustTeleported", "bPendingDelete", "bIsMoving", "bTickIsDisabled", "bShadowParented", "bAlwaysEncroachCheck", "bForceNetUpdate", "bStationary", "bProjTarget",
                 "bCollideComplex", "bMoveIgnoresDestruction", "bForceOctreeSNFilter", "bComponentOutsideWorld", "bIgnoreRigidBodyPawns", "bTearOff", "bBounce" })
            own.push_back(Flag(name));
        own.insert(own.end(), { Named("BaseBoneName"), Of("Rotation", turns), Of("RelativeRotation", turns), Of("RotationRate", turns), Byte("Physics"), Byte("RemoteRole"), Byte("Role"), Byte("CollisionType"), Byte("ReplicatedCollisionType"), Flag("BlockRigidBody"), Real("DrawScale"), Real("LastRenderTime") });

        const int32_t note = build.Add(object, "Note", 0, kDefined | kNative, { { "What", "NameProperty", kParameter }, { "Who", "ObjectProperty", kParameter, root } }, nullptr).object;
        const int32_t turn_to = build.Add(object, "TurnTo", 0, kDefined | kNative, { { "To", "StructProperty", kParameter, turns } }, nullptr).object;
        // Events that say who they are for, and answer yes or no
        const auto heard = [&](int32_t owner, const char* name, std::vector<Member> given, int who, int answer) {
            if (answer >= 0)
                given.push_back({ "ReturnValue", "BoolProperty", kParameter | kResult });
            return std::pair{ name, build.Add(owner, name, 0, kDefined, given, [&, name](Code& c, const std::vector<Member>& v) {
                c.Variable(Op::FinalFunction, note).Name(name);
                if (who >= 0)
                    c.Variable(Op::LocalVariable, v[size_t(who)].object);
                else
                    c.Do(Op::NoObject);
                c.Do(Op::EndOfParameters).Do(Op::Return).Do(answer < 0 ? Op::Nothing : answer ? Op::True : Op::False);
            }).object };
        };
        const Member who{ "Other", "ObjectProperty", kParameter, root }, part{ "OtherComp", "ObjectProperty", kParameter, root }, where{ "HitLocation", "StructProperty", kParameter, place }, away{ "HitNormal", "StructProperty", kParameter, place },
            turn{ "NewRotation", "StructProperty", kParameter, turns };
        std::vector<std::pair<const char*, int32_t>> events{ { "Note", note }, heard(object, "Touch", { who, part, where, away }, 0, -1), heard(object, "Bump", { who, part, away }, 0, -1), heard(object, "HitWall", { away, who, part }, 1, -1),
            heard(object, "EncroachingOn", { who }, 0, 0) };
        for (const char* name : { "UnTouch", "RanInto", "EncroachedBy", "Attach", "Detach", "PhysicsVolumeChange", "ActorEnteredVolume", "ActorLeavingVolume", "PawnEnteredVolume", "PawnLeavingVolume", "HeadVolumeChange" })
            events.push_back(heard(object, name, { who }, 0, -1));
        events.push_back(heard(object, "BaseChange", {}, -1, -1)), events.push_back({ "TurnTo", turn_to });
        events.push_back({ "UpdatePawnRotation", build.Add(object, "UpdatePawnRotation", 0, kDefined, { turn }, [&](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, turn_to).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }).object });
        m.PutName(m.Data(build.AddClass("Actor", root, own, events, 0, "None", object).defaults), "None");
        const auto more = [&](const char* name, int32_t parent, std::vector<Member> variables, const auto& functions) {
            const int32_t cls = m.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> all = functions(cls);
            m.PutName(m.Data(build.AddClass(name, parent, variables, all, 0, "None", cls).defaults), "None");
            return cls;
        };
        using Functions = std::vector<std::pair<const char*, int32_t>>;
        t.Class("WorldInfo", object, { Byte("NetMode"), Real("TimeSeconds"), Flag("bBegunPlay") });
        t.Class("Trigger", object, {}), t.Class("Projectile", object, {}), t.Class("KActorFromStatic", object, {});
        more("Stubborn", object, {}, [&](int32_t cls) { return Functions{ heard(cls, "EncroachingOn", { who }, 0, 1) }; }); // it lets nobody be where it goes
        t.Class("Pawn", object, { One("Controller", root), One("Mesh", root), One("CylinderComponent", root), One("HeadVolume", root), One("PhysicsPushBody", root), Real("BaseEyeHeight"), Flag("bForceFloorCheck"), Flag("bCrawler") });
        const int32_t controller = more("Controller", object, { One("Pawn", root), Of("OldBasedRotation", turns) }, [&](int32_t cls) {
            return Functions{ heard(cls, "NotifyBump", { who, away }, 0, 0), heard(cls, "NotifyHitWall", { away, who }, 1, 0), heard(cls, "NotifyPhysicsVolumeChange", { who }, 0, -1), heard(cls, "NotifyHeadVolumeChange", { who }, 0, 0) };
        });
        more("Busy", controller, {}, [&](int32_t cls) { return Functions{ heard(cls, "NotifyBump", { who, away }, 0, 1), heard(cls, "NotifyHitWall", { away, who }, 1, 1) }; }); // it sees to that itself

        std::vector<Member> primitive{ One("Owner", root), Of("LocalToWorld", matrix), Of("CachedParentToWorld", matrix), Of("Bounds", bounds), Of("Translation", place), Of("Scale3D", place), Of("Rotation", turns), Of("LightingChannels", channels),
            Real("Scale"), Real("BoundsScale"), Real("LocalToWorldDeterminant"), Real("CachedMaxDrawDistance"), Real("MaxDrawDistance"), Real("LastRenderTime"), Whole("Scene"), t.Things("DecalList"), t.Things("DecalsToReattach"), Byte("TickGroup") };
        for (const char* name : { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "CollideActors", "BlockActors", "BlockRigidBody", "BlockZeroExtent", "BlockNonZeroExtent", "AlwaysCheckCollision", "AbsoluteTranslation", "AbsoluteRotation", "AbsoluteScale",
                 "bAcceptsLights", "bUsePrecomputedShadows", "bDontForceEnableDynamicChannel", "bHasExplicitShadowParent", "CastShadow", "bCastDynamicShadow", "bWasSNFiltered" })
            primitive.push_back(Flag(name));
        for (const char* name : { "FogVolumeComponent", "LightEnvironment", "PreviousLightEnvironment", "ShadowParent", "BodyInstance", "PhysMaterialOverride" })
            primitive.push_back(One(name, root));
        const int32_t component = t.Class("PrimitiveComponent", root, primitive);
        t.Class("CylinderComponent", component, { Real("CollisionRadius"), Real("CollisionHeight") });
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.05f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.05f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }
}

int main()
{
    std::string error;
    ScriptProgram program;
    auto package = Package::Parse(Engine(), error);
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto turned = [&](ScriptObject& o) -> Rotator& { return Field<Rotator>(machine, o, u"Rotation"); };
        const auto at = [&](ScriptObject& o) -> Vector& { return vector(o, u"Location"); };
        const auto physics = [&](ScriptObject& o) -> uint8_t& { return Field<uint8_t>(machine, o, u"Physics"); };
        const auto put = [&](ScriptObject& o, const char16_t* n, ScriptObject& what) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = &what;
        };
        const auto has = [&](ScriptObject& o, const char16_t* n, ScriptObject& what) {
            const ScriptArray& a = Field<ScriptArray>(machine, o, n);
            for (int32_t i = 0; i < a.count; i++)
                if (reinterpret_cast<ScriptObject**>(a.data)[i] == &what)
                    return true;
            return false;
        };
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
        struct Heard
        {
            ScriptObject* by;
            std::u16string what;
            ScriptObject* who;
        };
        std::vector<Heard> heard;
        std::function<void(const Heard&)> answers; // what a script would do when it hears something
        machine.Register(u"Engine.Actor.Note", [&](NativeCall& call) {
            heard.push_back({ call.self, std::u16string(world.Names().Text(call.Get<ScriptName>(0).index)), call.Get<ScriptObject*>(1) });
            if (answers)
                answers(Heard(heard.back()));
        });
        machine.Register(u"Engine.Actor.TurnTo", [&](NativeCall& call) { turned(*call.self) = call.Get<Rotator>(0); });
        const auto told = [&](ScriptObject& by, const char16_t* what, ScriptObject* who) {
            int n = 0;
            for (const Heard& h : heard)
                n += h.by == &by && h.what == what && h.who == who;
            return n;
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };

        // Each part has a world of its own.
        struct Place
        {
            EngineState state;
            ScriptObject* info = nullptr;
        };
        const auto place = [&] {
            auto p = std::make_unique<Place>();
            p->info = &make(u"Engine.WorldInfo");
            p->state.levels.resize(1), p->state.levels[0].actors = { p->info }, p->state.playing = true;
            in(*p->info, u"PhysicsVolume") = p->info, yes(*p->info, u"bBegunPlay") = true;
            heard.clear();
            return p;
        };
        const auto thing = [&](Place& p, const char16_t* kind, const Vector& where, float radius, float height) -> ScriptObject& {
            ScriptObject &o = make(kind), &c = make(u"Engine.CylinderComponent");
            yes(o, u"bMovable") = true, real(o, u"DrawScale") = 1, vector(o, u"DrawScale3D") = { 1, 1, 1 }, in(o, u"WorldInfo") = in(o, u"PhysicsVolume") = p.info, at(o) = where;
            for (const char16_t* flag : { u"bCollideActors", u"bCollideWorld", u"bBlockActors" })
                yes(o, flag) = true;
            vector(c, u"Scale3D") = { 1, 1, 1 }, real(c, u"Scale") = real(c, u"BoundsScale") = 1, real(c, u"CollisionRadius") = radius, real(c, u"CollisionHeight") = height;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                yes(c, flag) = true;
            put(o, u"Components", c), in(o, u"CollisionComponent") = &c;
            if (program.IsA(o.type->id, program.Find(u"Engine.Pawn")))
                in(o, u"CylinderComponent") = &c, in(o, u"HeadVolume") = p.info;
            AttachComponent(machine, p.state, c, &o, ActorToWorld(machine, o));
            return o;
        };
        const auto wall = [&](Place& p, const Vector& where, float radius, float height) -> ScriptObject& {
            ScriptObject& o = thing(p, u"Engine.Actor", where, radius, height);
            yes(o, u"bWorldGeometry") = true;
            return o;
        };
        const auto component = [&](ScriptObject& o) -> ScriptObject& { return *in(o, u"CollisionComponent"); };
        const auto shown_at = [&](ScriptObject& o) { return Inside(machine, component(o), u"Bounds").Get<Vector>(u"Origin"); };

        // Going
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &pillar = wall(*p, { 200, 0, 0 }, 30, 100);
            LineHit hit;
            bool went = MoveActor(machine, p->state, man, { 50, 10, 0 }, { 0, 100, 0 }, 0, hit);
            Expect(went && !hit.actor && hit.time == 1 && Near(at(man), { 50, 10, 0 }) && turned(man).yaw == 100 && Near(shown_at(man), at(man)), "a free way");
            went = MoveActor(machine, p->state, man, { 0, -10, 0 }, {}, 0, hit);
            went = MoveActor(machine, p->state, man, { 300, 0, 0 }, {}, 0, hit);
            Expect(went && hit.actor == &pillar && hit.time < 1 && at(man).x < 150.01f && at(man).x > 145 && Near(hit.normal, { -1, 0, 0 }), "as far as the pillar");
            Expect(heard.empty(), "a wall of the level tells nobody that it was met");
            const Vector before = at(man);
            MoveActor(machine, p->state, man, { 0, 0, 0 }, turned(man), 0, hit);
            Expect(at(man) == before && !hit.actor, "nowhere to go");
            yes(man, u"bCollideWorld") = false, yes(man, u"bBlockActors") = false;
            MoveActor(machine, p->state, man, { 300, 0, 0 }, {}, 0, hit);
            Expect(Near(at(man).x, before.x + 300) && !hit.actor, "through it, if it does not collide with the world");
            yes(man, u"bStatic") = true;
            Expect(!MoveActor(machine, p->state, man, { 10, 0, 0 }, {}, 0, hit) && Near(at(man).x, before.x + 300), "a fixed thing does not go");
            yes(man, u"bStatic") = false, yes(man, u"bDeleteMe") = true;
            Expect(!MoveActor(machine, p->state, man, { 10, 0, 0 }, {}, 0, hit), "one that is gone does not go");
        }

        // Flying
        {
            constexpr uint8_t kFalling = 2, kProjectile = 6;
            auto p = place();
            ScriptObject &ball = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 10, 10), &pillar = thing(*p, u"Engine.Actor", { 100, 0, 0 }, 30, 100), &other = thing(*p, u"Engine.Actor", { -100, 0, 0 }, 30, 100);
            Vector &speed = vector(ball, u"Velocity"), &push = vector(ball, u"Acceleration");
            const auto flies = [&](const Vector& from, const Vector& by, float seconds) { at(ball) = from, speed = by, heard.clear(), FollowActor(machine, p->state, ball), PerformPhysics(machine, p->state, ball, seconds); };
            physics(ball) = kProjectile, push = { 0, 0, 10 };
            flies({}, {}, 0.5f);
            Expect(speed == Vector{ 0, 0, 5 } && Near(at(ball), { 0, 0, 2.5f }), "a thing flies faster and faster");
            flies({}, { 0, 8, 6 }, 0.5f);
            const float all = std::sqrt(64.0f + 121.0f);
            Expect(Near(speed, { 0, 80 / all, 110 / all }) && Near(at(ball), { 0, 40 / all, 55 / all }), "as fast as it is pushed at most");
            push = {}, flies({}, { 200, 0, 0 }, 0.5f);
            Expect(at(ball).x > 55 && at(ball).x < 60.01f && told(ball, u"HitWall", &pillar) == 1 && speed.x == 200, "it hears what it flew into");
            const auto bounces = [&](const Heard& h) {
                if (h.by == &ball && h.what == u"HitWall")
                    speed.x = -speed.x;
            };
            yes(ball, u"bBounce") = true, answers = bounces, flies({}, { 200, 0, 0 }, 0.5f);
            Expect(at(ball).x > 15 && at(ball).x < 21 && speed.x == -200 && told(ball, u"HitWall", &pillar) == 1, "and flies on from there if it bounces");
            flies({}, { 1000, 0, 0 }, 1);
            Expect(told(ball, u"HitWall", &pillar) == 2 && told(ball, u"HitWall", &other) == 1 && at(ball).x > 55, "three times in one turn at most");
            answers = [&](const Heard& h) { yes(*h.by, u"bDeleteMe") = h.what == u"HitWall"; }, turned(ball) = {}, Field<Rotator>(machine, ball, u"RotationRate") = { 0, 1000, 0 }, flies({}, { 200, 0, 0 }, 0.5f);
            Expect(told(ball, u"HitWall", &pillar) == 1 && at(ball).x > 55 && turned(ball).yaw == 0, "one that is gone then does nothing more");
            yes(ball, u"bDeleteMe") = false, answers = nullptr, flies({}, { 0, 10, 0 }, 0.5f);
            Expect(turned(ball).yaw == 500 && Near(at(ball), { 0, 5, 0 }), "it turns while it flies");
            answers = [&](const Heard&) { physics(ball) = kFalling; };
            Expect(refused([&] { flies({}, { 200, 0, 0 }, 0.5f); }), "one that falls after that is not written, and says so");
            ScriptObject& shot = thing(*p, u"Engine.Projectile", { 0, 500, 0 }, 1, 1);
            physics(shot) = kProjectile, answers = nullptr;
            Expect(refused([&] { PerformPhysics(machine, p->state, shot, 0.1f); }), "nor is the flight of a shot");
            physics(shot) = 12;
            Expect(refused([&] { PerformPhysics(machine, p->state, shot, 0.1f); }), "nor other ways to move");
            ScriptObject& plank = thing(*p, u"Engine.KActorFromStatic", { 0, -200, 0 }, 10, 10);
            thing(*p, u"Engine.Actor", { 100, -200, 0 }, 10, 10);
            LineHit hit;
            Expect(refused([&] { MoveActor(machine, p->state, plank, { 100, 0, 0 }, {}, 0, hit); }), "nor a thing that comes loose when something hits it");
        }

        // Between two walls
        {
            const auto goes_on = [](const Vector& way, const Vector& second, const Vector& first) {
                Vector now = way;
                AlongTwoWalls(way, now, second, first, 0.25f);
                return now;
            };
            const float half = std::sqrt(0.5f);
            Expect(Near(goes_on({ 4, 0, 4 }, { -1, 0, 0 }, { -half, half, 0 }), { 0, 0, 3 }), "along the second wall, if the two face the same side");
            Expect(goes_on({ 4, 0, 0 }, { -1, 0, 0 }, { -half, half, 0 }) == Vector{}, "nowhere, if that leads no further");
            Expect(Near(goes_on({ 4, 4, 8 }, { -1, 0, 0 }, { 0, -1, 0 }), { 0, 0, 6 }) && Near(goes_on({ 4, 4, -8 }, { -1, 0, 0 }, { 0, -1, 0 }), { 0, 0, -6 }), "along the edge in their corner");
            Expect(Near(goes_on({ 4, 4, 8 }, { -half, 0, half }, { half, 0, -half }), {}), "but there is none between walls that face each other");
        }

        // Running into others
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &other = thing(*p, u"Engine.Pawn", { 100, 0, 0 }, 20, 40), &area = thing(*p, u"Engine.Trigger", { 40, 0, 0 }, 5, 40);
            yes(area, u"bBlockActors") = yes(area, u"bCollideWorld") = false;
            LineHit hit;
            MoveActor(machine, p->state, man, { 100, 0, 0 }, {}, 0, hit);
            Expect(hit.actor == &other && at(man).x < 60.01f && at(man).x > 55, "as far as somebody else");
            Expect(told(man, u"Bump", &other) == 1 && told(other, u"Bump", &man) == 1, "both know that they met");
            Expect(told(man, u"Touch", &area) == 1 && told(area, u"Touch", &man) == 1 && has(man, u"Touching", area) && has(area, u"Touching", man), "it touches what lies on its way");
            Expect(told(man, u"Touch", &other) == 0, "but not who stopped it");
            heard.clear();
            MoveActor(machine, p->state, man, { -200, 0, 0 }, {}, 0, hit);
            Expect(told(man, u"UnTouch", &area) == 1 && told(area, u"UnTouch", &man) == 1 && !has(man, u"Touching", area) && !has(area, u"Touching", man), "and lets go when it leaves");
            in(man, u"Controller") = &make(u"Engine.Controller"), in(other, u"Controller") = &make(u"Engine.Busy");
            heard.clear();
            MoveActor(machine, p->state, man, { 400, 0, 0 }, {}, 0, hit);
            Expect(told(*in(man, u"Controller"), u"NotifyBump", &other) == 1 && told(man, u"Bump", &other) == 1, "the controller hears of it first");
            Expect(told(*in(other, u"Controller"), u"NotifyBump", &man) == 1 && told(other, u"Bump", &man) == 0, "and may see to it alone");
            heard.clear();
            yes(component(other), u"BlockActors") = false;
            MoveActor(machine, p->state, man, { 30, 0, 0 }, {}, 0, hit);
            Expect(!hit.actor && told(man, u"Touch", &other) == 1, "who does not stop others is touched");
        }

        // A second part that touches
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &area = thing(*p, u"Engine.Trigger", { 100, 0, 200 }, 10, 40), &hat = make(u"Engine.CylinderComponent");
            yes(area, u"bBlockActors") = yes(area, u"bCollideWorld") = false;
            vector(hat, u"Scale3D") = { 1, 1, 1 }, real(hat, u"Scale") = real(hat, u"BoundsScale") = 1, real(hat, u"CollisionRadius") = 10, real(hat, u"CollisionHeight") = 10, vector(hat, u"Translation") = { 0, 0, 200 };
            for (const char16_t* flag : { u"CollideActors", u"BlockNonZeroExtent" })
                yes(hat, flag) = true;
            put(man, u"Components", hat);
            AttachComponent(machine, p->state, hat, &man, ActorToWorld(machine, man));
            LineHit hit;
            MoveActor(machine, p->state, man, { 100, 0, 0 }, {}, 0, hit);
            const bool without = told(man, u"Touch", &area) == 0;
            MoveActor(machine, p->state, man, { -100, 0, 0 }, {}, 0, hit);
            yes(hat, u"AlwaysCheckCollision") = true, heard.clear();
            MoveActor(machine, p->state, man, { 100, 0, 0 }, {}, 0, hit);
            Expect(without && told(man, u"Touch", &area) == 1 && told(area, u"Touch", &man) == 1, "a part that always looks what it touches");

            // While the actors have their turns, only what something can run into is there at once
            const auto part_at = [&] { return Field<Matrix>(machine, hat, u"LocalToWorld").m[3][0]; };
            const auto main_at = [&] { return Field<Matrix>(machine, *in(man, u"CollisionComponent"), u"LocalToWorld").m[3][0]; };
            const auto goes = [&](float x) { MoveActor(machine, p->state, man, { x - at(man).x, 0, 0 }, {}, 0, hit); };
            goes(0), p->state.ticking = true, goes(10);
            Expect(part_at() == 10 && main_at() == 10 && !yes(hat, u"bNeedsUpdateTransform"), "what always looks what it touches goes along at once");
            yes(hat, u"AlwaysCheckCollision") = false, goes(20);
            Expect(part_at() == 10 && main_at() == 20 && yes(hat, u"bNeedsUpdateTransform"), "another part waits until all have had their turns");
            UpdateActorComponents(machine, p->state, man);
            Expect(part_at() == 20 && !yes(hat, u"bNeedsUpdateTransform"), "and comes then");
            p->state.ticked_late = true, goes(30);
            Expect(part_at() == 30, "or at once after that"), p->state.ticked_late = false;
            PutActor(machine, p->state, man, { 40, 0, 0 }, true, false);
            Expect(at(man).x == 40 && part_at() == 30 && main_at() == 40, "also when they are put somewhere");
            yes(hat, u"bAttached") = false, yes(hat, u"AlwaysCheckCollision") = true, goes(50);
            Expect(!yes(hat, u"bAttached") && main_at() == 50, "and what is not in the world does not come into it"), yes(hat, u"bAttached") = true;
            p->state.ticking = false;
        }

        // Carrying others
        {
            auto p = place();
            ScriptObject &cart = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 50, 10), &box = thing(*p, u"Engine.Actor", { 30, 0, 21 }, 5, 10), &man = thing(*p, u"Engine.Pawn", { -20, 0, 51 }, 10, 40), &lamp = thing(*p, u"Engine.Actor", { 0, 60, 0 }, 1, 1);
            in(man, u"Controller") = &make(u"Engine.Controller");
            for (ScriptObject* o : { &box, &man, &lamp })
            {
                in(*o, u"Base") = &cart, put(cart, u"Attached", *o);
                vector(*o, u"RelativeLocation") = at(*o);
            }
            yes(lamp, u"bHardAttach") = true, yes(lamp, u"bBlockActors") = false;
            LineHit hit;
            MoveActor(machine, p->state, cart, { 10, 20, 0 }, {}, 0, hit);
            Expect(Near(at(cart), { 10, 20, 0 }) && Near(at(box), { 40, 20, 21 }) && Near(at(man), { -10, 20, 51 }) && Near(at(lamp), { 10, 80, 0 }), "what stands on it or is fixed to it comes along");
            Expect(Near(vector(box, u"RelativeLocation"), { 30, 0, 21 }), "and stays where it was on it");
            MoveActor(machine, p->state, cart, { 0, 0, 0 }, { 0, 16384, 0 }, 0, hit);
            Expect(Near(at(box), { 10, 50, 21 }) && turned(box).yaw == 16384 && Near(at(lamp), { -50, 20, 0 }) && turned(lamp).yaw == 16384, "it turns with it");
            Expect(turned(*in(man, u"Controller")).yaw == 16384 && turned(man).yaw == 16384, "who controls a person turns too");
            const Rotator was = turned(*in(man, u"Controller"));
            yes(man, u"bIgnoreBaseRotation") = true;
            const Vector stands = at(man);
            MoveActor(machine, p->state, cart, { 0, 0, 0 }, { 0, 0, 0 }, 0, hit);
            Expect(Near(at(man), stands) && turned(*in(man, u"Controller")) == was, "but not one that ignores it");
        }

        // What it carries cannot go: all goes back
        {
            auto p = place();
            ScriptObject &cart = thing(*p, u"Engine.Stubborn", { 0, 0, 0 }, 50, 10), &box = thing(*p, u"Engine.Actor", { 30, 0, 21 }, 5, 10);
            wall(*p, { 80, 0, 40 }, 10, 15);
            in(box, u"Base") = &cart, put(cart, u"Attached", box), vector(box, u"RelativeLocation") = at(box);
            physics(cart) = 7; // it pushes
            LineHit hit;
            const bool went = MoveActor(machine, p->state, cart, { 100, 0, 15 }, {}, 0, hit);
            Expect(!went && Near(at(cart), { 0, 0, 0 }) && Near(at(box), { 30, 0, 21 }) && told(cart, u"EncroachingOn", &box) == 1, "the one that carries goes back if something on it stays behind");
            const bool regardless = MoveActor(machine, p->state, cart, { 100, 0, 15 }, {}, kMoveRegardless, hit);
            Expect(regardless && Near(at(cart), { 100, 0, 15 }), "unless it goes regardless");
        }

        // Pushing
        {
            auto p = place();
            ScriptObject &lift = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 50, 20), &man = thing(*p, u"Engine.Pawn", { 100, 0, 0 }, 20, 40);
            physics(lift) = 7, yes(man, u"bPushedByEncroachers") = true;
            LineHit hit;
            const bool went = MoveActor(machine, p->state, lift, { 60, 0, 0 }, {}, 0, hit);
            Expect(went && Near(at(lift), { 60, 0, 0 }) && at(man).x - at(lift).x > 69.9f && Near(at(man).y, 0) && yes(man, u"bForceFloorCheck"), "it pushes somebody along");
            Expect(told(lift, u"EncroachingOn", &man) == 0 && told(lift, u"RanInto", &man) == 1 && told(man, u"EncroachedBy", &lift) == 1 && yes(lift, u"bBlockActors"), "and tells both");
            yes(man, u"bPushedByEncroachers") = false, heard.clear();
            const Vector stays = at(man);
            Expect(MoveActor(machine, p->state, lift, { 40, 0, 0 }, {}, 0, hit) && told(lift, u"EncroachingOn", &man) == 1 && at(man) == stays, "who is not pushed is asked about");

            ScriptObject &door = thing(*p, u"Engine.Stubborn", { 0, 500, 0 }, 50, 20), &other = thing(*p, u"Engine.Pawn", { 100, 500, 0 }, 20, 40), &area = thing(*p, u"Engine.Trigger", { 0, 600, 0 }, 40, 20);
            physics(door) = 7, yes(area, u"bBlockActors") = yes(area, u"bCollideWorld") = false;
            Expect(!MoveActor(machine, p->state, door, { 60, 0, 0 }, { 0, 5, 0 }, 0, hit) && Near(at(door), { 0, 500, 0 }) && turned(door).yaw == 0 && Near(shown_at(door), at(door)) && told(other, u"EncroachedBy", &door) == 0, "one that lets nobody be there stays itself");
            Expect(MoveActor(machine, p->state, door, { 0, 50, 0 }, {}, 0, hit) && has(door, u"Touching", area) && has(area, u"Touching", door), "it touches what it does not push");
            yes(door, u"bNoEncroachCheck") = true;
            Expect(MoveActor(machine, p->state, door, { 60, -50, 0 }, {}, 0, hit) && Near(at(door), { 60, 500, 0 }), "it goes anyway if it does not look");
        }

        // One that turns takes others round
        {
            auto p = place();
            ScriptObject &wheel = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 50, 20), &man = thing(*p, u"Engine.Pawn", { 65, 0, 0 }, 20, 40);
            physics(wheel) = 7, yes(man, u"bPushedByEncroachers") = true;
            LineHit hit;
            MoveActor(machine, p->state, wheel, { 0, 0, 0 }, { 0, 2048, 0 }, 0, hit);
            Expect(at(man).y > 5 && at(man).x > 65, "one that turns pushes somebody round");
        }

        // Those who are not in the way of one that pushes
        {
            auto p = place();
            ScriptObject &lift = thing(*p, u"Engine.Stubborn", { 0, 0, 0 }, 50, 20), &rider = thing(*p, u"Engine.Actor", { 0, 100, 0 }, 20, 20), &ghost = thing(*p, u"Engine.Actor", { 0, -100, 0 }, 20, 20), &rock = wall(*p, { 100, 0, 0 }, 20, 20);
            physics(lift) = 7, in(rider, u"Base") = &lift;
            LineHit hit;
            Expect(MoveActor(machine, p->state, lift, { 60, 0, 0 }, {}, 0, hit) && told(lift, u"EncroachingOn", &rock) == 0 && told(rock, u"EncroachedBy", &lift) == 0, "one that pushes goes into the level");
            Expect(MoveActor(machine, p->state, lift, { -60, 60, 0 }, {}, 0, hit) && told(lift, u"EncroachingOn", &rider) == 0 && told(rider, u"EncroachedBy", &lift) == 0, "and to what stands on it");
            at(lift) = {}, FollowActor(machine, p->state, lift);
            yes(lift, u"bCollideActors") = false;
            Expect(MoveActor(machine, p->state, lift, { 0, -60, 0 }, {}, 0, hit) && told(lift, u"EncroachingOn", &ghost) == 0, "one that does not collide goes anywhere");

            ScriptObject &first = thing(*p, u"Engine.Stubborn", { 1000, 0, 0 }, 50, 20), &second = thing(*p, u"Engine.Actor", { 1100, 0, 0 }, 20, 20), &area = thing(*p, u"Engine.Trigger", { 1000, 100, 0 }, 20, 20);
            physics(first) = physics(second) = 7, yes(second, u"bPushedByEncroachers") = true, yes(area, u"bBlockActors") = yes(area, u"bCollideWorld") = false;
            Expect(MoveActor(machine, p->state, first, { 60, 0, 0 }, {}, 0, hit) && Near(at(second), { 1100, 0, 0 }) && told(first, u"EncroachingOn", &second) == 0, "two that push do not meet");
            at(first) = { 1000, 0, 0 }, FollowActor(machine, p->state, first);
            MoveActor(machine, p->state, first, { 0, 60, 0 }, {}, 0, hit);
            const bool touched = has(first, u"Touching", area);
            MoveActor(machine, p->state, first, { 0, -60, 0 }, {}, 0, hit);
            Expect(touched && !has(first, u"Touching", area) && told(area, u"UnTouch", &first) == 1, "it lets go of what it touched");
        }

        // How far something is taken round
        {
            auto p = place();
            ScriptObject &wheel = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 50, 20), &box = thing(*p, u"Engine.Actor", { 65, 0, 0 }, 20, 40);
            physics(wheel) = 7, yes(box, u"bPushedByEncroachers") = true;
            LineHit hit;
            MoveActor(machine, p->state, wheel, { 0, 0, 0 }, { 0, 4096, 0 }, 0, hit);
            Expect(Near(at(box), { 65 + (65 * std::cos(0.3927f) - 65) * 1.5f, 65 * std::sin(0.3927f) * 1.5f, 0 }, 0.1f), "it goes half as far again as the wheel");
        }

        // What is taken along, more closely
        {
            auto p = place();
            ScriptObject &cart = thing(*p, u"Engine.Actor", { 0, 0, 0 }, 50, 10), &lamp = thing(*p, u"Engine.Actor", { 0, 80, 0 }, 5, 5), &sign = thing(*p, u"Engine.Actor", { 0, -80, 0 }, 5, 5), &hand = thing(*p, u"Engine.Actor", { -80, 0, 0 }, 5, 5);
            for (ScriptObject* o : { &lamp, &sign, &hand })
                in(*o, u"Base") = &cart, put(cart, u"Attached", *o), vector(*o, u"RelativeLocation") = at(*o), yes(*o, u"bHardAttach") = true;
            yes(lamp, u"bBlockActors") = false, in(hand, u"BaseSkelComponent") = &hand, vector(sign, u"RelativeLocation") = { 0, -90, 0 };
            LineHit hit;
            MoveActor(machine, p->state, cart, { 10, 0, 0 }, {}, 0, hit);
            Expect(Near(at(lamp), { 10, 80, 0 }) && Near(at(sign), { 10, -80, 0 }), "one that is fixed and blocks goes by the same way, not to its place");
            Expect(Near(at(hand), { -80, 0, 0 }), "one on a bone waits for the bone");
            MoveActor(machine, p->state, cart, { 0, 0, 0 }, { 0, 7, 0 }, 0, hit);
            Expect(turned(sign).yaw == 4 && turned(cart).yaw == 7, "the smallest turns do not count for what stands on it");
            wall(*p, { 60, 80, 0 }, 10, 50);
            const bool went = MoveActor(machine, p->state, cart, { 80, 0, 0 }, { 0, 7, 0 }, 0, hit);
            Expect(!went && Near(at(cart), { 10, 0, 0 }) && Near(at(lamp), { 10, 80, 0 }), "if one that is fixed to it cannot go, it does not go either");
        }
        {
            auto p = place();
            ScriptObject &cart = thing(*p, u"Engine.Stubborn", { 0, 0, 0 }, 50, 10), &man = thing(*p, u"Engine.Pawn", { 30, 0, 51 }, 10, 40);
            in(man, u"Controller") = &make(u"Engine.Controller"), in(man, u"Base") = &cart, put(cart, u"Attached", man), vector(man, u"RelativeLocation") = at(man), physics(cart) = 7;
            LineHit hit;
            Expect(MoveActor(machine, p->state, cart, { 10, 0, 0 }, {}, 0, hit) && told(cart, u"EncroachingOn", &man) == 0, "who comes along is not in the way");
            wall(*p, { 70, 0, 60 }, 10, 40);
            Field<Rotator>(machine, *in(man, u"Controller"), u"Rotation").yaw = 100;
            Expect(!MoveActor(machine, p->state, cart, { 60, 0, 15 }, { 0, 400, 0 }, 0, hit) && turned(*in(man, u"Controller")).yaw == 100 && Near(at(man), { 40, 0, 51 }), "going back turns the one who controls it back too");
        }

        // What stops and what does not
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &other = thing(*p, u"Engine.Pawn", { 100, 0, 0 }, 20, 40), &floor = wall(*p, { 0, 0, -60 }, 1000, 10);
            LineHit hit;
            in(man, u"Base") = &other;
            MoveActor(machine, p->state, man, { 60, 0, 0 }, {}, kMoveWithoutBase, hit);
            Expect(!hit.actor && at(man).x == 60 && told(man, u"Touch", &other) == 0, "carried along, what it stands on does not stop it");
            in(man, u"Base") = nullptr, at(man) = {}, FollowActor(machine, p->state, man), in(other, u"Base") = &man;
            MoveActor(machine, p->state, man, { 60, 0, 0 }, {}, 0, hit);
            Expect(!hit.actor && at(man).x == 60 && told(man, u"Touch", &other) == 0, "nor what stands on it");
            in(other, u"Base") = nullptr, at(man) = {}, FollowActor(machine, p->state, man), yes(man, u"bCollideWorld") = false;
            MoveActor(machine, p->state, man, { 60, 0, 0 }, {}, 0, hit);
            Expect(hit.actor == &other, "one that does not collide with the world is stopped by others");
            (void)floor;
        }

        // Being put somewhere: what does not matter then
        {
            auto p = place();
            ScriptObject &guard = thing(*p, u"Engine.Stubborn", { 0, 0, 0 }, 20, 40), &hat = thing(*p, u"Engine.Actor", { 0, 0, 60 }, 5, 5);
            thing(*p, u"Engine.Pawn", { 200, 0, 0 }, 20, 40), wall(*p, { 200, 0, 60 }, 30, 10);
            in(hat, u"Base") = &guard, put(guard, u"Attached", hat);
            Expect(PutActor(machine, p->state, guard, { 205, 0, 0 }, true, false) && told(guard, u"EncroachingOn", nullptr) == 0 && Near(at(guard), { 205, 0, 0 }) && Near(at(hat), { 205, 0, 60 }), "anywhere: it does not ask who is there, nor does what it carries");
        }

        // Sliding along a wall
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &floor = wall(*p, { 0, 0, -60 }, 1000, 10);
            SlideActor(machine, p->state, man, { 100, 0, -100 });
            Expect(at(man).x > 90 && at(man).z < -9 && at(man).z > -10.01f, "along the floor");
            Expect(SlideActor(machine, p->state, man, { 0, 0, 30 }) && at(man).z > 19, "and up again");
            wall(*p, { 200, 0, 0 }, 30, 100);
            Expect(refused([&] { SlideActor(machine, p->state, man, { 100, 0, 0 }); }), "stepping over a wall is not written");
            ScriptObject& pillar = wall(*p, { 200, 500, 0 }, 30, 100);
            at(man) = { 0, 510, -5 }, FollowActor(machine, p->state, man), heard.clear();
            SlideActor(machine, p->state, man, { 300, 60, -150 });
            Expect(told(man, u"HitWall", &pillar) == 1 && at(man).x > 140 && at(man).y > 555 && at(man).z < -9, "into a corner of the floor and a pillar, and along both");
            at(man) = { 0, 500, -5 }, FollowActor(machine, p->state, man), in(man, u"Controller") = &make(u"Engine.Busy"), heard.clear();
            SlideActor(machine, p->state, man, { 300, 60, -150 });
            Expect(told(man, u"HitWall", &pillar) == 0 && told(*in(man, u"Controller"), u"NotifyHitWall", &pillar) == 1, "the controller may see to a wall alone");
            (void)floor;
        }

        // Being put somewhere
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &floor = wall(*p, { 0, 0, -60 }, 1000, 10), &box = thing(*p, u"Engine.Actor", { 0, 0, 60 }, 5, 5), &cart = thing(*p, u"Engine.Actor", { -300, 0, 0 }, 5, 5);
            in(box, u"Base") = &man, put(man, u"Attached", box), in(man, u"Base") = &cart, put(cart, u"Attached", man);
            Expect(PutActor(machine, p->state, man, { 200, 0, 0 }, false, false) && Near(at(man), { 200, 0, 0 }) && Near(at(box), { 200, 0, 60 }) && yes(man, u"bJustTeleported") && Near(shown_at(man), at(man)), "a free place, with what it carries");
            Expect(!in(man, u"Base") && !has(cart, u"Attached", man), "off what it stood on");
            Expect(PutActor(machine, p->state, man, { 300, 0, -30 }, false, false) && at(man).z > -10.01f && at(man).z < -7, "out of the floor");
            Expect(!PutActor(machine, p->state, man, { 0, 0, -60 }, false, false) && Near(at(man).x, 300), "nowhere in the floor");
            Expect(PutActor(machine, p->state, man, { 0, 0, -60 }, true, false) && Near(at(man), { 0, 0, -60 }), "anywhere, if that is wanted");
            yes(man, u"bCollideWorld") = false;
            ScriptObject& area = thing(*p, u"Engine.Trigger", { 500, 0, 500 }, 40, 20);
            yes(area, u"bBlockActors") = false, heard.clear();
            Expect(PutActor(machine, p->state, man, { 500, 0, 500 }, false, true) && has(man, u"Touching", area) && told(area, u"Touch", &man) == 1, "it touches what is there");
            in(man, u"Base") = &cart;
            PutActor(machine, p->state, man, { 0, 0, 500 }, false, true);
            Expect(in(man, u"Base") == &cart && !has(man, u"Touching", area), "carried: it keeps what it stands on");
            yes(man, u"bMovable") = false;
            Expect(!PutActor(machine, p->state, man, { 5, 0, 500 }, true, false) && Near(at(man), { 0, 0, 500 }), "a fixed thing stays");
            (void)floor;
        }
        {
            auto p = place();
            ScriptObject &guard = thing(*p, u"Engine.Stubborn", { 0, 0, 0 }, 20, 40), &other = thing(*p, u"Engine.Pawn", { 200, 0, 0 }, 20, 40);
            Expect(!PutActor(machine, p->state, guard, { 210, 0, 0 }, false, false) && Near(at(guard), { 0, 0, 0 }) && told(guard, u"EncroachingOn", &other) == 1, "not where somebody is, if it says so");
            yes(guard, u"bNoEncroachCheck") = true;
            Expect(PutActor(machine, p->state, guard, { 210, 0, 0 }, false, false) && Near(at(guard), { 210, 0, 0 }), "unless it does not look");
        }

        // Another way to collide
        {
            auto p = place();
            ScriptObject &man = thing(*p, u"Engine.Pawn", { 0, 0, 0 }, 20, 40), &other = thing(*p, u"Engine.Actor", { 10, 0, 0 }, 20, 40);
            enum : uint8_t { kNone = 1, kTouchAll = 4, kTouchWeapons = 5 };
            SetCollisionType(machine, p->state, other, kNone);
            Expect(!yes(other, u"bCollideActors") && !yes(component(other), u"CollideActors") && yes(component(other), u"bAttached") && Field<uint8_t>(machine, other, u"ReplicatedCollisionType") == kNone && yes(other, u"bNetDirty") && heard.empty(), "nothing runs into it");
            SetCollisionType(machine, p->state, other, kTouchAll);
            Expect(yes(other, u"bCollideActors") && !yes(other, u"bBlockActors") && told(man, u"Touch", &other) == 1 && told(other, u"Touch", &man) == 1 && has(other, u"Touching", man), "it is touched at once where it is");
            heard.clear(), SetCollisionType(machine, p->state, other, kTouchWeapons);
            Expect(heard.empty() && !yes(component(other), u"BlockNonZeroExtent") && has(other, u"Touching", man), "one that collided before is not asked again");
            SetCollisionType(machine, p->state, other, kNone);
            Expect(told(man, u"UnTouch", &other) == 1 && told(other, u"UnTouch", &man) == 1 && !has(man, u"Touching", other), "and let go");
            p->state.playing = false, heard.clear(), SetCollisionType(machine, p->state, other, kTouchAll);
            Expect(yes(other, u"bCollideActors") && heard.empty(), "before the game is played nobody is told");
        }

        // A free place
        {
            auto p = place();
            wall(*p, { 0, 0, -10 }, 1000, 10);
            const Vector size{ 20, 20, 40 };
            const auto find = [&](Vector where, Vector extent = Vector{ 20, 20, 40 }) {
                const bool found = FindSpot(machine, p->state, extent, where, false);
                return std::pair{ found, where };
            };
            auto [found, where] = find({ 0, 0, 200 });
            Expect(found && where == Vector{ 0, 0, 200 }, "it is free already");
            std::tie(found, where) = find({ 0, 0, 30 });
            Expect(found && where.z > 40 && where.z < 43 && where.x == 0, "a little further up");
            std::tie(found, where) = find({ 0, 0, -10 });
            Expect(!found, "none in the middle of something");
            std::tie(found, where) = find({ 0, 0, -10 }, {});
            Expect(!found && where == Vector{ 0, 0, -10 }, "a point does not look for another place");
            ScriptObject& roof = wall(*p, { 0, 0, 130 }, 1000, 10);
            std::tie(found, where) = find({ 0, 0, 100 });
            Expect(found && where.z + 40 < 120.01f && where.z > 40, "down from under a roof");
            at(roof).z = 60, FollowActor(machine, p->state, roof);
            std::tie(found, where) = find({ 0, 0, 25 });
            Expect(!found, "no room between floor and roof");
            const Vector side{ 400, 0, 400 };
            wall(*p, side, 30, 200);
            std::tie(found, where) = find({ side.x + 45, 0, side.z });
            Expect(found && where.x > side.x + 45 && !WorldPlace(machine, p->state, where, size, kTraceMovers | kTraceLevel | kTraceLevelGeometry).actor, "beside a wall");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        g_failures++;
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}

// How pawns walk, climb steps, slide along walls, fall and land, and the surface of water, in small worlds made here (no game data).
// The comparison with the original is native/parity/script_test.cpp.

#include "fields.h"
#include "components.h"
#include "pawn_moves.h"
#include "test_words.h"
#include "world_checks.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class", root);
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic"), words.Structure("Atom", "Plane: Rotation Vector: Translation real: Scale");
        words.Structure("BasedPosition", "one: Base Vector: Position CachedBaseLocation Rotator: CachedBaseRotation Vector: CachedTransPosition");

        // Events that say they were heard, and with which direction; some then answer
        const int32_t notes = m.Add("Class", "Notes", 0);
        const Member what{ "What", "NameProperty", kParameter }, normal{ "Normal", "StructProperty", kParameter, words.structures.at("Vector") };
        const int32_t note = build.Add(notes, "Note", 0, kDefined | kNative, { what }, nullptr).object, note_way = build.Add(notes, "NoteWay", 0, kDefined | kNative, { what, normal }, nullptr).object,
                      answer = build.Add(notes, "Answer", 0, kDefined | kNative, { { "ReturnValue", "BoolProperty", kParameter | kResult } }, nullptr).object;
        std::vector<Member> no_variables;
        m.PutName(m.Data(build.AddClass("Notes", root, no_variables, { { "Note", note }, { "NoteWay", note_way }, { "Answer", answer } }, 0, "None", notes).defaults), "None");
        enum Answer { kNothing, kNo, kAsTold };
        const auto hears = [&](const char* name, const std::string& given, Answer answers = kNothing) {
            const bool way = given.starts_with("Vector: HitNormal");
            return Task{ name, given, answers == kNothing ? "" : "flag: ReturnValue", false, [=](Code& c, const std::vector<Member>& v) {
                            c.Variable(Op::FinalFunction, way ? note_way : note).Name(name);
                            if (way)
                                c.Variable(Op::LocalVariable, v[0].object);
                            c.Do(Op::EndOfParameters).Do(Op::Return);
                            if (answers == kAsTold)
                                c.Variable(Op::FinalFunction, answer).Do(Op::EndOfParameters);
                            else
                                c.Do(answers == kNo ? Op::False : Op::Nothing);
                        }, false };
        };
        const int32_t actor = With(m, build, words, "Actor", root,
                                   "one: Owner Base BaseSkelComponent CollisionComponent PhysicsVolume PendingTouch WorldInfo Instigator things: Attached Components AllComponents Touching Children GeneratedEvents LatentActions "
                                   "Vector: Location RelativeLocation Velocity Acceleration AngularVelocity Floor DrawScale3D PrePivot flag: bStatic bHidden bDeleteMe bNoDelete bNetDirty bMovable bWorldGeometry bHardAttach bIgnoreBaseRotation "
                                   "bCollideActors bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bCollideAsEncroacher bIgnoreEncroachers bPushedByEncroachers bJustTeleported bPendingDelete bIsMoving bTickIsDisabled bShadowParented "
                                   "bAlwaysEncroachCheck bForceNetUpdate bStationary bProjTarget bCollideComplex bMoveIgnoresDestruction bForceOctreeSNFilter bComponentOutsideWorld bIgnoreRigidBodyPawns bTearOff bCanStepUpOn BlockRigidBody bBounce "
                                   "name: BaseBoneName Rotator: Rotation RelativeRotation RotationRate byte: Physics RemoteRole Role CollisionType ReplicatedCollisionType real: DrawScale LastRenderTime",
                                   { hears("Touch", "one: Other OtherComp Vector: HitLocation HitNormal"), hears("UnTouch", "one: Other"), hears("Bump", "one: Other OtherComp Vector: HitNormal"), hears("RanInto", "one: Other"),
                                     hears("HitWall", "Vector: HitNormal one: Wall WallComp"), hears("Attach", "one: Other"), hears("Detach", "one: Other"), hears("BaseChange", ""), hears("PhysicsVolumeChange", "one: NewVolume"),
                                     hears("PostTouch", "one: Other"), hears("FellOutOfWorld", "one: DamageType"), hears("OutsideWorldBounds", ""), hears("CollisionChanged", ""), hears("PhysicsChangedFor", "one: Other"), hears("PawnEnteredVolume", "one: Other"),
                                     hears("PawnLeavingVolume", "one: Other"), hears("Falling", ""), hears("Landed", "Vector: HitNormal one: FloorActor"), hears("StuckOnPawn", "one: Other"), hears("HeadVolumeChange", "one: NewVolume"),
                                     hears("EncroachingOn", "one: Other", kNo), hears("EncroachedBy", "one: Other"), hears("UpdatePawnRotation", "Rotator: To") });
        cls("WorldInfo", actor, "byte: NetMode real: TimeSeconds WorldGravityZ GlobalGravityZ DefaultGravityZ KillZ SoftKill TerminalVelocity FluidFriction flag: bBegunPlay bSoftKillZ bWaterVolume one: KillZDamageType Vector: ZoneVelocity things: StreamingLevels real: GroundFriction whole: Priority");
        cls("PhysicsVolume", cls("Volume", actor, ""), "flag: bWaterVolume bPhysicsOnContact Vector: ZoneVelocity real: FluidFriction GroundFriction TerminalVelocity whole: Priority");
        cls("PortalTeleporter", actor, "");
        cls("Pawn", actor, "one: Controller Mesh CylinderComponent HeadVolume PhysicsPushBody real: BaseEyeHeight MaxStepHeight WalkableFloorZ LedgeCheckThreshold UncrouchTime CrouchHeight CrouchRadius AvgPhysicsTime GroundSpeed AccelRate JumpZ WaterSpeed AirSpeed Buoyancy MovementSpeedModifier DesiredSpeed WalkingPct CrouchedPct "
                           "AirControl flag: bForceFloorCheck bCrawler bIsCrouched bIsWalking bForceMaxAccel bWantsToCrouch bCanCrouch bTryToUncrouch bSimulateGravity bLimitFallAccel bForceRMVelocity bForceRegularVelocity bDirectHitWall byte: WalkingPhysics whole: Health "
                           "FailedLandingCount Vector: RMVelocity Floor");
        const int32_t controller = With(m, build, words, "Controller", actor, "one: Pawn real: MinHitWall MoveTimer flag: bPreciseDestination bNotifyApex bNotifyFallingHitWall bNotifyPostLanded BasedPosition: DestinationPosition Rotator: OldBasedRotation",
                                        { hears("NotifyHitWall", "Vector: HitNormal one: Wall", kAsTold), hears("NotifyFallingHitWall", "Vector: HitNormal one: Wall"), hears("NotifyLanded", "Vector: HitNormal one: FloorActor", kAsTold),
                                          hears("NotifyPostLanded", ""), hears("NotifyJumpApex", ""), hears("NotifyBump", "one: Other Vector: HitNormal", kNo), hears("NotifyPhysicsVolumeChange", "one: NewVolume"),
                                          hears("NotifyHeadVolumeChange", "one: NewVolume", kNo) });
        cls("PlayerController", controller, ""), cls("AIController", controller, "");
        const int32_t shape = cls("PrimitiveComponent", root,
                                  "one: Owner FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation "
                                  "LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene things: DecalList DecalsToReattach byte: TickGroup "
                                  "flag: bAttached bNeedsReattach bNeedsUpdateTransform CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights "
                                  "bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered CanStepUpOn bDisableAllRigidBody");
        cls("CylinderComponent", shape, "real: CollisionRadius CollisionHeight"), cls("SkeletalMeshComponent", shape, "one: PhysicsAssetInstance real: PhysicsWeight Atom: RootMotionDelta byte: RootMotionMode PreviousRMM");
        cls("FluidSurfaceComponent", shape, "real: FluidWidth FluidHeight one: FluidMaterial");
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("SHPawnMinerBase", m.Import("Engine", "Pawn"), Words{ t, {} }(""));
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.02f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.1f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ +u"SHGame", Title() } })
    {
        auto package = Package::Parse(data, error);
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
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto at = [&](ScriptObject& o) -> Vector& { return vector(o, u"Location"); };
        const auto put = [&](ScriptObject& o, const char16_t* n, ScriptObject& what) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = &what;
        };
        const auto fails = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                if (std::string(e.what()).find(text) != std::string::npos)
                    return true;
                std::printf("      it says: %s\n", e.what());
            }
            return false;
        };

        struct Heard
        {
            ScriptObject* by;
            std::u16string what;
            Vector normal;
        };
        std::vector<Heard> heard;
        bool sees_to_it = false;                 // what the controller answers
        std::function<void(ScriptObject&)> then; // and does
        const auto listen = [&](ScriptObject& who, ScriptName what, const Vector& normal) {
            heard.push_back({ &who, std::u16string(world.Names().Text(what)), normal });
            if (then && program.IsA(who.type->id, program.Find(u"Engine.Controller")))
                then(who);
        };
        machine.Register(u"Engine.Notes.Note", [&](NativeCall& call) { listen(*call.self, call.Get<ScriptName>(0), {}); });
        machine.Register(u"Engine.Notes.NoteWay", [&](NativeCall& call) { listen(*call.self, call.Get<ScriptName>(0), call.Get<Vector>(1)); });
        machine.Register(u"Engine.Notes.Answer", [&](NativeCall& call) { call.Return(bool(sees_to_it)); });
        const auto told = [&](const char16_t* what) {
            int n = 0;
            for (const Heard& h : heard)
                n += h.what == what;
            return n;
        };

        const auto quiet = [&] { return told(u"HitWall") + told(u"NotifyHitWall") + told(u"Falling") + told(u"Landed") == 0; };
        const auto last = [&](const char16_t* what) {
            Heard r{};
            for (const Heard& h : heard)
                if (h.what == what)
                    r = h;
            return r;
        };
        const auto normal_of = [&](const char16_t* what) { return last(what).normal; };
        const auto by = [&](const char16_t* what) { return last(what).by; };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        // Each part has a world of its own, with ground up to the height 0, and somebody who stands on it at the middle.
        struct Place
        {
            EngineState state;
            ScriptObject *info = nullptr, *ground = nullptr, *man = nullptr, *mind = nullptr, *mesh = nullptr;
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
        // From a height up to another one
        const auto wall = [&](Place& p, float x, float y, float radius, float low, float high) -> ScriptObject& {
            ScriptObject& o = thing(p, u"Engine.Actor", { x, y, (low + high) / 2 }, radius, (high - low) / 2);
            yes(o, u"bWorldGeometry") = true;
            return o;
        };
        constexpr float kStands = 42.19f; // 40 is half of the height; a way that ends at something ends a little before it
        const auto place = [&](const char16_t* mind = u"Engine.PlayerController", float ground = 1000) {
            auto p = std::make_unique<Place>();
            ScriptObject& info = *(p->info = &make(u"Engine.WorldInfo"));
            p->state.levels.resize(1), p->state.levels[0].actors = { p->info }, p->state.playing = true;
            in(info, u"PhysicsVolume") = p->info, yes(info, u"bBegunPlay") = true, real(info, u"WorldGravityZ") = -1000, real(info, u"KillZ") = -5000, real(info, u"SoftKill") = 1000, real(info, u"TerminalVelocity") = 4000;
            p->ground = &wall(*p, 0, 0, ground, -100, 0);
            ScriptObject& man = *(p->man = &thing(*p, u"Engine.Pawn", { 0, 0, kStands }, 20, 40));
            real(man, u"MaxStepHeight") = 35, real(man, u"WalkableFloorZ") = 0.7f, real(man, u"LedgeCheckThreshold") = 4, real(man, u"GroundSpeed") = 350, real(man, u"AccelRate") = 1000, real(man, u"JumpZ") = 420, real(man, u"AirControl") = 0.05f;
            byte(man, u"Physics") = byte(man, u"WalkingPhysics") = 1, Field<int32_t>(machine, man, u"Health") = 100, real(man, u"CrouchHeight") = 25, real(man, u"CrouchRadius") = 20;
            p->mesh = in(man, u"Mesh") = &make(u"Engine.SkeletalMeshComponent"), byte(*p->mesh, u"RootMotionMode") = byte(*p->mesh, u"PreviousRMM") = 3;
            p->mind = in(man, u"Controller") = &make(mind), in(*p->mind, u"Pawn") = &man, real(*p->mind, u"MinHitWall") = -0.5f;
            heard.clear(), sees_to_it = false, then = nullptr;
            return p;
        };
        const auto delta = [&](Place& p) -> Vector& { return Field<BoneAtom>(machine, *p.mesh, u"RootMotionDelta").place; };
        const auto walk = [&](Place& p, const Vector& way, float seconds = 0.1f) {
            delta(p) = way;
            PerformPawnPhysics(machine, p.state, *p.man, seconds);
        };

        // On the ground
        {
            auto p = place();
            ScriptObject& man = *p->man;
            real(*p->mind, u"MoveTimer") = 5, real(man, u"AvgPhysicsTime") = 0.2f, delta(*p) = { 30, 0, 9 };
            PerformPawnPhysics(machine, p->state, man, 0.1f);
            Expect(Near(at(man), { 30, 0, kStands }) && Near(vector(man, u"Velocity"), { 300, 0, 0 }) && Near(vector(man, u"Acceleration"), { 3000, 0, 0 }, 0.1f) && delta(*p).x == 0 && quiet(), "somebody walks as far as the animations say");
            Expect(in(man, u"Base") == p->ground && Near(vector(man, u"Floor"), { 0, 0, 1 }) && Near(real(*p->mind, u"MoveTimer"), 4.9f, 0.0001f) && Near(real(man, u"AvgPhysicsTime"), 0.18f, 0.0001f) && yes(man, u"bSimulateGravity"), "on the ground, and time passes");
            walk(*p, {});
            const bool rests = Near(at(man), { 30, 0, kStands }) && vector(man, u"Velocity") == Vector{};
            PutActor(machine, p->state, man, { 30, 0, 60 }, false, true), walk(*p, {});
            const bool down = Near(at(man).z, kStands, 0.1f);
            byte(*p->mesh, u"RootMotionMode") = 2;
            walk(*p, { 30, 0, 0 });
            Expect(rests && down && Near(at(man).x, 30), "stands still, close to the ground, if they say nothing"), byte(*p->mesh, u"RootMotionMode") = 3;
            walk(*p, { 30, 0, 0 }, 0.0002f);
            const bool too_short = Near(at(man).x, 30);
            in(man, u"Controller") = nullptr, walk(*p, { 3, 4, 0 });
            Expect(too_short && Near(at(man), { 33, 4, kStands }), "not in no time, but also without a controller");
            in(man, u"Mesh") = nullptr;
            Expect(fails([&] { PerformPawnPhysics(machine, p->state, man, 0.1f); }, "without a mesh"), "somebody without a mesh cannot walk");
            for (const char16_t* no : { u"bIsCrouched", u"bWantsToCrouch" })
            {
                yes(man, u"bCanCrouch") = yes(man, no) = true;
                Expect(fails([&] { PerformPawnPhysics(machine, p->state, man, 0.1f); }, "that crouches"), "crouching is refused"), yes(man, no) = false;
            }
            byte(man, u"Physics") = 5, PerformPawnPhysics(machine, p->state, man, 0.1f);
            const bool still = byte(man, u"Physics") == 0 && !yes(man, u"bSimulateGravity");
            const Vector before = at(man);
            PerformPawnPhysics(machine, p->state, man, 0.1f);
            Expect(still && at(man) == before, "other ways to move that a pawn does not have end");
        }
        // Against a wall
        {
            auto p = place();
            ScriptObject &man = *p->man, &post = wall(*p, 100, 0, 30, -10, 200);
            walk(*p, { 80, 0, 0 });
            const bool stops = Near(at(man).x, 50, 1) && at(man).x < 50 && Near(at(man).z, kStands, 0.1f) && told(u"NotifyHitWall") >= 1 && told(u"HitWall") == told(u"NotifyHitWall") && Near(normal_of(u"HitWall"), { -1, 0, 0 });
            Expect(stops && Near(vector(man, u"Velocity").x, at(man).x * 10, 0.1f), "a wall stops them, and tells them");
            heard.clear(), sees_to_it = true, walk(*p, { 80, 0, 0 });
            const bool seen_to = told(u"NotifyHitWall") >= 1 && told(u"HitWall") == 0;
            heard.clear(), sees_to_it = false, real(*p->mind, u"MinHitWall") = -1.5f, walk(*p, { 80, 0, 0 });
            const bool head_on_only = quiet();
            yes(man, u"bDirectHitWall") = true, walk(*p, { 80, 0, 0 });
            Expect(seen_to && head_on_only && told(u"NotifyHitWall") == 0 && told(u"HitWall") >= 1, "unless they see to it, or it is not straight enough");
            yes(man, u"bDirectHitWall") = false, real(*p->mind, u"MinHitWall") = -0.5f, heard.clear(), PutActor(machine, p->state, man, { 60, 60, kStands }, false, true), walk(*p, { 0, -40, 0 });
            const Vector slid = at(man);
            Expect(slid.y < 40 && slid.x < 60 && std::hypot(slid.x - 100, slid.y) > 50 && std::hypot(slid.x - 100, slid.y) < 55, "along it, if they come from the side");
            in(man, u"Controller") = nullptr, heard.clear(), PutActor(machine, p->state, man, { 0, 0, kStands }, false, true), walk(*p, { 80, 0, 0 });
            Expect(told(u"HitWall") >= 1 && told(u"NotifyHitWall") == 0, "also without a controller");
            yes(post, u"bCanStepUpOn") = true, heard.clear(), PutActor(machine, p->state, man, { 0, 0, kStands }, false, true), walk(*p, { 80, 0, 0 });
            Expect(Near(at(man), { 50, 0, kStands }, 1.5f) && quiet(), "too high for a step");
        }
        for (const float height : { 20.0f, 34.0f, 39.0f }) // up to 35 is a step
        {
            auto p = place();
            ScriptObject &man = *p->man, &box = wall(*p, 200, 0, 150, -10, height);
            walk(*p, { 80, 0, 0 });
            const bool blocked = at(man).x < 30.1f && told(u"HitWall") >= 1;
            yes(box, u"bCanStepUpOn") = true, PutActor(machine, p->state, man, { 0, 0, kStands }, false, true), walk(*p, { 80, 0, 0 });
            const bool up = height < 35 ? Near(at(man).z, kStands + height, 0.1f) && Near(at(man).x, 80, 3) && in(man, u"Base") == &box : at(man).x < 30.1f && Near(at(man).z, kStands, 0.1f);
            Expect(blocked && up, "a step, only where one may step up, and not too high");
            if (height < 35)
            {
                PutActor(machine, p->state, man, { 80, 0, kStands + height }, false, true), walk(*p, { -80, 0, 0 });
                Expect(Near(at(man), { 0, 0, kStands }) && byte(man, u"Physics") == 1, "and down again");
            }
        }
        {
            auto p = place(u"Engine.Controller");
            ScriptObject &man = *p->man, &other = thing(*p, u"Engine.Pawn", { 100, 0, 40 }, 20, 40);
            walk(*p, { 80, 0, 0 });
            const bool silent = quiet() && at(man).x < 60.1f;
            ScriptObject& gate = thing(*p, u"Engine.PortalTeleporter", { -100, 0, 40 }, 20, 40);
            Expect(silent && fails([&] { walk(*p, { -140, 0, 0 }); }, "through a portal"), "others stop them without a word, and portals are refused");
            byte(other, u"Physics") = 10, in(gate, u"CollisionComponent"), PutActor(machine, p->state, man, { 0, 0, kStands }, false, true);
            walk(*p, { 30, 0, 0 });
            Expect(Near(at(man), { 30, 0, kStands }), "on they go");
        }
        // Characters that could crouch
        for (const char16_t* kind : { u"Engine.AIController", u"Engine.PlayerController" })
        {
            auto p = place(kind);
            const bool player = std::u16string(kind) == u"Engine.PlayerController";
            ScriptObject &man = *p->man, &beam = wall(*p, 100, 0, 30, 60, 200);
            yes(man, u"bCanCrouch") = true, Inside(machine, *p->mind, u"DestinationPosition").Get<Vector>(u"Position") = { 200, 0, 40 };
            walk(*p, { 60, 0, 0 });
            const bool wants = yes(man, u"bWantsToCrouch") && yes(man, u"bTryToUncrouch") && real(man, u"UncrouchTime") == 0.5f;
            const bool nothing = !yes(man, u"bWantsToCrouch");
            Expect(player ? nothing : wants, player ? "the player is not made to crouch" : "a character crouches below a beam");
            if (player)
                continue;
            yes(man, u"bWantsToCrouch") = false, in(beam, u"CollisionComponent"), real(man, u"CrouchHeight") = 39.9f, PutActor(machine, p->state, man, { 0, 0, kStands }, false, true);
            Expect(fails([&] { walk(*p, { 60, 0, 0 }); }, "walks into a wall") && !yes(man, u"bWantsToCrouch"), "if there is room for it");
            // Where they go to may move
            ScriptObject& cart = make(u"Engine.Actor");
            at(cart) = { -200, 0, 0 }, Field<Rotator>(machine, cart, u"Rotation").yaw = 16384, real(man, u"CrouchHeight") = 25, PutActor(machine, p->state, man, { 0, 0, kStands }, false, true);
            const Members goal = Inside(machine, *p->mind, u"DestinationPosition");
            goal.Get<ScriptObject*>(u"Base") = &cart, goal.Get<Vector>(u"Position") = { 10, 20, 30 }, heard.clear(), walk(*p, { 60, 0, 0 });
            const bool away = told(u"NotifyHitWall") == 0 && Near(goal.Get<Vector>(u"CachedTransPosition"), { -220, 10, 30 });
            goal.Get<Vector>(u"CachedTransPosition") = { 500, 0, 40 }, walk(*p, { 60, 0, 0 });
            Expect(away && told(u"NotifyHitWall") >= 1 && yes(man, u"bWantsToCrouch"), "what counts is the way to where they go, also on something that moves");
        }

        // Over an edge
        {
            auto p = place(u"Engine.PlayerController", 100);
            ScriptObject& man = *p->man;
            for (int i = 0; i < 6; i++)
                walk(*p, { 15, 0, 0 });
            const bool stands = byte(man, u"Physics") == 1 && Near(at(man).x, 90);
            walk(*p, { 60, 0, 0 });
            Expect(stands && byte(man, u"Physics") == 2 && told(u"Falling") == 1 && at(man).z < kStands && !in(man, u"Base") && at(man).x > 120, "over the edge they fall");
            real(*p->info, u"KillZ") = 1000;
            PerformPawnPhysics(machine, p->state, man, 0.1f);
            const bool out = told(u"FellOutOfWorld") == 1;
            yes(*p->info, u"bSoftKillZ") = true;
            PerformPawnPhysics(machine, p->state, man, 0.1f);
            const bool not_yet = told(u"FellOutOfWorld") == 1;
            real(*p->info, u"SoftKill") = 900, PerformPawnPhysics(machine, p->state, man, 0.1f);
            Expect(out && not_yet && told(u"FellOutOfWorld") == 2, "and out of the world");
            real(*p->info, u"KillZ") = -5000, PutActor(machine, p->state, man, { 262120, 0, 0 }, false, true), PerformPawnPhysics(machine, p->state, man, 0.001f);
            const bool inside = told(u"OutsideWorldBounds") == 0;
            PutActor(machine, p->state, man, { 262130, 0, 0 }, false, true), PerformPawnPhysics(machine, p->state, man, 0.001f);
            Expect(inside && told(u"OutsideWorldBounds") == 1 && byte(man, u"Physics") == 0 && !yes(man, u"bCollideActors"), "or beyond its sides");
        }
        // Falling
        const auto falls = [&](const Vector& where, const Vector& velocity) {
            auto p = place();
            byte(*p->man, u"Physics") = 2, vector(*p->man, u"Velocity") = velocity, byte(*p->mesh, u"RootMotionMode") = 0, PutActor(machine, p->state, *p->man, where, false, true);
            return p;
        };
        const auto fall = [&](Place& p, float seconds) {
            PerformPawnPhysics(machine, p.state, *p.man, seconds);
        };
        // In water, which here is everywhere or nowhere
        {
            auto p = falls({ 0, 0, 1200 }, { 100, 0, 0 });
            ScriptObject &man = *p->man, &info = *p->info;
            byte(man, u"Physics") = 3, real(man, u"WaterSpeed") = 200, real(man, u"MovementSpeedModifier") = real(man, u"DesiredSpeed") = 1, real(man, u"Buoyancy") = 1, real(info, u"FluidFriction") = 0.4f, yes(info, u"bWaterVolume") = true;
            fall(*p, 0.1f);
            Expect(Near(at(man).x, 9.604f) && at(man).z == 1200 && Near(vector(man, u"Velocity").x, 96.04f) && byte(man, u"Physics") == 3, "water carries somebody and slows them");
            yes(info, u"bWaterVolume") = false, fall(*p, 0.1f);
            Expect(Near(at(man).x, 18.8277f) && Near(vector(man, u"Velocity").x, 92.2368f) && byte(man, u"Physics") == 2, "out of the water they fall");
        }
        // Out of a pool: 300 wide, up to a height of 1300
        {
            auto p = falls({ 250, 0, 1200 }, { 500, 0, 0 });
            ScriptObject &man = *p->man, &pool = thing(*p, u"Engine.PhysicsVolume", { 0, 0, 1200 }, 300, 100);
            yes(pool, u"bWaterVolume") = yes(pool, u"bPhysicsOnContact") = true, yes(pool, u"bBlockActors") = false, Field<int32_t>(machine, pool, u"Priority") = 1, in(pool, u"PhysicsVolume") = &pool;
            byte(man, u"Physics") = 3, real(man, u"WaterSpeed") = 1000, real(man, u"MovementSpeedModifier") = real(man, u"DesiredSpeed") = 1;
            in(man, u"PhysicsVolume") = nullptr;
            const auto volume = [&]() -> ScriptObject& { return VolumeOfActor(machine, p->state, man, at(man)); };
            const bool starts = &volume() == &pool;
            put(man, u"Touching", pool), put(pool, u"Touching", man), fall(*p, 0.05f);
            const bool stays = byte(man, u"Physics") == 3 && Near(at(man).x, 275, 0.5f) && in(man, u"PhysicsVolume") == &pool;
            for (int i = 0; i < 4; i++)
                fall(*p, 0.05f);
            Expect(starts && stays && byte(man, u"Physics") == 2 && at(man).x > 300 && at(man).z < 1200 && in(man, u"PhysicsVolume") == p->info, "who swims out of a pool falls");
        }
        // A miner along the ceiling
        {
            auto p = place();
            ScriptObject& miner = thing(*p, u"SHGame.SHPawnMinerBase", { 0, 0, 150 }, 20, 40);
            wall(*p, 0, 0, 1000, 200, 300);
            p->man = &miner, in(miner, u"Mesh") = p->mesh, in(miner, u"Controller") = p->mind, in(*p->mind, u"Pawn") = &miner;
            byte(miner, u"Physics") = 8, real(miner, u"MaxStepHeight") = 35, vector(miner, u"Floor") = { 0, 0, -1 }, real(miner, u"GroundSpeed") = 100, real(miner, u"AccelRate") = 1000;
            real(miner, u"MovementSpeedModifier") = real(miner, u"DesiredSpeed") = 1, real(*p->info, u"GroundFriction") = 8;
            walk(*p, { 30, 0, 0 });
            Expect(at(miner).x > 20 && at(miner).x < 31 && Near(at(miner).z, 139, 0.5f) && byte(miner, u"Physics") == 8 && Near(vector(miner, u"Floor"), { 0, 0, -1 }, 0.001f), "a miner goes along the ceiling"); // far lines end a little early: this one is 20000 long, so 21 units
            wall(*p, 140, 0, 50, 150, 200), PutActor(machine, p->state, miner, { 40, 0, 156 }, false, true);
            walk(*p, { 30, 0, 0 });
            Expect(Near(at(miner).z, 109, 0.5f) && Near(vector(miner, u"Floor"), { 0, 0, -1 }, 0.001f), "and lower, where something hangs from it in front of him");

            // Under his own power
            byte(*p->mesh, u"RootMotionMode") = 0, PutActor(machine, p->state, miner, { -500, 0, 156 }, false, true), vector(miner, u"Velocity") = { 100, 0, 0 }, vector(miner, u"Acceleration") = {};
            fall(*p, 0.05f);
            const float slower = vector(miner, u"Velocity").x; // twice, of the two parts of a frame: 0.03 and 0.02
            const float first = 1 - 2 * 0.03f * 8, sum = (first * 0.03f + first * (1 - 2 * 0.02f * 8) * 0.02f) / 0.05f;
            for (int i = 0; i < 6; i++)
                fall(*p, 0.05f);
            Expect(Near(slower, 100 * sum, 0.01f) && vector(miner, u"Velocity") == Vector{}, "who does not want to go on comes to a stop");
            const float stood = at(miner).x;
            vector(miner, u"Acceleration") = { 5000, 0, 0 }, fall(*p, 0.05f);
            const bool limited = Near(vector(miner, u"Acceleration").x, 1000) && Near(vector(miner, u"Velocity").x, 50);
            fall(*p, 0.05f), fall(*p, 0.05f), fall(*p, 0.05f);
            Expect(limited && at(miner).x > stood && Near(vector(miner, u"Velocity").x, 100), "who wants to gets faster, up to what he can");
            yes(miner, u"bForceMaxAccel") = true, vector(miner, u"Acceleration") = { 0, 1, 0 }, fall(*p, 0.01f);
            const bool at_once = Near(vector(miner, u"Acceleration"), { 0, 1000, 0 });
            vector(miner, u"Acceleration") = {}, vector(miner, u"Velocity") = { 0, 0, 30 }, fall(*p, 0.01f);
            const bool onward = Near(vector(miner, u"Acceleration"), { 0, 0, 1000 });
            vector(miner, u"Acceleration") = vector(miner, u"Velocity") = {}, Field<Rotator>(machine, miner, u"Rotation") = { 0, 16384, 0 }, fall(*p, 0.01f);
            Expect(at_once && onward && Near(vector(miner, u"Acceleration"), { 0, 1000, 0 }, 0.5f), "always as fast as they can: where they want to, where they go, or where they look");
            yes(miner, u"bForceMaxAccel") = false, byte(*p->mesh, u"RootMotionMode") = 1, byte(*p->mesh, u"PreviousRMM") = 1, vector(miner, u"Velocity") = {}, vector(miner, u"Acceleration") = { 7, 0, 0 };
            walk(*p, { 1, 0, 0 }, 0.1f);
            Expect(Near(vector(miner, u"Acceleration").x, 100) && Near(vector(miner, u"Velocity").x, 10), "or as the animations push them");
            yes(miner, u"bForceRMVelocity") = true, vector(miner, u"RMVelocity") = { 1, 2, 3 }, walk(*p, {});
            const bool kept = vector(miner, u"Velocity") == Vector{ 1, 2, 3 };
            yes(miner, u"bForceRMVelocity") = false, byte(*p->mesh, u"RootMotionMode") = 0, yes(*p->mind, u"bPreciseDestination") = true;
            Expect(kept && fails([&] { fall(*p, 0.1f); }, "to an exact place"), "or as before");
            in(miner, u"Controller") = nullptr;
            const Vector before = at(miner);
            fall(*p, 0.1f);
            const bool idle = at(miner) == before;
            byte(*in(*place()->man, u"Mesh"), u"RootMotionMode") = 0;
            auto other = place();
            byte(*other->man, u"Physics") = 8;
            Expect(idle && fails([&] { PerformPawnPhysics(machine, other->state, *other->man, 0.1f); }, "climbs on walls"), "only a miner does it, and only with a mind");
        }
        // Things that are nobody
        {
            auto p = place();
            const auto slide = [&](const Vector& from, const Vector& way) -> Vector {
                ScriptObject& box = thing(*p, u"Engine.Actor", from, 20, 20);
                heard.clear(), SlideActor(machine, p->state, box, way);
                const Vector to = at(box);
                DetachComponent(machine, p->state, *in(box, u"CollisionComponent"));
                return to;
            };
            wall(*p, 300, 0, 100, 0, 30), wall(*p, 300, 600, 100, 0, 200);
            Expect(Near(slide({ 150, 0, 23 }, { 100, 0, 0 }), { 250, 0, 52 }, 2.5f) && quiet(), "a thing goes up a step of 35");
            const Vector stopped = slide({ 150, 600, 23 }, { 100, 0, 0 });
            Expect(stopped.x < 180.5f && stopped.x > 175 && told(u"HitWall") >= 1 && Near(normal_of(u"HitWall"), { -1, 0, 0 }), "but not up a wall, which it hears");
            const Vector slid = slide({ 180, 660, 23 }, { 100, 0, 0 });
            Expect(slid.x > 185 && slid.y > 665 && std::hypot(slid.x - 300, slid.y - 600) > 119, "it goes along it");
            ScriptObject& box = thing(*p, u"Engine.Actor", { -60, 0, 42 }, 20, 20);
            heard.clear(), SlideActor(machine, p->state, box, { 100, 0, 0 });
            Expect(at(box).x < -38 && told(u"HitWall") == 0, "somebody in its way is no wall");
        }
        // Flying
        {
            auto p = falls({ 0, 0, 1200 }, { 100, 0, 0 });
            ScriptObject &man = *p->man, &info = *p->info;
            byte(man, u"Physics") = 4, real(man, u"AirSpeed") = 200, real(man, u"MovementSpeedModifier") = real(man, u"DesiredSpeed") = 1, real(info, u"FluidFriction") = 0.4f;
            fall(*p, 0.1f);
            Expect(Near(at(man).x, 9.604f) && at(man).z == 1200 && Near(vector(man, u"Velocity").x, 96.04f) && byte(man, u"Physics") == 4 && Near(vector(man, u"Floor"), { 0, 0, 1 }), "who flies doesn't fall, and the air slows them");
            real(info, u"FluidFriction") = 0, vector(info, u"ZoneVelocity") = { 0, 50, 0 }, vector(man, u"Velocity") = { 0, 0, 100 }, fall(*p, 0.1f);
            Expect(Near(at(man), { 9.604f, 5, 1210 }, 0.01f), "a stream takes them along"), vector(info, u"ZoneVelocity") = {};
            real(man, u"AirSpeed") = 5000;
            wall(*p, 100, 0, 30, 60, 400), PutActor(machine, p->state, man, { 30, 0, 120 }, false, true), vector(man, u"Velocity") = { 300, 0, 300 }, heard.clear(), fall(*p, 0.2f);
            Expect(at(man).x < 51 && Near(at(man).z, 180, 0.5f) && std::fabs(vector(man, u"Floor").x + 1) < 0.01f && byte(man, u"Physics") == 4, "up a wall");
            wall(*p, -100, 0, 30, 60, 125), real(man, u"MaxStepHeight") = 30, PutActor(machine, p->state, man, { -30, 0, 150 }, false, true), vector(man, u"Velocity") = { -300, 0, 0 }, fall(*p, 0.2f);
            Expect(at(man).x < -85 && at(man).z > 150 && byte(man, u"Physics") == 4, "over a low one");
            PutActor(machine, p->state, man, { 0, 0, 400 }, false, true), vector(man, u"Velocity") = { 100, 0, -2000 }, heard.clear(), fall(*p, 0.25f);
            Expect(at(man).z < 245 && at(man).z > 0 && byte(man, u"Physics") == 4, "and along the ground without landing");
        }
        {
            auto p = falls({ 0, 0, 1200 }, { 100, 50, 0 }); // the engine has always let people fall twice as fast as its gravity says
            ScriptObject& man = *p->man;
            fall(*p, 0.04f);
            Expect(Near(at(man), { 4, 2, 1198.4f }, 0.02f) && Near(vector(man, u"Velocity"), { 100, 50, -80 }, 0.02f) && yes(man, u"bSimulateGravity"), "gravity makes them faster");
            for (int i = 0; i < 24; i++)
                fall(*p, 0.04f);
            Expect(Near(at(man).z, 200, 0.5f) && Near(vector(man, u"Velocity").z, -2000, 0.5f), "and faster");
            auto q = falls({ 0, 0, 1000 }, {});
            fall(*q, 0.12f); // in parts of at most 0.05, or halves
            const bool parts = Near(at(*q->man).z, 1000 - 14.4f, 0.01f);
            real(*q->info, u"TerminalVelocity") = 100, vector(*q->man, u"Velocity") = { 0, 300, -400 }, fall(*q, 0.04f);
            const Vector v = vector(*q->man, u"Velocity");
            Expect(parts && Near(std::hypot(v.y, v.z), 100, 0.01f) && v.y > 50, "never faster than what the volume allows");
            vector(*q->info, u"ZoneVelocity") = { 1000, 0, 0 }, vector(*q->man, u"Velocity") = {};
            const float before = at(*q->man).x;
            fall(*q, 0.04f);
            Expect(Near(at(*q->man).x, before + 40), "a stream takes them along");
            yes(*q->info, u"bWaterVolume") = true;
            fall(*q, 0.04f);
            Expect(byte(*q->man, u"Physics") == 2 && vector(*q->man, u"Velocity").z < 0, "who falls in water goes on falling until they enter it");
        }
        {
            auto p = falls({ 0, 0, 60 }, { 0, 0, -500 });
            ScriptObject &man = *p->man, &mind = *p->mind;
            yes(mind, u"bNotifyPostLanded") = true, Field<int32_t>(machine, man, u"FailedLandingCount") = 7, vector(man, u"Acceleration") = { 30, 40, 0 }, real(man, u"AirControl") = 0;
            fall(*p, 0.05f);
            Expect(byte(man, u"Physics") == 1 && told(u"NotifyLanded") == 1 && told(u"Landed") == 1 && told(u"NotifyPostLanded") == 1 && in(man, u"Base") == p->ground && Near(vector(man, u"Floor"), { 0, 0, 1 }) &&
                       Field<int32_t>(machine, man, u"FailedLandingCount") == 0 && Near(at(man).z, kStands, 0.1f), "they land and walk on");
            auto q = falls({ 0, 0, 60 }, { 0, 0, -500 });
            sees_to_it = true, Field<int32_t>(machine, *q->man, u"Health") = 0, fall(*q, 0.05f);
            Expect(byte(*q->man, u"Physics") == 0 && told(u"NotifyLanded") == 1 && told(u"Landed") == 0 && told(u"NotifyPostLanded") == 0 && !yes(*q->man, u"bSimulateGravity"), "the dead stay where they are");
        }
        {
            auto p = falls({ 0, 0, 500 }, { 0, 0, 40 });
            ScriptObject &man = *p->man, &mind = *p->mind;
            yes(mind, u"bNotifyApex") = true, fall(*p, 0.01f);
            const bool rises = told(u"NotifyJumpApex") == 0 && Near(vector(man, u"Velocity").z, 20, 0.1f);
            fall(*p, 0.025f);
            Expect(rises && told(u"NotifyJumpApex") == 1 && !yes(mind, u"bNotifyApex"), "the highest point of a jump is told once");
        }
        // What the pawn does itself in the air
        {
            auto p = falls({ 0, 0, 2000 }, {});
            ScriptObject& man = *p->man;
            const auto speeds = [&](const Vector& velocity, const Vector& acceleration, float control) {
                vector(man, u"Velocity") = velocity, vector(man, u"Acceleration") = acceleration, real(man, u"AirControl") = control, PutActor(machine, p->state, man, { 0, 0, 2000 }, false, true), fall(*p, 0.04f);
                return vector(man, u"Velocity");
            };
            const bool free = Near(speeds({}, { 1000, 0, 0 }, 0.05f).x, 80, 0.1f) && Near(vector(man, u"Acceleration"), { 1000, 0, 0 });
            yes(man, u"bLimitFallAccel") = true;
            const bool starts = Near(speeds({}, { 9000, 0, 0 }, 0.05f).x, 2 * (10 / 0.04f + 50) * 0.04f, 0.1f); // up to 10 at once
            const bool limited = Near(speeds({ 100, 0, 0 }, { 9000, 0, 0 }, 0.05f).x, 100 + 2 * 50 * 0.04f, 0.1f) && Near(speeds({ 100, 0, 0 }, { 9000, 0, 0 }, 0.5f).x, 100 + 2 * 500 * 0.04f, 0.1f);
            const bool none = Near(speeds({}, { 9000, 0, 0 }, 0).x, 0, 0.01f);
            const bool fast = Near(speeds({ 400, 0, 0 }, { 9000, 0, 0 }, 0.05f).x, 400 + 0.08f, 0.01f);
            const Vector turned = speeds({ 400, 0, 0 }, { 0, 9000, 0 }, 0.5f);
            Expect(free && starts && limited && none && fast && Near(std::hypot(turned.x, turned.y), 400, 1.5f) && turned.y > 15, "they steer a little in the air");
            wall(*p, 30, 0, 9.5f, 1900, 2100);
            Expect(Near(speeds({}, { 9000, 0, 0 }, 0.5f).x, 0, 0.01f), "but not towards a wall");
        }
        {
            auto p = falls({ 0, 0, 500 }, { 1, 2, -10 });
            ScriptObject &man = *p->man, &mesh = *p->mesh;
            byte(mesh, u"RootMotionMode") = 3, delta(*p) = { 4, 8, 100 }, vector(man, u"Acceleration") = { 700, 0, 0 }, fall(*p, 0.04f);
            const bool by_them = Near(vector(man, u"Velocity"), { 100, 200, -50 }) && Near(vector(man, u"RMVelocity"), { 100, 200, -10 }) && delta(*p).x == 0 && vector(man, u"Acceleration").x == 0;
            yes(man, u"bForceRMVelocity") = true, vector(man, u"RMVelocity") = { 5, 6, 7 }, delta(*p) = { 4, 8, 100 }, fall(*p, 0.01f);
            const bool forced = Near(vector(man, u"Velocity"), { 5, 6, -3 }) && delta(*p).x == 4;
            yes(man, u"bForceRMVelocity") = false, yes(man, u"bForceRegularVelocity") = true, vector(man, u"Velocity") = {}, fall(*p, 0.01f);
            const bool usual = Near(vector(man, u"Velocity").x, 0);
            yes(man, u"bForceRegularVelocity") = false, byte(mesh, u"PreviousRMM") = 2, fall(*p, 0.01f);
            const bool before = Near(vector(man, u"Velocity").x, 0);
            byte(mesh, u"PreviousRMM") = 3, byte(mesh, u"RootMotionMode") = 1, fall(*p, 0.01f);
            Expect(by_them && forced && usual && before && Near(vector(man, u"Velocity").x, 0) && delta(*p).x == 0, "or as their animations say");
        }
        // Against things in the air
        {
            auto p = falls({ 0, 0, 500 }, { 1000, 200, 0 });
            ScriptObject &man = *p->man, &mind = *p->mind;
            wall(*p, 1050, 0, 1000, 100, 2000);
            fall(*p, 0.05f);
            const bool slides = at(man).x < 30.1f && at(man).x > 25 && Near(at(man).y, 10, 0.5f) && at(man).z < 499 && told(u"HitWall") == 1 && byte(man, u"Physics") == 2;
            Expect(slides && Near(vector(man, u"Velocity").z, -100, 1), "a wall stops them, and they fall on along it");
            heard.clear(), yes(mind, u"bNotifyFallingHitWall") = true, vector(man, u"Velocity") = { 1000, 0, 0 };
            fall(*p, 0.05f);
            const bool both = told(u"NotifyHitWall") >= 1 && told(u"NotifyFallingHitWall") >= 1 && told(u"HitWall") >= 1;
            heard.clear(), real(mind, u"MinHitWall") = -1.5f, vector(man, u"Velocity") = { 1000, 0, 0 };
            then = [&](ScriptObject&) { vector(man, u"Velocity") = { 0, 0, 77 }; };
            fall(*p, 0.05f);
            Expect(both && told(u"NotifyFallingHitWall") >= 1 && told(u"HitWall") == 0 && Near(vector(man, u"Velocity"), { 0, 0, 77 }), "a controller may change that");

            // Between two walls
            auto q = falls({ 0, 0, 500 }, { 0, 1000, 0 });
            wall(*q, 60, 60, 50, 100, 2000), wall(*q, -60, 60, 50, 100, 2000), fall(*q, 0.05f);
            Expect(at(*q->man).y < 45 && at(*q->man).y > 5 && at(*q->man).z < 500 && Near(at(*q->man).x, 0, 3), "nor do they get through between two");

            // Up against somebody
            auto r = falls({ 0, 0, 500 }, { 0, 0, 1000 });
            thing(*r, u"Engine.Pawn", { 0, 0, 600 }, 20, 40), fall(*r, 0.05f);
            Expect(at(*r->man).z < 520.1f && at(*r->man).z > 510 && vector(*r->man, u"Velocity").z < 1000, "or up through somebody");
        }
        // Onto an edge that does not hold them
        {
            auto p = place(u"Engine.PlayerController", 100);
            ScriptObject& man = *p->man;
            const auto once = [&](int32_t failed) {
                byte(man, u"Physics") = 2, vector(man, u"Velocity") = { 0, 0, -500 }, byte(*p->mesh, u"RootMotionMode") = 0, PutActor(machine, p->state, man, { 119.5f, 0, 50 }, false, true), Field<int32_t>(machine, man, u"FailedLandingCount") = failed;
                heard.clear(), fall(*p, 0.05f);
            };
            once(0);
            const Vector v = vector(man, u"Velocity");
            const bool off = byte(man, u"Physics") == 2 && told(u"Landed") == 0 && Field<int32_t>(machine, man, u"FailedLandingCount") == 1 && at(man).z < 50 && at(man).z > kStands + 0.5f && std::fabs(v.x) <= 35 && std::fabs(v.y) <= 35 && v.y != 0;
            once(149);
            const bool jumps = Near(vector(man, u"Velocity").z, 420, 0.01f);
            once(150);
            const bool not_each = vector(man, u"Velocity").z < 0;
            real(man, u"JumpZ") = 0, once(199);
            const bool at_least = Near(vector(man, u"Velocity").z, 1, 0.01f);
            Expect(off && jumps && not_each && at_least && fails([&] { once(300); }, "cannot land"), "they are pushed off, and in the end they jump");
        }
        // What they touched is told after they moved
        {
            auto p = place();
            ScriptObject &man = *p->man, &one = make(u"Engine.Actor"), &two = make(u"Engine.Actor");
            in(man, u"PendingTouch") = &one, in(one, u"PendingTouch") = &two, walk(*p, {});
            const bool first = told(u"PostTouch") == 1 && by(u"PostTouch") == &one && in(man, u"PendingTouch") == &two && !in(one, u"PendingTouch");
            walk(*p, {}), walk(*p, {});
            Expect(first && told(u"PostTouch") == 2 && !in(man, u"PendingTouch"), "what they touched is told, one each time");
            in(man, u"PhysicsVolume") = nullptr, walk(*p, {});
            Expect(in(man, u"PhysicsVolume") == p->info && told(u"PawnEnteredVolume") == 1, "and which volume they are in is found first");
        }

        // The surface of water: 200 by 100, turned a quarter, at a height of 30
        {
            auto p = place();
            ScriptObject &pool = make(u"Engine.Actor"), &water = make(u"Engine.FluidSurfaceComponent"), &stuff = make(u"Engine.Object");
            real(pool, u"DrawScale") = 1, vector(pool, u"DrawScale3D") = { 1, 1, 1 }, at(pool) = { 10, 20, 30 }, Field<Rotator>(machine, pool, u"Rotation") = { 0, 16384, 0 }, in(water, u"Owner") = &pool, in(water, u"PhysMaterialOverride") = &stuff;
            real(water, u"FluidWidth") = 200, real(water, u"FluidHeight") = 100;
            const auto lies = [&] { Field<Matrix>(machine, water, u"LocalToWorld") = ActorToWorld(machine, pool); };
            lies();
            LineHit hit;
            const auto line = [&](const Vector& from, const Vector& to, const Vector& size = {}) { return hit = {}, ComponentLine(machine, p->state, water, from, to, size, 0x209F, hit); };
            const bool down = line({ 20, 40, 80 }, { 20, 40, -20 }) && Near(hit.time, 0.5f, 0.0001f) && Near(hit.location, { 20, 40, 30 }) && Near(hit.normal, { 0, 0, 1 }, 0.0001f) && hit.actor == &pool && hit.component == &water && hit.phys_material == &stuff;
            const bool ends = !line({ 20, 40, 80 }, { 20, 40, 30.5f }) && !line({ 20, 40, 29.5f }, { 20, 40, -20 }) && !line({ 20, 40, 31 }, { 90, 40, 31 });
            bool sides = true;
            for (const auto& [x, y, meets] : { std::tuple{ 59.5f, 20.0f, true }, { 60.5f, 20.0f, false }, { -39.5f, 20.0f, true }, { -40.5f, 20.0f, false }, { 10.0f, 119.5f, true }, { 10.0f, 120.5f, false }, { 10.0f, -79.5f, true }, { 10.0f, -80.5f, false } })
                sides &= line({ x, y, 80 }, { x, y, -20 }) == meets;
            Expect(down && ends && sides, "a line meets the surface of water, as far as it goes");
            const Vector size{ 5, 6, 7 }; // the water counts as 10 high to each side
            const bool box = line({ 20, 40, 80 }, { 20, 40, -20 }, size) && Near(hit.time, 0.33f, 0.002f) && Near(hit.location, { 20, 40, 47 }, 0.2f);
            const bool edge = line({ 64.8f, 20, 80 }, { 64.8f, 20, -20 }, size) && !line({ 65.2f, 20, 80 }, { 65.2f, 20, -20 }, size) && line({ 10, 125.8f, 80 }, { 10, 125.8f, -20 }, size) && !line({ 10, 126.2f, 80 }, { 10, 126.2f, -20 }, size);
            Expect(box && edge, "so does a box");
            const auto in_it = [&](const Vector& where) { return hit = {}, ComponentOverlaps(machine, p->state, water, where, size, 0x209F, &hit); };
            const bool deep = in_it({ 20, 40, 25 }) && Near(hit.location, { 20, 40, 50 }) && Near(hit.normal, { 0, 0, 1 }, 0.0001f) && hit.component == &water && in_it({ 20, 40, 46.8f }) && Near(hit.location, { 20, 40, 50 });
            const bool out = !in_it({ 20, 40, 47.2f }) && !in_it({ 20, 40, 12.8f }) && in_it({ 20, 40, 13.2f }) && in_it({ 64.8f, 20, 30 }) && !in_it({ 65.2f, 20, 30 }) && in_it({ 10, 125.8f, 30 }) && !in_it({ 10, 126.2f, 30 });
            Expect(deep && out && ComponentOverlaps(machine, p->state, water, { 20, 40, 25 }, size, 0x209F, nullptr), "and one that lies in it is lifted out");
            // On a slope of 30 degrees, and to the side
            Field<Rotator>(machine, pool, u"Rotation") = { 5461, 0, 0 }, at(pool) = { 0, 0, 0 }, lies();
            const float cos = std::cos(5461 * 3.14159265f / 32768), sin = std::sin(5461 * 3.14159265f / 32768);
            const bool slope = line({ 40, 10, 100 }, { 40, 10, -100 }) && Near(hit.location, { 40, 10, 40 * sin / cos }) && Near(hit.normal, { -sin, 0, cos }, 0.0001f);
            const bool reach = line({ 100 * cos - 0.5f, 0, 100 }, { 100 * cos - 0.5f, 0, -100 }) && !line({ 100 * cos + 0.5f, 0, 100 }, { 100 * cos + 0.5f, 0, -100 }) && line({ 0, 49.5f, 100 }, { 0, 49.5f, -100 }) && !line({ 0, 50.5f, 100 }, { 0, 50.5f, -100 });
            Expect(slope && reach, "also if it lies askew");
            in(water, u"PhysMaterialOverride") = nullptr;
            Expect(line({ 40, 10, 100 }, { 40, 10, -100 }) && !hit.phys_material, "of nothing in particular");
        }

        // Things that fly and turn by themselves
        {
            auto p = place();
            at(*p->man) = { 0, 800, kStands };
            ScriptObject &ball = thing(*p, u"Engine.Actor", { 0, 0, 100 }, 10, 10), &pin = thing(*p, u"Engine.Actor", { 0, 500, 100 }, 10, 10);
            constexpr uint8_t kRotating = 5, kProjectile = 6;
            byte(ball, u"Physics") = kProjectile, vector(ball, u"Velocity") = { 100, 0, 50 };
            const auto flies = [&](float seconds) { heard.clear(), PerformPhysics(machine, p->state, ball, seconds); };
            yes(ball, u"bJustTeleported") = true, flies(0.5f);
            Expect(Near(at(ball), { 50, 0, 125 }) && !yes(ball, u"bJustTeleported") && heard.empty(), "something that flies goes straight ahead");
            vector(ball, u"Acceleration") = { 0, 0, -100 }, at(ball) = { 0, 0, 100 }, flies(0.5f);
            const bool pulled = Near(vector(ball, u"Velocity"), { 100, 0, 0 }, 0.01f) && Near(at(ball), { 50, 0, 100 }, 0.01f);
            vector(ball, u"Velocity") = { 300, 0, 0 }, vector(ball, u"Acceleration") = { 40, 0, 0 }, at(ball) = { 0, 0, 100 }, flies(0.5f);
            Expect(pulled && Near(vector(ball, u"Velocity"), { 40, 0, 0 }, 0.01f) && Near(at(ball), { 20, 0, 100 }, 0.01f), "is pulled, but never faster than that");

            // Into a wall
            const auto starts = [&] { at(ball) = { 100, 0, 100 }, AttachToActor(machine, p->state, ball, in(ball, u"CollisionComponent")); };
            wall(*p, 200, 0, 50, 0, 300);
            vector(ball, u"Acceleration") = {}, vector(ball, u"Velocity") = { 200, 0, 0 }, starts(), flies(1);
            const float stopped = at(ball).x;
            Expect(stopped > 130 && stopped < 140.5f && told(u"HitWall") == 1 && Near(normal_of(u"HitWall"), { -1, 0, 0 }, 0.01f), "until it hits something");
            yes(ball, u"bBounce") = true, starts(), flies(1);
            Expect(told(u"HitWall") == 3 && at(ball).x < 140.5f, "what bounces tries again, three times at most");

            // Turning
            Field<Rotator>(machine, pin, u"RotationRate") = { 0, 8192, -4096 }, byte(pin, u"Physics") = kRotating, PerformPhysics(machine, p->state, pin, 0.5f);
            const Rotator turned = Field<Rotator>(machine, pin, u"Rotation");
            Expect(turned.yaw == 4096 && turned.roll == -2048 && Near(at(pin), { 0, 500, 100 }) && std::fabs(vector(pin, u"AngularVelocity").z) > 0.5f, "something turns by itself");
            byte(pin, u"Physics") = 0, PerformPhysics(machine, p->state, pin, 0.5f);
            Expect(Field<Rotator>(machine, pin, u"Rotation").yaw == 4096, "but not without physics");
            byte(pin, u"Physics") = 9;
            Expect(fails([&] { PerformPhysics(machine, p->state, pin, 0.5f); }, "physics of kind 9"), "other ways to move are not written");

            // Whoever was touched hears of it afterwards, one each time
            ScriptObject &first = make(u"Engine.Actor"), &next = make(u"Engine.Actor");
            byte(pin, u"Physics") = kRotating, in(pin, u"PendingTouch") = &first, in(first, u"PendingTouch") = &next, heard.clear(), PerformPhysics(machine, p->state, pin, 0.5f);
            const bool one = told(u"PostTouch") == 1 && by(u"PostTouch") == &first && in(pin, u"PendingTouch") == &next && !in(first, u"PendingTouch");
            PerformPhysics(machine, p->state, pin, 0.5f);
            Expect(one && told(u"PostTouch") == 2 && by(u"PostTouch") == &next && !in(pin, u"PendingTouch"), "what was touched hears of it afterwards");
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

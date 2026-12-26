// The player's camera: its ways to look, its paths, its shaking, and the step of an event graph that changes them. On small packages
// made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "level_steps.h"
#include "player_camera.h"
#include "sequences.h"
#include "test_types.h"

#include <cmath>
#include <cstdio>
#include <cstring>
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
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", t.Structure("QWord", { Whole("A"), Whole("B") })) }, root);
        const int32_t actor = t.Class("Actor", root, { Of("Location", place), Of("Rotation", turns), One("Base", root), Flag("bDeleteMe"), Real("DrawScale"), Of("DrawScale3D", place), Of("PrePivot", place) });
        t.Class("WorldInfo", actor, { Flag("bBegunPlay"), One("ControllerList", root) });
        t.Class("Pawn", actor, { One("Controller", root), One("Mesh", root) });
        const int32_t controller = t.Class("Controller", actor, { One("Pawn", root), One("NextController", root) });
        t.Class("PlayerController", controller, { One("PlayerCamera", root) });

        const int32_t cache = t.Structure("TCameraCache", { Of("POV", t.Structure("TPOV", { Of("Location", place), Of("Rotation", turns) })) });
        t.Class("Camera", actor, { One("PCOwner", root), Of("CameraCache", cache), t.Things("ActiveAnims"), t.Things("FreeAnims"), One("AnimCameraActor", root) });
        t.Class("CameraAnim", root, { One("CameraInterpGroup", root), Real("AnimLength") });
        const int32_t film = m.Add("Class", "CameraAnimInst", 0);
        const auto given = [](Member v) { return v.flags |= kParameter, v; };
        const int32_t update = build.Add(film, "Update", 0, kDefined | kNative, { given(Real("Rate")), given(Real("Scale")), given(Real("In")), given(Real("Out")), given(Real("Lasts")) }, nullptr).object;
        const int32_t stop = build.Add(film, "Stop", 0, kDefined | kNative, { given(Flag("AtOnce")) }, nullptr).object;
        std::vector<Member> of_film{ One("CamAnim", root), One("InterpGroupInst", root), Real("CurTime"), Flag("bLooping"), Flag("bFinished"), Flag("bBlendingIn"), Flag("bBlendingOut"), Real("BlendInTime"), Real("BlendOutTime"),
            Real("CurBlendInTime"), Real("CurBlendOutTime"), Real("PlayRate"), Real("BasePlayScale"), Real("TransientScaleModifier"), Real("RemainingTime"), One("MoveTrack", root), One("MoveInst", root), One("SourceAnimNode", root), Byte("PlaySpace") };
        m.PutName(m.Data(build.AddClass("CameraAnimInst", root, of_film, { { "Update", update }, { "Stop", stop } }, 0, "None", film).defaults), "None");
        const int32_t wave = t.Structure("WaveformSample", { Byte("LeftAmplitude"), Byte("RightAmplitude"), Byte("LeftFunction"), Byte("RightFunction"), Real("Duration") });
        t.Class("ForceFeedbackWaveform", root, { Flag("bIsLooping"), t.List("Samples", "StructProperty", wave) });

        const int32_t curve = t.Structure("InterpCurveVector", { t.List("Points", "StructProperty", t.Structure("InterpCurvePointVector", { Real("InVal"), Of("OutVal", place), Of("ArriveTangent", place), Of("LeaveTangent", place), Byte("InterpMode") })), Byte("InterpMethod") });
        const int32_t track = t.Class("InterpTrack", root, { Flag("bIsAnimControlTrack") });
        t.Class("InterpTrackMove", track, { Of("PosTrack", curve), Of("EulerTrack", curve), Byte("MoveFrame") });
        t.Class("InterpTrackEvent", track, { t.List("EventTrack", "StructProperty", t.Structure("EventTrackKey", { Real("Time"), Named("EventName") })) });
        t.Class("InterpGroup", root, { t.Things("InterpTracks") }), t.Class("InterpGroupInst", root, { One("Group", root), One("GroupActor", root), t.Things("TrackInst") });

        const int32_t input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse") }), output = t.Structure("SeqOpOutputLink", { Flag("bHasImpulse"), Flag("bDisabled") });
        t.Class("SequenceOp", root, { t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output) });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), camera = m.Import("Engine", "Camera");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t matrix = t.Structure("Matrix", { { "A", "FloatProperty", 0, 0, 0, 16 } }), turn = t.Structure("Quat", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t blend = t.Structure("CameraBlend", { Real("Weight"), Real("TargetWeight"), Real("BlendTime2Go"), Real("BlendExponent"), One("CameraMode", anything), One("CameraActor", anything), Byte("BlendType") });

        const int32_t own = m.Add("Class", "SHPlayerCamera", 0);
        std::vector<std::pair<const char*, int32_t>> events;
        for (const char* name : { "PlayShakeForceFeedbackWaveform", "StopShakeForceFeedbackWaveform" })
            events.push_back({ name, build.Add(own, name, 0, kDefined, {}, [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object });
        events.push_back({ "Reset", build.Add(own, "Reset", 0, kDefined | kNative, {}, nullptr).object });
        std::vector<Member> of_camera{ Flag("bLockCamera"), Flag("bCameraStateFrozen"), Flag("bZoomEnabled"), Flag("bOtherWorld"), Flag("bViewRotationCut"), t.Things("CameraModes"), One("ActiveCameraMode", anything),
            One("PreviousCameraMode", anything), t.List("CameraBlendList", "StructProperty", blend), t.List("CameraActors", "StructProperty", blend), t.List("CameraPaths", "StructProperty", blend), Real("CameraOffsetModifier"), Real("TargetCameraOffsetModifier"),
            Real("CameraOffsetModifierInterpTime2Go"), t.Things("CameraOffsetModifierClasses"), Real("CameraFOVModifier"), Real("TargetCameraFOVModifier"), Real("CameraFOVModifierInterpTime2Go"), t.Things("CameraFOVModifierClasses"),
            One("ShakeCameraAnimInst", anything), One("ShakeCameraTarget", anything), Real("ShakeDuration"), Real("ShakeMinDistance"), Real("ShakeMaxDistance"), Real("ShakeMinDistanceScale"), Real("ShakeMaxDistanceScale"), Real("ShakeMinDistanceRate"),
            Real("ShakeMaxDistanceRate"), Byte("ShakeMinLeftAmplitude"), Byte("ShakeMaxLeftAmplitude"), Byte("ShakeMinRightAmplitude"), Byte("ShakeMaxRightAmplitude"), Real("ShakeBlendOut"), Real("ShakeBlendWeight"), Real("ShakeBlendTargetWeight"),
            Real("ShakeBlendTime2Go"), One("ShakeForceFeedbackWaveform", anything), Real("RollAngle"), Real("TargetRollAngle"), Real("Time2TargetRollAngle"), Of("ViewRotationCut", turns), Of("PawnMatrix", matrix) };
        m.PutName(m.Data(build.AddClass("SHPlayerCamera", camera, of_camera, events, 0, "None", own).defaults), "None");

        const int32_t mode = t.Class("CameraMode", anything, { Real("Weight"), Byte("BlendFunction"), Real("BlendExp"), Real("BlendTime"), Of("PivotLocation", place), Of("CameraOffset", place), Of("CameraTarget", place), Real("FOV"),
            Real("HorizontalSpeedRate"), Real("VerticalSpeedRate"), Flag("bAnimFOV"), One("Camera", anything), Of("Rotation", turns), Of("CameraMatrix", matrix), One("ZoomedMode", anything), One("NormalMode", anything), One("OtherWorldMode", anything),
            One("NormalWorldMode", anything), Real("AnimFOVDuration"), Real("AnimFOVTime") });
        const int32_t orbit = t.Class("CameraModeOrbit", mode, { Real("AngleUpLimit"), Real("AngleDownLimit"), Real("AllowInputRotationDelay"), Real("InputRotationSpeed"), Of("DstDirection", place), Of("PrevRotation", turns), Real("CollisionTime") });
        t.Class("CameraModeOrbitZoom", orbit, {}), t.Class("CameraModeOrbitOTW", orbit, {});
        t.Class("CameraModeCombat", orbit, { Of("AttackRotation", turns), Of("TargetRotation", turns), Real("CurrentCollDistRatio"), Flag("bPrevTickAttackFound"), Flag("bPrevTickBlockFound"), Flag("bDisableTargetRotation"),
            Flag("bEnableFinishAttackFOV"), Real("FocusPointSwitchTime"), Of("CurrentFocusPoint", place), Of("TargetFocusPoint", place) });
        t.Class("CameraModeMove", orbit, { Real("MoveYawRatio"), Real("InputViewAngularSpeed"), Real("SpeedRatio"), Real("TargetSpeedRatio"), Real("SpeedRatioInterpTime") });
        t.Class("CameraModeReverse", mode, {}), t.Class("CameraModeLinked", mode, { One("Actor", anything) });
        const int32_t fixed = t.Class("CameraModeFixed", mode, {});
        t.Class("CameraModePushObject", fixed, { Of("LocalRotation", turns), Real("LocalRotationZeroTimer") });
        t.Class("CameraModeTrajectory", fixed, { Of("LocalRotation", turns), Flag("bFixRotation"), Flag("bOnDeath"), One("Base", anything), Of("BaseRotation", turns) });
        t.Class("CameraModeDeath", mode, { Named("BoneName"), Of("BoneLocation", place), Of("CameraLocation", place), Of("CameraRotation", turns), One("Pawn", anything) });
        t.Class("CameraModeDoorExt", mode, { Of("LocalRotation", turns), Of("CameraLocation", place), Of("CameraRotation", turns), Real("NearClippingPlane"), Real("OldNearClippingPlane") });
        const int32_t eye = t.Class("CameraModeFixedEye", mode, { Of("PreviousModeRotation", turns), Real("OldNearClippingPlane") });
        t.Class("CameraModeContest", eye, { Real("CameraAnimRate"), Of("ActualRotation", turns), Of("TargetRotation", turns) });
        const int32_t path = t.Class("CameraModePath", mode, { One("CameraPath", anything), One("ReferenceActor", anything), Of("LineLocation", place), Whole("LinePointIdx"), Real("BlendInTime"), Real("BlendOutTime"), Real("BlendExponent"),
            Of("TargetPointOffset", place), Flag("bUseRotationFromAnim"), Flag("bSetPlayerCameraRotation"), Flag("bLimitCameraRotation"), Real("RotationUpLimit"), Real("RotationDownLimit"), Real("RotationLeftLimit"), Real("RotationRightLimit"),
            Of("RefMatrix", matrix), Of("RefQuat", turn) });
        t.Class("CameraModePathCurve", path, { Real("HoldDistance") }), t.Class("CameraModePathPoints", path, { Real("HoldDistance"), Real("CurrentTime") }), t.Class("CameraModePathTrajectory", path, { Real("CurrentTime") });
        t.Class("CameraPath", anything, { One("CameraPathInterpGroup", anything), One("CameraTargetInterpGroup", anything) });
        t.Class("InterpTrackCameraPath", m.Import("Engine", "InterpTrackMove"), {});

        t.Class("Change", m.Import("Engine", "SequenceOp"), { Real("CameraOffsetModifier"), Real("CameraOffsetModifierInterpTime"), t.Things("CameraOffsetModifierModes"), Real("CameraFOVModifier"), Real("CameraFOVModifierInterpTime"),
            t.Things("CameraFOVModifierModes"), Real("CameraRoll"), Real("CameraRollSetInterpTime"), Real("CameraRollResetInterpTime"), One("CameraModePath", anything), One("ActivatedCameraModePath", anything), One("CameraMode", anything),
            Real("CameraModeBlendInTime"), Real("CameraModeBlendOutTime"), One("PreviousCameraMode", anything), One("ShakeCameraAnim", anything), Real("ShakeDuration"), Flag("bUseShakeCameraAnimLength"), Flag("bScaleByDistance"), Flag("bForceFeedback"),
            Real("ShakeBlendIn"), Real("ShakeBlendOut"), Real("ShakeMinDistance"), Real("ShakeMaxDistance"), Real("ShakeMinDistanceScale"), Real("ShakeMaxDistanceScale"), Real("ShakeMinDistanceRate"), Real("ShakeMaxDistanceRate"),
            Byte("ShakeMinLeftAmplitude"), Byte("ShakeMaxLeftAmplitude"), Byte("ShakeMinRightAmplitude"), Byte("ShakeMaxRightAmplitude"), Byte("ShakeLeftFunction"), Byte("ShakeRightFunction"), One("ShakeCameraTarget", anything) });
        return m.Finish();
    }

    struct Key // of a curve
    {
        float time;
        Vector value, arrive, leave;
        uint8_t mode;
    };
    bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }
    bool Near(const Vector& a, const Vector& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }
    bool Near(const Rotator& a, const Rotator& b) { return std::abs(a.pitch - b.pitch) < 3 && std::abs(a.yaw - b.yaw) < 3 && std::abs(a.roll - b.roll) < 3; }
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
        RegisterPlayerCamera(machine, state);
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto turned = [&](ScriptObject& o, const char16_t* n) -> Rotator& { return Field<Rotator>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto class_of = [&](const char16_t* path) {
            const DefinitionId id = program.Find(path);
            return world.Refer(id.package, id.object);
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Class") = class_of(kind);
            return o;
        };
        const auto add = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto blend = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        const auto keys = [&](ScriptObject& track, const char16_t* curve, std::initializer_list<Key> all) {
            const Members c = Inside(machine, track, curve);
            const ObjectVariable& v = *c.Type().by_name.at({ world.Names().Index(u"Points"), 0 });
            ScriptArray& a = c.Get<ScriptArray>(u"Points");
            ResizeArray(*v.element, a, int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<Key*>(a.data));
        };

        ScriptObject &info = make(u"Engine.WorldInfo"), &other = make(u"Engine.PlayerController"), &player = make(u"Engine.PlayerController"), &pawn = make(u"Engine.Pawn"), &camera = make(u"SHGame.SHPlayerCamera");
        state.levels.resize(1), state.levels[0].actors = { &info };
        in(info, u"ControllerList") = &other, in(other, u"NextController") = &player, in(player, u"Pawn") = &pawn, in(camera, u"PCOwner") = &player;
        Expect(!PlayerCameraOf(machine, state), "no player has a camera yet");
        in(player, u"PlayerCamera") = &camera;
        Expect(PlayerCameraOf(machine, state) == &camera, "the first player's camera");
        turned(pawn, u"Rotation") = { 1000, 16384, 5 }, real(pawn, u"DrawScale") = 1, vector(pawn, u"DrawScale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
        real(camera, u"CameraOffsetModifier") = 1, state.near_plane = 10;

        std::vector<ScriptObject*> modes;
        const auto mode = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& o = make(kind);
            in(o, u"Camera") = &camera, real(o, u"BlendTime") = 0.25f, real(o, u"BlendExp") = 2, byte(o, u"BlendFunction") = 3;
            Native::Steps::Append(machine, camera, u"CameraModes", &o);
            modes.push_back(&o);
            return o;
        };
        ScriptObject &orbit = mode(u"SHGame.CameraModeOrbit"), &zoom = mode(u"SHGame.CameraModeOrbitZoom"), &there = mode(u"SHGame.CameraModeOrbitOTW"), &combat = mode(u"SHGame.CameraModeCombat"), &move = mode(u"SHGame.CameraModeMove");
        for (ScriptObject* o : { &orbit, &zoom, &there, &combat, &move })
            real(*o, u"AngleUpLimit") = 45, real(*o, u"AngleDownLimit") = -45;
        const auto set = [&](const char16_t* kind, float time = 0) { return SetMode(machine, state, camera, class_of(kind), time); };
        const auto active = [&] { return ActiveMode(machine, camera); };

        // Ways to look
        {
            turned(orbit, u"Rotation") = { 9000, 777, 4 };
            const bool first = set(u"SHGame.CameraModeOrbit") == &orbit && active() == &orbit && list(camera, u"CameraBlendList").count == 1;
            const Members b = blend(camera, u"CameraBlendList", 0);
            Expect(first && b.Get<float>(u"TargetWeight") == 1 && b.Get<float>(u"BlendTime2Go") == 0.25f && b.Get<float>(u"BlendExponent") == 2 && b.Get<uint8_t>(u"BlendType") == 3 && b.Get<ScriptObject*>(u"CameraMode") == &orbit, "a way to look begins");
            Expect(turned(orbit, u"Rotation").pitch == 8192 && yes(camera, u"bViewRotationCut") && turned(camera, u"ViewRotationCut").yaw == 777 && turned(camera, u"ViewRotationCut").pitch == 0 && real(orbit, u"CollisionTime") == 1 &&
                       turned(orbit, u"PrevRotation").pitch == 8192 && Near(vector(orbit, u"DstDirection"), { 0.9972f, 0.0744f, 0 }), "within its limits");
            Expect(set(u"SHGame.CameraModeOrbit") == &orbit && list(camera, u"CameraBlendList").count == 1, "it is active already");
            Expect(!SetMode(machine, state, camera, nullptr, 0) && !set(u"SHGame.CameraModePathCurve"), "a camera without that way to look");
            real(orbit, u"InputRotationSpeed") = 7;
            Expect(set(u"SHGame.CameraModeCombat", 0.5f) == &combat && blend(camera, u"CameraBlendList", 1).Get<float>(u"BlendTime2Go") == 0.5f && in(camera, u"PreviousCameraMode") == &orbit && turned(combat, u"Rotation").yaw == 777 &&
                       real(combat, u"InputRotationSpeed") == 7 && turned(combat, u"AttackRotation").yaw == 777 && turned(combat, u"AttackRotation").pitch == 0 && real(combat, u"CurrentCollDistRatio") == 1, "the next one goes on from it");
            real(move, u"MoveYawRatio") = 3;
            Expect(set(u"SHGame.CameraModeMove") == &move && real(move, u"MoveYawRatio") == 0 && real(move, u"SpeedRatio") == 0, "while walking");

            in(orbit, u"ZoomedMode") = class_of(u"SHGame.CameraModeOrbitZoom"), in(zoom, u"NormalMode") = class_of(u"SHGame.CameraModeOrbit");
            in(orbit, u"OtherWorldMode") = class_of(u"SHGame.CameraModeOrbitOTW"), in(there, u"NormalWorldMode") = class_of(u"SHGame.CameraModeOrbit");
            const bool normal = set(u"SHGame.CameraModeOrbitZoom") == &orbit;
            yes(camera, u"bZoomEnabled") = true;
            const bool zoomed = set(u"SHGame.CameraModeOrbit") == &zoom;
            yes(camera, u"bOtherWorld") = true;
            const bool far = set(u"SHGame.CameraModeOrbit") == &there;
            yes(camera, u"bOtherWorld") = yes(camera, u"bZoomEnabled") = false;
            Expect(normal && zoomed && far && set(u"SHGame.CameraModeOrbitOTW") == &orbit, "variants for the Otherworld and for looking closely");
            Expect(list(camera, u"CameraBlendList").count == 6 && blend(camera, u"CameraBlendList", 0).Get<ScriptObject*>(u"CameraMode") == &combat, "the oldest of too many goes");
        }

        // Others and what they do as they begin and end
        {
            ScriptObject &back = mode(u"SHGame.CameraModeReverse"), &linked = mode(u"SHGame.CameraModeLinked"), &push = mode(u"SHGame.CameraModePushObject"), &fall = mode(u"SHGame.CameraModeTrajectory"), &death = mode(u"SHGame.CameraModeDeath"),
                         &door = mode(u"SHGame.CameraModeDoorExt"), &contest = mode(u"SHGame.CameraModeContest");
            const auto drop = [&] { // everything fades, as when the camera starts again
                for (int i = 0; i < 6; i++)
                    set(i % 2 ? u"SHGame.CameraModeOrbit" : u"SHGame.CameraModeMove");
            };
            const auto last = [&] { return blend(camera, u"CameraBlendList", list(camera, u"CameraBlendList").count - 1); };
            set(u"SHGame.CameraModeReverse", 5);
            const bool at_once = active() == &back && last().Get<float>(u"BlendTime2Go") == 0x1.a36e2ep-14f && yes(camera, u"bLockCamera");
            drop();
            Expect(at_once && !yes(camera, u"bLockCamera"), "looking back begins at once and holds the camera");
            in(linked, u"Actor") = &pawn, set(u"SHGame.CameraModeLinked");
            Expect(!in(linked, u"Actor"), "a linked camera waits for its actor");
            real(push, u"LocalRotationZeroTimer") = 3, turned(push, u"LocalRotation").yaw = 3, set(u"SHGame.CameraModePushObject");
            Expect(Near(turned(push, u"Rotation"), { 0, 16384, 0 }) && !turned(push, u"LocalRotation").yaw && !real(push, u"LocalRotationZeroTimer"), "someone who pushes something is seen from behind");
            in(pawn, u"Base") = &info, turned(info, u"Rotation") = { 0, 123, 0 }, turned(pawn, u"Rotation").yaw = 20000, yes(fall, u"bOnDeath") = true, set(u"SHGame.CameraModeTrajectory");
            Expect(in(fall, u"Base") == &info && turned(fall, u"BaseRotation").yaw == 123 && turned(fall, u"Rotation").yaw == 20000 && !yes(fall, u"bOnDeath") && turned(camera, u"ViewRotationCut").yaw == 20000, "or on something that moves");
            drop();
            Expect(!in(fall, u"Base"), "until that ends");
            vector(pawn, u"Location") = { 100, 200, 0 }, vector(death, u"PivotLocation") = { 0, 0, 50 }, set(u"SHGame.CameraModeOrbit");
            Field<Matrix>(machine, death, u"CameraMatrix") = Matrix::FromRotationAndOrigin({}, { -10, 0, 0 });
            turned(orbit, u"Rotation") = {}, set(u"SHGame.CameraModeMove"), turned(move, u"Rotation") = {}, set(u"SHGame.CameraModeDeath");
            Expect(in(death, u"Pawn") == &pawn && Near(vector(death, u"BoneLocation"), { 100, 200, 0 }) && Near(vector(death, u"CameraLocation"), { 90, 0, 50 }) && std::abs(turned(death, u"CameraRotation").yaw - 15863) < 5 &&
                       turned(death, u"CameraRotation").pitch < -2000 && yes(camera, u"bCameraStateFrozen"), "whoever dies is looked at");
            drop();
            Expect(!in(death, u"Pawn"), "and forgotten");
            real(door, u"NearClippingPlane") = 0.5f, vector(door, u"CameraOffset") = { 1, 2, 3 }, set(u"SHGame.CameraModeDoorExt");
            const bool close = state.near_plane == 1 && real(door, u"OldNearClippingPlane") == 10 && Near(vector(door, u"CameraLocation"), { 101, 2, 3 });
            drop();
            const bool as_before = state.near_plane == 10;
            real(door, u"NearClippingPlane") = 4, set(u"SHGame.CameraModeDoorExt");
            Expect(close && as_before && state.near_plane == 4, "through a door, things close to the eye are seen");
            drop(), yes(camera, u"bCameraStateFrozen") = false, turned(contest, u"Rotation") = { 1, 2, 3 }, set(u"SHGame.CameraModeOrbit"), turned(orbit, u"Rotation") = { 5, 6, 0 };
            real(*machine.DefaultObject(class_of(u"SHGame.CameraModeContest")), u"CameraAnimRate") = 0.75f, set(u"SHGame.CameraModeContest");
            const bool struggle = turned(contest, u"PreviousModeRotation").yaw == 6 && turned(contest, u"TargetRotation").yaw == 20000 && state.near_plane == 1 && yes(camera, u"bCameraStateFrozen") && yes(camera, u"bLockCamera") && real(contest, u"CameraAnimRate") == 0.75f;
            drop();
            Expect(struggle && turned(contest, u"Rotation").yaw == 6 && state.near_plane == 10 && !yes(camera, u"bCameraStateFrozen") && !yes(camera, u"bLockCamera"), "a struggle holds the camera");

            set(u"SHGame.CameraModePushObject"), turned(push, u"Rotation").pitch = 50, turned(orbit, u"Rotation") = { 600, 5, 0 }, set(u"SHGame.CameraModeOrbit");
            Expect(turned(orbit, u"Rotation").pitch == 600 && turned(orbit, u"Rotation").yaw == turned(push, u"Rotation").yaw, "looking up or down stays as it was, after a way without that");
            TurnMode(machine, orbit, { 20000, 7, 9 });
            const bool least = turned(orbit, u"Rotation").pitch == 8192;
            TurnMode(machine, push, { 20000, 7, 9 });
            Expect(least && turned(push, u"Rotation").pitch == 20000 && turned(push, u"Rotation").yaw == 7 && turned(push, u"Rotation").roll == 0, "only some ways to look have limits");
            for (ScriptObject* o : { &orbit, &move })
                yes(*o, u"bAnimFOV") = true;
            real(orbit, u"AnimFOVDuration") = 4, real(orbit, u"AnimFOVTime") = 1, real(move, u"AnimFOVDuration") = 2, real(move, u"Weight") = 0, set(u"SHGame.CameraModeMove");
            Expect(real(move, u"AnimFOVTime") == 0.5f, "a change of width goes on from the same part of it");
            // Starting again
            std::byte none[8]{};
            vector(contest, u"CameraTarget") = { 0, 0, 100 }, real(contest, u"VerticalSpeedRate") = 0, real(contest, u"HorizontalSpeedRate") = 3;
            real(*machine.DefaultObject(class_of(u"SHGame.SHPlayerCamera")), u"CameraOffsetModifier") = 1;
            machine.Call(camera, *machine.FindFunction(camera, machine.NameFrom(u"Reset")), none, none);
            const Matrix& up = Field<Matrix>(machine, contest, u"CameraMatrix");
            Expect(active() == &orbit && list(camera, u"CameraBlendList").count == 1 && real(contest, u"VerticalSpeedRate") == 1 && real(contest, u"HorizontalSpeedRate") == 3, "starting again");
            Expect(Near(Vector{ up.m[0][0], up.m[0][1], up.m[0][2] }, { 0, 0, 1 }) && Near(Vector{ up.m[1][0], up.m[1][1], up.m[1][2] }, { 1, 0, 0 }), "looking straight up");
        }

        ScriptObject& op = make(u"SHGame.Change");
        for (int i = 0; i < 11; i++)
            add(op, u"InputLinks");
        add(op, u"OutputLinks");
        const auto arrive = [&](int at) {
            for (int32_t i = 0; i < 11; i++)
                Steps::Input(machine, op, i).Get<bool>(u"bHasImpulse") = i == at;
            Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse") = false;
            ActivateLevelStep(machine, state, op, 0x82C080A0);
            return Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse");
        };
        const auto number = [&](std::initializer_list<std::pair<const char16_t*, float>> all) { for (const auto& [n, v] : all) real(op, n) = v; };

        // The step: how far, how wide, how tilted, and which way
        {
            const auto classes = [&](const char16_t* n) { return list(camera, n).count; };
            number({ { u"CameraOffsetModifier", 2.0f }, { u"CameraOffsetModifierInterpTime", 3.0f }, { u"CameraFOVModifier", 0.5f }, { u"CameraFOVModifierInterpTime", 0.0f } });
            for (const char16_t* n : { u"CameraOffsetModifierModes", u"CameraFOVModifierModes" })
                add(op, n), reinterpret_cast<ScriptObject**>(list(op, n).data)[0] = class_of(u"SHGame.CameraModeOrbit");
            vector(orbit, u"CameraOffset") = { -100, 0, 0 }, vector(move, u"CameraOffset") = { -100, 0, 0 };
            Expect(arrive(0) && real(camera, u"TargetCameraOffsetModifier") == 2 && real(camera, u"CameraOffsetModifier") == 1 && real(camera, u"CameraOffsetModifierInterpTime2Go") == 3 && classes(u"CameraOffsetModifierClasses") == 1, "farther away, bit by bit");
            real(op, u"CameraOffsetModifierInterpTime") = 0, arrive(0);
            Expect(real(camera, u"CameraOffsetModifier") == 2 && Near(Field<Matrix>(machine, orbit, u"CameraMatrix").m[3][0], -200) && Near(Field<Matrix>(machine, move, u"CameraMatrix").m[3][0], -100), "or at once, in the chosen ways to look");
            ResizeArray(ElementOf(machine, op, u"CameraOffsetModifierModes"), list(op, u"CameraOffsetModifierModes"), 0), arrive(0);
            Expect(Near(Field<Matrix>(machine, orbit, u"CameraMatrix").m[3][0], -200) && Near(Field<Matrix>(machine, move, u"CameraMatrix").m[3][0], -200), "in all if none is chosen");
            Expect(arrive(1) && real(camera, u"CameraFOVModifier") == 0.5f && classes(u"CameraFOVModifierClasses") == 1, "wider");
            Expect(arrive(2) && real(camera, u"CameraFOVModifier") == 1 && real(camera, u"CameraOffsetModifier") == 1 && !classes(u"CameraFOVModifierClasses") && !classes(u"CameraOffsetModifierClasses"), "as usual");
            number({ { u"CameraRoll", 30.0f }, { u"CameraRollSetInterpTime", 0.0f }, { u"CameraRollResetInterpTime", 2.0f } });
            const bool tilted = arrive(5) && real(camera, u"RollAngle") == 30;
            Expect(tilted && arrive(6) && real(camera, u"RollAngle") == 30 && real(camera, u"TargetRollAngle") == 0 && real(camera, u"Time2TargetRollAngle") == 2, "tilted");

            set(u"SHGame.CameraModeOrbit"), in(op, u"CameraMode") = class_of(u"SHGame.CameraModeMove"), number({ { u"CameraModeBlendInTime", 1.0f }, { u"CameraModeBlendOutTime", 1.5f } });
            const bool changed = arrive(7) && active() == &move && yes(camera, u"bCameraStateFrozen") && in(op, u"PreviousCameraMode") == class_of(u"SHGame.CameraModeOrbit");
            Expect(changed && arrive(8) && active() == &orbit && !yes(camera, u"bCameraStateFrozen") && !in(op, u"PreviousCameraMode"), "another way to look, and back");
            yes(camera, u"bCameraStateFrozen") = true, arrive(7);
            const bool kept = active() == &orbit;
            yes(camera, u"bCameraStateFrozen") = false, in(op, u"CameraMode") = class_of(u"SHGame.CameraModePathCurve"), arrive(7);
            Expect(kept && active() == &orbit && !in(op, u"PreviousCameraMode"), "but not while it is held, nor a path");
        }

        // Paths
        {
            ScriptObject &path = make(u"SHGame.CameraPath"), &group = make(u"Engine.InterpGroup"), &track = make(u"SHGame.InterpTrackCameraPath"), &curve = make(u"SHGame.CameraModePathCurve");
            const auto hold = [&](ScriptObject& o, ScriptObject& what) { add(o, u"InterpTracks"), reinterpret_cast<ScriptObject**>(list(o, u"InterpTracks").data)[list(o, u"InterpTracks").count - 1] = &what; };
            hold(group, track), in(path, u"CameraPathInterpGroup") = &group;
            keys(track, u"PosTrack", { { 0, { 0, 0, 100 }, {}, {}, 0 }, { 2, { 1000, 0, 100 }, {}, {}, 0 }, { 4, { 1000, 1000, 100 }, {}, {}, 0 } });
            keys(track, u"EulerTrack", { { 0, { 0, 0, 0 }, {}, {}, 0 }, { 2, { 0, 0, 90 }, {}, {}, 0 }, { 4, { 0, 0, 90 }, {}, {}, 0 } });
            vector(pawn, u"Location") = { 500, 0, 100 }, turned(pawn, u"Rotation") = {};
            const auto prepare = [&](ScriptObject& o) { in(o, u"CameraPath") = &path, real(o, u"BlendInTime") = 0.5f, real(o, u"BlendOutTime") = 0.75f, real(o, u"BlendExponent") = 3, yes(o, u"bUseRotationFromAnim") = true, in(op, u"CameraModePath") = &o; };
            const auto location = [&]() -> Vector& { return Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"); };
            const auto leave = [&] { arrive(4), ResizeArray(ElementOf(machine, camera, u"CameraPaths"), list(camera, u"CameraPaths"), 0); };
            prepare(curve), real(curve, u"HoldDistance") = 250, location() = { 0, 0, 0 };
            const bool on = arrive(3) && in(op, u"ActivatedCameraModePath") == &curve && list(camera, u"CameraPaths").count == 1 && yes(camera, u"bLockCamera") && blend(camera, u"CameraPaths", 0).Get<float>(u"BlendTime2Go") == 0.5f;
            Expect(on && Near(vector(curve, u"LineLocation"), { 250, 0, 100 }) && Field<int32_t>(machine, curve, u"LinePointIdx") == 0 && std::abs(turned(curve, u"Rotation").yaw - 4096) < 5, "a path is followed at a distance");
            arrive(3);
            const bool once = list(camera, u"CameraPaths").count == 1;
            yes(curve, u"bSetPlayerCameraRotation") = true, Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation") = { 100, 200, 300 };
            arrive(4);
            Expect(once && !in(op, u"ActivatedCameraModePath") && blend(camera, u"CameraPaths", 0).Get<float>(u"TargetWeight") == 0 && blend(camera, u"CameraPaths", 0).Get<float>(u"BlendTime2Go") == 0.75f && turned(orbit, u"Rotation").yaw == 200 &&
                       turned(camera, u"ViewRotationCut").yaw == 200, "and left, looking the same way");
            leave(), location() = { 900, 0, 100 }, arrive(3);
            Expect(Near(vector(curve, u"LineLocation"), { 750, 0, 100 }), "on the side where the camera was");
            leave(), vector(pawn, u"Location") = { 500, 400, 100 }, real(curve, u"HoldDistance") = 10, arrive(3);
            Expect(Near(vector(curve, u"LineLocation"), { 500, 0, 100 }), "as close as it comes");
            leave(), vector(pawn, u"Location") = { -500, 0, 100 }, arrive(3);
            Expect(Near(vector(curve, u"LineLocation"), { 0, 0, 100 }), "or at its end");
            ScriptObject& next = make(u"SHGame.CameraModePathCurve");
            prepare(next), vector(curve, u"LineLocation") = { 123, 0, 100 }, arrive(3);
            Expect(Near(vector(next, u"LineLocation"), { 123, 0, 100 }) && list(camera, u"CameraPaths").count == 2, "or where another one was on it");
            leave(), prepare(curve), yes(curve, u"bUseRotationFromAnim") = false, vector(pawn, u"Location") = { 500, 0, 100 }, real(curve, u"HoldDistance") = 250, location() = {}, arrive(3);
            const bool looks = Near(turned(curve, u"Rotation"), {});
            leave(), yes(curve, u"bLimitCameraRotation") = true, real(curve, u"RotationUpLimit") = real(curve, u"RotationRightLimit") = 10, real(curve, u"RotationDownLimit") = real(curve, u"RotationLeftLimit") = -10, arrive(3);
            Expect(looks && std::abs(turned(curve, u"Rotation").yaw - (4096 - 1820)) < 5, "looking at the player, within limits");
            leave(), in(curve, u"ReferenceActor") = &info, byte(track, u"MoveFrame") = 1, vector(info, u"Location") = { 0, 0, 50 }, arrive(3);
            Expect(Near(Field<Matrix>(machine, curve, u"RefMatrix").m[3][2], 50) && Near(vector(curve, u"LineLocation").z, 150), "a path that belongs to an actor");
            byte(track, u"MoveFrame") = 0, in(curve, u"ReferenceActor") = nullptr, leave();

            ScriptObject &points = make(u"SHGame.CameraModePathPoints"), &moments = make(u"Engine.InterpTrackEvent");
            prepare(points), real(points, u"HoldDistance") = 600, arrive(3);
            const bool none = Field<int32_t>(machine, points, u"LinePointIdx") == -1;
            leave(), hold(group, moments);
            for (const float time : { 0.0f, 2.0f, 3.0f })
                add(moments, u"EventTrack").Get<float>(u"Time") = time;
            vector(pawn, u"Location") = { 300, 0, 100 }, arrive(3);
            Expect(none && Field<int32_t>(machine, points, u"LinePointIdx") == 1 && Near(vector(points, u"LineLocation"), { 1000, 0, 100 }) && real(points, u"CurrentTime") == 2, "from point to point");
            leave(), real(points, u"HoldDistance") = 100, arrive(3);
            Expect(Field<int32_t>(machine, points, u"LinePointIdx") == 0 && real(points, u"CurrentTime") == 0, "to the nearest that is far enough away");
            ScriptObject& fallen = make(u"SHGame.CameraModeTrajectory"); // looked at from behind the player, however it is turned
            leave(), arrive(3), in(fallen, u"Camera") = &camera, in(camera, u"ActiveCameraMode") = &fallen, turned(fallen, u"Rotation").yaw = 5, turned(pawn, u"Rotation").yaw = 4000, arrive(4);
            Expect(turned(camera, u"ViewRotationCut").yaw == 4000, "back to someone who falls");
            in(camera, u"ActiveCameraMode") = &orbit, turned(pawn, u"Rotation").yaw = 0;
            ScriptObject &along = make(u"SHGame.CameraModePathTrajectory"), &targets = make(u"Engine.InterpGroup"), &where = make(u"SHGame.InterpTrackCameraPath");
            leave(), prepare(along), real(along, u"CurrentTime") = 9, arrive(3);
            const bool nowhere = real(along, u"CurrentTime") == 9;
            leave(), hold(targets, where), in(path, u"CameraTargetInterpGroup") = &targets;
            keys(where, u"PosTrack", { { 0, { 0, 50, 0 }, {}, {}, 0 }, { 4, { 1000, 50, 0 }, {}, {}, 0 } });
            vector(pawn, u"Location") = { 250, 0, 0 }, arrive(3);
            const bool beside = Near(real(along, u"CurrentTime"), 1) && std::abs(turned(along, u"Rotation").yaw - 8192) < 5;
            leave(), vector(pawn, u"Location") = { 5000, 0, 0 }, arrive(3);
            const bool past = real(along, u"CurrentTime") == 4;
            leave(), vector(pawn, u"Location") = { -5000, 0, 0 }, arrive(3);
            Expect(nowhere && beside && past && real(along, u"CurrentTime") == 0, "as the player goes along another path");
            leave();
        }

        // Shaking
        {
            ScriptObject &anim = make(u"Engine.CameraAnim"), &definition = make(u"Engine.InterpGroup"), &film = make(u"Engine.CameraAnimInst"), &group = make(u"Engine.InterpGroupInst"), &pad = make(u"Engine.ForceFeedbackWaveform"), &far = make(u"Engine.Actor");
            in(anim, u"CameraInterpGroup") = &definition, real(anim, u"AnimLength") = 5, in(film, u"InterpGroupInst") = &group, in(camera, u"ShakeForceFeedbackWaveform") = &pad;
            const auto unused = [&] { return list(camera, u"FreeAnims").count; };
            arrive(9), arrive(10);
            in(op, u"ShakeCameraAnim") = &anim, arrive(9);
            Expect(!in(camera, u"ShakeCameraAnimInst"), "nothing left to shake with");
            Steps::Append(machine, camera, u"FreeAnims", &film), add(pad, u"Samples");
            number({ { u"ShakeDuration", 3.0f }, { u"ShakeBlendOut", 1.0f }, { u"ShakeMinDistance", 100.0f }, { u"ShakeMaxDistance", 300.0f }, { u"ShakeMinDistanceScale", 1.0f }, { u"ShakeMaxDistanceScale", 3.0f }, { u"ShakeMinDistanceRate", 2.0f }, { u"ShakeMaxDistanceRate", 1.0f } });
            byte(op, u"ShakeMinLeftAmplitude") = 100, byte(op, u"ShakeMaxLeftAmplitude") = 50, byte(op, u"ShakeMinRightAmplitude") = 10, byte(op, u"ShakeLeftFunction") = 2, yes(op, u"bForceFeedback") = true;
            arrive(9);
            const Members sample = blend(pad, u"Samples", 0);
            Expect(in(camera, u"ShakeCameraAnimInst") == &film && !unused() && real(camera, u"ShakeDuration") == 2 && real(film, u"PlayRate") == 1 && yes(film, u"bLooping") && in(group, u"Group") == &definition && real(camera, u"ShakeBlendWeight") == 1 &&
                       sample.Get<uint8_t>(u"LeftAmplitude") == 100 && sample.Get<uint8_t>(u"RightAmplitude") == 10 && sample.Get<uint8_t>(u"LeftFunction") == 2 && sample.Get<float>(u"Duration") == 0.5f && yes(pad, u"bIsLooping"), "the camera shakes");
            yes(op, u"bScaleByDistance") = true, in(op, u"ShakeCameraTarget") = &far, vector(pawn, u"Location") = {}, vector(far, u"Location") = { 120, 160, 999 }, arrive(9);
            Expect(real(film, u"BasePlayScale") == 2 && real(film, u"PlayRate") == 1.5f && sample.Get<uint8_t>(u"LeftAmplitude") == 75 && sample.Get<uint8_t>(u"RightAmplitude") == 5 && in(camera, u"ShakeCameraTarget") == &far, "less when it is far away");
            arrive(10);
            const bool fades = real(camera, u"ShakeDuration") == 0 && real(camera, u"ShakeBlendTargetWeight") == 0 && real(camera, u"ShakeBlendTime2Go") == 1 && in(camera, u"ShakeCameraAnimInst");
            real(op, u"ShakeBlendOut") = 0, arrive(10);
            Expect(fades && !in(camera, u"ShakeCameraAnimInst") && unused() == 1 && yes(film, u"bFinished") && !in(camera, u"ShakeCameraTarget"), "it stops");
            real(op, u"ShakeBlendIn") = 2, yes(op, u"bUseShakeCameraAnimLength") = true, arrive(9);
            Expect(real(camera, u"ShakeDuration") == 5 && real(camera, u"ShakeBlendWeight") == 0 && real(film, u"BasePlayScale") == 0 && sample.Get<uint8_t>(u"LeftAmplitude") == 0 && real(camera, u"ShakeBlendTime2Go") == 2, "or begins bit by bit");

            const auto call = [&](const char16_t* name, std::initializer_list<float> numbers, bool at_once = false) {
                float block[8]{};
                std::byte none[8]{};
                std::copy(numbers.begin(), numbers.end(), block);
                if (numbers.size() == 0)
                    std::memcpy(block, &at_once, sizeof(at_once));
                machine.Call(film, *machine.FindFunction(film, machine.NameFrom(name)), reinterpret_cast<std::byte*>(block), none);
            };
            real(film, u"BlendOutTime") = 2, real(film, u"CurBlendOutTime") = 1, yes(film, u"bBlendingIn") = false;
            call(u"Stop", {});
            const bool slowly = yes(film, u"bBlendingOut") && real(film, u"CurBlendOutTime") == 0 && !yes(film, u"bFinished");
            call(u"Update", { 1.5f, 0.5f, 3.0f, 4.0f, 10.0f });
            Expect(slowly && !yes(film, u"bBlendingOut") && yes(film, u"bBlendingIn") && real(film, u"CurBlendInTime") == 3 && real(film, u"PlayRate") == 1.5f && real(film, u"BasePlayScale") == 0.5f && real(film, u"BlendOutTime") == 4 && real(film, u"RemainingTime") == 6, "a film that ends goes on after all");
            call(u"Stop", {}, true);
            Expect(!yes(film, u"bBlendingOut") && yes(film, u"bFinished") && !in(film, u"MoveTrack"), "or stops at once");
        }
        in(player, u"PlayerCamera") = nullptr;
        Expect(!arrive(0), "without a camera, nothing");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

// Steps about people and the scene around them, and the marks on the player's map. On small packages made here (no game data). The
// comparison with the original is native/parity/script_test.cpp.

#include "level_steps.h"
#include "map_marks.h"
#include "sequences.h"
#include "test_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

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
    Member Text(const char* name) { return { name, "StrProperty" }; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", plane), Of("Translation", place), Real("Scale") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", t.Structure("QWord", { Whole("A"), Whole("B") })) }, root);

        const int32_t actor = m.Add("Class", "Actor", 0);
        std::vector<Member> own{ One("Owner", root), One("CollisionComponent", root), Of("Location", place), Of("Rotation", turns), Byte("CollisionType"), Byte("ReplicatedCollisionType"), t.Things("Components"), t.Things("AllComponents"), t.Things("Touching") };
        for (const char* name : { "bStatic", "bHidden", "bDeleteMe", "bNetDirty", "bMovable", "bCollideActors", "bBlockActors", "bTickIsDisabled" })
            own.push_back(Flag(name));
        const int32_t switched = build.Add(actor, "Switched", 0, kDefined | kNative, { { "What", "ObjectProperty", kParameter, root } }, nullptr).object;
        std::vector<std::pair<const char*, int32_t>> events{ { "Switched", switched } };
        events.push_back({ "OnTogglePawn", build.Add(actor, "OnTogglePawn", 0, kDefined, { { "What", "ObjectProperty", kParameter, root } }, [&](Code& c, const std::vector<Member>& v) {
                              c.Variable(Op::FinalFunction, switched).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
                          }).object });
        m.PutName(m.Data(build.AddClass("Actor", root, own, events, 0, "None", actor).defaults), "None");
        t.Class("GameEngine", root, { t.Things("GamePlayers"), Real("TimeBetweenPurgingPendingKillObjects") });
        t.Class("WorldInfo", actor, { Flag("bBegunPlay"), One("Game", root), One("ControllerList", root), One("PawnList", root) });
        t.Class("Volume", actor, {}), t.Class("Camera", actor, {}), t.Class("SceneCapture2DActor", actor, { One("SceneCapture", root) }), t.Class("CameraActor", actor, { Real("FOVAngle") });
        t.Class("Pawn", actor, { One("Controller", root), One("NextPawn", root), One("Mesh", root), Whole("Health") });
        const int32_t controller = t.Class("Controller", actor, { One("Pawn", root), One("NextController", root) });
        const int32_t player = m.Add("Class", "PlayerController", 0);
        std::vector<Member> of_player{ One("PlayerCamera", root), Whole("Cleaned") };
        const int32_t clean = build.Add(player, "Clean", 0, kDefined | kNative, {}, nullptr).object;
        std::vector<std::pair<const char*, int32_t>> of_players{ { "Clean", clean } };
        of_players.push_back({ "ClientForceGarbageCollection", build.Add(player, "ClientForceGarbageCollection", 0, kDefined, {}, [&](Code& c, const std::vector<Member>&) { c.Variable(Op::FinalFunction, clean).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }).object });
        m.PutName(m.Data(build.AddClass("PlayerController", controller, of_player, of_players, 0, "None", player).defaults), "None");

        const int32_t component = t.Class("ActorComponent", root, { One("Owner", root), Flag("bAttached"), Flag("bNeedsReattach"), Flag("bNeedsUpdateTransform") });
        t.Class("SceneCapture2DComponent", component, { Real("FieldOfView") });
        t.Class("SkeletalMeshComponent", component, { One("SkeletalMesh", root), One("ParentAnimComponent", root), Flag("bCastHiddenShadow"), Of("LocalToWorld", matrix), t.List("SpaceBases", "StructProperty", atom), t.List("ParentBoneMap", "IntProperty") });
        t.Class("SkeletalMesh", root, { t.Things("Sockets") });
        t.Class("SkeletalMeshSocket", root, { Named("SocketName"), Named("BoneName"), Of("RelativeLocation", place), Of("RelativeRotation", turns) });
        t.Class("Texture2D", root, {});

        const int32_t input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse") }), output = t.Structure("SeqOpOutputLink", { Text("LinkDesc"), Flag("bHasImpulse"), Flag("bDisabled") });
        const int32_t link = t.Structure("SeqVarLink", { One("ExpectedType", root), t.Things("LinkedVariables"), Text("LinkDesc"), Named("PropertyName"), Flag("bModifiesLinkedObject") });
        t.Class("SequenceOp", root, { t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output), t.List("VariableLinks", "StructProperty", link), t.Things("Targets"), Flag("bCallHandler"), Named("HandlerName"), Whole("PlayerIndex") });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), step = m.Import("Engine", "SequenceOp"), component = m.Import("Engine", "ActorComponent");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), colour = t.Structure("Color", { Byte("B"), Byte("G"), Byte("R"), Byte("A") }), two = t.Structure("Vector2D", { Real("X"), Real("Y") });
        const int32_t guid = t.Structure("Guid", { Whole("A"), Whole("B"), Whole("C"), Whole("D") });
        t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), {});
        const int32_t person = t.Class("SHPawn", m.Import("Engine", "Pawn"), { Flag("m_DoNotTick") });
        t.Class("SHPlayerPawn", person, { One("m_InventoryController", anything), One("m_InventoryManager", anything) });
        t.Class("SHPlayerCamera", m.Import("Engine", "Camera"), { Of("ViewTarget", t.Structure("TViewTarget", { One("Target", actor) })), One("ActiveCameraMode", anything) });
        t.Class("CameraMode", anything, { One("NormalMode", anything) });
        t.Class("SHCameraActor", m.Import("Engine", "CameraActor"), { Real("MinZoomAngle"), Real("MaxZoomAngle") });
        t.Class("SHSceneCapture2DActor", m.Import("Engine", "SceneCapture2DActor"), { Flag("bEnableFocus"), Real("FocusMinAngle"), Real("FocusMaxAngle") });
        const int32_t slot = t.Structure("SHInventorySlot", { One("m_Item", anything) });
        t.Class("SHInventoryController", anything, { t.List("m_AttachPoints", "StructProperty", slot) }), t.Class("SHInventoryManager", anything, { t.List("m_Slots", "StructProperty", slot) });
        t.Class("SHInventory_GadgetFlashUV", anything, { One("m_Mesh", anything), Flag("m_Enabled"), Byte("LightState") });
        const int32_t range = t.Structure("RangeInfo", { Real("m_1stDistXY"), Real("m_2ndDistXY"), Real("m_1stDefAngle"), Real("m_2ndDefAngle"), Real("m_MaxDistZ") });
        t.Class("SeqCond_PlayerInRange", step, { One("Object", anything), One("Player", anything), One("Capture2D", anything), Byte("DirectionSpecifier"), Flag("CheckEnabled"), Flag("InRange"), Flag("StopLinkCalled"), Flag("MustZoom"), Flag("PlayerGlimpse"),
            Flag("ContinuousCheck"), Real("Time"), Real("CheckInterval"), Real("LookAtTime"), Real("ZoomRatio"), Real("PublishedTime"), Of("RangeNew", range) });
        t.Class("SeqAct_TogglePawn", step, { t.Things("PawnList"), Real("Radius"), Flag("bSetOn"), Byte("CollisionType") });
        t.Class("SeqAct_AP2SetActiveComponent", step, { Whole("m_CompIndex") }), t.Class("SeqAct_WaitForLocalizedPackages", step, { Whole("TicksWaited"), Whole("TicksToWait") });
        t.Class("SeqAct_AreKeywordsDefined", step, { t.List("Keywords", "NameProperty"), t.List("UserKeywords", "NameProperty"), t.List("Groups", "StructProperty", t.Structure("SeqGroup", { Whole("m_OLinkFirst"), Whole("m_OLinksNum") })) });
        t.Class("ActionPoint2", actor, { t.Things("m_CompList"), Whole("m_ActiveCompIndex"), One("m_CurrInteraction", anything) });

        const int32_t icon = t.Structure("MapIconInfo", { One("Resource", anything), Of("Scale", two), Real("Rotation"), Of("Color", colour) });
        const int32_t mark = t.Class("SHMapComponent", component, { t.List("Resources", "StructProperty", icon), Byte("DisplayIn"), Byte("ZOrder"), Byte("Visibility"), Flag("bIsExplored"), Flag("bIsHidden"), Flag("bNeedsSave"), Of("ComponentID", guid) });
        t.Class("SHMapComponent_Door", mark, {}), t.Class("SHMapComponent_Objective", mark, {}), t.Class("SHMapComponent_SmashableActor", mark, {}), t.Class("SHMapComponent_SHPawn", mark, {});
        t.Class("SHObjective", actor, { Of("Record", t.Structure("ObjectiveRecord", { Byte("State") })) }), t.Class("SmashableActor", actor, { Byte("State") });
        const int32_t info = t.Structure("SHMapComponentInfo", { Of("ComponentID", guid), Byte("DisplayIn"), Of("Location", place), One("Resource", anything), Of("Scale", two), Byte("ZOrder"), Real("Rotation"), Of("Color", colour), Flag("bExplored"), Flag("bHidden"), Flag("bNeedsSave") });
        t.Class("SHMapWorker", anything, { Of("Components", t.Structure("SHMapComponents", { t.List("Infos", "StructProperty", info), t.Things("Registered"), Flag("bDirty") })), Flag("bForceUpdate") });
        t.Class("SHGameInfo", actor, { One("MapWorker", anything), Byte("SHGameDifficulty") });
        return m.Finish();
    }

    std::vector<uint8_t> Minds()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        t.Class("AIServiceRequestScriptControlSetAI", anything, { Byte("m_Status"), Flag("m_Value"), One("m_AffectedPawn", anything) });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", Minds() } })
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
        const auto name = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto at = [&](ScriptObject& o) -> Vector& { return Field<Vector>(machine, o, u"Location"); };
        const auto turned = [&](ScriptObject& o) -> Rotator& { return Field<Rotator>(machine, o, u"Rotation"); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return a.data + size_t(a.count - 1) * ElementOf(machine, o, n).element_size;
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), 0);
            for (ScriptObject* one : all)
                *reinterpret_cast<ScriptObject**>(one_more(o, n)) = one;
        };
        const auto has = [&](const ScriptArray& a, std::initializer_list<ScriptObject*> all) { return a.count == int32_t(all.size()) && std::equal(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(a.data)); };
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
        const auto step = [&](const char16_t* kind, int inputs, int outputs) -> ScriptObject& {
            ScriptObject& op = make(kind);
            for (int i = 0; i < inputs; i++)
                one_more(op, u"InputLinks");
            for (int i = 0; i < outputs; i++)
                one_more(op, u"OutputLinks");
            return op;
        };
        const auto arrive = [&](ScriptObject& op, int which) {
            for (int i = 0; i < Steps::Links(machine, op, u"InputLinks").count; i++)
                Steps::Input(machine, op, i).Get<bool>(u"bHasImpulse") = i == which;
        };
        const auto fired = [&](ScriptObject& op) { // and forgets it
            std::string all;
            for (int i = 0; i < Steps::Outputs(machine, op); i++)
            {
                bool& one = Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse");
                all += one ? '1' : '0', one = false;
            }
            return all;
        };

        ScriptObject &info = make(u"Engine.WorldInfo"), &player = make(u"SHGame.SHPlayerController"), &hero = make(u"SHGame.SHPlayerPawn"), &camera = make(u"SHGame.SHPlayerCamera"), &mode = make(u"SHGame.CameraMode");
        state.levels.resize(1), state.levels[0].actors = { &info }, state.playing = true;
        in(info, u"ControllerList") = &player, in(player, u"Pawn") = &hero, in(hero, u"Controller") = &player, in(player, u"PlayerCamera") = &camera, in(camera, u"ActiveCameraMode") = &mode;

        // Whether the player looks at something
        {
            enum : uint8_t { kCameraOrLamp, kCamera, kPerson, kCapture, kLamp, kUVLamp };
            ScriptObject &op = step(u"SHGame.SeqCond_PlayerInRange", 2, 4), &thing = make(u"Engine.Actor");
            const auto start = [&](int which) { return arrive(op, which), ActivateSceneStep(machine, state, op, 0x82C0B890); };
            const auto go_on = [&](float seconds) { return UpdateSceneStep(machine, state, op, 0x82C0BA08, seconds).value(); };
            const auto end = [&] { return DeactivateSceneStep(machine, op, 0x82C0C040), fired(op); };
            put(op, u"Targets", { &thing });
            const size_t before = machine.Warnings().size();
            Expect(start(0) && fired(op) == "0001" && machine.Warnings().size() == before + 1, "a thing cannot look");
            put(op, u"Targets", { &player });
            start(0);
            Expect(fired(op) == "0001" && machine.Warnings().size() == before + 2, "nothing to look at");
            in(op, u"Object") = &thing;
            yes(op, u"InRange") = true, real(op, u"Time") = real(op, u"CheckInterval") = 5;
            start(0);
            Expect(fired(op) == "0000" && in(op, u"Player") == &hero && yes(op, u"CheckEnabled") && !yes(op, u"InRange") && real(op, u"Time") == 0 && real(op, u"CheckInterval") == 0, "it starts from the beginning");
            start(1);
            Expect(yes(op, u"StopLinkCalled") && !yes(op, u"CheckEnabled") && go_on(1) && end() == "0010", "and can be stopped");
            start(0);
            Expect(!yes(op, u"StopLinkCalled"), "which is forgotten when it starts again");

            const Members range = Inside(machine, op, u"RangeNew");
            const auto limits = [&](float close, float close_angle, float distant, float distant_angle, float height) {
                range.Get<float>(u"m_1stDistXY") = close, range.Get<float>(u"m_1stDefAngle") = close_angle, range.Get<float>(u"m_2ndDistXY") = distant, range.Get<float>(u"m_2ndDefAngle") = distant_angle, range.Get<float>(u"m_MaxDistZ") = height;
            };
            const auto sees = [&](uint8_t from, const Vector& where) {
                arrive(op, -1), yes(op, u"InRange") = false, byte(op, u"DirectionSpecifier") = from, at(thing) = where, yes(op, u"CheckEnabled") = true, real(op, u"CheckInterval") = real(op, u"Time") = 0;
                go_on(0.1f);
                return yes(op, u"InRange");
            };
            real(op, u"LookAtTime") = 10, yes(op, u"ContinuousCheck") = true;
            limits(100, 300, 1000, 60, 300);
            Expect(sees(kCamera, { 900, 0, 0 }) && !sees(kCamera, { 1100, 0, 0 }) && !sees(kCamera, { 900, 600, 0 }), "far away only what is in front, and not farther than that");
            Expect(sees(kCamera, { -30, 60, 0 }) && !sees(kCamera, { -90, 0, 0 }), "close by nearly everything");
            Expect(!sees(kCamera, { 500, 0, 500 }), "not what is high above");
            turned(camera).pitch = 8192;
            Expect(!sees(kCamera, { 500, 0, 0 }) && sees(kCamera, { 500, 0, 500 }), "nor what is below where the camera looks");
            turned(camera) = { 0, 16384, 0 };
            Expect(sees(kCameraOrLamp, { 0, 900, 0 }) && sees(kPerson, { 900, 0, 0 }) && !sees(kPerson, { 0, 900, 0 }), "the person may look elsewhere");
            turned(camera) = {};
            Expect(sees(kPerson, { 990, 0, 290 }) && !sees(kPerson, { 500, 0, 310 }), "from a person the height counts by itself");
            turned(hero).pitch = 8192;
            Expect(sees(kPerson, { 500, 0, 0 }), "and so does whether they look up");
            turned(hero) = {}, limits(100, 300, 1000, 240, 300);
            Expect(sees(kCamera, { -87, 492, 0 }) && !sees(kCamera, { -500, 100, 0 }), "a little behind");
            limits(100, 300, 1000, 180.006f, 300);
            Expect(sees(kCamera, { 0, 500, 0 }), "degrees are exact");
            limits(100, 300, 1000, 60, 300);

            // How long
            real(op, u"LookAtTime") = 1;
            const float quick = (sees(kCamera, { 500, 0, 0 }), real(op, u"CheckInterval"));
            Expect(quick == 0x1.333334p-2f && real(op, u"Time") == 0.1f, "it looks again after a while");
            at(thing) = { 0, 500, 0 };
            Expect(!go_on(0.25f) && real(op, u"Time") == 0.35f && std::fabs(real(op, u"CheckInterval") - 0.05f) < 1e-6f && !go_on(0.25f) && yes(op, u"InRange"), "and thinks until then that it goes on");
            Expect(!go_on(0.1f) && !yes(op, u"InRange") && real(op, u"Time") == 0 && real(op, u"CheckInterval") > 0.29f, "then it starts from 0");
            sees(kCamera, { 500, 0, 0 });
            real(op, u"Time") = 0.5f, real(op, u"CheckInterval") = 0.4f;
            Expect(go_on(0.5f), "long enough");
            Expect(end() == "0100" && real(op, u"PublishedTime") == 1.0f, "the time is told");
            real(op, u"Time") = 0.5f;
            Expect(end() == "1000" && (in(op, u"Player") = nullptr, end()) == "0001", "or not looked for long enough, or nobody there");
            yes(op, u"ContinuousCheck") = false, real(op, u"CheckInterval") = 0, yes(op, u"CheckEnabled") = true, at(thing) = { 0, 500, 0 };
            Expect(go_on(0.1f) && !yes(op, u"CheckEnabled") && real(op, u"Time") == 0.5f, "a look away ends it");
            yes(op, u"CheckEnabled") = true, yes(op, u"PlayerGlimpse") = true, real(op, u"Time") = real(op, u"CheckInterval") = 0;
            const bool waits = !go_on(0.1f);
            yes(op, u"PlayerGlimpse") = false, real(op, u"CheckInterval") = 0;
            Expect(waits && go_on(0.1f), "unless they have to have seen it first");
            real(op, u"LookAtTime") = 0.2f, sees(kCamera, { 500, 0, 0 });
            Expect(real(op, u"CheckInterval") == 0.2f, "it does not wait longer than needed");
            real(op, u"LookAtTime") = 10, yes(op, u"ContinuousCheck") = true;

            // Zoomed
            ScriptObject &view = make(u"SHGame.SHCameraActor"), &target = view;
            yes(op, u"MustZoom") = true;
            const bool wide = sees(kCamera, { 500, 0, 0 });
            real(op, u"Time") = 3, real(op, u"CheckInterval") = 0;
            const bool forgets = !go_on(0.1f) && real(op, u"Time") == 0;
            in(mode, u"NormalMode") = &mode;
            Expect(!wide && forgets && sees(kCamera, { 500, 0, 0 }), "only while the camera is close up");
            Inside(machine, camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = &target;
            real(view, u"FOVAngle") = 50, real(view, u"MaxZoomAngle") = 100, real(op, u"ZoomRatio") = 55, at(view) = { 0, 0, 10 };
            const bool less = sees(kCamera, { 500, 0, 0 });
            real(op, u"ZoomRatio") = 50;
            Expect(!less && sees(kCamera, { 500, 0, 0 }), "a camera of the level by how far it zooms");
            Inside(machine, camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = nullptr;
            ScriptObject &capture = make(u"SHGame.SHSceneCapture2DActor"), &picture = make(u"Engine.SceneCapture2DComponent"), &simple = make(u"Engine.SceneCapture2DActor");
            put(op, u"Targets", { &capture }), start(0);
            in(capture, u"SceneCapture") = &picture, real(picture, u"FieldOfView") = 20, real(capture, u"FocusMaxAngle") = 100;
            const bool still = sees(kCapture, { 500, 0, 0 });
            yes(capture, u"bEnableFocus") = true;
            Expect(in(op, u"Capture2D") == &capture && !still && sees(kCapture, { 500, 0, 0 }), "so does one that shows its picture elsewhere, if it can");
            put(op, u"Targets", { &simple }), start(0);
            const size_t said = machine.Warnings().size();
            Expect(!sees(kCapture, { 500, 0, 0 }) && machine.Warnings().size() == said + 1, "a simple one cannot");
            yes(op, u"MustZoom") = false;
            Expect(sees(kCapture, { 500, 0, 0 }) && machine.Warnings().size() == said + 1, "which only matters if it has to");
            put(op, u"Targets", { &player }), start(0);

            // With the lamp
            ScriptObject &lamp = make(u"SHGame.SHInventory_GadgetFlashUV"), &bag = make(u"SHGame.SHInventoryManager"), &hands = make(u"SHGame.SHInventoryController"), &shape = make(u"Engine.SkeletalMeshComponent"), &mesh = make(u"Engine.SkeletalMesh"), &socket = make(u"Engine.SkeletalMeshSocket");
            Expect(!sees(kLamp, { 500, 0, 0 }), "without a lamp nothing is lit");
            in(hero, u"m_InventoryManager") = &bag, in(hero, u"m_InventoryController") = &hands;
            *reinterpret_cast<ScriptObject**>(one_more(bag, u"m_Slots")) = &lamp, one_more(bag, u"m_Slots"), one_more(hands, u"m_AttachPoints");
            in(lamp, u"m_Mesh") = &shape, in(shape, u"SkeletalMesh") = &mesh, put(mesh, u"Sockets", { nullptr, &socket });
            name(socket, u"SocketName") = machine.NameFrom(u"ConeAndLight"), name(socket, u"BoneName") = machine.NameFrom(u"Tip");
            turned(player) = {}, Field<Rotator>(machine, socket, u"RelativeRotation") = { 0, 16384, 0 }, Field<Vector>(machine, socket, u"RelativeLocation") = { 0, 1000, 0 };
            Field<Matrix>(machine, shape, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
            auto* bone = reinterpret_cast<float*>(one_more(shape, u"SpaceBases"));
            bone[3] = 1, bone[7] = 1;
            byte(lamp, u"LightState") = 1, state.skeletons[&mesh] = {};
            Expect(!sees(kLamp, { 0, 1900, 0 }), "nor if it is off");
            yes(lamp, u"m_Enabled") = true;
            Expect(sees(kLamp, { 500, 0, 0 }) && !sees(kLamp, { 0, 1900, 0 }), "a lamp without its bone lights from nowhere");
            state.skeletons[&mesh].bones = { machine.NameFrom(u"Tip") };
            Expect(sees(kLamp, { 0, 1900, 0 }) && !sees(kLamp, { 500, 0, 0 }) && !sees(kUVLamp, { 0, 1900, 0 }), "where the lamp shines");
            Expect(!sees(kCameraOrLamp, { 0, 1900, 0 }), "the camera counts while it is in the bag");
            byte(lamp, u"LightState") = 2;
            Expect(sees(kUVLamp, { 0, 1900, 0 }) && !sees(kLamp, { 0, 1900, 0 }), "its other light");
            *reinterpret_cast<ScriptObject**>(list(hands, u"m_AttachPoints").data) = &lamp;
            Expect(sees(kCameraOrLamp, { 0, 1900, 0 }), "in the hand it counts");
            yes(lamp, u"m_Enabled") = false;
            Expect(!sees(kCameraOrLamp, { 0, 1900, 0 }) && sees(kCameraOrLamp, { 500, 0, 0 }), "if it is on");
            in(lamp, u"m_Mesh") = nullptr, yes(lamp, u"m_Enabled") = true;
            Expect(refused([&] { sees(kUVLamp, {}); }), "a lamp without a mesh is refused");
        }

        // People switched off and on
        ScriptObject &near_one = make(u"SHGame.SHPawn"), &far_one = make(u"SHGame.SHPawn"), &dead = make(u"SHGame.SHPawn"), &animal = make(u"Engine.Pawn"), &mind = make(u"Engine.Controller");
        {
            for (ScriptObject* one : { &hero, &near_one, &far_one, &dead, &animal })
            {
                ScriptObject& mesh = make(u"Engine.SkeletalMeshComponent");
                in(*one, u"Mesh") = &mesh, in(mesh, u"Owner") = one, whole(*one, u"Health") = 10, put(*one, u"AllComponents", { &mesh });
            }
            whole(dead, u"Health") = 0, at(near_one) = { 0, 300, 400 }, at(far_one) = { 5000, 0, 0 };
            in(info, u"PawnList") = &hero, in(hero, u"NextPawn") = &near_one, in(near_one, u"NextPawn") = &far_one, in(far_one, u"NextPawn") = &dead, in(dead, u"NextPawn") = &animal;
            in(mind, u"Pawn") = &far_one;
            ScriptObject& op = step(u"SHGame.SeqAct_TogglePawn", 3, 2);
            const auto go = [&](int which) { return arrive(op, which), ActivateSceneStep(machine, state, op, 0x82C10198); };
            std::vector<ScriptObject*> told;
            machine.Register(u"Engine.Actor.Switched", [&](NativeCall& call) { told.push_back(call.self); });
            const auto order = [&]() -> const ScriptObject* {
                const ScriptObject* last = nullptr;
                for (const ScriptObject& o : world.Made())
                    if (o.type->id == program.Find(u"SHGameAI.AIServiceRequestScriptControlSetAI"))
                        last = &o;
                return last;
            };
            real(op, u"Radius") = 501, byte(op, u"CollisionType") = 2;
            go(1);
            Expect(has(list(op, u"PawnList"), { &near_one }) && yes(near_one, u"bHidden") && yes(near_one, u"m_DoNotTick") && byte(near_one, u"CollisionType") == 1 && !yes(far_one, u"bHidden") && fired(op) == "10", "whoever is near the player goes, but the player");
            Expect(yes(*in(near_one, u"Mesh"), u"bNeedsReattach") && yes(near_one, u"bNetDirty") && !yes(*in(near_one, u"Mesh"), u"bCastHiddenShadow"), "and is drawn anew");
            ScriptObject* request = const_cast<ScriptObject*>(order());
            Expect(request && !yes(*request, u"m_Value") && byte(*request, u"m_Status") == 2, "their brain would be told");
            real(op, u"Radius") = 499, go(0);
            Expect(list(op, u"PawnList").count == 0 && yes(near_one, u"bHidden") && fired(op) == "10", "nobody is that close");
            real(op, u"Radius") = -1, go(0);
            request = const_cast<ScriptObject*>(order());
            Expect(has(list(op, u"PawnList"), { &near_one, &far_one }) && !yes(near_one, u"bHidden") && !yes(near_one, u"m_DoNotTick") && byte(near_one, u"CollisionType") == 2 && yes(*in(far_one, u"Mesh"), u"bCastHiddenShadow") && yes(*request, u"m_Value"), "all who live come back");
            put(op, u"Targets", { &mind, &animal, &dead }), yes(op, u"bCallHandler") = true;
            yes(*in(far_one, u"Mesh"), u"bNeedsReattach") = false, go(0);
            Expect(has(list(op, u"PawnList"), { &far_one, &dead }) && !yes(*in(far_one, u"Mesh"), u"bNeedsReattach") && told.size() == 3, "or those who are named, by themselves or by their mind");
            go(2);
            Expect(yes(far_one, u"bHidden") && yes(dead, u"bHidden") && !yes(op, u"bSetOn"), "the third turns it round");
            go(2);
            Expect(!yes(far_one, u"bHidden") && yes(op, u"bSetOn"), "and round again");
            put(op, u"Targets", {}), in(player, u"Pawn") = nullptr, fired(op), go(0);
            Expect(fired(op) == "01", "without a player");
            in(player, u"Pawn") = &hero;
        }

        // Places for people, words, texts, cleaning up
        {
            ScriptObject &op = step(u"SHGame.SeqAct_AP2SetActiveComponent", 1, 2), &one = make(u"SHGame.ActionPoint2"), &two = make(u"SHGame.ActionPoint2"), &part = make(u"Engine.Actor");
            const auto go = [&](int32_t which) { return whole(op, u"m_CompIndex") = which, ActivateSceneStep(machine, state, op, 0x82C12E38), fired(op); };
            put(one, u"m_CompList", { &part, &part }), put(two, u"m_CompList", { &part }), put(op, u"Targets", { &one, &part, &two });
            Expect(go(0) == "10" && go(1) == "01" && whole(one, u"m_ActiveCompIndex") == 1 && whole(two, u"m_ActiveCompIndex") == 0 && go(-1) == "01", "which part of a place is used, if it has it");
            in(one, u"m_CurrInteraction") = &part;
            Expect(go(0) == "01" && whole(one, u"m_ActiveCompIndex") == 1, "not while somebody is there");
            in(one, u"m_CurrInteraction") = nullptr, whole(one, u"m_ActiveCompIndex") = 7;
            Expect(refused([&] { go(0); }), "without a part in use it is refused");
        }
        {
            ScriptObject& op = step(u"SHGame.SeqAct_AreKeywordsDefined", 1, 4);
            const char16_t* const titles[] = { u"No match!", u"rain", u"SNOW", u"rain" };
            for (int i = 0; i < 4; i++)
                Steps::Output(machine, op, i).Get<std::u16string>(u"LinkDesc") = titles[i];
            const auto words = [&](const char16_t* where, std::initializer_list<const char16_t*> all) {
                ResizeArray(ElementOf(machine, op, where), list(op, where), 0);
                for (const char16_t* one : all)
                    *reinterpret_cast<ScriptName*>(one_more(op, where)) = machine.NameFrom(one);
            };
            const auto go = [&] { return ActivateSceneStep(machine, state, op, 0x82C0C230), fired(op); };
            words(u"Keywords", { u"Fog", u"Rain", u"Snow" }), words(u"UserKeywords", { u"Rain" });
            Expect(go() == "0000", "without groups there is nothing to fire");
            *reinterpret_cast<int32_t*>(one_more(op, u"Groups")) = 0;
            InList(machine, op, u"Groups", list(op, u"Groups"), 0).Get<int32_t>(u"m_OLinksNum") = 3;
            Expect(go() == "0100", "a word that is known");
            words(u"UserKeywords", { u"Snow", u"Sun", u"Rain" });
            Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse") = true;
            Expect(go() == "0110", "two of them, and what was before is forgotten");
            words(u"UserKeywords", { u"Fog" });
            Expect(go() == "0000", "one that no output is for");
            words(u"UserKeywords", { u"Sun" });
            Expect(go() == "1000", "none that is known");
        }
        {
            ScriptObject& op = step(u"SHGame.SeqAct_WaitForLocalizedPackages", 1, 1);
            whole(op, u"TicksToWait") = 2;
            const auto go = [&] { return UpdateSceneStep(machine, state, op, 0x82C71F48, 0.1f).value(); };
            const bool first = go();
            state.texts_on_the_way = 1;
            const bool second = go(), forgot = whole(op, u"TicksWaited") == 0;
            state.texts_on_the_way = 0;
            Expect(!first && !second && forgot && !go() && fired(op) == "0" && go() && fired(op) == "1", "texts are there, for a few ticks");
            int cleaned = 0;
            machine.Register(u"Engine.PlayerController.Clean", [&](NativeCall&) { cleaned++; });
            Expect(ActivateSceneStep(machine, state, op, 0x826E6DD0) && cleaned == 1, "every player is told to clean up");
            state.engine = &make(u"Engine.GameEngine");
            real(*state.engine, u"TimeBetweenPurgingPendingKillObjects") = 60;
            state.unclean = 61;
            const bool busy = !UpdateSceneStep(machine, state, op, 0x826E6E70, 0).value();
            state.unclean = 60;
            Expect(busy && UpdateSceneStep(machine, state, op, 0x826E6E70, 0).value() && !UpdateSceneStep(machine, state, op, 1, 0) && !ActivateSceneStep(machine, state, op, 1), "until it is done; others are not of these");
            state.engine = nullptr;
        }

        // Marks on the map
        {
            using Number = std::array<int32_t, 4>;
            using Two = std::array<float, 2>;
            using Colour = std::array<uint8_t, 4>;
            ScriptObject &game = make(u"SHGame.SHGameInfo"), &maps = make(u"SHGame.SHMapWorker"), &picture = make(u"Engine.Texture2D"), &other = make(u"Engine.Texture2D");
            in(info, u"Game") = &game, in(game, u"MapWorker") = &maps;
            const Members marks = Inside(machine, maps, u"Components");
            const ScriptArray &entries = marks.Get<ScriptArray>(u"Infos"), &known = marks.Get<ScriptArray>(u"Registered");
            const auto entry = [&](int32_t i) { return marks.InList(u"Infos", i); };
            const auto mark = [&](const char16_t* kind, ScriptObject& owner, int32_t number, int pictures) -> ScriptObject& {
                ScriptObject& c = make(kind);
                in(c, u"Owner") = in(c, u"Outer") = &owner, yes(c, u"bAttached") = true, byte(c, u"Visibility") = 1, Field<Number>(machine, c, u"ComponentID") = { number, 0, 0, 1 };
                for (int i = 0; i < pictures; i++)
                {
                    one_more(c, u"Resources");
                    const Members p = InList(machine, c, u"Resources", list(c, u"Resources"), i);
                    p.Get<ScriptObject*>(u"Resource") = i ? &other : &picture, p.Get<Two>(u"Scale") = { 2, 3 }, p.Get<float>(u"Rotation") = 10.0f, p.Get<Colour>(u"Color") = { 1, 2, 3, uint8_t(4 + i) };
                }
                return c;
            };
            const auto dirty = [&] { bool& d = marks.Get<bool>(u"bDirty"); const bool was = d; d = false; return was; };
            ScriptObject &chair = make(u"Engine.Actor"), &plain = mark(u"SHGame.SHMapComponent", chair, 5, 1);
            at(chair) = { 1, 2, 3 }, byte(plain, u"DisplayIn") = 2, byte(plain, u"ZOrder") = 7, yes(plain, u"bIsExplored") = yes(plain, u"bNeedsSave") = true;
            EnterMap(machine, state, plain);
            Expect(entries.count == 1 && has(known, { &plain }) && dirty() && entry(0).Get<Number>(u"ComponentID") == Number{ 5, 0, 0, 1 } && entry(0).Get<Vector>(u"Location") == Vector{ 1, 2, 3 } && entry(0).Get<ScriptObject*>(u"Resource") == &picture &&
                       entry(0).Get<Two>(u"Scale") == Two{ 2, 3 } && entry(0).Get<Colour>(u"Color") == Colour{ 1, 2, 3, 4 } && entry(0).Get<float>(u"Rotation") == 10 && entry(0).Get<uint8_t>(u"DisplayIn") == 2 && entry(0).Get<uint8_t>(u"ZOrder") == 7,
                "a mark is noted with its place and picture");
            Expect(entry(0).Get<bool>(u"bExplored") && !entry(0).Get<bool>(u"bHidden") && entry(0).Get<bool>(u"bNeedsSave"), "and what is known of it");
            entry(0).Get<bool>(u"bExplored") = false, entry(0).Get<bool>(u"bHidden") = true, at(chair).x = 9;
            EnterMap(machine, state, plain);
            Expect(entries.count == 1 && known.count == 1 && !dirty() && !yes(plain, u"bIsExplored") && yes(plain, u"bIsHidden") && entry(0).Get<Vector>(u"Location").x == 9, "a mark that was there before gets back what was known");
            at(chair).x = 11, LeaveMap(machine, state, plain);
            Expect(entries.count == 1 && known.count == 0 && dirty() && yes(maps, u"bForceUpdate") && entry(0).Get<Vector>(u"Location").x == 11, "one to be saved stays noted");
            const size_t said = machine.Warnings().size();
            EnterMap(machine, state, plain), yes(plain, u"bNeedsSave") = false;

            ScriptObject &someone = make(u"SHGame.SHPawn"), &person = mark(u"SHGame.SHMapComponent_SHPawn", someone, 6, 1), &bare = mark(u"SHGame.SHMapComponent", chair, 7, 0);
            turned(someone).yaw = 16384, yes(person, u"bNeedsSave") = true, whole(someone, u"Health") = 1, byte(bare, u"Visibility") = 0, yes(bare, u"bIsExplored") = yes(bare, u"bNeedsSave") = true;
            EnterMap(machine, state, person), EnterMap(machine, state, bare);
            Expect(std::fabs(entry(1).Get<float>(u"Rotation") - 100.0f) < 0.01f && entry(1).Get<bool>(u"bNeedsSave"), "a person's mark is turned like them");
            Expect(!entry(2).Get<ScriptObject*>(u"Resource") && entry(2).Get<Colour>(u"Color") == Colour{ 255, 255, 255, 255 } && entry(2).Get<Two>(u"Scale") == Two{} && entry(2).Get<bool>(u"bHidden") && !entry(2).Get<bool>(u"bExplored") && !entry(2).Get<bool>(u"bNeedsSave"), "one without a picture that is never shown");
            LeaveMap(machine, state, plain);
            Expect(entries.count == 2 && has(known, { &bare, &person }) && entry(0).Get<Number>(u"ComponentID")[0] == 7 && entry(1).Get<Number>(u"ComponentID")[0] == 6 && machine.Warnings().size() == said, "one that is not saved goes, and the last takes its place");
            whole(someone, u"Health") = 0, LeaveMap(machine, state, person);
            Expect(entries.count == 1 && has(known, { &bare }), "so does that of someone dead");
            for (int i = 0; i < 2; i++)
                InsertInArray(marks.ElementOf(u"Registered"), marks.Get<ScriptArray>(u"Registered"), 0, 1); // marks that are no more
            LeaveMap(machine, state, person);
            Expect(machine.Warnings().size() == said + 1 && entries.count == 1 && has(known, { &bare }), "one that is not there, and the list is tidied");

            ScriptObject &task = make(u"SHGame.SHObjective"), &goal = mark(u"SHGame.SHMapComponent_Objective", task, 8, 2), &crate = make(u"SHGame.SmashableActor"), &crack = mark(u"SHGame.SHMapComponent_SmashableActor", crate, 9, 2);
            uint8_t &done = Inside(machine, task, u"Record").Get<uint8_t>(u"State"), &hard = byte(game, u"SHGameDifficulty");
            yes(goal, u"bNeedsSave") = true;
            const auto shown = [&](ScriptObject& c) { EnterMap(machine, state, c); return std::pair(entry(entries.count - 1).Get<ScriptObject*>(u"Resource"), entry(entries.count - 1).Get<bool>(u"bNeedsSave")); };
            const auto fresh = shown(goal);
            done = 1;
            const auto later = shown(goal);
            done = 2;
            const auto over = shown(goal);
            hard = 2;
            const auto harder = shown(goal);
            Expect(fresh == std::pair(&picture, true) && later == std::pair(&other, true) && over == std::pair(&other, false) && harder.first == &picture, "a task's mark shows how far it is, but not if the game is hard");
            hard = 3;
            state.engine = &make(u"Engine.GameEngine");
            Expect(shown(goal) == std::pair(&other, false), "without settings the game is as usual");
            state.engine = nullptr, hard = 0;
            const auto intact = shown(crack);
            byte(crate, u"State") = 2;
            Expect(intact.first == &picture && shown(crack).first == &other, "something broken has another picture");
            in(goal, u"Owner") = &chair;
            const size_t before = machine.Warnings().size();
            Expect(shown(goal).second == false && machine.Warnings().size() > before, "a task's mark on something else is remarked on");

            const int32_t count = entries.count;
            ScriptObject &lost = mark(u"SHGame.SHMapComponent", chair, 20, 1), &model = mark(u"SHGame.SHMapComponent", chair, 21, 1), &nameless = mark(u"SHGame.SHMapComponent", chair, 23, 1), &off = mark(u"SHGame.SHMapComponent", chair, 24, 1);
            in(lost, u"Owner") = nullptr, model.is_template = true, Field<Number>(machine, nameless, u"ComponentID") = {};
            EnterMap(machine, state, lost), EnterMap(machine, state, model);
            Expect(entries.count == count, "nobody's marks and patterns for others are not noted");
            const Number own_number{ 1, 2, 3, 4 };
            state.new_number = [&] { return own_number; };
            EnterMap(machine, state, nameless);
            Expect(entries.count == count + 1 && Field<Number>(machine, nameless, u"ComponentID") == own_number, "a mark that needs a number gets one");
            LeaveMap(machine, state, nameless), Field<Number>(machine, nameless, u"ComponentID") = {}, state.new_number = nullptr;
            EnterMap(machine, state, nameless);
            const Number first_number = Field<Number>(machine, nameless, u"ComponentID");
            LeaveMap(machine, state, nameless), Field<Number>(machine, nameless, u"ComponentID") = {}, EnterMap(machine, state, nameless);
            Expect(first_number != Number{} && Field<Number>(machine, nameless, u"ComponentID") != Number{} && Field<Number>(machine, nameless, u"ComponentID") != first_number, "always another one");
            LeaveMap(machine, state, nameless), Field<Number>(machine, nameless, u"ComponentID") = {};
            yes(nameless, u"bNeedsSave") = true;
            const size_t remarks = machine.Warnings().size();
            const int32_t so_far = entries.count;
            EnterMap(machine, state, nameless), LeaveMap(machine, state, nameless);
            Expect(machine.Warnings().size() == remarks + 1 && entries.count == so_far, "one without a number that should have one is only remarked on");
            yes(off, u"bAttached") = false, EnterMap(machine, state, off);
            Expect(entries.count == so_far + 1 && !entry(so_far).Get<ScriptObject*>(u"Resource"), "one that is not in the world is noted, and nothing about it");
            in(info, u"Game") = nullptr, LeaveMap(machine, state, off);
            Expect(entries.count == so_far + 1, "without the game there is no map");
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

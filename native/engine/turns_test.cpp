// What the title does once in each frame, and the frames of its own actors, on small packages made here (no game data): the clock, what lies
// around, what glows because it can be used, where somebody can be hit, wind, things to smash and what only shows in ultraviolet light.
// The comparison with the original is native/parity/script_test.cpp.

#include "game_turn.h"
#include "sequences.h"
#include "test_types.h"
#include "weather.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Four = std::array<float, 4>;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }

    std::vector<Member> With(std::vector<Member> all, std::initializer_list<const char*> flags, std::initializer_list<const char*> reals = {}, std::initializer_list<const char*> wholes = {})
    {
        for (const char* n : flags)
            all.push_back(Flag(n));
        for (const char* n : reals)
            all.push_back(Real(n));
        for (const char* n : wholes)
            all.push_back(Whole(n));
        return all;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const auto lists = [&](std::vector<Member> all, std::initializer_list<const char*> names) {
            for (const char* n : names)
                all.push_back(t.Things(n));
            return all;
        };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", plane), Of("Translation", place), Real("Scale") }), number = t.Structure("QWord", { Whole("A"), Whole("B") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", number) }, root);
        t.Class("Component", root, {});

        const int32_t actor = m.Add("Class", "Actor", 0);
        std::vector<Member> of_actors = With(lists({ One("Owner", root), Of("Location", place), Of("Rotation", turns), Of("DrawScale3D", place), Of("PrePivot", place), Byte("Role"), Byte("RemoteRole"), Byte("Physics"), One("CollisionComponent", root) },
                       { "Components", "AllComponents", "GeneratedEvents", "Timers" }),
                                              { "bStatic", "bTickIsDisabled", "bDeleteMe", "bTicked", "bComponentOutsideWorld", "bCallRigidBodyWakeEvents", "bCollideActors", "bCollideWorld", "bBlockActors", "bWorldGeometry", "bHidden" }, { "DrawScale", "LifeSpan" });
        std::vector<std::pair<const char*, int32_t>> moments{ { "Tick", build.Add(actor, "Tick", 0, kDefined, { { "DeltaTime", "FloatProperty", kParameter } }, [&](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object } };
        m.PutName(m.Data(build.AddClass("Actor", root, of_actors, moments, 0, "None", actor).defaults), "None");
        t.Class("WorldInfo", actor, { Flag("bBegunPlay"), Byte("NetMode"), One("Game", root), One("ControllerList", root), Real("TimeSeconds"), Real("RealTimeSeconds"), One("PawnList", root) });
        t.Class("GameEngine", root, { Flag("bUseSound"), Flag("HACK_UseTickFrequency"), t.Things("GamePlayers") });
        t.Class("Pawn", actor, { One("NextPawn", root), Whole("Health") }), t.Class("PlayerController", t.Class("Controller", actor, { One("Pawn", root), One("NextController", root), Flag("bIsPlayer") }), { One("PlayerCamera", root) });
        t.Class("Camera", actor, { Of("CameraCache", t.Structure("TCameraCache", { Of("POV", t.Structure("TPOV", { Of("Location", place), Of("Rotation", turns) })) })) });
        t.Class("LocalPlayer", root, { One("Actor", root), One("ViewportClient", root) });

        const int32_t component = t.Class("ActorComponent", m.Import("Core", "Component"), With({ One("Owner", root), Whole("Scene") }, { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "HiddenEditor" }));
        t.Class("LineBatchComponent", component, {}), t.Class("CylinderComponent", component, With({ Of("Bounds", t.Structure("BoxSphereBounds", { Of("Origin", place), Of("BoxExtent", place), Real("SphereRadius") })), Of("LocalToWorld", matrix) }, { "CollideActors", "BlockActors", "BlockNonZeroExtent", "BlockZeroExtent" }, { "CollisionRadius", "CollisionHeight" }));
        const int32_t mesh = t.Class("MeshComponent", component, { t.Things("Materials") });
        t.Class("StaticMeshComponent", mesh, { One("StaticMesh", root) }), t.Class("StaticMesh", root, {}), t.Class("OddMeshComponent", mesh, {});
        t.Class("SkeletalMeshComponent", mesh, { One("SkeletalMesh", root), One("ParentAnimComponent", root), Of("LocalToWorld", matrix), t.List("SpaceBases", "StructProperty", atom), Real("Scale"), Of("Scale3D", place) });
        t.Class("SkeletalMesh", root, { t.Things("Materials") });
        const int32_t round = t.Structure("KSphereElem", { Of("TM", matrix), Real("Radius") });
        t.Class("RB_BodySetup", root, { Of("AggGeom", t.Structure("KAggregateGeom", { t.List("SphereElems", "StructProperty", round), t.List("BoxElems", "StructProperty", round), t.List("SphylElems", "StructProperty", round), t.List("ConvexElems", "StructProperty", round) })) });
        t.Class("Material", root, {});
        const int32_t value = t.Structure("VectorParameterValue", { Named("ParameterName"), Of("ParameterValue", plane) });
        t.Class("MaterialInstanceConstant", t.Class("MaterialInstance", root, { One("Parent", root) }), { t.List("VectorParameterValues", "StructProperty", value) });

        const int32_t follow = t.Structure("SeqOpOutputInputLink", { One("LinkedOp", root), Whole("InputLinkIdx") });
        const int32_t input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse"), Flag("bDisabled"), One("LinkedOp", root), Real("ActivateDelay") });
        const int32_t output = t.Structure("SeqOpOutputLink", { t.List("Links", "StructProperty", follow), { "LinkDesc", "StrProperty" }, Flag("bHasImpulse"), Flag("bDisabled") });
        const int32_t link = t.Structure("SeqVarLink", { One("ExpectedType", root), t.Things("LinkedVariables"), { "LinkDesc", "StrProperty" }, Named("PropertyName"), Flag("bModifiesLinkedObject") });
        const int32_t op = t.Class("SequenceOp", t.Class("SequenceObject", root, { One("ParentSequence", root) }),
            { t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output), t.List("VariableLinks", "StructProperty", link), t.Things("Targets"), Flag("bCallHandler"), Named("HandlerName"), Whole("PlayerIndex"), Flag("bActive"),
              Flag("bOutputObjCommentToScreen"), Whole("ActivateCount") });
        t.Class("Sequence", op, { Flag("bEnabled"), t.Things("ActiveSequenceOps") });
        const int32_t event = m.Add("Class", "SequenceEvent", 0);
        std::vector<Member> own = With({ One("Originator", root), One("Instigator", root) }, { "bEnabled", "bPlayerOnly", "bClientSideOnly" }, { "ActivationTime", "ReTriggerDelay" }, { "TriggerCount", "MaxTriggerCount" });
        std::vector<std::pair<const char*, int32_t>> functions{ { "Activated", build.Add(event, "Activated", 0, kDefined, {}, [&](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object } };
        m.PutName(m.Data(build.AddClass("SequenceEvent", op, own, functions, 0, "None", event).defaults), "None");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), event = m.Import("Engine", "SequenceEvent");
        Types t{ m, build, anything };
        const auto things = [&](std::initializer_list<const char*> names) {
            std::vector<Member> all;
            for (const char* n : names)
                all.push_back(One(n, anything));
            return all;
        };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Vector4", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });

        // The game's own actor, and what it looks after
        t.Class("SHPostAsyncTicker", actor, {}), t.Class("SHPostUpdateTicker", actor, {});
        t.Class("SHPickup", actor, { Flag("m_Dynamic") }), t.Class("SHPickupFactory", actor, {});
        t.Class("SHPickupsManager", anything, With({ t.List("m_SpawnRecords", "StructProperty", t.Structure("SpawnRecord", { One("m_Factory", anything), Real("m_Time") })), t.Things("m_RemovedLevels") }, {}, { "m_TimeToSpawnAttempt", "m_TimeToGroundCheck" }));
        t.Class("ActorLists", anything, With({ t.Things("m_Interactions"), t.Things("m_HiddenSounds"), t.Things("m_Pickups"), t.Things("m_WTTargets"), t.Things("m_Pawns") }, {}, { "m_TimeToUpdate", "m_TimeBetweenUpdates" }));
        t.Class("Noises", anything, { t.Things("m_Records") });

        // What glows
        const int32_t glow = t.Class("SHInteractionEffect", anything, With({ t.Things("m_Materials"), One("m_PrevEffect", anything), One("m_Instigator", anything) }, { "m_Active" }));
        t.Class("SHInteractionEffect_Pulsation", glow, With({ Of("m_ColorMin", four), Of("m_ColorMax", four) }, { "m_Pulsate" }, { "m_Time", "m_Duration" }, { "m_Phase" }));
        t.Class("SHInteractionEffect_EnvironmentHighlighting", glow, { Flag("m_Pickable") });
        t.Class("SHInteractionEffectManager", anything, { t.List("m_Actors", "StructProperty", t.Structure("TouchedActor", { One("m_Actor", anything), One("m_Effect", anything), t.List("m_Components", "IntProperty") })),
                                                          t.List("m_Meshes", "StructProperty", t.Structure("TouchedMesh", { One("m_Mesh", anything), Whole("m_RefCounter"), Whole("m_Mask") })) });

        // Where somebody can be hit
        t.Class("SHPawn", m.Import("Engine", "Pawn"), { One("m_DmgModel", anything) });
        t.Class("SHDamageModel", anything, { One("m_SkelMesh", anything), Of("m_Scale", place), Of("m_BBox", t.Structure("Box", { Of("Min", place), Of("Max", place), Byte("IsValid") })),
                                             t.List("m_Data", "StructProperty", t.Structure("DamagePart", { Whole("m_BoneIndex"), One("m_RBodyDef", anything), Flag("m_Valid"), Of("m_BoneMatrix", matrix) })) });

        // Things to use, to smash, to see in ultraviolet light, and places at doors
        const int32_t entity = t.Class("EntityBase", actor, {});
        t.Class("ActionPoint2", entity, { Whole("m_ActiveCompIndex"), t.Things("m_CompList") }), t.Class("ActionPoint2Comp", anything, { One("m_Condition", anything) });
        t.Class("ActionPoint2Condition_PlayerMovesForward", t.Class("ActionPoint2Condition", anything, {}), { t.List("m_Records", "StructProperty", t.Structure("ForwardRecord", { Real("m_Duration"), Flag("m_Valid") })) });
        std::vector<Member> smashed = things({ "SkeletalMeshComponent", "SkeletalMeshComponentDestroyed", "SaveDataTmp" });
        smashed.push_back(Byte("State")), smashed.push_back(Whole("CurrentSmashStep")), smashed.push_back(Whole("SmashStepsCount"));
        t.Class("SmashableActor", entity, smashed), t.Class("SHMapEntity", entity, {});
        t.Class("Door", entity, With({ Byte("WingState"), Byte("LockState"), One("SkeletalMeshComponent", anything), One("AudioComponentClose", anything) }, { "Autoclose", "IsPeeking" }, { "AnimationProgress", "AutocloseTimer" }));
        t.Class("SHNavigationPointDoor", actor, { One("m_Door", anything), Flag("bBlocked") });
        t.Class("SHUVLightActor", actor, With({}, { "bTriggered" }, { "UVLightIntensity", "UVLightVisibility" }));
        t.Class("SeqEvent_UVLightObjectVisible", event, With({}, {}, { "TimeVisible", "TimeToTriggerEvent", "PercentVisible" }));

        // The effects of a whole picture
        t.Class("SHFxScreenRain", anything, { Flag("bEnable"), t.Things("RainSprites"), Real("FrameTime") });
        const int32_t state = t.Structure("SceneWindInfo", { Of("Blends", place), Real("WindStrength") });
        t.Class("SHFxSceneWind", anything, With({ Of("CurrentState", state), Of("DesiredState", state) }, {}, { "CurrentTransitionStartTime", "TransitionBlendDuration" }));
        t.Class("SHFxSceneRainLightning", anything, With({ Whole("ForceLightning"), One("LightningChain", anything) }, { "bEnabled", "bLightningStrikes" }, { "DeltaTime", "TickTime", "LightsUpdateDuration", "FlashInterpolationDuration" }));
        t.Class("SHFxWaterCamera", anything, { Flag("bEnabled"), One("WaterPostprocess1", anything) });
        t.Class("SHWaterVolume", actor, { Flag("bUseUnderWaterCameraEffect") });
        t.Class("SHViewportClient", anything, { One("PostProcessManager", anything) });
        t.Class("Pictures", anything, { Flag("bEngineShuttingDown"), Flag("bPostProcessChanged"), Byte("PprType"), t.Things("MaterialInstances"), t.List("DesiredState", "StructProperty", t.Structure("DesiredPPStateInfo", { One("ProcessChain", anything), Real("BlendTime") })) });
        std::vector<Member> effects = things({ "ScreenRainEffect", "SceneWindEffect", "SceneRainLightning", "WaterCameraEffect", "LethalLightning" });
        for (const char* n : { "FrameTime", "Dissolve_StartValue", "Dissolve_EndValue", "Dissolve_Time" })
            effects.push_back(Real(n));
        effects.push_back(t.List("GlobalParameterValues", "StructProperty", t.Structure("GlobalShaderParameterInfo", { Of("Data", four), Whole("NumAttemptsToChange") })));
        const auto given = [](Member v) { return v.flags |= kParameter, v; };
        const auto result = [](Member v) { return v.flags |= kParameter | kResult, v; };
        const auto with_function = [&](const char* name, int32_t parent, std::vector<Member> members, const char* function, uint32_t flags, std::vector<Member> parameters, const std::function<void(Code&, const std::vector<Member>&)>& write) {
            const int32_t cls = m.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> functions{ { function, build.Add(cls, function, 0, flags, std::move(parameters), write).object } };
            m.PutName(m.Data(build.AddClass(name, parent, members, functions, 0, "None", cls).defaults), "None");
        };
        with_function("SHSpecialEffectsManager", anything, effects, "Tick", kDefined | kNative, { given(Real("DeltaTime")) }, nullptr);
        std::vector<Member> eye{ One("Water", anything) };
        const Builder::Class wet = build.AddClass("WetCamera", m.Import("Engine", "Camera"), eye);
        m.PutName(m.Data(wet.defaults), "None");
        const int32_t camera = m.Add("Class", "SHPlayerCamera", 0);
        std::vector<Member> none, heard{ Flag("Heard") };
        const Builder::Class hears = build.AddClass("Hears", actor, heard); // the function needs the number of this
        m.PutName(m.Data(hears.defaults), "None");
        with_function("SHGameInfo", hears.object, With({ One("m_AIManager", anything), One("MapWorker", anything) }, { "bConfigChanged" }, { "LastRealTickTime", "DeltaTime", "RealDeltaTime" }), "CallConfigChangedDelegates", kDefined, {},
                      [&](Code& c, const std::vector<Member>&) { c.Do(Op::LetBool).Do(Op::BoolVariable).Variable(Op::InstanceVariable, heard[0].object).Do(Op::True).Do(Op::Return).Do(Op::Nothing); });
        std::vector<std::pair<const char*, int32_t>> functions{ { "GetTouchingSHWaterVolume", build.Add(camera, "GetTouchingSHWaterVolume", 0, kDefined, { result(One("ReturnValue", anything)) }, [&](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Variable(Op::InstanceVariable, eye[0].object); }).object } };
        m.PutName(m.Data(build.AddClass("SHPlayerCamera", wet.object, none, functions, 0, "None", camera).defaults), "None");
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    Maker core;
    {
        Builder build{ core };
        Types t{ core, build, 0 };
        t.Class("Component", 0, {});
    }
    for (const auto& [name, bytes] : { std::pair{ u"Core", core.Finish() }, std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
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
        RegisterEffects(machine, state);
        const auto name = [&](const char16_t* n) { return machine.NameFrom(n); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto entry = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        const auto more = [&](ScriptObject& o, const char16_t* n) {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return entry(o, n, list(o, n).count - 1);
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(list(o, n).data));
        };
        const auto has = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            const ScriptArray& a = list(o, n);
            return size_t(a.count) == all.size() && std::equal(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(a.data));
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto actor = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& o = make(kind);
            real(o, u"DrawScale") = 1, Field<Vector>(machine, o, u"DrawScale3D") = { 1, 1, 1 }, byte(o, u"Role") = 3;
            return o;
        };
        const auto near_to = [](float a, float b) { return std::fabs(a - b) < 0.0001f; };
        const auto refused = [&](const auto& what) {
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

        ScriptObject &info = actor(u"Engine.WorldInfo"), &engine = make(u"Engine.GameEngine"), &graph = make(u"Engine.Sequence"), &gone = actor(u"Engine.Actor"), &thing = actor(u"Engine.Actor"), &other = actor(u"Engine.Actor");
        state.levels.push_back({ nullptr, { &info } });
        state.playing = true, state.engine = &engine, yes(info, u"bBegunPlay") = yes(graph, u"bEnabled") = yes(gone, u"bDeleteMe") = true;

        // The game's own actor
        ScriptObject &game = actor(u"SHGame.SHGameInfo"), &lists = make(u"SHGame.ActorLists"), &pickups = make(u"SHGame.SHPickupsManager"), &noises = make(u"SHGame.Noises");
        const auto turn = [&](ScriptObject& who, float seconds) {
            state.ticked = !state.ticked;
            return TickActor(machine, state, who, seconds);
        };
        real(info, u"RealTimeSeconds") = 7, real(game, u"LastRealTickTime") = 6.75f;
        Expect(turn(game, 0.5f) && real(game, u"DeltaTime") == 0.5f && real(game, u"RealDeltaTime") == 0.25f && real(game, u"LastRealTickTime") == 7, "the game knows how long a frame took, also in real time");
        state.entities = &lists, state.pickups = &pickups, state.impacts = state.noises = &noises;
        real(lists, u"m_TimeToUpdate") = 0.75f, real(lists, u"m_TimeBetweenUpdates") = 3, real(pickups, u"m_TimeToSpawnAttempt") = -1;
        put(lists, u"m_Pickups", { &gone, &thing, nullptr, &other }), put(lists, u"m_WTTargets", { &gone });
        turn(game, 0.5f);
        Expect(list(lists, u"m_Pickups").count == 4 && real(lists, u"m_TimeToUpdate") == 0.25f && real(pickups, u"m_TimeToSpawnAttempt") == -1, "the lists wait for their time");
        turn(game, 0.5f);
        Expect(has(lists, u"m_Pickups", { &other, &thing }) && list(lists, u"m_WTTargets").count == 0 && real(lists, u"m_TimeToUpdate") == 3, "then what is gone leaves them, and the last takes its place");

        real(info, u"TimeSeconds") = 20;
        for (const auto& [from, when] : { std::pair<ScriptObject*, float>{ nullptr, 19.0f }, { &thing, 19.0f }, { &gone, 19.0f }, { &other, 5.0f } })
        {
            const Members one = more(pickups, u"m_SpawnRecords");
            one.Get<ScriptObject*>(u"m_Factory") = from, one.Get<float>(u"m_Time") = when;
        }
        real(pickups, u"m_TimeToSpawnAttempt") = 0.6f, real(pickups, u"m_TimeToGroundCheck") = 0.6f, put(pickups, u"m_RemovedLevels", { nullptr });
        turn(game, 0.5f);
        Expect(list(pickups, u"m_SpawnRecords").count == 4 && list(pickups, u"m_RemovedLevels").count == 1, "what is to appear waits for its time");
        turn(game, 0.5f);
        Expect(list(pickups, u"m_SpawnRecords").count == 1 && entry(pickups, u"m_SpawnRecords", 0).Get<ScriptObject*>(u"m_Factory") == &thing && real(pickups, u"m_TimeToSpawnAttempt") == 0.5f, "without ground it waits for 15 seconds at most");
        Expect(list(pickups, u"m_RemovedLevels").count == 0 && real(pickups, u"m_TimeToGroundCheck") < 0, "and what lies around was looked at once");
        real(info, u"TimeSeconds") = 40, turn(game, 0.5f);
        Expect(list(pickups, u"m_SpawnRecords").count == 0 && real(pickups, u"m_TimeToSpawnAttempt") == -1, "when nothing waits, nothing is looked at");

        // The same with something to stand on: a pillar far below
        ScriptObject &pillar = actor(u"Engine.Actor"), &round = make(u"Engine.CylinderComponent"), &dropped = actor(u"SHGame.SHPickup"), &below = actor(u"SHGame.SHPickup"), &placed = actor(u"SHGame.SHPickup");
        yes(dropped, u"m_Dynamic") = yes(below, u"m_Dynamic") = true, Field<Vector>(machine, below, u"Location") = { 0, 0, -6000 }, Field<Vector>(machine, placed, u"Location") = { 0, 0, -6000 };
        put(pillar, u"Components", { &round }), in(pillar, u"CollisionComponent") = &round, in(round, u"Owner") = &pillar, real(round, u"CollisionRadius") = 50, real(round, u"CollisionHeight") = 100;
        for (const char16_t* n : { u"bAttached", u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
            yes(round, n) = true;
        yes(pillar, u"bCollideActors") = yes(pillar, u"bBlockActors") = true;
        const Box around{ { 0, 0, -4000 }, { 50, 50, 100 } };
        Inside(machine, round, u"Bounds").Get<Vector>(u"Origin") = around.centre, Inside(machine, round, u"Bounds").Get<Vector>(u"BoxExtent") = around.extent;
        const auto check = [&](ScriptObject& what) {
            put(lists, u"m_Pickups", { nullptr, &gone, &thing, &what }), real(pickups, u"m_TimeToGroundCheck") = 0.25f;
            return refused([&] { turn(game, 0.5f); });
        };
        Expect(check(dropped) && !check(placed), "what was dropped goes when there is no ground, which is not there yet");
        Field<Matrix>(machine, round, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, -4000 }), state.tree.Add(round, around, true);
        Expect(!check(dropped) && check(below), "it stays above some");
        const Members late = more(pickups, u"m_SpawnRecords");
        late.Get<ScriptObject*>(u"m_Factory") = &thing, late.Get<float>(u"m_Time") = 39, put(lists, u"m_Pickups", {}), real(pickups, u"m_TimeToSpawnAttempt") = 0.25f;
        Expect(refused([&] { turn(game, 0.5f); }), "above it something appears, which is not there yet");
        ScriptObject& basket = actor(u"SHGame.SHPickup");
        yes(basket, u"bCollideActors") = yes(basket, u"bBlockActors") = true, in(basket, u"CollisionComponent") = &round, in(round, u"Owner") = &basket, put(basket, u"Components", { &round });
        real(pickups, u"m_TimeToSpawnAttempt") = 0.25f, turn(game, 0.5f);
        Expect(list(pickups, u"m_SpawnRecords").count == 1, "but not on other things that lie around");
        list(pickups, u"m_SpawnRecords").count = 0, real(pickups, u"m_TimeToSpawnAttempt") = -1;
        state.tree.Remove(round);

        put(noises, u"m_Records", { nullptr });
        Expect(refused([&] { turn(game, 0.5f); }), "sounds of what falls are not there yet");
        list(noises, u"m_Records").count = 0, yes(game, u"bConfigChanged") = true;
        turn(game, 0.5f);
        const bool once = yes(game, u"Heard") && !yes(game, u"bConfigChanged");
        yes(game, u"Heard") = false, turn(game, 0.5f);
        Expect(once && !yes(game, u"Heard"), "whoever wants to know hears once that settings changed");
        in(game, u"m_AIManager") = &thing;
        bool thought = false;
        try
        {
            turn(game, 0.5f);
        }
        catch (const std::exception&) // this is no manager
        {
            thought = true;
        }
        Expect(thought, "the characters think too");
        in(game, u"m_AIManager") = nullptr;

        // What glows
        ScriptObject &after = actor(u"SHGame.SHPostAsyncTicker"), &touched = make(u"SHGame.SHInteractionEffectManager");
        const auto glows = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject &glow = make(kind), &material = make(u"Engine.MaterialInstanceConstant");
            put(glow, u"m_Materials", { &material }), yes(glow, u"m_Active") = true;
            return glow;
        };
        const auto colour = [&](ScriptObject& glow, const char16_t* called) {
            ScriptObject& material = **reinterpret_cast<ScriptObject**>(list(glow, u"m_Materials").data);
            const ScriptArray& all = list(material, u"VectorParameterValues");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(machine, material, u"VectorParameterValues", all, i); one.Get<ScriptName>(u"ParameterName") == name(called))
                    return one.Get<Four>(u"ParameterValue");
            return Four{ -1, -1, -1, -1 };
        };
        ScriptObject &pulse = glows(u"SHGame.SHInteractionEffect_Pulsation"), &light = glows(u"SHGame.SHInteractionEffect_EnvironmentHighlighting"), &odd = glows(u"SHGame.SHInteractionEffect");
        Field<Four>(machine, pulse, u"m_ColorMax") = { 4, 8, 12, 16 }, real(pulse, u"m_Duration") = 2, yes(pulse, u"m_Pulsate") = true;
        turn(after, 0.5f), state.touched = &touched;
        const Members first = more(touched, u"m_Actors");
        first.Get<ScriptObject*>(u"m_Actor") = &thing, first.Get<ScriptObject*>(u"m_Effect") = &pulse;
        turn(after, 0.5f);
        Expect(colour(pulse, u"codeHighlighting") == Four{ 1, 2, 3, 4 } && real(pulse, u"m_Time") == 0.5f, "a thing glows");
        turn(after, 1.75f);
        Expect(colour(pulse, u"codeHighlighting") == Four{ 4, 8, 12, 16 } && real(pulse, u"m_Time") == 0 && whole(pulse, u"m_Phase") == 1, "up to its second colour");
        turn(after, 0.5f);
        Expect(colour(pulse, u"codeHighlighting") == Four{ 3, 6, 9, 12 }, "and back");
        turn(after, 1.5f);
        Expect(whole(pulse, u"m_Phase") == 0 && yes(pulse, u"m_Active"), "over and over");
        yes(pulse, u"m_Pulsate") = false, whole(pulse, u"m_Phase") = 1, turn(after, 2.0f);
        Expect(!yes(pulse, u"m_Active") && whole(pulse, u"m_Phase") == 0, "or once");

        ScriptObject*& shown = entry(touched, u"m_Actors", 0).Get<ScriptObject*>(u"m_Effect");
        in(pulse, u"m_PrevEffect") = &light, in(light, u"m_Instigator") = &other, turn(after, 0.5f);
        Expect(shown == &light && yes(light, u"m_Active"), "then the way it glowed before shows again");
        in(light, u"m_Instigator") = nullptr, turn(after, 0.5f);
        Expect(shown == &light && !yes(light, u"m_Active"), "until nobody lights it any more");
        in(light, u"m_PrevEffect") = &pulse, yes(pulse, u"m_Active") = true, real(pulse, u"m_Time") = 1, turn(after, 0.5f);
        Expect(shown == &pulse && colour(pulse, u"codeHighlighting") == Four{ 3, 6, 9, 12 }, "or pulsates on from where it was");
        in(pulse, u"m_PrevEffect") = nullptr, yes(pulse, u"m_Active") = false, turn(after, 0.5f);
        Expect(!shown, "or does not glow at all");
        shown = &odd;
        Expect(refused([&] { turn(after, 0.5f); }), "another way to glow is not there");

        // What has glowed gets its own materials back
        ScriptObject &plain = make(u"Engine.Material"), &shiny = make(u"Engine.MaterialInstanceConstant"), &mesh = make(u"Engine.StaticMeshComponent"), &shape = make(u"Engine.StaticMesh"), &bones = make(u"Engine.SkeletalMeshComponent"), &skin = make(u"Engine.SkeletalMesh");
        in(shiny, u"Parent") = &plain, in(mesh, u"StaticMesh") = &shape, state.meshes[&shape].parts.resize(3), put(mesh, u"Materials", { &shiny, &shiny, &plain, &shiny }), in(mesh, u"Owner") = in(bones, u"Owner") = &other;
        in(bones, u"SkeletalMesh") = &skin, put(skin, u"Materials", { nullptr, nullptr }), put(bones, u"Materials", { &shiny, &shiny });
        const auto use = [&](ScriptObject* what, int32_t users, int32_t mask) {
            const Members one = more(touched, u"m_Meshes");
            one.Get<ScriptObject*>(u"m_Mesh") = what, one.Get<int32_t>(u"m_RefCounter") = users, one.Get<int32_t>(u"m_Mask") = mask;
        };
        const auto uses = [&](int32_t which, std::initializer_list<int32_t> all) {
            const Members one = entry(touched, u"m_Actors", which);
            ScriptArray& used = one.Get<ScriptArray>(u"m_Components");
            ResizeArray(one.ElementOf(u"m_Components"), used, int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<int32_t*>(used.data));
        };
        use(&mesh, 1, 0b1101), use(&bones, 2, 3), use(&bones, 1, 1);
        shown = &pulse, entry(touched, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") = &gone, in(pulse, u"m_PrevEffect") = &light, in(light, u"m_PrevEffect") = nullptr;
        yes(pulse, u"m_Active") = yes(light, u"m_Active") = yes(light, u"m_Pickable") = true, Field<Four>(machine, pulse, u"m_ColorMin") = { 1, 1, 1, 0 };
        const Members second = more(touched, u"m_Actors");
        second.Get<ScriptObject*>(u"m_Actor") = &thing;
        uses(0, { 0, 1 }), uses(1, { 1, 2 });
        turn(after, 0.5f);
        Expect(list(touched, u"m_Actors").count == 1 && entry(touched, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") == &thing, "what is gone no longer glows");
        Expect(!yes(pulse, u"m_Active") && real(pulse, u"m_Time") == 0 && colour(pulse, u"codeHighlighting") == Four{ 1, 1, 1, 0 } && !yes(light, u"m_Active") && colour(light, u"codeHighlighting2") == Four{ 1, 1, 1, 0 }, "in any of its ways");
        Expect(has(mesh, u"Materials", { &plain, &shiny, &plain, &shiny }) && yes(mesh, u"bNeedsReattach"), "its mesh has its own materials again, as far as they were changed");
        const ScriptArray& used = entry(touched, u"m_Actors", 0).Get<ScriptArray>(u"m_Components");
        Expect(list(touched, u"m_Meshes").count == 2 && entry(touched, u"m_Meshes", 1).Get<int32_t>(u"m_RefCounter") == 1 && entry(touched, u"m_Meshes", 0).Get<int32_t>(u"m_Mask") == 1 && reinterpret_cast<int32_t*>(used.data)[0] == 1 && reinterpret_cast<int32_t*>(used.data)[1] == 0,
            "a mesh that others need stays, and they know its new place");
        entry(touched, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") = nullptr, turn(after, 0.5f);
        Expect(list(touched, u"m_Meshes").count == 0 && list(touched, u"m_Actors").count == 0 && has(bones, u"Materials", { &plain, &plain }), "the same for a mesh with bones");
        const auto refuses = [&](ScriptObject& what) {
            use(&what, 1, 1), more(touched, u"m_Actors"), uses(0, { 0 });
            const bool answer = refused([&] { turn(after, 0.5f); });
            for (const char16_t* all : { u"m_Meshes", u"m_Actors" })
                ResizeArray(ElementOf(machine, touched, all), list(touched, all), 0);
            return answer;
        };
        list(bones, u"Materials").count = 0;
        Expect(refuses(bones) && refuses(make(u"Engine.OddMeshComponent")), "not without materials or for other meshes");

        // Where somebody can be hit
        ScriptObject &last = actor(u"SHGame.SHPostUpdateTicker"), &person = actor(u"SHGame.SHPawn"), &model = make(u"SHGame.SHDamageModel"), &body = make(u"Engine.SkeletalMeshComponent"), &def = make(u"Engine.RB_BodySetup"), &nothing = make(u"Engine.RB_BodySetup"), &lines = make(u"Engine.LineBatchComponent");
        put(lists, u"m_Pawns", { nullptr, &thing, &person }), turn(last, 0.5f);
        in(person, u"m_DmgModel") = &model, in(model, u"m_SkelMesh") = &body, in(body, u"Owner") = &person, real(person, u"DrawScale") = 2, real(body, u"Scale") = 0.5f, Field<Vector>(machine, body, u"Scale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, body, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
        const Members geometry = Inside(machine, def, u"AggGeom");
        InsertInArray(geometry.ElementOf(u"SphereElems"), geometry.Get<ScriptArray>(u"SphereElems"), 0, 1);
        const Members ball = geometry.InList(u"SphereElems", 0);
        ball.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, { 0, 0, 5 }), ball.Get<float>(u"Radius") = 2;
        for (int32_t i = 0; i < 4; i++)
        {
            const Members bone = more(body, u"SpaceBases"), part = more(model, u"m_Data");
            bone.Get<Four>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, 10.0f * float(i), 0 }, bone.Get<float>(u"Scale") = i == 2 ? 0.0f : 3.0f;
            part.Get<int32_t>(u"m_BoneIndex") = i, part.Get<ScriptObject*>(u"m_RBodyDef") = i == 3 ? &nothing : &def;
        }
        state.lines = &lines, turn(last, 0.5f);
        const Members box = Inside(machine, model, u"m_BBox");
        const auto vector_is = [&](const Vector& v, float x, float y, float z) { return near_to(v.x, x) && near_to(v.y, y) && near_to(v.z, z); };
        Expect(yes(lines, u"bNeedsReattach") && vector_is(Field<Vector>(machine, model, u"m_Scale"), 1, 1, 1), "at the end of a frame, a person has a size");
        Expect(box.Get<uint8_t>(u"IsValid") && vector_is(box.Get<Vector>(u"Min"), 98, -2, 3) && vector_is(box.Get<Vector>(u"Max"), 102, 12, 7), "and a box around the parts that can be hit");
        Expect(entry(model, u"m_Data", 0).Get<bool>(u"m_Valid") && !entry(model, u"m_Data", 2).Get<bool>(u"m_Valid") && near_to(entry(model, u"m_Data", 1).Get<Matrix>(u"m_BoneMatrix").m[0][0], 1) && near_to(entry(model, u"m_Data", 1).Get<Matrix>(u"m_BoneMatrix").m[3][1], 10),
            "which are where their bones are");
        Field<Vector>(machine, person, u"DrawScale3D").y = 2, turn(last, 0.5f);
        Expect(!box.Get<uint8_t>(u"IsValid") && vector_is(box.Get<Vector>(u"Max"), 0, 0, 0), "nobody is hit who is stretched");

        // Actions, things to smash, what is on the map, and places at doors
        ScriptObject &point = actor(u"SHGame.ActionPoint2"), &idle = make(u"SHGame.ActionPoint2Comp"), &forward = make(u"SHGame.ActionPoint2Comp"), &condition = make(u"SHGame.ActionPoint2Condition_PlayerMovesForward");
        put(point, u"m_CompList", { &idle, &forward }), in(forward, u"m_Condition") = &condition, whole(point, u"m_ActiveCompIndex") = -1;
        for (const bool told : { false, true })
        {
            const Members one = more(condition, u"m_Records");
            one.Get<bool>(u"m_Valid") = told, one.Get<float>(u"m_Duration") = told ? 1.0f : 9.0f;
        }
        turn(point, 0.5f), whole(point, u"m_ActiveCompIndex") = 0, turn(point, 0.5f);
        Expect(list(condition, u"m_Records").count == 2, "an action that does not wait for the player");
        whole(point, u"m_ActiveCompIndex") = 1, turn(point, 0.5f);
        Expect(list(condition, u"m_Records").count == 1 && entry(condition, u"m_Records", 0).Get<float>(u"m_Duration") == 1.5f, "one that does counts how long the player goes forward");
        turn(point, 0.5f);
        Expect(list(condition, u"m_Records").count == 0, "until they stop");

        ScriptObject &crate = actor(u"SHGame.SmashableActor"), &whole_mesh = make(u"Engine.LineBatchComponent"), &pieces = make(u"Engine.SkeletalMeshComponent");
        in(crate, u"SkeletalMeshComponent") = in(crate, u"CollisionComponent") = &whole_mesh, whole(crate, u"SmashStepsCount") = 2, whole(crate, u"CurrentSmashStep") = 1, yes(crate, u"bCollideActors") = yes(crate, u"bCollideWorld") = true;
        in(crate, u"SkeletalMeshComponentDestroyed") = &pieces, turn(crate, 0.5f);
        Expect(byte(crate, u"State") == 0 && in(crate, u"CollisionComponent"), "a crate stands a blow");
        whole(crate, u"CurrentSmashStep") = 2, turn(crate, 0.5f);
        Expect(byte(crate, u"State") == 2 && !in(crate, u"CollisionComponent") && !yes(crate, u"bCollideActors") && !yes(crate, u"bCollideWorld"), "but not two, and without pieces nothing is in the way");
        yes(crate, u"bCollideActors") = true, turn(crate, 0.5f);
        Expect(yes(crate, u"bCollideActors"), "it breaks once");
        in(crate, u"SaveDataTmp") = &thing;
        Expect(refused([&] { turn(crate, 0.5f); }), "one that was saved is not there yet");

        ScriptObject &mark = actor(u"SHGame.SHMapEntity"), &cylinder = make(u"Engine.CylinderComponent");
        in(cylinder, u"Owner") = &mark, in(mark, u"CollisionComponent") = &cylinder, turn(mark, 0.5f);
        Expect(yes(cylinder, u"HiddenEditor") && yes(cylinder, u"bNeedsReattach"), "a thing on the map hides its cylinder");
        yes(cylinder, u"bNeedsReattach") = false, turn(mark, 0.5f);
        Expect(!yes(cylinder, u"bNeedsReattach"), "once");

        ScriptObject &way = actor(u"SHGame.SHNavigationPointDoor"), &door = actor(u"SHGame.Door");
        turn(way, 0.5f);
        Expect(!yes(way, u"bBlocked"), "a way without a door is free");
        in(way, u"m_Door") = &door, byte(door, u"WingState") = 2, turn(way, 0.5f);
        Expect(yes(way, u"bBlocked"), "one with a closed door is not");
        byte(door, u"WingState") = 1, turn(way, 0.5f);
        Expect(!yes(way, u"bBlocked"), "one with an open door is");

        // Ultraviolet light
        ScriptObject &sign = actor(u"SHGame.SHUVLightActor"), &seen = make(u"SHGame.SeqEvent_UVLightObjectVisible"), &unrelated = make(u"Engine.SequenceEvent");
        put(sign, u"GeneratedEvents", { nullptr, &unrelated, &seen }), yes(seen, u"bEnabled") = true, in(seen, u"ParentSequence") = &graph;
        real(seen, u"TimeToTriggerEvent") = 1, real(seen, u"PercentVisible") = 50, real(sign, u"UVLightIntensity") = 1, real(sign, u"UVLightVisibility") = 0.6f;
        turn(sign, 0.75f), turn(sign, 0.75f);
        Expect(real(seen, u"TimeVisible") == 1.5f && whole(seen, u"TriggerCount") == 0, "a sign is lit");
        real(sign, u"UVLightVisibility") = 0.4f, turn(sign, 0.75f);
        Expect(real(seen, u"TimeVisible") == 0, "it has to be lit well");
        real(sign, u"UVLightVisibility") = 0.6f, turn(sign, 0.75f), turn(sign, 0.75f), turn(sign, 0.75f);
        Expect(whole(seen, u"TriggerCount") == 1 && yes(sign, u"bTriggered") && in(seen, u"Originator") == &sign, "for long enough, then its event happens");
        turn(sign, 0.75f);
        Expect(whole(seen, u"TriggerCount") == 1, "once");
        real(sign, u"UVLightIntensity") = 0, turn(sign, 0.75f);
        Expect(!yes(sign, u"bTriggered"), "in the dark it is ready again");

        // The effects of a whole picture
        ScriptObject &effects = make(u"SHGame.SHSpecialEffectsManager"), &rain = make(u"SHGame.SHFxScreenRain"), &wind = make(u"SHGame.SHFxSceneWind"), &water = make(u"SHGame.SHFxWaterCamera"), &player = make(u"Engine.LocalPlayer"), &controller = actor(u"Engine.PlayerController");
        ScriptObject &camera = actor(u"SHGame.SHPlayerCamera"), &view = make(u"SHGame.SHViewportClient"), &pictures = make(u"SHGame.Pictures"), &chain = make(u"Engine.Object"), &flash = make(u"SHGame.SHFxSceneRainLightning"), &pool = actor(u"SHGame.SHWaterVolume");
        const auto fails = [&](const auto& what) {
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
        const auto frame = [&](float seconds) {
            const ScriptFunction& f = *machine.FindFunction(effects, name(u"Tick"));
            machine.Call(effects, f, reinterpret_cast<std::byte*>(&seconds), nullptr);
        };
        Expect(fails([&] { frame(0.5f); }), "effects that were not made");
        in(effects, u"ScreenRainEffect") = &rain, in(effects, u"SceneWindEffect") = &wind;
        Expect(fails([&] { frame(0.5f); }), "or have no player to show them to");
        in(effects, u"ScreenRainEffect") = &rain, in(effects, u"SceneWindEffect") = &wind, in(player, u"Actor") = &controller, in(player, u"ViewportClient") = &view, put(engine, u"GamePlayers", { &player });
        Expect(fails([&] { frame(0.5f); }), "or no numbers for materials");
        for (int32_t i = 0; i < 3; i++)
            more(effects, u"GlobalParameterValues").Get<int32_t>(u"NumAttemptsToChange") = 2;
        const auto number = [&](int32_t i) { return entry(effects, u"GlobalParameterValues", i).Get<Four>(u"Data"); };
        real(effects, u"Dissolve_EndValue") = 1, real(effects, u"Dissolve_Time") = 2;
        frame(0.5f);
        Expect(number(0) == Four{ 0, 0, 0, 0.25f } && real(effects, u"Dissolve_Time") == 1.5f && real(effects, u"FrameTime") == 0.5f && real(rain, u"FrameTime") == 0.5f && entry(effects, u"GlobalParameterValues", 2).Get<int32_t>(u"NumAttemptsToChange") == 0, "things dissolve");
        in(controller, u"PlayerCamera") = &camera, Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation") = { 0, 16384, 0 };
        frame(3.0f);
        Expect(near_to(number(0)[0], 0) && near_to(number(0)[1], 1) && near_to(number(0)[2], 0) && number(0)[3] == 1, "wholly in the end, and materials know where the camera looks");
        real(effects, u"Dissolve_StartValue") = 1, real(effects, u"Dissolve_EndValue") = 0.5f, real(effects, u"Dissolve_Time") = 2, frame(1.0f);
        Expect(number(0)[3] == 0.75f, "and come back");

        const Members now = Inside(machine, wind, u"CurrentState"), then = Inside(machine, wind, u"DesiredState");
        now.Get<float>(u"WindStrength") = 2, then.Get<float>(u"WindStrength") = 6, then.Get<Vector>(u"Blends") = { 1, 2, 3 };
        real(info, u"TimeSeconds") = 12, real(wind, u"CurrentTransitionStartTime") = 11, real(wind, u"TransitionBlendDuration") = 3, frame(0.5f);
        Expect(near_to(number(2)[3], 3) && now.Get<float>(u"WindStrength") == 2, "the wind rises");
        real(info, u"TimeSeconds") = 15.5f, frame(0.5f);
        Expect(number(2)[3] == 6 && now.Get<float>(u"WindStrength") == 6 && now.Get<Vector>(u"Blends").z == 3 && real(wind, u"TransitionBlendDuration") == 0 && real(wind, u"CurrentTransitionStartTime") == 0, "until it is as it should be");
        real(info, u"TimeSeconds") = 0, real(wind, u"TransitionBlendDuration") = 3, frame(0.5f);
        Expect(number(2)[3] == 0, "before the first moment there is none");

        in(effects, u"WaterCameraEffect") = &water, frame(0.5f), yes(water, u"bEnabled") = true, frame(0.5f);
        in(view, u"PostProcessManager") = &pictures, in(water, u"WaterPostprocess1") = &chain, more(pictures, u"DesiredState"), frame(0.5f);
        in(camera, u"Water") = &pool, frame(0.5f);
        yes(pool, u"bUseUnderWaterCameraEffect") = true;
        Expect(refused([&] { frame(0.5f); }), "a camera below the water is not there yet");
        in(camera, u"Water") = nullptr, entry(pictures, u"DesiredState", 0).Get<ScriptObject*>(u"ProcessChain") = &chain;
        frame(0.5f);
        Expect(!Field<ScriptArray>(machine, pictures, u"DesiredState").count && yes(pictures, u"bPostProcessChanged"), "outside of it its picture goes");
        yes(pictures, u"bEngineShuttingDown") = true, frame(0.5f), in(effects, u"SceneRainLightning") = &flash, frame(0.5f), whole(flash, u"ForceLightning") = 1, frame(0.5f);
        Expect(whole(flash, u"ForceLightning") == 0 && real(flash, u"DeltaTime") == 0.5f, "lightning has its turn");
        whole(flash, u"ForceLightning") = 0, yes(rain, u"bEnable") = true;
        Expect(refused([&] { frame(0.5f); }), "nor is rain on the screen");
        yes(rain, u"bEnable") = false, in(effects, u"LethalLightning") = &thing;
        Expect(refused([&] { frame(0.5f); }), "nor is lightning that kills");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

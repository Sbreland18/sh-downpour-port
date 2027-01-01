// A whole frame of the world, the areas that decide which parts of it are there, and the turns of a few special actors, on small packages made
// here (no game data). The comparison with the original is native/parity/frame_parity.inl.

#include "world_frame.h"

#include "components.h"
#include "level_areas.h"
#include "light_environments.h"
#include "sequences.h"
#include "special_ticks.h"
#include "test_words.h"
#include "volumes.h"
#include "water.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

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

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("Box", "Vector: Min Max byte: IsValid");
        words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius"), words.Structure("OctreeObject", "Box: BoundingBox Vector: BoxCenter");
        words.Structure("PhysXSceneProperties", "flag: bFixedTimeStep real: TimeStep whole: MaxSubSteps"), words.Structure("WorldPhysicsProperties", "PhysXSceneProperties: PrimaryScene");
        words.Structure("TimerData", "flag: bLoop bPaused name: FuncName real: Rate Count TimerTimeDilation one: TimerObj"), words.Structure("Stone", "real: X"), words.Structure("Stones", "list-Stone: Instances"), words.Structure("Decor", "list-Stones: Decorations");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name", root);
        const int32_t actor = With(m, build, words, "Actor", root,
            "Vector: Location Velocity DrawScale3D PrePivot Rotator: Rotation one: CollisionComponent WorldInfo Owner Base BaseSkelComponent PhysicsVolume things: Components AllComponents Touching Attached Children GeneratedEvents LatentActions "
            "list-TimerData: Timers real: DrawScale LifeSpan CustomTimeDilation TickFrequency TickFrequencyAtEndDistance LatentFloat byte: TickGroup Physics Role RemoteRole "
            "flag: bAlwaysTick bDeleteMe bTicked bTickIsDisabled bStatic bNoDelete bHidden bCollideActors bAllowFluidSurfaceInteraction bCallRigidBodyWakeEvents bRigidBodyWasAwake bComponentOutsideWorld bShadowParented bForceOctreeSNFilter bPendingDelete",
            { { "Tick", "real: Seconds", "", false } });
        cls("WorldInfo", actor, "one: Pauser Game ControllerList HighestPriorityReverbVolume HighestPriorityPostProcessVolume things: StreamingLevels texts: DeferredExecs byte: NetMode WorldPhysicsProperties: PhysicsProperties whole: NumFacturedChunksSpawnedThisFrame MaxPhysicsSubsteps "
            "real: RealTimeSeconds AudioTimeSeconds TimeSeconds DeltaSeconds TimeDilation PauseDelay RealTimeToUnPause MaxPhysicsDeltaTime RBPhysicsGravityScaling WorldGravityZ GlobalGravityZ DefaultGravityZ "
            "flag: bPlayersOnly bPlayersOnlyPending bBegunPlay bRequestedBlockOnAsyncLoading bHighPriorityLoading bHighPriorityLoadingLocal");
        const int32_t volume = With(m, build, words, "Volume", actor, "one: BrushComponent Brush", { { "Encompasses", "one: Other", "flag: ReturnValue" }, { "EncompassesPoint", "Vector: Place", "flag: ReturnValue" } });
        cls("LevelStreamingVolume", volume, "byte: StreamingUsage flag: bEditorPreVisOnly bDisabled bTestDistanceToVolume");
        cls("ReverbVolume", volume, "real: Priority one: NextLowerPriorityVolume"), cls("PostProcessVolume", volume, "real: Priority one: NextLowerPriorityVolume");
        cls("LevelStreaming", root, "things: EditorStreamingVolumes one: EditorGridVolume flag: bShouldBeLoaded bShouldBeVisible bShouldBlockOnLoad real: LastVolumeUnloadRequestTime MinTimeBetweenVolumeUnloadRequests");
        cls("Pawn", actor, "one: Controller");
        const int32_t controller = cls("Controller", actor, "one: Pawn NextController");
        // A class whose events tell the test of them: "SayX" for the event X
        const auto telling = [&](const char* name, int32_t parent, const std::string& members, std::vector<std::pair<std::string, std::string>> events) {
            static std::deque<std::string> names;
            const int32_t object = m.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> all;
            for (const auto& [event, parameters] : events)
            {
                std::vector<Member> given = words(parameters), too;
                for (Member& v : given)
                    v.flags |= kParameter;
                too = given;
                const char *said = names.emplace_back("Say" + event).c_str(), *own = names.emplace_back(event).c_str();
                const int32_t say = build.Add(object, said, 0, kDefined | kNative, given, nullptr).object;
                all.push_back({ said, say });
                all.push_back({ own, build.Add(object, own, 0, kDefined, too, [&](Code& c, const std::vector<Member>& v) {
                                          c.Variable(Op::FinalFunction, say);
                                          for (const Member& one : v)
                                              if (one.flags & kParameter)
                                                  c.Variable(Op::LocalVariable, one.object);
                                          c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
                                      }).object });
            }
            std::vector<Member> own = words(members);
            m.PutName(m.Data(build.AddClass(name, parent, own, all, 0, "None", object).defaults), "None");
            return object;
        };
        std::vector<Member> eye = words("Vector: Eye one: Player PlayerInput PlayerCamera flag: bIsUsingStreamingVolumes");
        const int32_t looker = m.Add("Class", "Looker", 0);
        m.PutName(m.Data(build.AddClass("Looker", controller, eye, {}, 0, "None", looker).defaults), "None");
        const auto from_eye = [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::LocalOutVariable, v[0].object).Variable(Op::InstanceVariable, eye[0].object).Do(Op::Return).Do(Op::Nothing); };
        const int32_t seer = With(m, build, words, "Seer", looker, "", { { "GetPlayerViewPoint", "Vector: Place Rotator: Turn", "", false, from_eye }, { "GetViewPointForStreamingVolume", "Vector: Place", "", false, from_eye } });
        telling("PlayerController", seer, "", { { "ConditionalPause", "flag: On" }, { "LevelStreamingStatusChanged", "one: Part flag: Load Show Wait" } });
        telling("Camera", actor, "", { { "UpdateCamera", "real: Seconds" } });
        telling("PlayerInput", root, "stick: aForward real: Kept", { { "PlayerInput", "real: Seconds" } });
        const int32_t component = cls("ActorComponent", root, "one: Owner whole: Scene byte: TickGroup flag: bAttached bNeedsReattach bNeedsUpdateTransform Matrix: CachedParentToWorld");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic");
        const int32_t shape = cls("PrimitiveComponent", component, "Matrix: LocalToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation real: Scale BoundsScale LastRenderTime LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LightingChannelContainer: LightingChannels things: DecalList DecalsToReattach "
            "flag: CollideActors BlockActors BlockRigidBody AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered one: LightEnvironment FogVolumeComponent PreviousLightEnvironment ShadowParent BodyInstance");
        cls("LineBatchComponent", shape, "things: BatchedLines"), cls("BrushComponent", shape, "one: Brush"), cls("Model", root, "");
        cls("CylinderComponent", shape, "real: CollisionHeight CollisionRadius"), cls("FluidSurfaceComponent", shape, "real: ForceContinuous GridSpacing flag: EnableSimulation");
        cls("DynamicLightEnvironmentComponent", component, "flag: bEnabled bAllowStreamingUpdates");
        cls("FluidSurfaceActor", actor, "one: FluidComponent"), cls("NavigationPoint", actor, "one: CylinderComponent OctreeObject: NavOctreeObject");
        cls("AudioComponent", component, "one: SoundCue CueFirstNode LastOwner CurrentNotifyBufferFinishedHook things: WaveInstances SoundNodeData InstanceParameters "
            "real: PlaybackTime FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume AdjustVolumeStartTime AdjustVolumeStopTime AdjustVolumeTargetVolume CurrAdjustVolumeTargetVolume "
            "flag: bWasPlaying bFinished bUseOwnerLocation");
        cls("AmbientSound", actor, "one: AudioComponent flag: bAutoPlay bIsPlaying"), cls("Terrain", actor, "things: TerrainComponents list-Decor: DecoLayers");
        cls("GameEngine", root, "things: GamePlayers real: TimeBetweenPurgingPendingKillObjects texts: DeferredCommands flag: HACK_UseTickFrequency bShouldCommitPendingMapChange"), cls("LocalPlayer", root, "one: Actor");
        cls("DecalComponent", shape, "");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        words.Structure("FootStepRecord", "whole: m_Steps one: m_Mesh"), words.Structure("Splash", "one: m_Decal real: m_RemainingTime whole: m_Flags");
        t.Class("SHPawnFootStepsManager", m.Import("Engine", "Actor"), words("things: m_WetPawns m_DecalsPool m_Sounds m_SoundsPool list-FootStepRecord: m_FootStepRecords list-Splash: m_Splashes flag: m_DebugDraw"));
        return m.Finish();
    }
    std::vector<uint8_t> Keys()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("OurPlayerInput", m.Import("Engine", "PlayerInput"), words("one: Layers")), t.Class("InputLayers", t.anything, words("things: Layers")), t.Class("InputLayer_Rules", t.anything, words("things: Rules"));
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() }, std::pair{ u"OurGameInput", Keys() } })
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
        int made = 0;
        const auto make = [&](const std::u16string& cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls.find(u'.') == cls.npos ? u"Engine." + cls : cls), u"Things.thing" + std::u16string(number.begin(), number.end()));
            if (program.IsA(o.type->id, program.Find(u"Engine.Actor")))
                Field<Vector>(machine, o, u"DrawScale3D") = { 1, 1, 1 }, Field<float>(machine, o, u"DrawScale") = 1, Field<uint8_t>(machine, o, u"Role") = 3, Field<float>(machine, o, u"CustomTimeDilation") = 1, Field<bool>(machine, o, u"bTicked") = !state.ticked;
            return o;
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n).count; };
        const auto put = [&]<class T>(ScriptObject& o, const char16_t* n, const T& what) {
            ScriptArray& all = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        };
        const auto add = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        };
        const auto throws = [&]<class E>(std::type_identity<E>, const auto& what) {
            try
            {
                what();
            }
            catch (const E&)
            {
                return true;
            }
            return false;
        };
        const auto refused = [&](const auto& what) { return throws(std::type_identity<NotWritten>{}, what); };
        const auto wrong = [&](const auto& what) { return throws(std::type_identity<ScriptError>{}, what); };

        ScriptObject &info = make(u"WorldInfo"), &engine = make(u"GameEngine"), &player = make(u"LocalPlayer"), &controller = make(u"PlayerController"), &pawn = make(u"Pawn"), &camera = make(u"Camera");
        state.levels.push_back({ nullptr, { &info } });
        real(info, u"TimeDilation") = 1, real(info, u"TimeSeconds") = 100, in(info, u"ControllerList") = &controller;
        Vector& place = Field<Vector>(machine, controller, u"Eye");
        std::vector<std::string> told;
        machine.Register(u"Engine.PlayerController.SayConditionalPause", [&](NativeCall& call) { told.push_back(call.Get<bool>(0) ? "pause" : "go on"); in(info, u"Pauser") = nullptr; });
        machine.Register(u"Engine.PlayerController.SayLevelStreamingStatusChanged", [&](NativeCall& call) {
            told.push_back(std::string(call.Get<ScriptObject*>(0) ? "part" : "?") + (call.Get<bool>(1) ? " loaded" : " gone") + (call.Get<bool>(2) ? " seen" : "") + (call.Get<bool>(3) ? " at once" : ""));
        });
        machine.Register(u"Engine.Camera.SayUpdateCamera", [&](NativeCall& call) { told.push_back("camera " + std::to_string(int(call.Get<float>(0) * 1000 + 0.5f))); });
        machine.Register(u"Engine.PlayerInput.SayPlayerInput", [&](NativeCall&) { told.push_back("keys"); });
        RegisterVolumes(machine, state);
        const auto hears = [&] { return std::exchange(told, {}); };
        using All = std::vector<std::string>;

        // What is in a brush
        ScriptObject &area = make(u"LevelStreamingVolume"), &shape = make(u"BrushComponent"), &model = make(u"Model");
        {
            // A room from -100 to 100 along x, 50 high: three planes, and what is behind all of them is inside
            BrushTree room;
            room.nodes = { { { 1, 0, 0 }, 100, -1, 1, true }, { { -1, 0, 0 }, 100, -1, 2, true }, { { 0, 0, 1 }, 50, -1, -1, true } };
            const Matrix here = ActorToWorld(machine, area);
            Expect(IsInBrush(room, here, { 0, 0, 0 }) && !IsInBrush(room, here, { 150, 0, 0 }) && !IsInBrush(room, here, { -150, 0, 0 }) && !IsInBrush(room, here, { 0, 0, 60 }), "a place inside a brush, and beside it");
            Field<Vector>(machine, area, u"Location") = { 1000, 0, 0 }, Field<Rotator>(machine, area, u"Rotation").yaw = 0x4000, Field<Vector>(machine, area, u"DrawScale3D") = { 2, 1, -1 };
            const Matrix there = ActorToWorld(machine, area);
            Expect(IsInBrush(room, there, { 1000, 190, 0 }) && !IsInBrush(room, there, { 1000, 210, 0 }) && !IsInBrush(room, there, { 1000, 0, -60 }) && IsInBrush(room, there, { 1000, 0, 60 }), "one that is turned, stretched and mirrored");
            BrushTree none;
            Expect(!IsInBrush(none, here, {}) && (none.outside_is_free = false, IsInBrush(none, here, {})), "without planes everything is outside, or nothing");
            room.nodes[0].back = 7;
            Expect(wrong([&] { IsInBrush(room, here, {}); }), "planes that do not belong together");
            room.nodes[0].back = 1;

            Field<Rotator>(machine, area, u"Rotation").yaw = 0, Field<Vector>(machine, area, u"DrawScale3D") = { 1, 1, 1 };
            Expect(!IsInVolume(machine, state, area, { 1000, 0, 0 }), "nothing is in a volume without a shape");
            in(area, u"CollisionComponent") = in(area, u"BrushComponent") = &shape;
            Expect(!IsInVolume(machine, state, area, { 1000, 0, 0 }), "nor without a brush");
            in(area, u"Brush") = &model;
            Expect(refused([&] { IsInVolume(machine, state, area, { 1000, 0, 0 }); }), "a brush whose planes nobody has read");
            state.walls[&model] = room;
            Field<Vector>(machine, pawn, u"Location") = { 1050, 0, 0 };
            Expect(machine.AskWith(area, u"Encompasses", &pawn) && !machine.AskWith(area, u"Encompasses", &info), "who is in it");
            Expect(machine.AskWith(area, u"EncompassesPoint", Vector{ 950, 0, 0 }) && wrong([&] { machine.AskWith(area, u"Encompasses", static_cast<ScriptObject*>(nullptr)); }), "and what");
        }

        // The areas that say which parts of the world are there
        ScriptObject &part = make(u"LevelStreaming"), &other = make(u"LevelStreaming"), &second = make(u"LevelStreamingVolume");
        put(info, u"StreamingLevels", static_cast<ScriptObject*>(nullptr)), put(info, u"StreamingLevels", &part), put(info, u"StreamingLevels", &other);
        put(part, u"EditorStreamingVolumes", static_cast<ScriptObject*>(nullptr)), put(part, u"EditorStreamingVolumes", &area), put(part, u"EditorStreamingVolumes", &second);
        real(part, u"MinTimeBetweenVolumeUnloadRequests") = 2.0f;
        yes(second, u"bDisabled") = true;
        const auto wants = [&] { return std::string(yes(part, u"bShouldBeLoaded") ? "L" : "") + (yes(part, u"bShouldBeVisible") ? "V" : "") + (yes(part, u"bShouldBlockOnLoad") ? "B" : ""); };
        const auto decide = [&](uint8_t usage) {
            byte(area, u"StreamingUsage") = usage;
            yes(part, u"bShouldBeLoaded") = yes(part, u"bShouldBeVisible") = yes(part, u"bShouldBlockOnLoad") = false;
            AreasDecide(machine, state);
            return wants();
        };
        place = { 1000, 0, 0 };
        Expect(decide(1).empty() && hears().empty(), "a player who does not use areas changes nothing");
        yes(controller, u"bIsUsingStreamingVolumes") = true;
        Expect(decide(0) == "L" && hears() == All{ "part loaded" }, "an area that loads a part of the world");
        Expect(decide(1) == "LV" && decide(2) == "LVB" && decide(3) == "LB" && decide(4) == "L", "one that shows it, waits for it, or keeps it hidden");
        Expect(hears() == All{ "part loaded seen", "part loaded seen at once", "part loaded at once", "part loaded" }, "and the players' machines are told");
        AreasDecide(machine, state);
        Expect(hears().empty(), "but only of what is new");
        Expect(wrong([&] { decide(9); }), "an area that wants something unknown");
        yes(second, u"bDisabled") = false, byte(second, u"StreamingUsage") = 3, in(second, u"CollisionComponent") = &shape, in(second, u"Brush") = &model, Field<Vector>(machine, second, u"Location") = { 1050, 0, 0 };
        place = { 1050, 0, 0 };
        Expect(decide(1) == "LVB", "two areas together");
        hears();
        yes(second, u"bEditorPreVisOnly") = true, byte(area, u"StreamingUsage") = 1;
        place = { 0, 0, 0 };
        real(part, u"LastVolumeUnloadRequestTime") = 99.0f;
        AreasDecide(machine, state);
        const bool stays = wants() == "LVB" && hears().empty();
        real(info, u"TimeSeconds") = 102.0f;
        AreasDecide(machine, state);
        Expect(stays && wants() == "B" && hears() == All{ "part gone at once" } && real(part, u"LastVolumeUnloadRequestTime") == 102.0f, "a part that nobody is near goes, but not too soon");
        byte(area, u"StreamingUsage") = 3, yes(part, u"bShouldBeLoaded") = true, real(part, u"LastVolumeUnloadRequestTime") = 0;
        AreasDecide(machine, state);
        Expect(wants() == "LB", "one that is waited for stays");
        state.areas_wait = 2, place = { 1000, 0, 0 };
        Expect(decide(1).empty() && decide(1).empty() && state.areas_wait == 0 && decide(1) == "LV", "for some frames the areas say nothing");
        state.areas_wait = -1;
        Expect(decide(1).empty() && state.areas_wait == -1, "or never");
        state.areas_wait = 0, place = {};
        yes(area, u"bTestDistanceToVolume") = true;
        Expect(refused([&] { decide(1); }), "how far an area is");
        yes(area, u"bTestDistanceToVolume") = false, in(part, u"EditorGridVolume") = &area;
        Expect(refused([&] { decide(1); }), "a grid of areas");
        in(part, u"EditorGridVolume") = nullptr;
        hears();

        // The frame
        Expect(wrong([&] { TickWorld(machine, state, 0.1f); }), "a frame without an engine");
        state.engine = &engine;
        in(player, u"Actor") = &controller, in(controller, u"PlayerCamera") = &camera, in(controller, u"Pawn") = &pawn;
        put(engine, u"GamePlayers", &player);
        ScriptObject &lines = make(u"LineBatchComponent"), &brief = make(u"LineBatchComponent"), &one = make(u"Actor"), &always = make(u"Actor");
        state.lines = &lines, state.brief_lines = &brief;
        state.levels[0].with_tick = { &one, nullptr, &always };
        state.levels[0].actors = { &info, &one, nullptr, &always, nullptr, &controller };
        real(one, u"LifeSpan") = real(always, u"LifeSpan") = 1000, yes(always, u"bAlwaysTick") = true;
        const auto lived = [&](ScriptObject& o) { return int(std::lround((1000 - std::exchange(real(o, u"LifeSpan"), 1000.0f)) * 1000)); };
        float bodies = 0, served = 0;
        int whole = 0, partly = 0;
        bool on_its_way = false;
        state.move_bodies = [&](float s) { bodies = s; }, state.tick_services = [&](float s) { served = s; }, state.loads = [&] { return on_its_way; };
        state.clean = [&](bool all) { (all ? whole : partly)++; };
        real(info, u"TimeDilation") = 0.5f, real(info, u"TimeSeconds") = 200, Field<int32_t>(machine, info, u"NumFacturedChunksSpawnedThisFrame") = 5;
        TickWorld(machine, state, 0.1f);
        Expect(lived(one) == 50 && lived(always) == 50 && bodies == 0.05f && served == 0.05f && hears() == All{ "camera 50" }, "everybody has a turn, the bodies move, and the cameras follow");
        Expect(std::fabs(real(info, u"TimeSeconds") - 200.05f) < 0.001f && std::fabs(real(info, u"RealTimeSeconds") - 0.1f) < 0.001f && std::fabs(real(info, u"AudioTimeSeconds") - 0.1f) < 0.001f && real(info, u"DeltaSeconds") == 0.05f && Field<int32_t>(machine, info, u"NumFacturedChunksSpawnedThisFrame") == 0, "the world's clocks");
        TickWorld(machine, state, 0.0001f);
        const bool shortest = real(info, u"DeltaSeconds") == 0.0005f;
        TickWorld(machine, state, 30.0f);
        Expect(shortest && real(info, u"DeltaSeconds") == 0.4f, "no frame is shorter or longer than it may be");
        lived(one), lived(always), hears();
        float waited = 0;
        state.load_now = [&](float s) { waited = s; }, yes(info, u"bHighPriorityLoading") = true;
        state.playing = true, byte(area, u"StreamingUsage") = 1, place = { 1000, 0, 0 };
        put(info, u"DeferredExecs", std::u16string());
        reinterpret_cast<std::u16string*>(Field<ScriptArray>(machine, info, u"DeferredExecs").data)[0] = u"say hello";
        TickWorld(machine, state, 0.1f);
        Expect(waited == 0.02f && wants() == "LV" && hears() == All{ "camera 50", "part loaded seen" }, "what is urgently needed is waited for, and the areas decide");
        const ScriptArray& typed = Field<ScriptArray>(machine, engine, u"DeferredCommands");
        Expect(count(info, u"DeferredExecs") == 0 && typed.count == 1 && reinterpret_cast<std::u16string*>(typed.data)[0] == u"say hello", "commands of the world are given to the engine");
        state.playing = false;

        // Cleaning
        yes(info, u"bBegunPlay") = true, state.clear_up = true, on_its_way = true, real(engine, u"TimeBetweenPurgingPendingKillObjects") = 0.12f, state.unclean = 0;
        TickWorld(machine, state, 0.1f);
        const bool later = whole == 0 && state.clear_up;
        on_its_way = false;
        TickWorld(machine, state, 0.1f);
        Expect(later && whole == 1 && partly == 0 && !state.clear_up && state.unclean == 0.05f && state.levels[0].actors.size() == 6, "all is cleaned when somebody asks, but not while something is on its way in");
        TickWorld(machine, state, 0.1f), TickWorld(machine, state, 0.1f);
        Expect(whole == 1 && partly == 1 && state.unclean == 0 && state.levels[0].actors == std::vector<ScriptObject*>{ &info, &one, &always, &controller } && state.levels[0].with_tick == std::vector<ScriptObject*>{ &one, &always }, "or every now and then, with the places of those who have gone");
        lived(one), lived(always), hears();

        // While the world waits
        ScriptObject& input = make(u"OurGameInput.OurPlayerInput");
        in(controller, u"PlayerInput") = &input;
        real(input, u"aForward") = real(input, u"Kept") = 1.0f;
        in(info, u"Pauser") = &pawn, state.levels[0].with_tick.push_back(&controller);
        bodies = 0;
        const float then = real(info, u"TimeSeconds"), heard = real(info, u"AudioTimeSeconds");
        TickWorld(machine, state, 0.1f);
        Expect(lived(one) == 0 && lived(always) == 50 && bodies == 0 && real(info, u"TimeSeconds") == then && real(info, u"AudioTimeSeconds") == heard && hears() == All{ "keys" }, "only a few have turns while the world waits");
        Expect(real(input, u"aForward") == 0 && real(input, u"Kept") == 1 && yes(one, u"bTicked") != state.ticked && yes(controller, u"bTicked") != state.ticked, "and no key stays held");
        real(info, u"RealTimeToUnPause") = real(info, u"RealTimeSeconds") + 0.05f;
        TickWorld(machine, state, 0.1f);
        Expect(hears() == All{ "keys", "go on", "camera 50" } && real(info, u"RealTimeToUnPause") == 0 && !in(info, u"Pauser"), "until it is time to go on");

        state.levels[0].with_tick.pop_back();

        // The rules of keys
        ScriptObject &layers = make(u"OurGameInput.InputLayers"), &rules = make(u"OurGameInput.InputLayer_Rules");
        in(input, u"Layers") = &layers, put(layers, u"Layers", &rules), put(rules, u"Rules", static_cast<ScriptObject*>(nullptr));
        TickWorld(machine, state, 0.1f);
        yes(info, u"bPlayersOnlyPending") = true;
        TickWorld(machine, state, 0.1f);
        Expect(yes(info, u"bPlayersOnly") && !yes(info, u"bPlayersOnlyPending") && refused([&] { TickWorld(machine, state, 0.1f); }), "from the next frame on only the players move, which is not written");
        yes(info, u"bPlayersOnly") = false, byte(info, u"NetMode") = 3;
        Expect(refused([&] { TickWorld(machine, state, 0.1f); }), "nor is a world that another machine leads");
        byte(info, u"NetMode") = 0, hears();
        state.move_bodies = nullptr;
        StepBodies(machine, state, 0.1f);
        Expect(!state.solid, "without solid bodies none move");

        // Lights that look again whether the level has more light by now
        std::vector<ScriptObject*> lights;
        for (int i = 0; i < 9; i++)
        {
            ScriptObject& light = make(u"DynamicLightEnvironmentComponent");
            in(light, u"Owner") = i == 8 ? nullptr : &one, yes(light, u"bAllowStreamingUpdates") = i != 7;
            state.surroundings[&light].first = false, state.light_environments.push_back(&light), lights.push_back(&light);
        }
        RelightNew(machine, state);
        const auto fresh = [&](int i) { return state.surroundings[lights[size_t(i)]].first; };
        Expect(state.light_environments.size() == 8 && !fresh(7) && fresh(6) && fresh(2) && !fresh(1) && state.light_environments_seen == 6, "six of them look in one frame, the newest first");
        RelightNew(machine, state);
        Expect(fresh(0) && fresh(1) && state.light_environments_seen == 8, "and then the others");

        // What a few actors' components do besides
        ScriptObject &low = make(u"ReverbVolume"), &high = make(u"ReverbVolume"), &middle = make(u"ReverbVolume"), &colours = make(u"PostProcessVolume");
        real(low, u"Priority") = 1, real(middle, u"Priority") = 2, real(high, u"Priority") = 3;
        for (ScriptObject* v : { &low, &high, &middle, &middle, &colours })
            UpdateActorComponents(machine, state, *v);
        Expect(in(info, u"HighestPriorityReverbVolume") == &high && in(high, u"NextLowerPriorityVolume") == &middle && in(middle, u"NextLowerPriorityVolume") == &low && !in(low, u"NextLowerPriorityVolume") && in(info, u"HighestPriorityPostProcessVolume") == &colours, "places with an echo or colours of their own, the most important first");
        ScriptObject &noise = make(u"AmbientSound"), &sound = make(u"AudioComponent");
        in(noise, u"AudioComponent") = &sound;
        UpdateActorComponents(machine, state, noise);
        const bool silent = !yes(sound, u"bWasPlaying");
        yes(noise, u"bAutoPlay") = true;
        UpdateActorComponents(machine, state, noise);
        Expect(silent && yes(sound, u"bWasPlaying") && yes(noise, u"bIsPlaying"), "a place that sounds by itself");
        ScriptObject &point = make(u"NavigationPoint"), &round = make(u"CylinderComponent");
        in(point, u"CylinderComponent") = &round, real(round, u"CollisionRadius") = 10, real(round, u"CollisionHeight") = 20, Field<Vector>(machine, point, u"Location") = { 100, 0, 0 };
        UpdateActorComponents(machine, state, point);
        const Members known = Inside(machine, point, u"NavOctreeObject");
        const bool not_yet = known.Get<Vector>(u"BoxCenter").x == 0;
        yes(round, u"bNeedsUpdateTransform") = true;
        UpdateActorComponents(machine, state, point);
        Expect(not_yet && known.Get<Vector>(u"BoxCenter").x == 100 && known.Inside(u"BoundingBox").Get<Vector>(u"Max").z == 20, "a place on a way is found where it is now");
        ScriptObject& ground = make(u"Terrain");
        put(ground, u"TerrainComponents", static_cast<ScriptObject*>(nullptr));
        UpdateActorComponents(machine, state, ground);
        const Members layer = add(ground, u"DecoLayers");
        ResizeArray(layer.ElementOf(u"Decorations"), layer.Get<ScriptArray>(u"Decorations"), 1);
        Expect(!refused([&] { UpdateActorComponents(machine, state, ground); }), "a kind of stones of which none lie on terrain");
        const Members stones = layer.InList(u"Decorations", 0);
        ResizeArray(stones.ElementOf(u"Instances"), stones.Get<ScriptArray>(u"Instances"), 1);
        Expect(refused([&] { UpdateActorComponents(machine, state, ground); }), "what stands on terrain is not written, and says so");

        // Water that somebody walks through
        ScriptObject &pond = make(u"FluidSurfaceActor"), &surface = make(u"FluidSurfaceComponent"), &body = make(u"CylinderComponent");
        in(pond, u"FluidComponent") = &surface, real(surface, u"ForceContinuous") = 7;
        for (ScriptObject* o : { static_cast<ScriptObject*>(nullptr), &one, &pawn })
            put(pond, u"Touching", o);
        yes(pawn, u"bAllowFluidSurfaceInteraction") = true;
        yes(surface, u"EnableSimulation") = true, in(surface, u"Owner") = &pond, real(pond, u"DrawScale") = 1, Field<Vector>(machine, pond, u"DrawScale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, surface, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, Field<Vector>(machine, pawn, u"Location"));
        Water& waves = *(state.waters[&surface] = std::make_shared<Water>());
        waves.waves = waves.seen = true, waves.size = waves.reach = { 200, 200 };
        const auto struck = [&] { return waves.pushes[1]; };
        PushWater(machine, state, pond);
        const bool still = struck().empty();
        Field<Vector>(machine, pawn, u"Velocity") = { 0, 3, 0 };
        PushWater(machine, state, pond);
        in(pawn, u"CollisionComponent") = &body, Inside(machine, body, u"Bounds").Get<float>(u"SphereRadius") = 10;
        const bool bodiless = struck().empty();
        TickActor(machine, state, pond, 0.1f);
        Expect(still && bodiless && struck().size() == 1 && struck()[0].strength == 3.5f && std::fabs(struck()[0].radius - 3) < 0.001f && !struck()[0].once, "whoever moves in water makes waves");
        in(pond, u"FluidComponent") = nullptr;
        Expect(wrong([&] { PushWater(machine, state, pond); }), "water without its surface");

        // Traces of feet
        ScriptObject &feet = make(u"SHGame.SHPawnFootStepsManager"), &gone = make(u"Pawn"), &mark = make(u"DecalComponent"), &mesh = make(u"DecalComponent"), &over = make(u"AudioComponent"), &on = make(u"AudioComponent"), &loose = make(u"AudioComponent");
        gone.pending_kill = true;
        put(feet, u"m_WetPawns", &pawn), put(feet, u"m_WetPawns", &gone), put(feet, u"m_WetPawns", static_cast<ScriptObject*>(nullptr));
        in(mesh, u"Owner") = &pawn;
        const auto step = [&](int32_t steps, ScriptObject* of) { const Members r = add(feet, u"m_FootStepRecords"); r.Get<int32_t>(u"m_Steps") = steps, r.Get<ScriptObject*>(u"m_Mesh") = of; };
        step(9, &mesh), step(10, &mesh), step(0, nullptr);
        const auto splash = [&](ScriptObject* of, float left, int32_t flags) { const Members r = add(feet, u"m_Splashes"); r.Get<ScriptObject*>(u"m_Decal") = of, r.Get<float>(u"m_RemainingTime") = left, r.Get<int32_t>(u"m_Flags") = flags; };
        const float now = real(info, u"TimeSeconds");
        real(mark, u"LastRenderTime") = now;
        splash(&mark, 5, 1), splash(&mark, 0.05f, 1), splash(nullptr, 5, 1);
        Field<uint32_t>(machine, over, u"Scene") = 7;
        for (ScriptObject* s : { &over, &on, &loose })
            put(feet, u"m_Sounds", s);
        yes(over, u"bFinished") = yes(loose, u"bFinished") = true, put(feet, u"Components", &over), in(over, u"Owner") = in(loose, u"Owner") = &feet;
        TickActor(machine, state, feet, 0.1f);
        Expect(count(feet, u"m_WetPawns") == 1 && count(feet, u"m_FootStepRecords") == 1, "who is gone leaves no more traces, and old ones end");
        const ScriptArray& splashes = Field<ScriptArray>(machine, feet, u"m_Splashes");
        const auto left = [&](int32_t i) { return InList(machine, feet, u"m_Splashes", splashes, i).Get<float>(u"m_RemainingTime"); };
        Expect(splashes.count == 2 && std::fabs(left(0) - 4.9f) < 0.001f && left(1) == 10.0f, "a splash stays as long as it is seen");
        Expect(count(feet, u"m_Sounds") == 1 && count(feet, u"m_SoundsPool") == 2 && count(feet, u"Components") == 0 && !in(over, u"Owner") && in(loose, u"Owner") == &feet, "sounds that are over are kept for later");
        Expect(!Field<uint32_t>(machine, over, u"Scene"), "and no scene has them");
        step(10, &mesh), step(3, &mesh), step(4, &mesh);
        TickFootSteps(machine, state, feet, 0.0f);
        const ScriptArray& traces = Field<ScriptArray>(machine, feet, u"m_FootStepRecords");
        const auto steps_of = [&](int32_t i) { return InList(machine, feet, u"m_FootStepRecords", traces, i).Get<int32_t>(u"m_Steps"); };
        Expect(traces.count == 3 && steps_of(0) == 9 && steps_of(1) == 4 && steps_of(2) == 3, "the last one comes in the place of one that ended");
        real(mark, u"LastRenderTime") = now - 3;
        TickFootSteps(machine, state, feet, 10.0f);
        Expect(splashes.count == 0 && count(feet, u"m_DecalsPool") == 0, "one that nobody sees goes, and a puddle of the level is not kept");
        yes(feet, u"m_DebugDraw") = true, splash(&mark, 5, 1);
        Expect(refused([&] { TickFootSteps(machine, state, feet, 0.1f); }), "lines for those who made the game");
        yes(feet, u"m_DebugDraw") = false, splash(nullptr, 5, 0);
        Expect(wrong([&] { TickFootSteps(machine, state, feet, 0.1f); }), "a splash without its mark");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

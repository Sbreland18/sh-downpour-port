// Doors on small packages made here (no game data): the step that opens, closes and locks them, what their scripts may ask, and what the
// player's map shows of them. The comparison with the original is native/parity/script_test.cpp.

#include "doors.h"
#include "level_steps.h"
#include "offers.h"
#include "map_marks.h"
#include "sequences.h"
#include "test_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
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
        const auto with = [&](std::vector<Member> all, std::initializer_list<const char*> flags, std::initializer_list<const char*> reals = {}) {
            for (const char* n : flags)
                all.push_back(Flag(n));
            for (const char* n : reals)
                all.push_back(Real(n));
            return all;
        };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", plane), Of("Translation", place), Real("Scale") }), number = t.Structure("QWord", { Whole("A"), Whole("B") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", number) }, root);

        const int32_t actor = t.Class("Actor", root, with({ One("Owner", root), Of("Location", place), Of("Rotation", turns), Of("DrawScale3D", place), Of("PrePivot", place), t.Things("Components"), t.Things("AllComponents"), t.Things("GeneratedEvents") },
                                                         { "bStatic", "bTickIsDisabled", "bDeleteMe" }, { "DrawScale" }));
        t.Class("WorldInfo", actor, { Flag("bBegunPlay"), Byte("NetMode"), One("Game", root), One("ControllerList", root), Real("TimeSeconds"), One("PawnList", root) });
        t.Class("GameEngine", root, { Flag("bUseSound"), t.Things("GamePlayers") });
        t.Class("Pawn", actor, { One("NextPawn", root), Whole("Health"), Real("EyeHeight") }), t.Class("PlayerController", t.Class("Controller", actor, { One("Pawn", root), One("NextController", root), Flag("bIsPlayer") }), {});

        const std::vector<Member> in_world = with({ One("Owner", root), Whole("Scene") }, { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform" });
        const int32_t component = t.Class("ActorComponent", root, in_world);
        t.Class("SkeletalMeshComponent", component, { One("SkeletalMesh", root), One("ParentAnimComponent", root), One("Animations", root), One("AnimTreeTemplate", root), One("PhysicsAssetInstance", root), One("PhysicsAsset", root), t.Things("AnimTickArray"), t.Things("AnimSets"),
            Whole("InitTag"), Flag("bRecentlyRendered"), Of("LocalToWorld", matrix), t.List("SpaceBases", "StructProperty", atom), t.List("ParentBoneMap", "IntProperty") });
        t.Class("SkeletalMesh", root, { t.Things("Sockets"), Of("SkelMeshRUID", number) });
        t.Class("SkeletalMeshSocket", root, { Named("SocketName"), Named("BoneName"), Of("RelativeLocation", place), Of("RelativeRotation", turns) });
        t.Class("AnimSet", root, { t.Things("Sequences"), t.List("LinkupCache", "StructProperty", t.Structure("AnimSetMeshLinkup", { Of("SkelMeshLinkupRUID", number) })) });
        t.Class("AnimSequence", root, { Named("SequenceName"), Real("SequenceLength"), Whole("NumFrames"), t.Things("Notifies"), t.Things("MetaData") });
        const int32_t node = t.Class("AnimNode", root, { One("SkelComponent", root), Named("NodeName"), Whole("NodeInitTag"), Whole("SearchTag"), Real("NodeTotalWeight"), t.List("CachedBoneAtoms", "StructProperty", atom), Byte("CachedNumDesiredBones") });
        t.Class("AnimNodeSequence", node, { Named("AnimSeqName"), One("AnimSeq", root), Whole("AnimLinkupIndex"), Real("CurrentTime"), Real("PreviousTime"), Real("NotifyWeightThreshold"), Real("Rate"), Flag("bPlaying"), Flag("bLooping"), Flag("bNoNotifies"), Flag("bIsIssuingNotifies"),
            One("ActiveCameraAnimInstance", root) });
        const int32_t blend = t.Class("AnimNodeBlendBase", node, { t.List("Children", "StructProperty", t.Structure("AnimBlendChild", { One("Anim", root), Real("Weight") })) });
        t.Class("AnimNodeBlendList", blend, { t.List("TargetWeight", "FloatProperty"), Real("BlendTimeToGo"), Whole("ActiveChildIndex"), Flag("bPlayActiveChild"), Flag("bForceChildFullWeightWhenBecomingRelevant"), Flag("bSkipBlendWhenNotRendered") });

        t.Class("SoundCue", root, { One("FirstNode", root), Whole("MaxConcurrentPlayCount"), Whole("CurrentPlayCount") });
        t.Class("AudioComponent", component, with({ One("SoundCue", root), One("CueFirstNode", root), One("LastOwner", root), One("CurrentNotifyBufferFinishedHook", root), t.Things("InstanceParameters"), t.Things("WaveInstances"), t.Things("SoundNodeData"), Of("Location", place),
                                                       Of("ComponentLocation", place), Of("LastUpdateTime", number), { "__OnAudioFinished__Delegate", "DelegateProperty" } },
                                                    { "bUseOwnerLocation", "bAutoPlay", "bAutoDestroy", "bStopWhenOwnerDestroyed", "bWasPlaying", "bFinished", "bWasOccluded", "bIsUISound", "bAllowSpatialization" },
                                                    { "PlaybackTime", "LastOcclusionCheckTime", "OcclusionCheckInterval", "FadeInStartTime", "FadeInStopTime", "FadeInTargetVolume", "FadeOutStartTime", "FadeOutStopTime", "FadeOutTargetVolume", "AdjustVolumeStartTime",
                                                      "AdjustVolumeStopTime", "AdjustVolumeTargetVolume", "CurrAdjustVolumeTargetVolume", "SourceInteriorVolume", "SourceInteriorLPF", "CurrentInteriorVolume", "CurrentInteriorLPF", "PitchMultiplier", "VolumeMultiplier" }));

        const int32_t follow = t.Structure("SeqOpOutputInputLink", { One("LinkedOp", root), Whole("InputLinkIdx") });
        const int32_t input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse"), Flag("bDisabled"), One("LinkedOp", root), Real("ActivateDelay") }), output = t.Structure("SeqOpOutputLink", { t.List("Links", "StructProperty", follow), Text("LinkDesc"), Flag("bHasImpulse"), Flag("bDisabled") });
        const int32_t link = t.Structure("SeqVarLink", { One("ExpectedType", root), t.Things("LinkedVariables"), Text("LinkDesc"), Named("PropertyName"), Flag("bModifiesLinkedObject") });
        const int32_t op = t.Class("SequenceOp", root, { One("ParentSequence", root), t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output), t.List("VariableLinks", "StructProperty", link), t.Things("Targets"), Flag("bCallHandler"),
            Named("HandlerName"), Whole("PlayerIndex"), Flag("bActive"), Flag("bOutputObjCommentToScreen"), Whole("ActivateCount") });
        t.Class("Sequence", op, { Flag("bEnabled"), t.Things("ActiveSequenceOps") });
        const int32_t event = m.Add("Class", "SequenceEvent", 0);
        std::vector<Member> own = with({ One("Originator", root), One("Instigator", root), Whole("TriggerCount"), Whole("MaxTriggerCount") }, { "bEnabled", "bPlayerOnly", "bClientSideOnly" }, { "ActivationTime", "ReTriggerDelay" });
        std::vector<std::pair<const char*, int32_t>> functions{ { "Activated", build.Add(event, "Activated", 0, kDefined, {}, [&](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object } };
        m.PutName(m.Data(build.AddClass("SequenceEvent", op, own, functions, 0, "None", event).defaults), "None");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), component = m.Import("Engine", "ActorComponent"), event = m.Import("Engine", "SequenceEvent");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), colour = t.Structure("Color", { Byte("B"), Byte("G"), Byte("R"), Byte("A") }), two = t.Structure("Vector2D", { Real("X"), Real("Y") });
        const int32_t guid = t.Structure("Guid", { Whole("A"), Whole("B"), Whole("C"), Whole("D") });
        t.Class("SHPawn", m.Import("Engine", "Pawn"), { Byte("m_PawnType") });
        t.Class("SHInteraction", anything, { One("m_Instigator", anything), One("m_Target", anything), One("m_ExecDesc", anything), One("m_Data", anything), Byte("m_ID"), Byte("m_Execution"), Byte("m_Type"), Named("m_Hint"), t.List("m_TargetPoints", "StructProperty", place) });
        t.Class("SHInteractionExecDesc", anything, { t.List("m_Points", "StructProperty", t.Structure("Start", { Of("Position", place), Of("Direction", place) })) });
        t.Class("SHInteractionData_DoorOpen", anything, { Byte("DoorOpenType"), Of("CameraPosition", place), Of("CameraRotation", t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") })) });
        const int32_t speeds = t.Structure("SqueakEffectDefinition", { Real("MinSpeed"), Real("MinVolume"), Real("MinPitch"), Real("MaxSpeed"), Real("MaxVolume"), Real("maxPitch") });
        t.Class("SfxDoorSqueakEffect", anything, { Of("HighSpeedDefinition", speeds), Of("LowSpeedDefinition", speeds), One("HighSpeedSound", anything), One("LowSpeedSound", anything), One("HighSpeedSoundCue", anything), One("LowSpeedSoundCue", anything), One("Owner", anything),
                                                  Real("CurrentSpeed"), Real("DesiredSpeed"), Byte("CurrentState"), Byte("DesiredState"), Real("StopTimeInterval"), Real("StopTimer"), Real("ReverseDirPitch") });

        std::vector<Member> own{ One("m_CurrInteraction", anything), Byte("WingState"), Byte("LockState"), Byte("m_CloseDefinition"), One("m_MapComponent", anything), Real("MonsterTooCloseForClosing"), One("SkeletalMeshComponent", anything), One("SoundEffectDoorPeek", anything), Named("NodeName"), Of("DirCenter", place), Of("DirNormal", place), Whole("DoorBoneIndex") };
        for (const char* n : { "AllowCheck", "AllowPeek", "AllowOpen", "AllowClose", "AllowLock", "AllowUnlock", "WasChecked", "PlayerInteracted", "OpenToMin", "UsedByPlayer", "PeekingForward", "IsPeeking", "Autoclose", "m_IsEnabled" })
            own.push_back(Flag(n));
        for (const char* n : { "AudioComponent", "AudioComponentClose", "AudioComponentLatch", "AudioComponentRelease", "SoundLatch", "SoundRelease", "SoundClose", "SoundLock", "SoundUnlock" })
            own.push_back(One(n, anything));
        for (const char* n : { "AnimationProgress", "AutocloseTimeout", "AutocloseTimer", "AutoCloseDist", "TimeNotifyPlayDoorClose", "TimeNotifyPlayDoorLatch", "LastAnimTime" })
            own.push_back(Real(n));
        const int32_t door = m.Add("Class", "Door", 0);
        std::vector<std::pair<const char*, int32_t>> functions;
        const auto add = [&](const char* name, std::vector<Member> members) { functions.push_back({ name, build.Add(door, name, 0, kDefined | kNative, std::move(members), nullptr).object }); };
        const auto given = [](Member v) { return v.flags |= kParameter, v; };
        const auto result = [](Member v) { return v.flags |= kParameter | kResult, v; };
        for (const char* n : { "CanInteract", "IsOpen", "IsLocked", "IsImpassable", "WasUsedByPlayer", "WasSeenByPlayer", "Check", "Peek" })
            add(n, { result(Flag("ReturnValue")) });
        for (const char* n : { "StartPeeking", "StopPeeking" })
            add(n, {});
        for (const char* n : { "Lock", "Unlock" })
            add(n, { given(Flag("Sounds")), result(Flag("ReturnValue")) });
        add("ShouldOpenToMin", { given(One("Who", anything)), result(Flag("ReturnValue")) }), add("GetCloseDefinition", { given(One("Who", anything)), result(Byte("ReturnValue")) });
        add("SetAnimationProgress", { given(Real("Progress")), given(Flag("Now")), given(Flag("Notifies")) }), add("GetAnimationProgress", { result(Real("ReturnValue")) });
        for (const char* n : { "Save", "Load", "OnAudioFinished" })
            add(n, { given(One("What", anything)) });
        m.PutName(m.Data(build.AddClass("Door", t.Class("EntityBaseInteractions", actor, {}), own, functions, 0, "None", door).defaults), "None");
        std::vector<Member> saved{ Byte("LockState"), Byte("WingState") };
        for (const char* n : { "UsedByPlayer", "AllowCheck", "AllowPeek", "AllowOpen", "AllowClose", "AllowLock", "AllowUnlock", "OpenToMin" })
            saved.push_back(Flag(n));
        t.Class("DoorSaveData", anything, saved);
        t.Class("SeqAct_Door", m.Import("Engine", "SequenceOp"), { Byte("OpenType"), Flag("Silent") });
        for (const char* n : { "SeqEvent_Door_Open", "SeqEvent_Door_Close", "SeqEvent_Door_Lock", "SeqEvent_Door_Unlock", "SeqEvent_Door_Check", "SeqEvent_Door_Peek" })
            t.Class(n, event, {});

        const int32_t icon = t.Structure("MapIconInfo", { One("Resource", anything), Of("Scale", two), Real("Rotation"), Of("Color", colour) });
        const int32_t mark = t.Class("SHMapComponent", component, { t.List("Resources", "StructProperty", icon), Byte("DisplayIn"), Byte("ZOrder"), Byte("Visibility"), Flag("bIsExplored"), Flag("bIsHidden"), Flag("bNeedsSave"), Of("ComponentID", guid) });
        t.Class("SHMapComponent_Door", mark, { Flag("bShowEvenNotUsedByPlayer") }), t.Class("SHMapComponent_Objective", mark, {}), t.Class("SHMapComponent_SmashableActor", mark, {}), t.Class("SHMapComponent_SHPawn", mark, {});
        t.Class("SHAudioComponent", m.Import("Engine", "AudioComponent"), {});
        const int32_t info = t.Structure("SHMapComponentInfo", { Of("ComponentID", guid), Byte("DisplayIn"), Of("Location", place), One("Resource", anything), Of("Scale", two), Byte("ZOrder"), Real("Rotation"), Of("Color", colour), Flag("bExplored"), Flag("bHidden"), Flag("bNeedsSave") });
        t.Class("SHMapWorker", anything, { Of("Components", t.Structure("SHMapComponents", { t.List("Infos", "StructProperty", info), t.Things("Registered"), Flag("bDirty") })), Flag("bForceUpdate") });
        t.Class("SHGameInfo", actor, { One("MapWorker", anything), t.List("m_InteractionRangeDesc", "StructProperty", t.Structure("Range", { Real("m_1stDistXY"), Real("m_1stDefAngle"), Real("m_2ndDistXY"), Real("m_2ndDefAngle"), Real("m_MaxDistZ") })) });
        return m.Finish();
    }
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
        RegisterDoors(machine, state);
        const auto name = [&](const char16_t* n) { return machine.NameFrom(n); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto more_of = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return reinterpret_cast<ScriptObject**>(list(o, n).data)[list(o, n).count - 1];
        };
        const auto more = [&](ScriptObject& o, const char16_t* n) {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return InList(machine, o, n, list(o, n), list(o, n).count - 1);
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(list(o, n).data));
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto actor = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& o = make(kind);
            real(o, u"DrawScale") = 1, at(o, u"DrawScale3D") = { 1, 1, 1 };
            return o;
        };
        const auto warned = [&] {
            const bool any = !machine.Warnings().empty();
            machine.ClearWarnings();
            return any;
        };
        const auto near = [](const Vector& a, const Vector& b) {
            const bool ok = std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f;
            if (!ok)
                std::printf("      at %g %g %g, not %g %g %g\n", double(a.x), double(a.y), double(a.z), double(b.x), double(b.y), double(b.z));
            return ok;
        };
        // A function of a door, with what it is given and what comes back
        const auto call = [&]<typename R = bool>(ScriptObject& o, const char16_t* function, const auto&... values) -> R {
            const ScriptFunction& f = *machine.FindFunction(o, name(function));
            std::byte block[64] = {}, result[64] = {};
            size_t i = 0;
            (std::memcpy(block + f.parameters[i++]->offset, &values, sizeof(values)), ...);
            machine.Call(o, f, block, f.result ? result : nullptr);
            return *reinterpret_cast<R*>(result);
        };

        // The world: a player's person, a door ten along whose handle is 100 away from its hinge, and the graph of the level
        ScriptObject &info = actor(u"Engine.WorldInfo"), &player = actor(u"Engine.PlayerController"), &person = actor(u"SHGame.SHPawn"), &door = actor(u"SHGame.Door"), &graph = make(u"Engine.Sequence");
        state.levels.push_back({ nullptr, { &info } });
        state.playing = state.audible = true, state.scene = 1;
        yes(info, u"bBegunPlay") = yes(graph, u"bEnabled") = true, in(info, u"ControllerList") = &player, in(player, u"Pawn") = &person;
        at(door, u"Location") = { 10, 0, 0 }, at(door, u"DirNormal") = { 0, 1, 0 }, at(door, u"DirCenter") = { 0, 0, 1 };

        ScriptObject &mesh = make(u"Engine.SkeletalMeshComponent"), &skin = make(u"Engine.SkeletalMesh"), &tree = make(u"Engine.AnimNodeBlendBase"), &moves = make(u"Engine.AnimNodeBlendList"), &set = make(u"Engine.AnimSet");
        state.skeletons[&skin].bones = { name(u"root"), name(u"Door") }, state.skeletons[&skin].parents = { 0, 0 };
        in(door, u"SkeletalMeshComponent") = &mesh, in(mesh, u"SkeletalMesh") = &skin, in(mesh, u"Animations") = &tree, in(mesh, u"Owner") = &door;
        Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 10, 0, 0 });
        for (const Vector& bone : { Vector{}, Vector{ 0, 0, 7 } })
        {
            const Members one = more(mesh, u"SpaceBases");
            one.Get<std::array<float, 4>>(u"Rotation") = { 0, 0, 0, 1 }, one.Get<Vector>(u"Translation") = bone, one.Get<float>(u"Scale") = 1;
        }
        const auto point = [&](const char16_t* called, const Vector& where) -> ScriptObject& {
            ScriptObject& socket = make(u"Engine.SkeletalMeshSocket");
            named(socket, u"SocketName") = name(called), named(socket, u"BoneName") = name(u"Door"), at(socket, u"RelativeLocation") = where;
            return socket;
        };
        ScriptObject &handle = point(u"DoorHandleFront", { 0, 100, 0 }), &middle = point(u"DoorSocketCenter", { 0, 50, 3 }), &icon = point(u"DoorIcon", { 9, 20, 9 });
        put(skin, u"Sockets", { nullptr, &handle, &middle }), put(mesh, u"AnimSets", { &set });
        more(set, u"LinkupCache");
        named(moves, u"NodeName") = named(door, u"NodeName") = name(u"DoorAnimNode");
        put(mesh, u"AnimTickArray", { &tree, &moves });
        ResizeArray(ElementOf(machine, moves, u"TargetWeight"), list(moves, u"TargetWeight"), 14);
        std::vector<ScriptObject*> nodes, films;
        for (int32_t i = 0; i < 14; i++)
        {
            ScriptObject &node = make(u"Engine.AnimNodeSequence"), &film = make(u"Engine.AnimSequence");
            const std::string number = std::to_string(i);
            const std::u16string called = u"move" + std::u16string(number.begin(), number.end());
            named(film, u"SequenceName") = named(node, u"AnimSeqName") = name(called.c_str());
            real(film, u"SequenceLength") = float(2 + i), whole(film, u"NumFrames") = 20, in(film, u"Outer") = &set, in(node, u"SkelComponent") = &mesh, yes(node, u"bPlaying") = true, whole(node, u"NodeInitTag") = -1;
            more(moves, u"Children").Get<ScriptObject*>(u"Anim") = &node;
            more_of(set, u"Sequences") = &film;
            nodes.push_back(&node), films.push_back(&film);
        }
        const auto shown = [&] { return whole(moves, u"ActiveChildIndex"); };

        // Its events
        const auto event = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& e = make(kind);
            yes(e, u"bEnabled") = true, in(e, u"ParentSequence") = &graph;
            more(e, u"OutputLinks"), more(e, u"OutputLinks");
            return e;
        };
        ScriptObject &opens = event(u"SHGame.SeqEvent_Door_Open"), &closes = event(u"SHGame.SeqEvent_Door_Close"), &locks = event(u"SHGame.SeqEvent_Door_Lock"), &unlocks = event(u"SHGame.SeqEvent_Door_Unlock"), &checks = event(u"SHGame.SeqEvent_Door_Check"),
                     &peeks = event(u"SHGame.SeqEvent_Door_Peek"), &once = event(u"SHGame.SeqEvent_Door_Open"), &off = event(u"SHGame.SeqEvent_Door_Open"), &last = event(u"SHGame.SeqEvent_Door_Open");
        whole(once, u"MaxTriggerCount") = whole(once, u"TriggerCount") = 1, yes(off, u"bEnabled") = false;
        put(door, u"GeneratedEvents", { &opens, &closes, nullptr, &locks, &unlocks, &checks, &peeks, &once, &off, &last });
        const auto times = [&](ScriptObject& e) { return whole(e, u"TriggerCount"); };
        const auto fired = [&](ScriptObject& e, int32_t i) { return Steps::Output(machine, e, i).Get<bool>(u"bHasImpulse"); };

        // The step
        const auto step = [&](int32_t input, ScriptObject* target, uint8_t kind = 0, bool silent = false) {
            ScriptObject& op = make(u"SHGame.SeqAct_Door");
            for (int32_t i = 0; i < 5; i++)
                more(op, u"InputLinks").Get<bool>(u"bHasImpulse") = i == input;
            put(op, u"Targets", { nullptr, &person, target }), byte(op, u"OpenType") = kind, yes(op, u"Silent") = silent;
            ActivateSceneStep(machine, state, op, 0x82BFDFA0);
        };
        ScriptObject& use = make(u"SHGame.SHInteraction");
        in(use, u"m_Instigator") = &person, in(door, u"m_CurrInteraction") = &use;
        uint8_t &wing = byte(door, u"WingState"), &lock = byte(door, u"LockState");
        enum : uint8_t { kMin, kMax, kClosed, kAjar };
        wing = kClosed, lock = 1, real(door, u"AutocloseTimeout") = 4;

        step(0, &door);
        Expect(wing == kMin && yes(door, u"OpenToMin") && yes(door, u"UsedByPlayer") && shown() == 4 && real(door, u"AutocloseTimer") == 0.0f, "a door opens to one side");
        Expect(times(opens) == 1 && times(last) == 1 && times(once) == 1 && times(off) == 0 && in(opens, u"Originator") == &door && in(opens, u"Instigator") == &person && fired(opens, 0) && !fired(opens, 1), "and tells the graph of its level, but not what may not happen again or is off");
        ScriptArray& next = list(graph, u"ActiveSequenceOps");
        Expect(next.count == 2 && reinterpret_cast<ScriptObject**>(next.data)[1] == &opens && reinterpret_cast<ScriptObject**>(next.data)[0] == &last, "in the order in which they are listed");
        warned();
        step(0, &door, 1);
        Expect(wing == kMin && shown() == 4 && !warned(), "an open door does not open");
        next.count = 0;
        const auto done = [&] {
            for (ScriptObject* e : { &opens, &closes, &locks, &unlocks, &checks, &peeks, &last })
                yes(*e, u"bActive") = false;
            next.count = 0;
        };
        done();
        step(1, &door);
        Expect(wing == kClosed && shown() == 12 && times(closes) == 1, "it closes from that side");
        step(1, &door);
        Expect(times(closes) == 1, "a closed door does not close");
        done(), yes(door, u"Autoclose") = true, in(door, u"m_CurrInteraction") = nullptr;
        step(0, &door, 1);
        Expect(wing == kMax && !yes(door, u"OpenToMin") && shown() == 5 && real(door, u"AutocloseTimer") == 4.0f && !in(opens, u"Instigator"), "to the other side, and closes by itself later");
        done(), wing = kAjar;
        step(1, &door);
        Expect(wing == kClosed && shown() == 13, "also from there, and when it is ajar");
        done(), wing = 7;
        step(1, &door);
        Expect(wing == 7 && times(closes) == 2, "nothing else closes");
        wing = kClosed;

        // Locks, and what is heard
        const auto cue = [&](const char16_t* where) -> ScriptObject& {
            ScriptObject& c = make(u"Engine.SoundCue");
            in(c, u"FirstNode") = &c;
            return *(in(door, where) = &c);
        };
        ScriptObject &clack = cue(u"SoundLock"), &click = cue(u"SoundUnlock"), &snap = cue(u"SoundLatch"), &thud = cue(u"SoundClose"), &rattle = cue(u"SoundRelease");
        done(), step(2, &door);
        ScriptObject* const sound = in(door, u"AudioComponent");
        Expect(lock == 0 && times(locks) == 1 && sound && in(*sound, u"SoundCue") == &clack && yes(*sound, u"bWasPlaying") && yes(*sound, u"bAutoDestroy") && yes(*sound, u"bUseOwnerLocation") && !yes(*sound, u"bAutoPlay") && yes(*sound, u"bAttached") && whole(clack, u"CurrentPlayCount") == 1,
            "a door is locked, which is heard");
        Expect(sound && near(at(*sound, u"Location"), { 10, 50, 10 }) && Field<ScriptDelegate>(machine, *sound, u"__OnAudioFinished__Delegate").object == &door && state.sounds.size() == 1, "in its middle");
        step(2, &door);
        Expect(times(locks) == 1, "only once");
        done(), warned();
        step(0, &door);
        Expect(warned() && wing == kMin && times(opens) == 2, "a locked door opens without its events, with a remark");
        step(3, &door);
        Expect(lock == 0 && times(unlocks) == 0, "an open door is not unlocked");
        wing = kClosed, put(skin, u"Sockets", { &handle });
        step(3, &door);
        Expect(lock == 1 && times(unlocks) == 1 && in(door, u"AudioComponent") == sound && in(*sound, u"SoundCue") == &click && whole(clack, u"CurrentPlayCount") == 0 && near(at(*sound, u"Location"), { 10, 0, 0 }) && sound->pending_kill,
            "unlocked with the same sound component, at the door itself when it has no middle; a sound that is cut off is given up, but goes on, as in the original");
        done(), step(2, &door, 0, true);
        Expect(lock == 0 && in(*sound, u"SoundCue") == &click, "silently");
        step(4, &door), step(3, nullptr);
        Expect(lock == 0, "other inputs and no door");
        done();
        Expect(call(door, u"Unlock", true) && !call(door, u"Unlock", true) && call(door, u"Lock", false) && !call(door, u"Lock", false), "scripts are told whether that worked");

        // Without what moves it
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
        const auto opens_with_remark = [&] {
            done(), wing = kClosed, lock = 1, warned();
            step(0, &door);
            return warned() && wing == kMin;
        };
        in(door, u"SkeletalMeshComponent") = nullptr;
        const bool no_mesh = opens_with_remark();
        in(door, u"SkeletalMeshComponent") = &mesh, in(mesh, u"Animations") = nullptr;
        const bool no_tree = opens_with_remark();
        in(mesh, u"Animations") = &tree, named(moves, u"NodeName") = name(u"Other");
        const bool no_node = opens_with_remark();
        named(moves, u"NodeName") = {}, named(tree, u"NodeName") = name(u"DoorAnimNode");
        const bool no_list = opens_with_remark();
        named(tree, u"NodeName") = {}, named(moves, u"NodeName") = name(u"DoorAnimNode");
        list(mesh, u"AnimTickArray").count = 0;
        const bool not_begun = refused(opens_with_remark);
        list(mesh, u"AnimTickArray").count = 2;
        Expect(no_mesh && no_tree && no_node && no_list && not_begun, "a door that cannot move opens all the same, with a remark");

        // What scripts ask
        done(), wing = kMax, lock = 1;
        Expect(call(door, u"IsOpen") && !call(door, u"IsLocked"), "open");
        wing = kMin;
        const bool other_side = call(door, u"IsOpen");
        wing = kClosed, lock = 0;
        Expect(other_side && !call(door, u"IsOpen") && call(door, u"IsLocked"), "closed and locked");
        bool ways[8];
        for (int i = 0; i < 8; i++)
            yes(door, u"AllowUnlock") = i & 1, lock = i >> 1 & 1, yes(door, u"AllowOpen") = i & 4, ways[i] = call(door, u"IsImpassable");
        wing = kMin, yes(door, u"AllowOpen") = false, lock = 1;
        Expect(ways[0] && ways[1] && ways[2] && ways[3] && ways[4] && !ways[5] && !ways[6] && !ways[7] && !call(door, u"IsImpassable"), "whether there is no way through");
        yes(door, u"UsedByPlayer") = true, yes(door, u"PlayerInteracted") = false;
        const bool used = call(door, u"WasUsedByPlayer") && !call(door, u"WasSeenByPlayer");
        yes(door, u"UsedByPlayer") = false, yes(door, u"PlayerInteracted") = true;
        Expect(used && !call(door, u"WasUsedByPlayer") && call(door, u"WasSeenByPlayer"), "what the player has done with it");
        Expect(call(door, u"Check") && yes(door, u"WasChecked") && times(checks) == 1, "a door is tried");
        ScriptObject* const nobody = nullptr;
        at(person, u"Location") = { 10, -300, 0 };
        const bool from_behind = call(door, u"ShouldOpenToMin", &person);
        yes(door, u"OpenToMin") = true;
        const uint8_t a = call.operator()<uint8_t>(door, u"GetCloseDefinition", &person), b = call.operator()<uint8_t>(door, u"GetCloseDefinition", nobody);
        yes(door, u"OpenToMin") = false;
        const uint8_t c = call.operator()<uint8_t>(door, u"GetCloseDefinition", &person), d = call.operator()<uint8_t>(door, u"GetCloseDefinition", nobody);
        Expect(from_behind && !call(door, u"ShouldOpenToMin", nobody) && a == 4 && b == 1 && c == 2 && d == 3, "it opens away from somebody");
        wing = kClosed, lock = 0;
        const bool locked_one = call(door, u"Peek");
        lock = 1, in(door, u"m_CurrInteraction") = &use;
        Expect(!locked_one && call(door, u"Peek") && wing == kAjar && times(peeks) == 1 && yes(door, u"OpenToMin") && !call(door, u"Peek"), "somebody looks through");

        // What the player could do
        const auto may = [&](std::initializer_list<const char16_t*> what) {
            for (const char16_t* flag : { u"AllowCheck", u"AllowPeek", u"AllowOpen", u"AllowClose", u"AllowLock", u"AllowUnlock", u"WasChecked", u"UsedByPlayer" })
                yes(door, flag) = false;
            for (const char16_t* flag : what)
                yes(door, flag) = true;
            return call(door, u"CanInteract");
        };
        wing = kClosed, lock = 1;
        const bool busy = may({});
        in(door, u"m_CurrInteraction") = nullptr;
        Expect(busy && !may({}) && may({ u"AllowCheck" }) && !may({ u"AllowCheck", u"WasChecked" }) && may({ u"AllowPeek" }) && may({ u"AllowOpen" }) && !may({ u"AllowClose", u"UsedByPlayer" }) && may({ u"AllowLock" }) && !may({ u"AllowUnlock" }), "with a closed door");
        lock = 0;
        Expect(!may({ u"AllowPeek", u"AllowOpen", u"AllowLock", u"AllowClose", u"UsedByPlayer" }) && may({ u"AllowUnlock" }), "with a locked one");
        wing = kAjar, lock = 1, at(person, u"Location") = { 10, 900, 0 };
        Expect(may({ u"AllowOpen" }) && !may({ u"AllowClose" }) && !may({ u"AllowLock" }), "with one that is ajar");
        // Its handle is 100 away, so somebody has to be within 141 of the hinge, in front of it and on the side to which it opens
        const auto from = [&](const Vector& where) { return at(person, u"Location") = where, may({}); };
        yes(door, u"OpenToMin") = false;
        Expect(from({ 60, -50, 0 }) && !from({ -40, -50, 0 }) && !from({ 60, 50, 0 }) && !from({ 210, -200, 0 }) && !from({ 60, -50, 101 }) && from({ 60, -50, 99 }), "how near one has to be");
        yes(door, u"OpenToMin") = true;
        Expect(!from({ 60, -50, 0 }) && from({ -40, -50, 0 }), "on the other side");
        wing = kMin;
        Expect(!may({}) && may({ u"AllowClose" }) && !(at(person, u"Location") = { 10, 900, 0 }, may({ u"AllowClose" })) && may({ u"AllowClose", u"UsedByPlayer" }) && !may({ u"AllowLock", u"AllowUnlock", u"AllowOpen", u"AllowPeek" }), "with an open one");
        put(skin, u"Sockets", {}), at(person, u"Location") = { -40, -50, 0 };
        const bool no_handle = may({ u"AllowClose" });
        put(skin, u"Sockets", { &handle, &middle });
        Expect(!no_handle, "without a handle");
        at(handle, u"RelativeLocation") = { 0, 0, 100 }, wing = kAjar, yes(door, u"OpenToMin") = false; // in a door that lies on its side
        const bool too_far = from({ 60, -50, 0 });
        Field<Matrix>(machine, mesh, u"LocalToWorld").m[2][0] = 1;
        Expect(!too_far && from({ 60, -50, 0 }), "a handle at another height");
        Field<Matrix>(machine, mesh, u"LocalToWorld").m[2][0] = 0, at(handle, u"RelativeLocation") = { 0, 100, 0 }, wing = kMin, yes(door, u"OpenToMin") = true;

        // Looking through it
        ScriptObject& squeak = make(u"SHGame.SfxDoorSqueakEffect");
        Inside(machine, squeak, u"HighSpeedDefinition").Get<float>(u"MaxSpeed") = 6, in(door, u"SoundEffectDoorPeek") = &squeak;
        warned();
        call(door, u"StartPeeking"), call(door, u"StopPeeking");
        Expect(machine.Warnings().size() == 2 && !yes(door, u"IsPeeking") && byte(squeak, u"DesiredState") == 0, "not every door may be looked through");
        warned(), yes(door, u"AllowPeek") = true, yes(door, u"OpenToMin") = true, in(*nodes[0], u"AnimSeq") = nullptr, real(door, u"AnimationProgress") = 0.7f;
        call(door, u"StartPeeking");
        Expect(yes(door, u"IsPeeking") && byte(squeak, u"DesiredState") == 3 && real(squeak, u"CurrentSpeed") == 6 && real(squeak, u"DesiredSpeed") == 0 && shown() == 0 && in(*nodes[0], u"AnimSeq") == films[0] && !yes(*nodes[0], u"bPlaying"), "it begins to be");
        real(door, u"TimeNotifyPlayDoorLatch") = 0.5f, real(door, u"TimeNotifyPlayDoorClose") = 0.25f, real(*nodes[0], u"PreviousTime") = 9;
        yes(door, u"PeekingForward") = true;
        call(door, u"SetAnimationProgress", 0.0f, true, false);
        const bool stays = !yes(door, u"PeekingForward");
        call(door, u"SetAnimationProgress", 0.2f, false, false);
        const bool waits = stays && real(door, u"LastAnimTime") == 0.0f;
        call(door, u"SetAnimationProgress", 0.2f, true, false);
        Expect(waits && call.operator()<float>(door, u"GetAnimationProgress") == 0.2f && real(door, u"LastAnimTime") == 0.4f && real(*nodes[0], u"CurrentTime") == 0.4f && real(*nodes[0], u"PreviousTime") == 9 && real(squeak, u"DesiredSpeed") == 0.4f && yes(door, u"PeekingForward") &&
                   !in(door, u"AudioComponentLatch"), "a little");
        call(door, u"SetAnimationProgress", 0.5f, true, false);
        ScriptObject* const latch = in(door, u"AudioComponentLatch");
        Expect(latch && in(*latch, u"SoundCue") == &snap && real(door, u"LastAnimTime") == 1.0f, "past the latch, which is heard");
        call(door, u"SetAnimationProgress", 0.2f, true, false);
        Expect(!in(door, u"AudioComponentClose") && !yes(door, u"PeekingForward"), "back");
        real(door, u"TimeNotifyPlayDoorClose") = 0.7f, call(door, u"SetAnimationProgress", 0.15f, true, false);
        Expect(!in(door, u"AudioComponentClose"), "it falls shut only as it passes that point");
        real(door, u"TimeNotifyPlayDoorClose") = 0.25f;
        call(door, u"SetAnimationProgress", 0.0f, true, false);
        ScriptObject* const falls = in(door, u"AudioComponentClose");
        Expect(falls && in(*falls, u"SoundCue") == &thud && whole(rattle, u"CurrentPlayCount") == 0, "until it falls shut");
        yes(door, u"IsPeeking") = false, real(squeak, u"DesiredSpeed") = 5, real(door, u"LastAnimTime") = 1.0f, whole(thud, u"CurrentPlayCount") = 0, yes(*falls, u"bWasPlaying") = false;
        call(door, u"SetAnimationProgress", 0.0f, true, false);
        Expect(whole(thud, u"CurrentPlayCount") == 0 && real(squeak, u"DesiredSpeed") == 5, "nobody hears that when it is not looked through");
        yes(door, u"IsPeeking") = true, byte(squeak, u"CurrentState") = 3, real(squeak, u"StopTimeInterval") = 0.1f;
        call(door, u"StopPeeking");
        const uint8_t slowly = byte(squeak, u"DesiredState");
        real(squeak, u"StopTimeInterval") = 0;
        call(door, u"StopPeeking");
        const uint8_t at_once = byte(squeak, u"DesiredState");
        byte(squeak, u"CurrentState") = 2, byte(squeak, u"DesiredState") = 9;
        call(door, u"StopPeeking");
        Expect(slowly == 2 && at_once == 1 && byte(squeak, u"DesiredState") == 9 && !yes(door, u"IsPeeking"), "and that ends");

        // What squeaks, frame by frame: fast from 2 to 6, slowly from 0.5 to 2
        ScriptObject& engine = make(u"Engine.GameEngine");
        state.engine = &engine, yes(engine, u"bUseSound") = true;
        const auto speeds = [&](const char16_t* which, float least, float most) {
            const Members d = Inside(machine, squeak, which);
            d.Get<float>(u"MinSpeed") = least, d.Get<float>(u"MaxSpeed") = most, d.Get<float>(u"MinPitch") = 1, d.Get<float>(u"maxPitch") = 3, d.Get<float>(u"MinVolume") = 0, d.Get<float>(u"MaxVolume") = 1;
        };
        speeds(u"HighSpeedDefinition", 2, 6), speeds(u"LowSpeedDefinition", 0.5f, 2);
        in(squeak, u"HighSpeedSoundCue") = &snap, in(squeak, u"LowSpeedSoundCue") = &thud, in(squeak, u"Owner") = &door, real(squeak, u"ReverseDirPitch") = 0.5f;
        const auto frame = [&](float speed, uint8_t wanted, float seconds = 0.25f) {
            real(squeak, u"DesiredSpeed") = speed, byte(squeak, u"DesiredState") = wanted;
            TickDoor(machine, state, door, seconds);
        };
        const auto heard = [&](ScriptObject* sound) { return sound && yes(*sound, u"bWasPlaying") && !yes(*sound, u"bFinished"); };
        yes(door, u"IsPeeking") = yes(door, u"Autoclose") = false, byte(squeak, u"CurrentState") = 1;
        frame(4, 3);
        ScriptObject *const high = in(squeak, u"HighSpeedSound"), *const low = in(squeak, u"LowSpeedSound");
        Expect(high && low && heard(high) && !heard(low) && in(*high, u"SoundCue") == &snap && yes(*low, u"bAllowSpatialization") && real(*high, u"PitchMultiplier") == 2 && real(*high, u"VolumeMultiplier") == 0.5f && real(squeak, u"CurrentSpeed") == 4 && byte(squeak, u"CurrentState") == 3, "a door that is moved fast squeaks");
        frame(-1.25f, 3);
        Expect(!heard(high) && heard(low) && real(*low, u"PitchMultiplier") == 1 && real(*low, u"VolumeMultiplier") == 0.5f, "otherwise when it moves slowly, and lower when it goes back");
        frame(9, 3);
        Expect(heard(high) && real(*high, u"PitchMultiplier") == 3 && !heard(low), "never higher than that");
        yes(door, u"IsPeeking") = true, frame(3, 3), yes(door, u"IsPeeking") = false;
        Expect(real(squeak, u"CurrentSpeed") == 3 && real(squeak, u"DesiredSpeed") == 0, "whoever looks through it says how fast it moves each time");
        real(squeak, u"StopTimeInterval") = 0.4f, frame(3, 2);
        const bool goes_on = heard(high) && byte(squeak, u"CurrentState") == 2 && real(squeak, u"StopTimer") == 0.4f;
        frame(3, 2);
        const bool still = byte(squeak, u"CurrentState") == 2;
        frame(3, 2);
        Expect(goes_on && still && byte(squeak, u"CurrentState") == 1 && byte(squeak, u"DesiredState") == 1 && real(squeak, u"StopTimer") == 0 && real(*high, u"FadeOutStopTime") == 0.1f, "it fades a moment after nobody moves it");
        yes(*high, u"bWasPlaying") = yes(*low, u"bWasPlaying") = true, yes(*high, u"bFinished") = yes(*low, u"bFinished") = false;
        frame(0, 1);
        const bool kept = in(squeak, u"HighSpeedSound") == high;
        yes(*low, u"bFinished") = true, frame(0, 1);
        Expect(kept && !in(squeak, u"HighSpeedSound") && !in(squeak, u"LowSpeedSound") && !yes(*high, u"bAttached"), "and what made the sounds goes when one is over");
        yes(engine, u"bUseSound") = false, warned(), frame(4, 3);
        Expect(!in(squeak, u"HighSpeedSound") && warned(), "without sounds it is silent");
        frame(4, 1);
        Expect(byte(squeak, u"CurrentState") == 1 && real(squeak, u"CurrentSpeed") == 0, "and at once, if asked");

        // It closes when nobody is there
        ScriptObject& stranger = actor(u"SHGame.SHPawn");
        in(info, u"PawnList") = &person, in(person, u"NextPawn") = &stranger, whole(person, u"Health") = whole(stranger, u"Health") = 100;
        at(person, u"Location") = at(stranger, u"Location") = { 10, 500, 0 };
        real(door, u"AutoCloseDist") = 100, real(door, u"AutocloseTimeout") = 4;
        const auto closes_now = [&](float left = 0.1f) {
            done(), wing = kMax, yes(door, u"OpenToMin") = false, yes(door, u"Autoclose") = true, real(door, u"AutocloseTimer") = left, whole(moves, u"ActiveChildIndex") = 1;
            frame(0, 1);
            return wing == kClosed && shown() == 13;
        };
        Expect(!closes_now(1) && real(door, u"AutocloseTimer") == 0.75f && closes_now() && real(door, u"AutocloseTimer") == 4, "a door closes by itself after a while");
        at(person, u"Location") = { 10, 60, 60 };
        const bool with_player = closes_now() || real(door, u"AutocloseTimer") != 4;
        at(person, u"Location") = { 10, 500, 0 }, at(stranger, u"Location") = { 10, 60, 60 };
        const bool with_stranger = closes_now();
        whole(stranger, u"Health") = 0;
        const bool with_dead = closes_now();
        whole(stranger, u"Health") = 1, at(stranger, u"Location") = { 10, 5000, 0 }, real(door, u"AutoCloseDist") = -1;
        const bool anywhere = closes_now();
        real(door, u"AutoCloseDist") = 100;
        Expect(!with_player && !with_stranger && with_dead && !anywhere, "but not on somebody who lives");
        in(player, u"Pawn") = nullptr;
        const bool alone = closes_now();
        in(player, u"Pawn") = &person;
        Expect(!alone && real(door, u"AutocloseTimer") == 0.1f, "nor without a player");
        yes(door, u"Autoclose") = false, wing = kMin, frame(0, 1);
        Expect(wing == kMin && IsDoorOpen(machine, door), "nor one that stays open");
        in(info, u"PawnList") = nullptr, state.engine = nullptr;

        in(door, u"SoundEffectDoorPeek") = nullptr, yes(door, u"IsPeeking") = true;
        Expect(refused([&] { TickDoor(machine, state, door, 0.1f); }), "nor is its frame without what squeaks");
        Expect(refused([&] { call(door, u"SetAnimationProgress", 0.1f, true, false); }) && refused([&] { call(door, u"StartPeeking"); }) && refused([&] { call(door, u"StopPeeking"); }), "a door that is looked through without its sound is not written, and says so");
        yes(door, u"IsPeeking") = false;

        // Saved and loaded
        ScriptObject &data = make(u"SHGame.DoorSaveData"), &other = actor(u"SHGame.Door");
        may({ u"AllowCheck", u"AllowOpen", u"AllowLock", u"UsedByPlayer" }), yes(door, u"OpenToMin") = true, wing = kMin, lock = 1;
        call(door, u"Save", &data);
        Expect(yes(data, u"AllowCheck") && !yes(data, u"AllowPeek") && yes(data, u"AllowOpen") && !yes(data, u"AllowClose") && yes(data, u"AllowLock") && !yes(data, u"AllowUnlock") && yes(data, u"UsedByPlayer") && yes(data, u"OpenToMin") && byte(data, u"WingState") == kMin && byte(data, u"LockState") == 1, "what is saved of a door");
        warned(), call(other, u"Load", &data);
        Expect(warned() && yes(other, u"AllowLock") && yes(other, u"UsedByPlayer") && !yes(other, u"AllowPeek") && byte(other, u"LockState") == 1, "and comes back");
        const auto loaded = [&](uint8_t state_of_wing, bool to_min) {
            byte(data, u"WingState") = state_of_wing, yes(data, u"OpenToMin") = to_min;
            for (ScriptObject* node : nodes)
                yes(*node, u"bPlaying") = true, real(*node, u"CurrentTime") = 0;
            whole(moves, u"ActiveChildIndex") = 1;
            call(door, u"Load", &data);
            const int32_t which = shown();
            return which == 1 ? 1 : std::fabs(real(*nodes[size_t(which)], u"CurrentTime") - float(2 + which)) < 0.01f && !yes(*nodes[size_t(which)], u"bPlaying") ? which : -1;
        };
        Expect(loaded(kMin, true) == 4 && loaded(kMax, false) == 5 && loaded(kClosed, true) == 8 && loaded(kClosed, false) == 9 && loaded(kAjar, true) == 1, "in the place where it was");
        named(*nodes[8], u"AnimSeqName") = name(u"lost"), in(*nodes[8], u"AnimSeq") = nullptr;
        Expect(loaded(kClosed, true) == 1, "or where it is, without that animation");

        // On the map
        ScriptObject &game = actor(u"SHGame.SHGameInfo"), &maps = make(u"SHGame.SHMapWorker"), &mark = make(u"SHGame.SHMapComponent_Door"), &empty = make(u"SHGame.DoorSaveData");
        in(info, u"Game") = &game, in(game, u"MapWorker") = &maps, in(mark, u"Owner") = in(mark, u"Outer") = &door, yes(mark, u"bAttached") = true;
        Inside(machine, mark, u"ComponentID").Get<int32_t>(u"A") = 5;
        std::vector<ScriptObject*> pictures;
        for (int i = 0; i < 5; i++)
        {
            const Members one = more(mark, u"Resources");
            pictures.push_back(&make(u"SHGame.DoorSaveData")), one.Get<ScriptObject*>(u"Resource") = pictures.back(), one.Get<float>(u"Rotation") = float(i);
        }
        Field<Rotator>(machine, door, u"Rotation").yaw = 16384;
        const auto entry = [&] {
            EnterMap(machine, state, mark);
            const Members marks = Inside(machine, maps, u"Components");
            return marks.InList(u"Infos", 0);
        };
        const auto picture = [&] {
            const ScriptObject* what = entry().Get<ScriptObject*>(u"Resource");
            return int(std::find(pictures.begin(), pictures.end(), what) - pictures.begin());
        };
        wing = kClosed, lock = 1;
        may({});
        const int no_way = picture();
        Expect(no_way == 4 && std::fabs(entry().Get<float>(u"Rotation") - 184.0f) < 0.01f, "no way through, turned as the door is");
        wing = kMin;
        const int open_and_useless = picture();
        may({ u"AllowClose", u"UsedByPlayer" });
        const int open = picture();
        wing = kClosed;
        may({ u"AllowOpen", u"UsedByPlayer" });
        const int shut = picture();
        may({ u"AllowOpen" });
        const int unknown = picture();
        yes(mark, u"bShowEvenNotUsedByPlayer") = true;
        const int even_so = picture();
        lock = 0;
        may({ u"AllowUnlock" });
        const int locked = picture();
        may({ u"AllowLock" }), lock = 1;
        const int blocked = picture();
        Expect(open_and_useless == 0 && open == 2 && shut == 1 && unknown == 0 && even_so == 0 && locked == 3 && blocked == 4, "the pictures of a door");
        Expect(near(entry().Get<Vector>(u"Location"), { 10, 50, 10 }), "in its middle");
        put(skin, u"Sockets", { &icon, &middle });
        const bool beside = near(entry().Get<Vector>(u"Location"), { 10, 0, -20 });
        put(skin, u"Sockets", {}), whole(door, u"DoorBoneIndex") = 1;
        Expect(beside && near(entry().Get<Vector>(u"Location"), { 10, 0, 7 }), "beside it, or at its bone");
        in(mark, u"Owner") = &person, warned(), picture();
        const bool four = machine.Warnings().size() == 4;
        Expect(four && picture() == 0 && warned() && entry().Get<float>(u"Rotation") == 0.0f && near(entry().Get<Vector>(u"Location"), at(person, u"Location")), "a mark for a door on something else");
        (void)empty;

        // What it lets somebody do who stands before it
        {
            ScriptObject &hands = make(u"Engine.Object"), &monster = actor(u"SHGame.SHPawn"), &game = *in(info, u"Game");
            state.transient = &hands, machine.ClearWarnings();
            for (int32_t i = 0; i < 4; i++)
            {
                const Members range = more(game, u"m_InteractionRangeDesc");
                range.Get<float>(u"m_1stDistXY") = range.Get<float>(u"m_2ndDistXY") = i == 3 ? 150.0f : 1.0f, range.Get<float>(u"m_1stDefAngle") = range.Get<float>(u"m_2ndDefAngle") = 90, range.Get<float>(u"m_MaxDistZ") = 200;
            }
            ScriptObject &front = point(u"DoorSocketFront", { 30, 50, 0 }), &back = point(u"DoorSocketBack", { -30, 50, 0 }), &peek = point(u"PeekCameraFront", { 5, 50, 60 });
            Field<Rotator>(machine, peek, u"RelativeRotation") = { 0, 16384, 0 };
            put(skin, u"Sockets", { &middle, &handle, &front, &back, &peek }), whole(door, u"DoorBoneIndex") = 1;
            in(door, u"m_CurrInteraction") = nullptr, in(door, u"m_MapComponent") = nullptr, at(door, u"DirNormal") = { 1, 0, 0 }, Field<Rotator>(machine, door, u"Rotation") = {};
            at(person, u"Location") = { -60, 50, 10 }, in(info, u"PawnList") = &person, in(person, u"NextPawn") = &monster, at(monster, u"Location") = { 2000, 0, 0 }, real(door, u"MonsterTooCloseForClosing") = 120;
            const auto offers = [&] {
                std::vector<ScriptObject*> found;
                OffersOf(machine, state, door, person, found);
                return found;
            };
            const auto only = [&](uint8_t what) {
                const auto all = offers();
                return all.size() == 1 && byte(*all[0], u"m_ID") == what;
            };
            const auto starts = [&](ScriptObject& offer) { return InList(machine, *in(offer, u"m_ExecDesc"), u"m_Points", list(*in(offer, u"m_ExecDesc"), u"m_Points"), 0); };

            wing = kClosed, lock = 1, may({ u"AllowOpen", u"AllowClose", u"AllowLock", u"AllowUnlock" }), yes(door, u"m_IsEnabled") = false;
            const bool off_now = offers().empty();
            yes(door, u"m_IsEnabled") = true;
            const auto shut_now = offers();
            Expect(off_now && shut_now.size() == 2 && byte(*shut_now[0], u"m_ID") == 10 && byte(*shut_now[1], u"m_ID") == 12 && in(*shut_now[0], u"m_Target") == &door && in(*shut_now[0], u"m_Instigator") == &person && named(*shut_now[0], u"m_Hint") == name(u"Open"), "a closed door can be opened, or locked");
            const Members first = starts(*shut_now[0]);
            ScriptObject& how = *in(*shut_now[0], u"m_Data");
            Expect(near(first.Get<Vector>(u"Position"), { 40, 50, 7 }) && near(first.Get<Vector>(u"Direction"), { 1, 0, 0 }) && byte(how, u"DoorOpenType") == 2 && near(at(how, u"CameraPosition"), { 15, 50, 67 }) && std::abs(Field<Rotator>(machine, how, u"CameraRotation").yaw - 16384) < 2, "from where one stands before it, with a place to look from");
            Expect(near(reinterpret_cast<Vector*>(list(*shut_now[0], u"m_TargetPoints").data)[0], { 10, 50, 10 }), "one takes it in its middle");
            at(person, u"Location") = { 80, 50, 10 }, Field<Rotator>(machine, person, u"Rotation") = { 0, 32768, 0 };
            const auto other_side = offers();
            Expect(other_side.size() == 2 && near(starts(*other_side[0]).Get<Vector>(u"Position"), { -20, 50, 7 }) && near(starts(*other_side[0]).Get<Vector>(u"Direction"), { -1, 0, 0 }) && byte(*in(*other_side[0], u"m_Data"), u"DoorOpenType") == 1 && near(at(*in(*other_side[0], u"m_Data"), u"CameraPosition"), {}), "the same from the other side");
            Field<Rotator>(machine, person, u"Rotation") = {};
            const bool turned_away = offers().empty();
            at(person, u"Location") = { -600, 50, 10 };
            const bool far_off = offers().empty();
            at(person, u"Location") = { -60, 50, 10 }, lock = 2;
            const bool broken = offers().empty();
            lock = 1, in(door, u"m_CurrInteraction") = &use;
            Expect(turned_away && far_off && broken && offers().empty(), "not if one looks away or is far off, if its lock is broken or if somebody uses it"), in(door, u"m_CurrInteraction") = nullptr;

            lock = 0, may({ u"AllowOpen" });
            const bool tries = only(8);
            may({ u"AllowOpen", u"UsedByPlayer" });
            const bool known = only(26);
            may({ u"AllowUnlock" });
            Expect(tries && known && only(13), "a locked one can be tried, and unlocked");
            wing = kAjar, lock = 1, may({ u"AllowOpen", u"AllowLock" });
            const auto ajar = offers();
            const bool both = ajar.size() == 2 && byte(*ajar[0], u"m_ID") == 10 && byte(*ajar[1], u"m_ID") == 11 && byte(*in(*ajar[0], u"m_Data"), u"DoorOpenType") == 2 && byte(*in(*ajar[1], u"m_Data"), u"DoorOpenType") == 1;
            may({});
            Expect(both && only(11), "one that is ajar can be opened or closed");

            // An open one, from near its handle
            wing = kMin, may({ u"AllowClose", u"OpenToMin" }), at(person, u"Location").y = -20, Field<Rotator>(machine, person, u"Rotation") = { 0, 8192, 0 };
            const auto open_now = offers();
            at(monster, u"Location") = { 10, 100, 0 };
            const auto crowded = offers();
            real(door, u"MonsterTooCloseForClosing") = -1, at(monster, u"Location").x = 2000;
            const auto anywhere = offers();
            Expect(open_now.size() == 1 && byte(*open_now[0], u"m_ID") == 11 && byte(*open_now[0], u"m_Type") == 0 && crowded.size() == 1 && byte(*crowded[0], u"m_Type") == 2 && anywhere.size() == 1 && byte(*anywhere[0], u"m_Type") == 2, "an open one can be closed, in another way if somebody is close to it, or anywhere");
            at(person, u"Location").y = 50;
            Expect(offers().empty(), "but only from near its handle"), Field<Rotator>(machine, person, u"Rotation") = {};

            // On the map
            ScriptObject& seen = make(u"SHGame.SHMapComponent_Door");
            in(door, u"m_MapComponent") = &seen, yes(door, u"m_IsEnabled") = false, offers();
            const bool not_yet = !yes(seen, u"bIsExplored");
            yes(door, u"m_IsEnabled") = true, offers();
            Expect(not_yet && yes(seen, u"bIsExplored"), "who stands there knows of it on the map");

            // Whether it could ever be used so
            const auto ever = [&](std::initializer_list<uint8_t> ways) {
                uint32_t which = 0, wanted = 0;
                for (uint8_t i = 0; i < 27; i++)
                    which |= uint32_t(MayOffer(machine, door, i, &person)) << i;
                for (const uint8_t way : ways)
                    wanted |= 1u << way;
                return which == wanted;
            };
            may({}), wing = kClosed, lock = 1;
            const bool closed_one = ever({ 8, 9, 10 });
            lock = 0;
            const bool never_used = ever({ 8, 10, 13 });
            yes(door, u"UsedByPlayer") = true;
            const bool locked_one = ever({ 8, 13 });
            wing = kMax, lock = 1;
            const bool open_one = ever({ 11, 12 });
            lock = 2;
            Expect(closed_one && never_used && locked_one && open_one && ever({}), "each state of a door has its ways to use it");
        }
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}

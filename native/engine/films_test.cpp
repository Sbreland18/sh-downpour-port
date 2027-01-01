// Films at work, on a small package made here (no game data): their course, what their tracks do to actors, and who is told. The
// comparison with the original is native/parity/script_test.cpp.

#include "animations.h"
#include "films.h"
#include "sounds.h"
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
}

int main()
{
    constexpr uint64_t kChanged = 0x100; // of a parameter: the caller gets it back
    Maker m;
    Builder build{ m };
    const int32_t root = m.Add("Class", "Object", 0);
    const auto element = [&](const char* kind, const std::string& name, int32_t detail) {
        const int32_t object = m.Add(kind, name, root);
        Bytes& b = m.Data(object);
        b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0);
        if (detail || std::strcmp(kind, "ByteProperty") == 0)
            b.U32(uint32_t(detail));
        return object;
    };
    const auto structure = [&](const char* name, std::vector<Member> members) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    const int32_t objects = element("ObjectProperty", "Objects_Element", root);
    const auto one = [&](const char* name) { return Member{ name, "ObjectProperty", 0, root }; };
    const auto list = [&](const char* name, int32_t of = 0) { return Member{ name, "ArrayProperty", 0, of ? of : objects }; };
    const auto flag = [](const char* name) { return Member{ name, "BoolProperty" }; };
    const auto whole = [](const char* name) { return Member{ name, "IntProperty" }; };
    const auto real = [](const char* name) { return Member{ name, "FloatProperty" }; };
    const auto text = [](const char* name) { return Member{ name, "StrProperty" }; };
    const auto named = [](const char* name) { return Member{ name, "NameProperty" }; };
    const auto byte = [](const char* name) { return Member{ name, "ByteProperty" }; };
    const auto list_of = [&](const char* name, std::vector<Member> members) { return element("StructProperty", std::string(name) + "_Element", structure(name, std::move(members))); };
    const int32_t vector = structure("Vector", { real("X"), real("Y"), real("Z") });
    const auto place = [&](const char* name) { return Member{ name, "StructProperty", 0, vector }; };

    struct Function
    {
        const char* name;
        std::vector<Member> parameters;
        bool native = false, answers = false;
        int32_t calls = 0; // a function that gets its parameter
    };
    const auto add = [&](const char* name, int32_t parent, std::vector<Member> variables = {}, std::vector<Function> functions = {}, int32_t object = 0) {
        if (!object)
            object = m.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> all;
        int32_t last = 0;
        for (Function& f : functions)
        {
            for (Member& p : f.parameters)
                p.flags |= kParameter;
            if (f.answers)
                f.parameters.push_back({ "ReturnValue", "BoolProperty", kParameter | kResult });
            const int32_t calls = f.calls ? last : 0;
            last = build.Add(object, f.name, 0, kDefined | (f.native ? kNative : 0), f.parameters, [&](Code& c, const std::vector<Member>& v) {
                if (calls)
                    c.Variable(Op::FinalFunction, calls).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters);
                c.Do(Op::Return).Do(f.answers ? Op::False : Op::Nothing);
            }).object;
            all.push_back({ f.name, last });
        }
        const Builder::Class c = build.AddClass(name, parent, variables, all, 0, "None", object);
        m.PutName(m.Data(c.defaults), "None");
        return c.object;
    };

    const int32_t pair = structure("Vector2D", { real("X"), real("Y") });
    const int32_t rotator = structure("Rotator", { whole("Pitch"), whole("Yaw"), whole("Roll") }), color = structure("Color", { byte("B"), byte("G"), byte("R"), byte("A") });
    const int32_t row = structure("Plane", { real("X"), real("Y"), real("Z"), real("W") });
    const int32_t matrix = structure("Matrix", { { "XPlane", "StructProperty", 0, row }, { "YPlane", "StructProperty", 0, row }, { "ZPlane", "StructProperty", 0, row }, { "WPlane", "StructProperty", 0, row } });
    const auto turn = [&](const char* name) { return Member{ name, "StructProperty", 0, rotator }; };
    const auto structured = [&](const char* name, int32_t of) { return Member{ name, "StructProperty", 0, of }; };

    add("Object", 0, { one("Outer"), one("Class"), named("Name"), structured("ObjectFlags", structure("QWord", { whole("A"), whole("B") })) }, {}, root);
    const int32_t part = add("SequenceObject", root, { one("ParentSequence"), text("ObjComment"), whole("ObjInstanceVersion"), flag("bOutputObjCommentToScreen") }, { { "GetObjClassVersion", { { "ReturnValue", "IntProperty", kResult } }, true } });
    const int32_t follow = list_of("SeqOpOutputInputLink", { one("LinkedOp"), whole("InputLinkIdx") });
    const int32_t inputs = list_of("SeqOpInputLink", { text("LinkDesc"), flag("bHasImpulse"), flag("bDisabled"), whole("QueuedActivations"), one("LinkedOp"), real("ActivateDelay") });
    const int32_t outputs = list_of("SeqOpOutputLink", { list("Links", follow), text("LinkDesc"), flag("bHasImpulse"), flag("bDisabled"), one("LinkedOp"), real("ActivateDelay") });
    const int32_t variables = list_of("SeqVarLink", { one("ExpectedType"), list("LinkedVariables"), text("LinkDesc"), named("LinkVar"), named("PropertyName"), flag("bAllowAnyType"), flag("bModifiesLinkedObject") });
    const int32_t events = list_of("SeqEventLink", { list("LinkedEvents"), text("LinkDesc") });
    const int32_t op = add("SequenceOp", part,
        { flag("bActive"), flag("bLatentExecution"), flag("bAutoActivateOutputLinks"), whole("ActivateCount"), whole("PlayerIndex"), byte("GamepadID"), list("InputLinks", inputs), list("OutputLinks", outputs), list("VariableLinks", variables), list("EventLinks", events) },
        { { "Activated", {} }, { "Deactivated", {} } });
    const int32_t later = list_of("ActivateOp", { one("ActivatorOp"), one("Op"), whole("InputIdx"), real("RemainingDelay") });
    const int32_t numbers = element("IntProperty", "Ints_Element", 0);
    const int32_t queued = list_of("QueuedActivationInfo", { one("ActivatedEvent"), one("InOriginator"), one("InInstigator"), list("ActivateIndices", numbers), flag("bPushTop") });
    add("Sequence", op, { flag("bEnabled"), list("SequenceObjects"), list("NestedSequences"), list("ActiveSequenceOps"), list("UnregisteredEvents"), list("DelayedActivatedOps", later), list("QueuedActivations", queued) });
    const int32_t variable = add("SequenceVariable", part, { named("VarName") });
    add("SeqVar_Object", variable, { one("ObjValue") }), add("SeqVar_External", variable), add("SeqVar_Named", variable, { named("FindVarName") });
    add("InterpData", variable, { real("InterpLength"), list("InterpGroups") });
    const int32_t action = add("SequenceAction", op, { named("HandlerName"), flag("bCallHandler"), list("Targets") });
    const int32_t latent = add("SeqAct_Latent", action, { list("LatentActors"), flag("bAborted") });
    add("SeqAct_Interp", latent,
        { real("PlayRate"), real("Position"), real("ForceStartPosition"), flag("bIsPlaying"), flag("bPaused"), flag("bLooping"), flag("bRewindOnPlay"), flag("bNoResetOnRewind"), flag("bRewindIfAlreadyPlaying"), flag("bReversePlayback"),
            flag("bInterpForPathBuilding"), flag("bForceStartPos"), flag("bClientSideOnly"), flag("bSkipUpdateIfNotVisible"), flag("bShouldShowGore"), flag("bSyncToAudioTrack"), one("InterpData"), list("GroupInst"), one("ReplicatedActorClass"),
            one("ReplicatedActor"), whole("PreferredSplitScreenNum"), list("CameraCuts", list_of("CameraCutInfo", { place("Location"), real("TimeStamp") })), real("TerminationTime"), one("SyncAudioComp"), real("PrevPlaybackTime") });

    // Groups, tracks and their instances.
    const int32_t group = add("InterpGroup", root, { list("InterpTracks"), list("GroupAnimSets"), named("GroupName"), flag("bIsFolder") });
    add("InterpGroupDirector", group), add("InterpGroupAI", group);
    const int32_t group_instance = add("InterpGroupInst", root, { one("Group"), one("GroupActor"), list("TrackInst") });
    add("InterpGroupInstDirector", group_instance), add("InterpGroupInstAI", group_instance);
    const int32_t track = add("InterpTrack", root, { one("TrackInstClass"), byte("ActiveCondition"), flag("bDisableTrack"), flag("bIsAnimControlTrack"), flag("bIsRecording") });
    const std::vector<Member> when{ flag("bFireEventsWhenForwards"), flag("bFireEventsWhenBackwards"), flag("bFireEventsWhenJumpingForwards") };
    const auto with = [](std::vector<Member> a, const std::vector<Member>& b) { return a.insert(a.end(), b.begin(), b.end()), a; };
    const int32_t vector_point = list_of("VectorPoint", { real("InVal"), place("OutVal"), place("ArriveTangent"), place("LeaveTangent"), byte("InterpMode") });
    const int32_t real_point = list_of("FloatPoint", { real("InVal"), real("OutVal"), real("ArriveTangent"), real("LeaveTangent"), byte("InterpMode") });
    const int32_t vector_curve = structure("VectorCurve", { list("Points", vector_point), byte("InterpMethod") }), real_curve = structure("FloatCurve", { list("Points", real_point), byte("InterpMethod") });
    const int32_t lookup = structure("LookupCurve", { list("Points", list_of("LookupPoint", { named("GroupName"), real("Time") })) });
    add("InterpTrackMove", track, { structured("PosTrack", vector_curve), structured("EulerTrack", vector_curve), structured("LookupTrack", lookup), flag("bUseQuatInterpolation"), byte("MoveFrame"), byte("RotMode"), named("LookAtGroupName") });
    add("InterpTrackEvent", track, with(when, { list("EventTrack", list_of("EventKey", { real("Time"), named("EventName") })) }));
    add("InterpTrackVisibility", track, with(when, { list("VisibilityTrack", list_of("VisibilityKey", { real("Time"), byte("Action"), byte("ActiveCondition") })) }));
    add("InterpTrackFloatProp", track, { structured("FloatTrack", real_curve), named("PropertyName") });
    add("InterpTrackVectorProp", track, { structured("VectorTrack", vector_curve), named("PropertyName") }), add("InterpTrackColorProp", track, { structured("VectorTrack", vector_curve), named("PropertyName") });
    add("InterpTrackBoolProp", track, { list("BoolTrack", list_of("BoolKey", { real("Time"), flag("Value") })), named("PropertyName") });
    add("InterpTrackDirector", track, { list("CutTrack", list_of("CutKey", { real("Time"), real("TransitionTime"), named("TargetCamGroup") })), flag("bSimulateCameraCutsOnClients") }), add("InterpTrackSound", track, { list("Sounds", list_of("SoundTrackKey", { real("Time"), real("Volume"), real("Pitch"), one("Sound") })), structured("VectorTrack", vector_curve), flag("bPlayOnReverse"), flag("bContinueSoundOnMatineeEnd"), flag("bSuppressSubtitles") }), add("InterpTrackAudioMaster", track, { structured("VectorTrack", vector_curve) });
    add("InterpTrackFade", track, { structured("FloatTrack", real_curve), flag("bPersistFade"), whole("FadeColor") }), add("InterpTrackSlomo", track, { structured("FloatTrack", real_curve) }), add("InterpTrackColorScale", track, { structured("VectorTrack", vector_curve) });
    const int32_t instance = add("InterpTrackInst", root), of_property = add("InterpTrackInstProperty", instance, { one("PropertyUpdateCallback"), one("PropertyOuterObjectInst") });
    add("InterpTrackInstMove", instance, { structured("InitialTM", matrix), structured("InitialQuat", row) });
    add("InterpTrackInstEvent", instance, { real("LastUpdatePosition") }), add("InterpTrackInstVisibility", instance, { byte("Action"), real("LastUpdatePosition") }), add("InterpTrackInstFloatProp", of_property);
    add("InterpTrackInstSound", instance, { real("LastUpdatePosition"), one("PlayAudioComp") }), add("InterpTrackInstDirector", instance, { one("OldViewTarget") }), add("InterpTrackInstFade", instance), add("InterpTrackInstColorScale", instance), add("InterpTrackInstSlomo", instance, { real("OldTimeDilation") });

    add("InterpTrackAnimControl", track, { structured("FloatTrack", real_curve), named("SlotName"), flag("bEnableRootMotion"),
        list("AnimSeqs", list_of("AnimControlTrackKey", { real("StartTime"), named("AnimSeqName"), real("AnimStartOffset"), real("AnimEndOffset"), real("AnimPlayRate"), flag("bLooping"), flag("bReverse") })) });
    add("InterpTrackInstAnimControl", instance, { real("LastUpdatePosition") });

    // Animations.
    const auto number = [&](const char* name) { return structured(name, structure((std::string(name) + "_QWord").c_str(), { whole("A"), whole("B") })); };
    const int32_t notify = add("AnimNotify", root);
    add("AnimNotify_Sound", notify, { one("SoundCue"), flag("bFollowActor"), flag("bIgnoreIfActorHidden"), named("BoneName"), real("PercentToPlay"), real("VolumeMultiplier"), real("PitchMultiplier") }), add("AnimNotify_Script", notify);
    add("AnimNotify_PlayParticleEffect", notify, { one("PSTemplate"), flag("bSkipIfOwnerIsHidden") });
    add("AnimMetaData_SkelControl", root);
    add("AnimSequence", root, { named("SequenceName"), real("SequenceLength"), whole("NumFrames"), flag("bIsAdditive"), list("MetaData"), list("Notifies", list_of("AnimNotifyEvent", { real("Time"), one("Notify"), real("Duration") })) });
    add("AnimSet", root, { list("Sequences"), list("LinkupCache", list_of("AnimSetMeshLinkup", { number("SkelMeshLinkupRUID") })) });
    add("SkeletalMesh", root, { number("SkelMeshRUID") });
    std::vector<Member> of_mesh{ one("Owner"), one("SkeletalMesh"), one("Animations"), list("AnimTickArray"), list("AnimSets"), list("TemporarySavedAnimSets"), byte("RootMotionMode"), whole("TickTag"), structured("LocalToWorld", matrix) };
    for (const char* name : { "bAnimTreeInitialised", "bAlwaysUseInstanceWeights", "bDisableWarningWhenAnimNotFound", "HiddenGame" })
        of_mesh.push_back(flag(name));
    const Function plays_effect{ "PlayParticleEffect", { one("Notify") }, true, true };
    add("SkeletalMeshComponent", root, of_mesh, { plays_effect });
    const int32_t node = add("AnimNode", root, { one("SkelComponent"), named("NodeName"), list("CachedBoneAtoms"), byte("CachedNumDesiredBones"), real("NodeTotalWeight") });
    std::vector<Member> of_sequence{ named("AnimSeqName"), one("AnimSeq"), whole("AnimLinkupIndex"), real("Rate"), real("CurrentTime"), real("PreviousTime"), real("NotifyWeightThreshold"), { "RootBoneOption", "ByteProperty", 0, 0, 0, 3 } };
    for (const char* name : { "bLooping", "bNoNotifies", "bIsIssuingNotifies" })
        of_sequence.push_back(flag(name));
    add("AnimNodeSequenceBlendBase", add("AnimNodeSequence", node, of_sequence));
    add("AnimNodeSlot", node, { list("Children", list_of("AnimBlendChild", { one("Anim"), real("Weight"), flag("bMirrorSkeleton") })) });

    // Sounds.
    add("SoundCue", root, { one("FirstNode"), whole("MaxConcurrentPlayCount"), whole("CurrentPlayCount") });
    std::vector<Member> of_sounds{ one("Owner"), whole("Scene"), one("SoundCue"), one("CueFirstNode"), one("LastOwner"), one("CurrentNotifyBufferFinishedHook"), named("TemplateName"), list("InstanceParameters"), list("WaveInstances"), list("SoundNodeData"),
        place("ComponentLocation"), structured("LastUpdateTime", structure("Double", { whole("A"), whole("B") })), { "__OnAudioFinished__Delegate", "DelegateProperty" } };
    for (const char* name : { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "bUseOwnerLocation", "bAutoPlay", "bAutoDestroy", "bStopWhenOwnerDestroyed", "bWasPlaying", "bFinished", "bWasOccluded", "bIsUISound", "bAllowSpatialization" })
        of_sounds.push_back(flag(name));
    for (const char* name : { "PlaybackTime", "LastOcclusionCheckTime", "OcclusionCheckInterval", "FadeInStartTime", "FadeInStopTime", "FadeInTargetVolume", "FadeOutStartTime", "FadeOutStopTime", "FadeOutTargetVolume", "AdjustVolumeStartTime",
             "AdjustVolumeStopTime", "AdjustVolumeTargetVolume", "CurrAdjustVolumeTargetVolume", "SourceInteriorVolume", "SourceInteriorLPF", "CurrentInteriorVolume", "CurrentInteriorLPF", "VolumeMultiplier", "PitchMultiplier", "SubtitlePriority" })
        of_sounds.push_back(real(name));
    add("AudioComponent", root, of_sounds);

    // Actors.
    add("HeightFogComponent", root, { flag("bAttached"), flag("bNeedsReattach"), flag("bNeedsUpdateTransform"), one("Owner"), whole("Scene"), named("TemplateName"), real("Height"), real("Density"), structured("LightColor", color), flag("bEnabled") });
    const std::vector<Function> hears{ { "InterpolationStarted", { one("Film"), one("Group") } }, { "InterpolationChanged", { one("Film") }, false, false }, { "InterpolationFinished", { one("Film") } }, { "ForceNetRelevant", {} }, { "BeginAnimControl", { one("Group") } },
        { "FinishAnimControl", { one("Group") } }, { "Attach", { one("Other") } }, { "Detach", { one("Other") } }, { "ActorEnteredVolume", { one("Other") } }, { "ActorLeavingVolume", { one("Other") } }, { "PhysicsVolumeChange", { one("NewVolume") } },
        { "PreBeginPlay", {} }, { "PostBeginPlay", {} }, { "SetInitialState", {} },
        { "SetAnimPosition", { named("Slot"), whole("Channel"), named("Sequence"), real("Position"), flag("bNotifies"), flag("bLoops"), flag("bRoot") }, true } };
    std::vector<Member> own{ one("Owner"), one("Base"), one("BaseSkelComponent"), one("CollisionComponent"), one("PhysicsVolume"), one("PendingTouch"), one("WorldInfo"), one("Instigator"), named("Tag"), named("BaseBoneName"), list("Attached"), list("Components", element("ComponentProperty", "Components_Element", root)), list("AllComponents"),
        list("Touching"), list("Children"), list("GeneratedEvents"), list("LatentActions"), place("Location"), place("RelativeLocation"), place("Velocity"), place("AngularVelocity"), place("Acceleration"), place("DrawScale3D"), place("PrePivot"), turn("Rotation"), turn("RelativeRotation"), turn("RotationRate"),
        byte("Physics"), byte("RemoteRole"), byte("Role"), byte("CollisionType"), real("DrawScale"), real("CreationTime"), real("LastRenderTime"), real("Glow"), place("Way"), flag("bOpen"), structured("Tint", vector) };
    for (const char* name : { "bStatic", "bHidden", "bDeleteMe", "bNoDelete", "bTicked", "bNetDirty", "bMovable", "bCollideComplex", "bWorldGeometry", "bHardAttach", "bIgnoreBaseRotation", "bCollideActors", "bCollideWorld", "bCollideWhenPlacing", "bBlockActors", "bNoEncroachCheck",
             "bCollideAsEncroacher", "bIgnoreEncroachers", "bShouldBaseAtStartup", "bTearOff", "bPendingDelete", "bForceAllowKismetModification", "bIsMoving", "bTickIsDisabled", "bShadowParented", "bAlwaysEncroachCheck", "bForceNetUpdate" })
        own.push_back(flag(name));
    const int32_t actor = add("Actor", root, own, hears);
    add("WorldInfo", actor, { one("ControllerList"), one("PawnList"), one("GRI"), real("TimeSeconds"), real("TimeDilation"), byte("NetMode"), flag("bBegunPlay") });
    add("MatineeActor", actor, { one("InterpAction"), real("Position") }, { { "Update", {} } });
    add("GameReplicationInfo", actor, {}, { { "ShouldShowGore", {}, false, true } });
    const int32_t settings = structure("PostProcessSettings", { flag("bOverride_EnableDOF"), flag("bEnableDOF"), flag("bOverride_DOF_FocusDistance"), flag("bOverride_AllowAmbientOcclusion"), flag("bAllowAmbientOcclusion"), flag("bOverride_RimShader_Color"), real("DOF_FocusDistance"), place("RimShader_Color") });
    add("CameraActor", actor, { real("FOVAngle"), real("AspectRatio"), one("DrawFrustum"), structured("CamOverridePostProcess", settings) }, { { "GetActorEyesViewPoint", { { "At", "StructProperty", kChanged, vector }, { "To", "StructProperty", kChanged, rotator } }, true } });
    const int32_t controller = add("Controller", actor, { one("NextController"), flag("bIsPlayer"), one("Pawn") });
    add("PlayerController", controller, { one("Player"), one("PlayerCamera"), real("Told") }, { { "ClientSetCameraFade", { flag("bOn"), whole("Color"), structured("Alpha", pair), real("Time") }, true } });
    add("Camera", actor, { real("FadeAmount"), real("FadeTimeRemaining"), whole("FadeColor"), place("ColorScale"), flag("bEnableFading"), flag("bEnableColorScaling"), flag("bEnableColorScaleInterp") }), add("LocalPlayer", root, { one("Actor") }), add("Engine", root, { list("GamePlayers"), flag("bUseSound") });
    add("Pawn", actor, { one("Controller"), one("Mesh"), list("SlotNodes") });
    const int32_t with_mesh = add("SkeletalMeshActor", actor, { one("SkeletalMeshComponent"), list("InterpGroupList") }, { { "MAT_BeginAnimControl", { one("Group") }, true }, { "MAT_FinishAnimControl", { one("Group") }, true }, plays_effect });
    add("SkeletalMeshActorMAT", with_mesh, { list("SlotNodes") },
        { { "MAT_SetAnimPosition", { named("Slot"), whole("Channel"), named("Sequence"), real("Position"), flag("bNotifies"), flag("bLoops"), flag("bRoot") }, true } });
    add("Level", root, {});

    std::string error;
    auto package = Package::Parse(m.Finish(), error);
    ScriptProgram program;
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    // The game's own player and cameras
    {
        Maker g;
        Builder own_build{ g };
        const int32_t anything = g.Import("Core", "Object"), of_player = g.Import("Engine", "PlayerController"), of_camera = g.Import("Engine", "Camera"), of_view = g.Import("Engine", "CameraActor");
        const auto shape = [&](const char* name, std::vector<Member> members) {
            const int32_t object = g.Add("ScriptStruct", name, 0), first = own_build.Variables(object, members, 0);
            Code none{ g, {} };
            own_build.Begin(object, false, first, &none);
            g.Data(object).U32(0), g.PutName(g.Data(object), "None");
            return object;
        };
        const auto a = [&](const char* name) { return Member{ name, "ObjectProperty", 0, anything }; };
        const auto make_class = [&](const char* name, int32_t parent, std::vector<Member> variables, std::vector<std::pair<const char*, std::vector<Member>>> functions = {}) {
            const int32_t object = g.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> all;
            for (auto& [function, parameters] : functions)
                all.push_back({ function, own_build.Add(object, function, 0, kDefined | kNative, parameters, nullptr).object });
            const Builder::Class c = own_build.AddClass(name, parent, variables, all, 0, "None", object);
            g.PutName(g.Data(c.defaults), "None");
        };
        const int32_t turns = shape("Rotator", { whole("Pitch"), whole("Yaw"), whole("Roll") }), spot = shape("Vector", { real("X"), real("Y"), real("Z") }), target = shape("TViewTarget", { a("Target") });
        const int32_t blend = shape("CameraBlend", { real("Weight"), real("TargetWeight"), real("BlendTime2Go"), real("BlendExponent"), a("CameraActor"), byte("BlendType"), real("HoldTime"), flag("bCinematicMode") });
        const int32_t blends = g.Add("StructProperty", "CameraActors_Element", 0);
        Bytes& b = g.Data(blends);
        b.U32(0), g.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0), b.U32(uint32_t(blend));
        make_class("SHPlayerController", of_player, { flag("bCinematicMode"), flag("bClientSimulatingViewTarget"), a("ControllingDirTrackInst"), whole("Directed") }, { { "NotifyDirectorControl", { { "bNow", "BoolProperty", kParameter } } } });
        make_class("SHPlayerCamera", of_camera, { { "ViewTarget", "StructProperty", 0, target }, { "CameraActors", "ArrayProperty", 0, blends }, a("PCOwner"), a("ActiveCameraMode"), flag("bViewRotationCut"), { "ViewRotationCut", "StructProperty", 0, turns } });
        std::vector<Member> times{ real("BlendOutTimeFromPlayerCamera"), real("BlendOutExponent"), real("BlendInTimeToPlayerCamera"), real("BlendInExponent"), real("HoldTime"), byte("BlendOutType"), byte("BlendInType"), flag("bUseBlendOutType"), flag("bUseBlendInType"),
            flag("bResetPlayerCamera"), flag("bSetCameraActorAnglesToPlayerCamera"), real("ResetPlayerCameraVerAngle"), real("ResetPlayerCameraHorAngle") };
        for (const char* part : { "AudioComponent_TurnLeft", "AudioComponent_TurnRight", "AudioComponent_TurnUp", "AudioComponent_TurnDown", "AudioComponent_ZoomIn", "AudioComponent_ZoomOut" })
            times.push_back(a(part));
        make_class("SHCameraActor", of_view, times);
        make_class("CameraModeOrbit", g.Import("Engine", "Actor"), { real("AngleUpLimit"), real("AngleDownLimit") });
        (void)spot;
        auto game = Package::Parse(g.Finish(), error);
        if (!game || !program.Add(u"SHGame", std::move(*game), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    // And its node that comes from one sequence to the next slowly
    {
        Maker g;
        Builder own_build{ g };
        const int32_t anything = g.Import("Core", "Object");
        const auto make_class = [&](const char* name, int32_t parent, std::vector<Member> variables) {
            const Builder::Class c = own_build.AddClass(name, parent, variables, {}, 0, "None", g.Add("Class", name, 0));
            g.PutName(g.Data(c.defaults), "None");
        };
        std::vector<Member> of_node{ { "OldAnimSeq", "ObjectProperty", 0, anything }, whole("OldAnimLinkupIndex") };
        for (const char* name : { "bKeepOldAnimSequence", "bRemoveSeqOnCeaseRelevant", "bForceAnimEndNotify", "bExtractSpeedFromRootMotion", "bAdditiveSequence", "bUseBlendingQueue", "bKeepPreviousTime", "bIgnoreAnimSetsUpdate" })
            of_node.push_back(flag(name));
        for (const char* name : { "SwitchAnimBlendTime", "SwitchAnimBlendTime2Go", "AnimEndDeltaTime", "Speed" })
            of_node.push_back(real(name));
        TestPackage::Types types{ g, own_build, anything };
        of_node.push_back(types.List("CustomSequenceQueue", "StructProperty", types.Structure("CustomSequenceQueueItem", { real("CurrentTime"), real("PreviousTime") })));
        make_class("AnimNodeCustomSequence", g.Import("Engine", "AnimNodeSequence"), of_node);
        make_class("AnimMetaData_SetBlendOut", g.Import("Engine", "Object"), { real("BlendOutTime") });
        make_class("AnimNotifySpeedInfo", g.Import("Engine", "AnimNotify"), { real("Speed") });
        auto more_game = Package::Parse(g.Finish(), error);
        if (!more_game || !program.Add(u"OurGameAnim", std::move(*more_game), error))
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
        RegisterEngineFunctions(machine, state);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto kind = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto at = [&](ScriptObject& o) -> Vector& { return Field<Vector>(machine, o, u"Location"); };
        const auto turned = [&](ScriptObject& o) -> Rotator& { return Field<Rotator>(machine, o, u"Rotation"); };
        const auto class_of = [&](const char16_t* cls) { const DefinitionId id = program.Find(std::u16string(u"Engine.") + cls); return world.Refer(id.package, id.object); };
        int made = 0;
        ScriptObject* inside = nullptr;
        const auto make = [&](const char16_t* cls, ScriptObject* outer = nullptr) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(std::u16string(u"Engine.") + cls), u"thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Outer") = outer ? outer : inside;
            return o;
        };
        const auto put = [&]<typename T>(ScriptObject& o, const char16_t* n, T what) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        };
        const auto count = [&](ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n).count; };
        const auto link = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto more = [&](const Members& of, const char16_t* n) -> std::byte* {
            ScriptArray& a = of.Get<ScriptArray>(n);
            const ObjectVariable& e = *of.Type().by_name.at(name(n))->element;
            InsertInArray(e, a, a.count, 1);
            return a.data + size_t(a.count - 1) * e.element_size;
        };
        const auto refused = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        };
        const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };

        // The world.
        ScriptObject &level = make(u"Level"), &info = make(u"WorldInfo", &level), &gore = make(u"GameReplicationInfo", &level), &engine = make(u"Engine");
        inside = &level;
        Level first;
        first.object = &level, first.actors = { &info };
        state.levels.push_back(first);
        state.engine = &engine, state.current = &level, state.playing = true;
        in(info, u"PhysicsVolume") = &info;
        const auto actor_of = [&](const char16_t* cls, const Vector& where = {}) -> ScriptObject& {
            ScriptObject& o = make(cls);
            yes(o, u"bMovable") = true, kind(o, u"Physics") = 7, size(o, u"DrawScale") = 1.0f;
            Field<Vector>(machine, o, u"DrawScale3D") = { 1.0f, 1.0f, 1.0f };
            in(o, u"WorldInfo") = &info, at(o) = where;
            return o;
        };

        ScriptObject& main = make(u"Sequence");
        yes(main, u"bEnabled") = true;
        const auto tick = [&](float seconds) {
            size(info, u"TimeSeconds") += seconds;
            UpdateSequence(machine, state, main, seconds);
        };
        // A film of 2 seconds for some actors, and its data.
        struct Film
        {
            ScriptObject &film, &data;
        };
        const auto film_of = [&](std::vector<std::pair<const char16_t*, std::vector<ScriptObject*>>> groups) {
            ScriptObject &film = make(u"SeqAct_Interp", &main), &data = make(u"InterpData", &main);
            for (int i = 0; i < 5; i++)
                link(film, u"InputLinks");
            for (const char16_t* n : { u"Completed", u"Reversed", u"Bang" })
                link(film, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = n;
            put(main, u"SequenceObjects", &film), in(film, u"ParentSequence") = &main;
            size(film, u"PlayRate") = 1.0f, size(data, u"InterpLength") = 2.0f;
            yes(film, u"bLatentExecution") = true;
            const Members l = link(film, u"VariableLinks");
            l.Get<ScriptObject*>(u"ExpectedType") = class_of(u"InterpData"), l.Get<std::u16string>(u"LinkDesc") = u"Data";
            *reinterpret_cast<ScriptObject**>(more(l, u"LinkedVariables")) = &data;
            for (const auto& [title, actors] : groups)
            {
                ScriptObject& g = make(u"InterpGroup", &data);
                Field<ScriptName>(machine, g, u"GroupName") = name(title);
                put(data, u"InterpGroups", &g);
                const Members v = link(film, u"VariableLinks");
                v.Get<ScriptObject*>(u"ExpectedType") = class_of(u"SeqVar_Object"), v.Get<std::u16string>(u"LinkDesc") = title;
                for (ScriptObject* a : actors)
                {
                    ScriptObject& o = make(u"SeqVar_Object", &main);
                    in(o, u"ObjValue") = a;
                    *reinterpret_cast<ScriptObject**>(more(v, u"LinkedVariables")) = &o;
                }
            }
            return Film{ film, data };
        };
        const auto group_at = [&](const Film& f, int32_t i) -> ScriptObject& { return *Steps::At(Field<ScriptArray>(machine, f.data, u"InterpGroups"), i); };
        const auto track_of = [&](ScriptObject& g, const char16_t* cls, const char16_t* instance_class) -> ScriptObject& {
            ScriptObject& t = make(cls, &g);
            in(t, u"TrackInstClass") = class_of(instance_class);
            put(g, u"InterpTracks", &t);
            return t;
        };
        const auto key = [&](ScriptObject& t, const char16_t* curve, float time, const auto& value, uint8_t mode = 0) {
            const Members c = Inside(machine, t, curve);
            const Members p(machine, *c.Type().by_name.at(name(u"Points"))->element->structure, more(c, u"Points"));
            p.Get<float>(u"InVal") = time, p.Get<std::remove_cvref_t<decltype(value)>>(u"OutVal") = value, p.Get<uint8_t>(u"InterpMode") = mode;
        };
        const auto start = [&](const Film& f, int32_t input = 0) {
            Steps::Input(machine, f.film, input).Get<bool>(u"bHasImpulse") = true;
            const ScriptArray& active = Field<ScriptArray>(machine, main, u"ActiveSequenceOps");
            bool there = false;
            for (int32_t i = 0; i < active.count; i++)
                there = there || Steps::At(active, i) == &f.film;
            if (!there)
                put(main, u"ActiveSequenceOps", &f.film);
        };
        const auto position = [&](const Film& f) -> float& { return size(f.film, u"Position"); };
        const auto moves = [&](ScriptObject& a, float seconds) { PerformPhysics(machine, state, a, seconds); };
        const auto mover = [&](ScriptObject& g, uint8_t frame, const Vector& to, const Vector& angles) -> ScriptObject& {
            ScriptObject& t = track_of(g, u"InterpTrackMove", u"InterpTrackInstMove");
            kind(t, u"MoveFrame") = frame;
            key(t, u"PosTrack", 0.0f, Vector{}), key(t, u"PosTrack", 2.0f, to), key(t, u"EulerTrack", 0.0f, Vector{}), key(t, u"EulerTrack", 2.0f, angles);
            return t;
        };
        // Counts how often an output fired: it leads to a step that does nothing.
        const auto follower = [&](const Film& f, int32_t output) -> ScriptObject& {
            ScriptObject& o = make(u"SequenceAction", &main);
            link(o, u"InputLinks"), in(o, u"ParentSequence") = &main;
            put(main, u"SequenceObjects", &o);
            const Members from = Steps::Output(machine, f.film, output);
            const Members to(machine, *from.Type().by_name.at(name(u"Links"))->element->structure, more(from, u"Links"));
            to.Get<ScriptObject*>(u"LinkedOp") = &o;
            return o;
        };
        const auto fired = [&](ScriptObject& o) { return Field<int32_t>(machine, o, u"ActivateCount"); };

        // From its beginning to its end, with something that moves, and something else that stands on that.
        ScriptObject &lift = actor_of(u"Actor", { 10.0f, 0.0f, 0.0f }), &rider = actor_of(u"Actor", { 10.0f, 5.0f, 0.0f }), &nail = actor_of(u"Actor", { 13.0f, 0.0f, 0.0f });
        put(lift, u"Attached", &rider), put(lift, u"Attached", &nail);
        in(rider, u"Base") = in(nail, u"Base") = &lift, kind(rider, u"Physics") = 0;
        Field<Vector>(machine, rider, u"RelativeLocation") = { 0.0f, 5.0f, 0.0f }, Field<Vector>(machine, nail, u"RelativeLocation") = { 3.0f, 0.0f, 0.0f };
        const Film up = film_of({ { u"Lift", { &lift } } });
        mover(group_at(up, 0), 1, { 0.0f, 0.0f, 100.0f }, { 0.0f, 0.0f, 90.0f });
        ScriptObject &completed = follower(up, 0), &reversed = follower(up, 1);
        in(up.film, u"ReplicatedActorClass") = class_of(u"MatineeActor");
        start(up), tick(0.5f);
        ScriptObject* copy = in(up.film, u"ReplicatedActor");
        Expect(yes(up.film, u"bIsPlaying") && count(up.film, u"GroupInst") == 1 && count(lift, u"LatentActions") == 1 && copy && in(*copy, u"InterpAction") == &up.film, "a film starts, with an actor of its own for other machines");
        tick(0.5f), moves(lift, 0.5f);
        const bool first_place = near(at(lift).x, 10.0f) && position(up) > 0.4f && near(at(lift).z, position(up) * 50.0f);
        Expect(first_place && size(*copy, u"Position") == position(up) && near(float(turned(lift).yaw), position(up) * 8192.0f) && Field<Vector>(machine, lift, u"Velocity").z > 0.0f, "it moves and turns an actor along a track");
        Expect(near(at(nail).z, at(lift).z) && at(nail).y > 0.5f && turned(nail).yaw == turned(lift).yaw && at(rider).x < 9.5f && std::abs(turned(rider).yaw - turned(lift).yaw) < 4, "and with it what stands on it or is fixed to it");
        const float before = position(up);
        start(up, 3), tick(0.25f);
        const bool halted = position(up) == before && yes(up.film, u"bPaused");
        start(up, 3), tick(0.25f);
        Expect(halted && near(position(up), before + 0.25f), "a pause, and on again");
        start(up, 4), tick(0.1f);
        Expect(yes(up.film, u"bReversePlayback") && position(up) < before + 0.25f, "turned round");
        tick(3.0f), tick(0.1f), tick(0.1f);
        Expect(position(up) == 0.0f && fired(reversed) == 1 && fired(completed) == 0 && count(up.film, u"GroupInst") == 0 && count(lift, u"LatentActions") == 0 && !in(up.film, u"InterpData"), "back at its beginning it is over");
        moves(lift, 0.1f);
        const bool stops = !yes(lift, u"bIsMoving") && Field<Vector>(machine, lift, u"Velocity") == Vector{};
        start(up), tick(5.0f), tick(0.1f), tick(0.1f), tick(0.1f);
        Expect(stops && position(up) == 2.0f && fired(completed) == 1, "and also at its end");
        start(up, 1), tick(0.5f);
        const bool from_end = near(position(up), 1.5f);
        start(up, 2), tick(0.5f), tick(0.5f);
        Expect(from_end && near(position(up), 1.5f) && !yes(up.film, u"bIsPlaying"), "backwards, and stopped in the middle");
        yes(up.film, u"bRewindOnPlay") = yes(up.film, u"bNoResetOnRewind") = yes(up.film, u"bLooping") = true;
        start(up), tick(0.25f);
        const bool rewound = near(position(up), 0.25f);
        tick(2.0f);
        const bool again = near(position(up), 0.25f) && yes(up.film, u"bIsPlaying");
        start(up, 1), tick(0.5f);
        Expect(rewound && again && near(position(up), 1.75f), "round and round, both ways");
        start(up, 2), tick(0.1f), tick(0.1f);
        yes(up.film, u"bLooping") = yes(up.film, u"bRewindOnPlay") = false, yes(up.film, u"bForceStartPos") = true;
        size(up.film, u"ForceStartPosition") = 1.0f;
        start(up), tick(0.25f);
        Expect(near(position(up), 1.25f), "from a place in the middle");
        size(up.film, u"PlayRate") = 0.0f;
        yes(lift, u"bDeleteMe") = true;
        start(up, 2), tick(0.1f), tick(0.1f);
        yes(up.film, u"bClientSideOnly") = true, kind(info, u"NetMode") = 1;
        start(up), tick(0.1f);
        Expect(count(up.film, u"GroupInst") == 0, "a film for players only does not run on a server without any");
        kind(info, u"NetMode") = 0;

        // One that nobody sees waits.
        ScriptObject& lamp = actor_of(u"Actor");
        const Film unseen = film_of({ { u"Lamp", { &lamp } } });
        yes(unseen.film, u"bClientSideOnly") = yes(unseen.film, u"bSkipUpdateIfNotVisible") = true;
        size(lamp, u"LastRenderTime") = -100.0f;
        start(unseen), tick(0.1f), tick(0.1f);
        const bool waits = position(unseen) == 0.0f;
        size(lamp, u"LastRenderTime") = size(info, u"TimeSeconds");
        tick(0.1f);
        Expect(waits && near(position(unseen), 0.1f) && !in(unseen.film, u"ReplicatedActor"), "a film that nobody sees waits");
        start(unseen, 2), tick(0.1f), tick(0.1f);

        // Values: of the actor, inside a structure, of a component by its name, and of any component that has it.
        ScriptObject &fog = make(u"HeightFogComponent", &lamp), &camera = actor_of(u"CameraActor");
        Field<ScriptName>(machine, fog, u"TemplateName") = name(u"Fog0");
        put(lamp, u"Components", &fog);
        yes(fog, u"bAttached") = true, in(fog, u"Owner") = &lamp;
        put(lamp, u"AllComponents", &fog);
        at(lamp) = { 0.0f, 0.0f, 33.0f };
        const Film shine = film_of({ { u"Lamp", { &lamp } }, { u"Camera", { &camera } } });
        const auto value_track = [&](ScriptObject& g, const char16_t* cls, const char16_t* property) -> ScriptObject& {
            ScriptObject& t = track_of(g, cls, u"InterpTrackInstFloatProp");
            Field<ScriptName>(machine, t, u"PropertyName") = name(property);
            return t;
        };
        ScriptObject &lamp_group = group_at(shine, 0), &camera_group = group_at(shine, 1);
        ScriptObject &glow = value_track(lamp_group, u"InterpTrackFloatProp", u"Glow"), &density = value_track(lamp_group, u"InterpTrackFloatProp", u"Density");
        key(glow, u"FloatTrack", 0.0f, 0.0f, 1), key(glow, u"FloatTrack", 1.0f, 8.0f, 2), key(glow, u"FloatTrack", 1.5f, 2.0f);
        key(density, u"FloatTrack", 0.0f, 4.0f);
        ScriptObject &way = value_track(lamp_group, u"InterpTrackVectorProp", u"Way"), &tint = value_track(lamp_group, u"InterpTrackColorProp", u"Fog0.LightColor"), &open = value_track(lamp_group, u"InterpTrackBoolProp", u"bOpen");
        key(way, u"VectorTrack", 0.0f, Vector{ 1.0f, 2.0f, 3.0f }, 1), key(way, u"VectorTrack", 2.0f, Vector{ 3.0f, 6.0f, 9.0f });
        key(tint, u"VectorTrack", 0.0f, Vector{ 1.0f, 0.0f, 0.21952f });
        for (const auto& [time, value] : { std::pair{ 0.5f, true }, { 1.0f, false }, { 3.0f, true } })
        {
            const Members k = link(open, u"BoolTrack");
            k.Get<float>(u"Time") = time, k.Get<bool>(u"Value") = value;
        }
        key(value_track(lamp_group, u"InterpTrackFloatProp", u"NotThere"), u"FloatTrack", 0.0f, 1.0f), key(value_track(lamp_group, u"InterpTrackFloatProp", u"Tint.X"), u"FloatTrack", 0.0f, 6.0f), key(value_track(lamp_group, u"InterpTrackFloatProp", u"Gone.X"), u"FloatTrack", 0.0f, 6.0f);
        key(value_track(camera_group, u"InterpTrackFloatProp", u"CamOverridePostProcess.DOF_FocusDistance"), u"FloatTrack", 0.0f, 50.0f);
        value_track(camera_group, u"InterpTrackBoolProp", u"CamOverridePostProcess.bAllowAmbientOcclusion"), value_track(camera_group, u"InterpTrackVectorProp", u"CamOverridePostProcess.RimShader_Color");
        key(value_track(camera_group, u"InterpTrackFloatProp", u"FOVAngle"), u"FloatTrack", 0.0f, 65.0f);
        start(shine), tick(0.5f);
        const Members light = Inside(machine, fog, u"LightColor");
        Expect(size(lamp, u"Glow") == 4.0f && size(fog, u"Density") == 4.0f && Field<Vector>(machine, lamp, u"Tint").x == 6.0f && size(fog, u"Height") == 33.0f, "values along a curve, of an actor and of what belongs to it");
        Expect(light.Get<uint8_t>(u"R") == 255 && light.Get<uint8_t>(u"G") == 0 && std::abs(light.Get<uint8_t>(u"B") - 128) <= 1 && light.Get<uint8_t>(u"A") == 255, "and a colour");
        const Vector quarter = Field<Vector>(machine, lamp, u"Way");
        const bool opened = yes(lamp, u"bOpen");
        tick(0.75f);
        Expect(size(lamp, u"Glow") == 8.0f && opened && !yes(lamp, u"bOpen") && quarter.y == 2.0f * quarter.x && quarter.x > 1.0f && quarter.x < 1.5f, "one that stays until the next key, a switch, and a vector");
        tick(0.5f);
        const Members picture = Inside(machine, camera, u"CamOverridePostProcess");
        Expect(size(lamp, u"Glow") == 2.0f && picture.Get<bool>(u"bOverride_EnableDOF") && picture.Get<bool>(u"bEnableDOF") && picture.Get<bool>(u"bOverride_DOF_FocusDistance") && picture.Get<float>(u"DOF_FocusDistance") == 50.0f && size(camera, u"FOVAngle") == 65.0f, "a camera's settings, and that they count");
        Expect(picture.Get<bool>(u"bOverride_AllowAmbientOcclusion") && picture.Get<bool>(u"bOverride_RimShader_Color") && !picture.Get<bool>(u"bAllowAmbientOcclusion"), "those without a switch too");
        start(shine, 2), tick(0.1f), tick(0.1f);

        // Moments.
        ScriptObject& door = actor_of(u"Actor");
        const Film scene = film_of({ { u"Door", { &door } } });
        ScriptObject &bangs = track_of(group_at(scene, 0), u"InterpTrackEvent", u"InterpTrackInstEvent"), &shows = track_of(group_at(scene, 0), u"InterpTrackVisibility", u"InterpTrackInstVisibility");
        for (ScriptObject* t : { &bangs, &shows })
            yes(*t, u"bFireEventsWhenForwards") = yes(*t, u"bFireEventsWhenBackwards") = true;
        const auto moment = [&](float time, uint8_t action, uint8_t condition = 0) {
            const Members k = link(shows, u"VisibilityTrack");
            k.Get<float>(u"Time") = time, k.Get<uint8_t>(u"Action") = action, k.Get<uint8_t>(u"ActiveCondition") = condition;
        };
        for (const float time : { 0.0f, 1.0f, 2.0f })
        {
            const Members k = link(bangs, u"EventTrack");
            k.Get<float>(u"Time") = time, k.Get<ScriptName>(u"EventName") = name(time == 1.0f ? u"Nothing" : u"bang");
        }
        moment(0.0f, 0), moment(0.6f, 0, 2), moment(1.0f, 1), moment(1.5f, 2);
        ScriptObject& bang = follower(scene, 2);
        in(info, u"GRI") = &gore;
        start(scene), tick(0.25f);
        const bool hides = yes(door, u"bHidden") && yes(door, u"bNetDirty");
        tick(0.25f), tick(0.4f), tick(0.2f);
        const bool shown = !yes(door, u"bHidden") && fired(bang) == 1;
        tick(0.6f);
        const bool toggled = yes(door, u"bHidden");
        tick(0.5f), tick(0.1f);
        Expect(hides && shown && toggled && fired(bang) == 2, "a film hides, shows and toggles an actor, and sets off events by name");
        yes(door, u"bHidden") = false;
        start(scene, 1), tick(0.6f), tick(0.2f), tick(0.1f);
        const bool back = !yes(door, u"bHidden"); // showing and hiding only begins to look at the time
        tick(0.3f);
        Expect(back && yes(door, u"bHidden") && fired(bang) == 3, "and the other way round when it runs back");
        tick(2.0f), tick(0.1f), tick(0.1f);
        yes(bangs, u"bFireEventsWhenJumpingForwards") = yes(scene.film, u"bForceStartPos") = true;
        size(scene.film, u"ForceStartPosition") = 1.5f;
        const int32_t so_far = fired(bang);
        start(scene), tick(0.1f), tick(0.1f);
        Expect(fired(bang) == so_far + 1, "a jump counts for tracks that want that");
        kind(bangs, u"ActiveCondition") = 1, yes(shows, u"bDisableTrack") = true;
        start(scene, 2), tick(0.1f), tick(0.1f);
        start(scene), tick(0.6f), tick(0.1f);
        Expect(fired(bang) == so_far + 1, "tracks for those who want to see blood only");
        tick(0.1f), tick(0.1f);

        // A film finds its data and its actors through names, and through the links of the graph around it.
        ScriptObject &whole_level = make(u"Sequence"), &hidden_door = make(u"SeqVar_Object", &whole_level), &by_name = make(u"SeqVar_Named", &main), &outside = make(u"SeqVar_External", &main), &data_name = make(u"SeqVar_Named", &main);
        in(main, u"ParentSequence") = &whole_level;
        in(main, u"Outer") = &whole_level;
        yes(whole_level, u"bEnabled") = true;
        ScriptObject &here = actor_of(u"Actor"), &there = actor_of(u"Actor"), &there_variable = make(u"SeqVar_Object", &whole_level);
        in(hidden_door, u"ObjValue") = &here, in(there_variable, u"ObjValue") = &there;
        Field<ScriptName>(machine, hidden_door, u"VarName") = Field<ScriptName>(machine, by_name, u"FindVarName") = name(u"TheDoor");
        put(whole_level, u"SequenceObjects", &main), put(whole_level, u"SequenceObjects", &hidden_door), state.levels[0].graphs = { &whole_level };
        const Members way_out = link(main, u"VariableLinks");
        way_out.Get<ScriptName>(u"LinkVar") = Field<ScriptName>(machine, outside, u"Name");
        *reinterpret_cast<ScriptObject**>(more(way_out, u"LinkedVariables")) = &there_variable;
        const Film named_film = film_of({ { u"Doors", {} } });
        const Members doors = InList(machine, named_film.film, u"VariableLinks", Field<ScriptArray>(machine, named_film.film, u"VariableLinks"), 1), its_data = InList(machine, named_film.film, u"VariableLinks", Field<ScriptArray>(machine, named_film.film, u"VariableLinks"), 0);
        for (ScriptObject* v : { &by_name, &outside })
            *reinterpret_cast<ScriptObject**>(more(doors, u"LinkedVariables")) = v;
        const auto data_link = [&]() -> ScriptObject*& { return *reinterpret_cast<ScriptObject**>(its_data.Get<ScriptArray>(u"LinkedVariables").data); };
        data_link() = &data_name;
        put(whole_level, u"SequenceObjects", &named_film.data);
        Field<ScriptName>(machine, named_film.data, u"VarName") = Field<ScriptName>(machine, data_name, u"FindVarName") = name(u"TheFilm");
        start(named_film), tick(0.1f);
        const auto group_actor = [&](int32_t i) { return in(*Steps::At(Field<ScriptArray>(machine, named_film.film, u"GroupInst"), i), u"GroupActor"); };
        Expect(in(named_film.film, u"InterpData") == &named_film.data && count(named_film.film, u"GroupInst") == 2 && group_actor(0) == &here && group_actor(1) == &there, "a film's data and actors by name, and through the graph around it");
        start(named_film, 2), tick(0.1f), tick(0.1f);
        *reinterpret_cast<ScriptObject**>(way_out.Get<ScriptArray>(u"LinkedVariables").data) = &named_film.data;
        data_link() = &outside;
        ResizeArray(*doors.Type().by_name.at(name(u"LinkedVariables"))->element, doors.Get<ScriptArray>(u"LinkedVariables"), 0);
        start(named_film), tick(0.1f);
        Expect(in(named_film.film, u"InterpData") == &named_film.data && count(named_film.film, u"GroupInst") == 1 && !group_actor(0), "also its data; a group without an actor gets an instance too");
        start(named_film, 2), tick(0.1f), tick(0.1f);
        data_link() = &by_name;
        start(named_film), tick(0.1f);
        Expect(!in(named_film.film, u"InterpData") && count(named_film.film, u"GroupInst") == 0, "something else is not a film's data");
        start(named_film, 2), tick(0.1f), tick(0.1f);

        // Cameras, and players.
        ScriptObject &one_player = actor_of(u"PlayerController"), &two = actor_of(u"PlayerController"), &local = make(u"LocalPlayer"), &other_local = make(u"LocalPlayer"), &eye = actor_of(u"CameraActor");
        in(info, u"ControllerList") = &one_player, in(one_player, u"NextController") = &two;
        yes(one_player, u"bIsPlayer") = yes(two, u"bIsPlayer") = true;
        in(one_player, u"Player") = &local, in(two, u"Player") = &other_local;
        put(engine, u"GamePlayers", &local), put(engine, u"GamePlayers", &other_local);
        in(local, u"Actor") = &one_player, in(other_local, u"Actor") = &two;
        machine.Register(u"Engine.PlayerController.ClientSetCameraFade", [&](NativeCall& c) { size(*c.self, u"Told") += c.Get<bool>(0) ? 100.0f : 1.0f; });
        const Film cut = film_of({ { u"Eye", { &eye } } });
        ScriptObject &director = make(u"InterpGroupDirector", &cut.data), &folder = make(u"InterpGroup", &cut.data);
        yes(folder, u"bIsFolder") = true;
        put(cut.data, u"InterpGroups", &director), put(cut.data, u"InterpGroups", &folder);
        const auto over = [&](const Film& f) { start(f, 2), tick(0.1f), tick(0.1f); };
        Steps::AddPlayerToFilm(machine, state, cut.film, &two);
        const int32_t idle = count(cut.film, u"GroupInst");
        in(one_player, u"NextController") = nullptr, start(cut), tick(0.1f);
        const int32_t alone = count(cut.film, u"GroupInst");
        Steps::AddPlayerToFilm(machine, state, cut.film, nullptr), Steps::AddPlayerToFilm(machine, state, cut.film, &one_player);
        const bool same = count(cut.film, u"GroupInst") == alone;
        Field<int32_t>(machine, cut.film, u"PreferredSplitScreenNum") = 1, Steps::AddPlayerToFilm(machine, state, cut.film, &two);
        const bool not_theirs = count(cut.film, u"GroupInst") == alone;
        Field<int32_t>(machine, cut.film, u"PreferredSplitScreenNum") = 0, Steps::AddPlayerToFilm(machine, state, cut.film, &two), Steps::AddPlayerToFilm(machine, state, cut.film, &two);
        Expect(!idle && alone == 2 && same && not_theirs && count(cut.film, u"GroupInst") == 3 && in(*Steps::At(Field<ScriptArray>(machine, cut.film, u"GroupInst"), 2), u"Group") == &director && in(*Steps::At(Field<ScriptArray>(machine, cut.film, u"GroupInst"), 2), u"GroupActor") == &two, "who comes while a film plays has a part in it, once");
        over(cut), in(one_player, u"NextController") = &two, position(cut) = 0.0f;
        start(cut), tick(0.1f);
        const int32_t everyone = count(cut.film, u"GroupInst");
        over(cut);
        Field<int32_t>(machine, cut.film, u"PreferredSplitScreenNum") = 2;
        start(cut), tick(0.1f);
        Expect(everyone == 3 && count(cut.film, u"GroupInst") == 2, "a film for every player, or for the second one");
        over(cut);

        // What a player sees: fades, colours, and the speed of the world, which only the first player's film changes.
        Field<int32_t>(machine, cut.film, u"PreferredSplitScreenNum") = 0;
        ScriptObject &view = make(u"Camera"), &fade = track_of(director, u"InterpTrackFade", u"InterpTrackInst"), &colors = track_of(director, u"InterpTrackColorScale", u"InterpTrackInst"), &slow = track_of(director, u"InterpTrackSlomo", u"InterpTrackInstSlomo");
        in(fade, u"TrackInstClass") = class_of(u"InterpTrackInstFade"), in(colors, u"TrackInstClass") = class_of(u"InterpTrackInstColorScale");
        in(one_player, u"PlayerCamera") = &view;
        key(fade, u"FloatTrack", 0.0f, -1.0f), key(fade, u"FloatTrack", 2.0f, 3.0f);
        Field<uint32_t>(machine, fade, u"FadeColor") = 0x11223344;
        key(colors, u"VectorTrack", 0.0f, Vector{ 0.5f, 0.25f, 2.0f });
        key(slow, u"FloatTrack", 0.0f, 0.0f, 2), key(slow, u"FloatTrack", 1.0f, 0.5f);
        size(info, u"TimeDilation") = 0.75f, size(view, u"FadeTimeRemaining") = 9.0f, yes(view, u"bEnableColorScaleInterp") = true;
        start(cut), tick(0.25f);
        Expect(yes(view, u"bEnableFading") && size(view, u"FadeAmount") == 0.0f && Field<uint32_t>(machine, view, u"FadeColor") == 0x11223344 && size(view, u"FadeTimeRemaining") == 0.0f && size(info, u"TimeDilation") == 0.1f, "a film darkens the picture and slows down the world, within bounds");
        Expect(yes(view, u"bEnableColorScaling") && !yes(view, u"bEnableColorScaleInterp") && Field<Vector>(machine, view, u"ColorScale") == Vector{ 0.5f, 0.25f, 2.0f }, "and colours it");
        tick(0.5f);
        const bool half = near(size(view, u"FadeAmount"), 2.0f * position(cut) - 1.0f);
        tick(0.75f);
        Expect(half && size(view, u"FadeAmount") == 1.0f && size(info, u"TimeDilation") == 0.5f && yes(info, u"bNetDirty"), "further on");
        over(cut);
        Expect(!yes(view, u"bEnableFading") && size(view, u"FadeAmount") == 0.0f && !yes(view, u"bEnableColorScaling") && Field<Vector>(machine, view, u"ColorScale") == Vector{ 1.0f, 1.0f, 1.0f } && size(info, u"TimeDilation") == 0.75f, "and leaves it all as it was");
        yes(fade, u"bPersistFade") = true, size(info, u"TimeDilation") = 0.0f;
        start(cut), tick(0.25f), over(cut);
        Expect(yes(view, u"bEnableFading") && size(info, u"TimeDilation") == 1.0f, "but for a fade that stays, and a world that stood still");
        yes(fade, u"bPersistFade") = false, in(one_player, u"Player") = nullptr;
        start(cut), tick(0.25f), over(cut);
        Expect(size(one_player, u"Told") == 1.0f, "a player on another machine is told of the end of a fade");
        in(one_player, u"Player") = &local;
        yes(view, u"bDeleteMe") = true, kind(info, u"NetMode") = 3, size(view, u"FadeAmount") = 7.0f, size(info, u"TimeDilation") = 0.75f;
        start(cut), tick(0.25f);
        Expect(size(view, u"FadeAmount") == 7.0f && size(info, u"TimeDilation") == 0.75f, "without a camera, and on such a machine, nothing happens");
        over(cut);
        kind(info, u"NetMode") = 0;
        Expect(refused([&] {
            ScriptObject& cuts = track_of(director, u"InterpTrackDirector", u"InterpTrackInstDirector");
            const Members k = link(cuts, u"CutTrack");
            k.Get<ScriptName>(u"TargetCamGroup") = name(u"Eye");
            for (ScriptObject* p : { &one_player, &two })
                kind(*p, u"Role") = 3;
            start(cut), tick(0.1f);
        }), "a cut needs the game's own camera, and says so");
        ResizeArray(ElementOf(machine, main, u"ActiveSequenceOps"), Field<ScriptArray>(machine, main, u"ActiveSequenceOps"), 0);

        // Cuts: to the game's camera with times of its own, to a plain one, and back to the player.
        const auto made_of = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Outer") = inside;
            return o;
        };
        machine.Register(u"Engine.CameraActor.GetActorEyesViewPoint", [&](NativeCall& c) { c.Get<Rotator>(1) = Field<Rotator>(machine, *c.self, u"Rotation"); });
        machine.Register(u"SHGame.SHPlayerController.NotifyDirectorControl", [&](NativeCall& c) { Field<int32_t>(machine, *c.self, u"Directed") += c.Get<bool>(0) ? 1 : 100; });
        ScriptObject &hero = made_of(u"SHGame.SHPlayerController"), &sight = made_of(u"SHGame.SHPlayerCamera"), &close = made_of(u"SHGame.SHCameraActor"), &wide = actor_of(u"CameraActor");
        in(hero, u"PlayerCamera") = &sight, in(sight, u"PCOwner") = &hero, in(hero, u"Player") = &local, yes(hero, u"bIsPlayer") = yes(hero, u"bCinematicMode") = true, kind(hero, u"Role") = 3;
        in(info, u"ControllerList") = &hero, in(local, u"Actor") = &hero, in(close, u"WorldInfo") = &info;
        ResizeArray(ElementOf(machine, engine, u"GamePlayers"), Field<ScriptArray>(machine, engine, u"GamePlayers"), 1);
        turned(close) = { 1, 2, 3 }, size(close, u"BlendOutTimeFromPlayerCamera") = 0.5f, size(close, u"BlendOutExponent") = 3.0f, size(close, u"HoldTime") = 4.0f, size(close, u"BlendInTimeToPlayerCamera") = 0.25f, size(close, u"BlendInExponent") = 5.0f;
        kind(close, u"BlendInType") = 4, yes(close, u"bUseBlendInType") = true;
        const Film edited = film_of({ { u"Close", { &close } }, { u"Wide", { &wide } } });
        ScriptObject &cutter = make(u"InterpGroupDirector", &edited.data), &cuts = track_of(cutter, u"InterpTrackDirector", u"InterpTrackInstDirector");
        put(edited.data, u"InterpGroups", &cutter), in(cutter, u"Outer") = &edited.data;
        Field<ScriptName>(machine, cutter, u"GroupName") = name(u"Director");
        const auto cut_to = [&](float time, float takes, const char16_t* to) {
            const Members k = link(cuts, u"CutTrack");
            k.Get<float>(u"Time") = time, k.Get<float>(u"TransitionTime") = takes, k.Get<ScriptName>(u"TargetCamGroup") = name(to);
        };
        cut_to(0.0f, 0.0f, u"Close"), cut_to(0.5f, 0.75f, u"Wide"), cut_to(1.0f, 1.5f, u"Director");
        const auto seen = [&] { return Inside(machine, sight, u"ViewTarget").Get<ScriptObject*>(u"Target"); };
        const auto blend = [&](int32_t i) { return InList(machine, sight, u"CameraActors", Field<ScriptArray>(machine, sight, u"CameraActors"), i); };
        const auto directed = [&] { return std::exchange(Field<int32_t>(machine, hero, u"Directed"), 0); };
        start(edited), tick(0.1f), tick(0.1f);
        Expect(count(sight, u"CameraActors") == 1 && seen() == &close && directed() == 1 && in(hero, u"ControllingDirTrackInst") && yes(sight, u"bViewRotationCut") && Field<Rotator>(machine, sight, u"ViewRotationCut") == Rotator{ 1, 2, 3 }, "a cut to a camera, once");
        Expect(blend(0).Get<float>(u"TargetWeight") == 1.0f && blend(0).Get<float>(u"BlendTime2Go") == 0.5f && blend(0).Get<float>(u"BlendExponent") == 3.0f && blend(0).Get<uint8_t>(u"BlendType") == 7 && blend(0).Get<float>(u"HoldTime") == 4.0f &&
                   blend(0).Get<bool>(u"bCinematicMode"),
               "which says itself how");
        tick(0.35f);
        Expect(count(sight, u"CameraActors") == 2 && seen() == &wide && blend(0).Get<float>(u"TargetWeight") == 0.0f && blend(0).Get<float>(u"BlendTime2Go") == 0.25f && blend(0).Get<float>(u"BlendExponent") == 5.0f && blend(0).Get<uint8_t>(u"BlendType") == 4 &&
                   directed() == 1,
               "to the next one, away from the first");
        Expect(blend(1).Get<float>(u"BlendTime2Go") == 0.75f && blend(1).Get<float>(u"BlendExponent") == 2.0f && blend(1).Get<uint8_t>(u"BlendType") == 1, "a plain one comes as the film says");
        tick(0.5f);
        Expect(blend(1).Get<float>(u"TargetWeight") == 0.0f && blend(1).Get<float>(u"BlendTime2Go") == 1.5f && directed() == 100 && !in(hero, u"ControllingDirTrackInst"), "and back to the player");
        over(edited);
        Expect(directed() == 100, "the end of a film with cuts");
        yes(close, u"bResetPlayerCamera") = true, in(sight, u"ActiveCameraMode") = &made_of(u"SHGame.CameraModeOrbit");
        position(edited) = 0.0f;
        ScriptObject& looks = *in(sight, u"ActiveCameraMode");
        const auto looks_to = [&](int32_t pitch, int32_t yaw) { const Rotator& now = Field<Rotator>(machine, looks, u"Rotation"); return now.pitch == pitch && now.yaw == yaw && now.roll == 5; };
        size(looks, u"AngleUpLimit") = 45, size(looks, u"AngleDownLimit") = -45, Field<Rotator>(machine, looks, u"Rotation") = { 1, 2, 5 };
        size(close, u"ResetPlayerCameraVerAngle") = 90, size(close, u"ResetPlayerCameraHorAngle") = -90;
        start(edited), tick(0.1f), over(edited);
        Expect(looks_to(8192, -16384), "the player's own camera is turned to where the film wants it, as far as it goes");
        yes(close, u"bSetCameraActorAnglesToPlayerCamera") = true, Field<Rotator>(machine, close, u"Rotation") = { 100, 200, 300 };
        Inside(machine, sight, u"ViewTarget").Get<ScriptObject*>(u"Target") = &wide, position(edited) = 0.0f, start(edited), tick(0.1f), over(edited);
        Expect(looks_to(100, 200), "or to where the film's camera looked");
        yes(close, u"bResetPlayerCamera") = false;
        ResizeArray(ElementOf(machine, main, u"ActiveSequenceOps"), Field<ScriptArray>(machine, main, u"ActiveSequenceOps"), 0);

        // Sounds: each begins at its time, at the actor, as loud as its track and the whole film say.
        ScriptObject &bell = actor_of(u"Actor"), &ding = make(u"SoundCue"), &dong = make(u"SoundCue"), &node = make(u"SoundCue");
        in(ding, u"FirstNode") = &node, in(dong, u"FirstNode") = &node;
        const Film chime = film_of({ { u"Bell", { &bell } } });
        ScriptObject &ringing = track_of(group_at(chime, 0), u"InterpTrackSound", u"InterpTrackInstSound"), &mixer = make(u"InterpGroupDirector", &chime.data);
        const auto note = [&](float time, float volume, float pitch, ScriptObject& cue) {
            const Members k = link(ringing, u"Sounds");
            k.Get<float>(u"Time") = time, k.Get<float>(u"Volume") = volume, k.Get<float>(u"Pitch") = pitch, k.Get<ScriptObject*>(u"Sound") = &cue;
        };
        note(0.1f, 0.5f, 2.0f, ding), note(1.0f, 0.25f, 1.0f, dong);
        yes(engine, u"bUseSound") = state.audible = true;
        state.sounds.clear();
        const auto heard = [&]() -> ScriptObject* { return state.sounds.empty() ? nullptr : state.sounds.back(); };
        const auto plays = [&](ScriptObject& cue) { return Field<int32_t>(machine, cue, u"CurrentPlayCount"); };
        start(chime), tick(0.04f);
        Expect(state.sounds.empty(), "no sound before its time");
        tick(0.2f);
        ScriptObject* const first_sound = heard();
        Expect(first_sound && count(bell, u"Components") == 1 && in(*first_sound, u"SoundCue") == &ding && in(*first_sound, u"CueFirstNode") == &node && in(*first_sound, u"LastOwner") == &bell && plays(ding) == 1 && yes(*first_sound, u"bWasPlaying"), "a film's sound");
        Expect(size(*first_sound, u"VolumeMultiplier") == 0.5f && size(*first_sound, u"PitchMultiplier") == 2.0f && size(*first_sound, u"SubtitlePriority") == 10000.0f, "as loud and high as its key says");
        ScriptObject& master = track_of(mixer, u"InterpTrackAudioMaster", u"InterpTrackInst");
        put(chime.data, u"InterpGroups", &mixer);
        key(master, u"VectorTrack", 0.0f, Vector{ 0.5f, 0.5f, 0.0f });
        yes(ringing, u"bSuppressSubtitles") = true;
        tick(0.8f);
        Expect(state.sounds.size() == 1 && heard() == first_sound && in(*first_sound, u"SoundCue") == &dong && plays(ding) == 0 && plays(dong) == 1, "the next one takes its place");
        Expect(size(*first_sound, u"VolumeMultiplier") == 0.125f && size(*first_sound, u"PitchMultiplier") == 0.5f && size(*first_sound, u"SubtitlePriority") == 0.0f, "with the whole film's volume");
        Field<ScriptArray>(machine, chime.data, u"InterpGroups").count = 1; // the director's group had no instance
        over(chime);
        Expect(state.sounds.empty() && plays(dong) == 0 && !yes(*first_sound, u"bWasPlaying") && yes(*first_sound, u"bFinished") && !yes(*first_sound, u"bAttached") && count(bell, u"Components") == 0 && !first_sound->pending_kill, "the film's end ends it");
        yes(ringing, u"bContinueSoundOnMatineeEnd") = true;
        position(chime) = 0.0f;
        start(chime), tick(0.2f);
        ScriptObject* const lasting = heard();
        over(chime);
        Expect(lasting && heard() == lasting && yes(*lasting, u"bAutoDestroy") && plays(ding) == 1, "one may go on after it");
        HaltSound(machine, state, *lasting);
        Expect(state.sounds.empty() && plays(ding) == 0 && lasting->pending_kill && count(bell, u"Components") == 0, "and is gone when it ends");
        yes(ringing, u"bContinueSoundOnMatineeEnd") = false, yes(ringing, u"bPlayOnReverse") = true;
        position(chime) = 1.5f;
        start(chime, 1), tick(0.25f);
        Expect(state.sounds.empty(), "backwards: none before its time");
        tick(0.5f);
        Expect(heard() && in(*heard(), u"SoundCue") == &dong && plays(dong) == 1, "then the one it comes to");
        start(chime, 4), tick(0.125f), tick(0.125f);
        Expect(state.sounds.empty() && plays(dong) == 0, "and silence when it turns round");
        over(chime);
        Field<ScriptArray>(machine, ringing, u"Sounds").count = 0;
        start(chime), tick(0.125f);
        Expect(state.sounds.empty(), "a track without sounds");
        over(chime);
        Field<int32_t>(machine, ding, u"MaxConcurrentPlayCount") = 1, Field<int32_t>(machine, ding, u"CurrentPlayCount") = 2;
        ScriptObject* quiet = MakeSound(machine, state, &ding, &bell, true, true);
        Expect(quiet && yes(*quiet, u"bAutoDestroy") && yes(*quiet, u"bStopWhenOwnerDestroyed") && state.sounds.empty() && !yes(*quiet, u"bWasPlaying"), "a cue that plays too often already");
        Field<int32_t>(machine, ding, u"CurrentPlayCount") = 0;
        StartSound(machine, state, *quiet), size(*quiet, u"FadeOutStopTime") = 3.0f, StartSound(machine, state, *quiet);
        Expect(state.sounds.size() == 1 && plays(ding) == 1 && size(*quiet, u"FadeOutStopTime") == -1.0f, "a sound that starts again counts once");
        put(*quiet, u"WaveInstances", &node);
        StartSound(machine, state, *quiet);
        Expect(state.sounds.size() == 1 && plays(ding) == 1, "nor twice when it is heard already");
        HaltSound(machine, state, *quiet);
        Expect(Field<ScriptArray>(machine, *quiet, u"WaveInstances").count == 0 && state.sounds.empty() && plays(ding) == 0, "but it can end");
        quiet = MakeSound(machine, state, &ding, &bell, true, true);
        StartSound(machine, state, *quiet);
        Field<ScriptDelegate>(machine, *quiet, u"__OnAudioFinished__Delegate").function = name(u"Ended");
        bool nobody = false;
        try
        {
            HaltSound(machine, state, *quiet);
        }
        catch (const ScriptError&)
        {
            nobody = true;
        }
        Expect(nobody, "telling of its end somebody who has no function for it");
        Field<ScriptDelegate>(machine, *quiet, u"__OnAudioFinished__Delegate").function = {};
        yes(engine, u"bUseSound") = false;
        Expect(!MakeSound(machine, state, &ding, &bell, true, true) && !MakeSound(machine, state, nullptr, &bell, true, true), "no sound");
        yes(engine, u"bUseSound") = true;
        const ScriptObject* free = MakeSound(machine, state, &ding, nullptr, false, true);
        Expect(free && !yes(*const_cast<ScriptObject*>(free), u"bUseOwnerLocation") && !in(*const_cast<ScriptObject*>(free), u"Owner") && yes(*const_cast<ScriptObject*>(free), u"bAttached"), "a sound at no actor");
        state.audible = false, state.sounds.clear();

        // Animations. First how the track asks for them, then what the nodes do.
        ScriptObject &dancer = actor_of(u"SkeletalMeshActorMAT"), &set = make(u"AnimSet"), &mesh = make(u"SkeletalMesh"), &figure = make(u"SkeletalMeshComponent");
        const auto sequence_of = [&](const char16_t* called, float length) -> ScriptObject& {
            ScriptObject& s = make(u"AnimSequence", &set);
            Field<ScriptName>(machine, s, u"SequenceName") = name(called), size(s, u"SequenceLength") = length, Field<int32_t>(machine, s, u"NumFrames") = 10;
            put(set, u"Sequences", &s);
            return s;
        };
        ScriptObject &step = sequence_of(u"Step", 1.0f), &bow = sequence_of(u"Bow", 2.0f);
        struct Shown
        {
            ScriptName what;
            float at;
            bool notifies, loops;
            int32_t channel;
        };
        std::vector<Shown> asked;
        machine.Register(u"Engine.Actor.SetAnimPosition", [&](NativeCall& call) { asked.push_back({ call.Get<ScriptName>(2), call.Get<float>(3), call.Get<bool>(4), call.Get<bool>(5), call.Get<int32_t>(1) }); });
        const auto asked_for = [&](std::vector<Shown> expected) {
            bool same = asked.size() == expected.size();
            for (size_t i = 0; same && i < asked.size(); i++)
                same = asked[i].what == expected[i].what && std::fabs(asked[i].at - expected[i].at) < 0.0005f && asked[i].notifies == expected[i].notifies && asked[i].loops == expected[i].loops;
            if (!same)
                for (const Shown& one : asked)
                    std::printf("      %s at %f, notifies %d, loops %d\n", one.what == name(u"Step") ? "Step" : one.what == name(u"Bow") ? "Bow" : "?", double(one.at), one.notifies, one.loops);
            asked.clear();
            return same;
        };
        const Film dance = film_of({ { u"Dancer", { &dancer } } });
        ScriptObject &troupe = group_at(dance, 0), &under = track_of(troupe, u"InterpTrackAnimControl", u"InterpTrackInstAnimControl"), &steps = track_of(troupe, u"InterpTrackAnimControl", u"InterpTrackInstAnimControl");
        put(troupe, u"GroupAnimSets", &set);
        Field<ScriptName>(machine, under, u"SlotName") = Field<ScriptName>(machine, steps, u"SlotName") = name(u"Body");
        yes(under, u"bDisableTrack") = true;
        const auto clip = [&](float time, const char16_t* called, float from, float end, bool loops, bool backwards, float rate = 1.0f) {
            const Members k = link(steps, u"AnimSeqs");
            k.Get<float>(u"StartTime") = time, k.Get<ScriptName>(u"AnimSeqName") = name(called), k.Get<float>(u"AnimStartOffset") = from, k.Get<float>(u"AnimEndOffset") = end;
            k.Get<float>(u"AnimPlayRate") = rate, k.Get<bool>(u"bLooping") = loops, k.Get<bool>(u"bReverse") = backwards;
        };
        const ScriptName stepping = name(u"Step"), bowing = name(u"Bow");
        clip(0.25f, u"Step", 0.0f, 0.0f, true, false), clip(1.5f, u"Bow", 0.5f, 0.5f, false, true, 2.0f);
        start(dance), tick(0.125f);
        asked.clear(), tick(0.0625f);
        Expect(asked_for({ { stepping, 0.0f, false, true, 1 } }), "an animation waits at its beginning");
        tick(0.3125f);
        Expect(!asked.empty() && asked[0].channel == 1 && asked_for({ { stepping, 0.0f, false, true, 1 }, { stepping, 0.25f, true, true, 1 } }), "it runs, on its own channel of the slot");
        tick(0.875f);
        Expect(asked_for({ { stepping, 1.0001f, true, true, 1 }, { stepping, 0.0f, false, true, 1 }, { stepping, 0.125f, true, true, 1 } }), "round and round, with nothing left out");
        tick(0.25f);
        Expect(asked_for({ { stepping, 0.25f, true, true, 1 }, { bowing, 1.5f, false, false, 1 }, { bowing, 1.25f, true, false, 1 } }), "the next one, backwards");
        const auto jump_to = [&](float to) {
            position(dance) = 0.0f, size(*Steps::At(Field<ScriptArray>(machine, *Steps::At(Field<ScriptArray>(machine, dance.film, u"GroupInst"), 0), u"TrackInst"), 1), u"LastUpdatePosition") = 9.0f;
            position(dance) = to;
            asked.clear(), tick(0.0625f);
        };
        jump_to(0.0f);
        Expect(asked_for({ { stepping, 0.0f, false, false, 1 } }), "from anywhere: before its beginning");
        jump_to(1.375f);
        Expect(asked_for({ { stepping, 0.1875f, false, true, 1 } }), "in a later round");
        jump_to(1.6875f);
        Expect(asked_for({ { bowing, 1.0f, false, false, 1 } }), "backwards");
        clip(1.8125f, u"Leap", 0.0f, 0.0f, true, false);
        jump_to(1.875f);
        Expect(asked_for({ { name(u"Leap"), 0.125f, false, false, 1 } }), "one that no set has");
        over(dance);

        // The mesh's nodes
        in(dancer, u"SkeletalMeshComponent") = &figure, in(figure, u"Owner") = &dancer, in(figure, u"SkeletalMesh") = &mesh;
        Inside(machine, mesh, u"SkelMeshRUID").Get<int32_t>(u"B") = 7;
        ScriptObject &base = make(u"AnimNodeSequence"), &slot = make(u"AnimNodeSlot"), &own_set = make(u"AnimSet"), &first_channel = make(u"AnimNodeSequence"), &second_channel = make(u"AnimNodeSequence");
        put(figure, u"AnimSets", &own_set);
        const auto child = [&](ScriptObject& n) {
            const Members c = link(slot, u"Children");
            c.Get<ScriptObject*>(u"Anim") = &n, c.Get<bool>(u"bMirrorSkeleton") = true;
            in(n, u"SkelComponent") = &figure;
        };
        child(base), child(first_channel), child(second_channel);
        in(slot, u"SkelComponent") = &figure, Field<ScriptName>(machine, slot, u"NodeName") = name(u"Body");
        put(dancer, u"SlotNodes", &slot);
        in(figure, u"Animations") = &base, put(figure, u"AnimTickArray", &base);
        Field<ScriptName>(machine, base, u"AnimSeqName") = stepping;
        const auto begin = [&] { machine.Tell(dancer, u"MAT_BeginAnimControl", static_cast<ScriptObject*>(&troupe)); };
        yes(figure, u"bAnimTreeInitialised") = true;
        Expect(refused(begin), "a set that meets a new mesh is not written, and says so");
        link(set, u"LinkupCache").Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"B") = 6;
        link(set, u"LinkupCache").Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"B") = 7;
        in(base, u"AnimSeq") = nullptr;
        begin(), begin();
        Expect(count(dancer, u"InterpGroupList") == 1 && count(figure, u"AnimSets") == 2 && count(figure, u"TemporarySavedAnimSets") == 1 && in(base, u"AnimSeq") == &step && Field<int32_t>(machine, base, u"AnimLinkupIndex") == 1, "a film's sets come after the mesh's own");
        machine.Tell(dancer, u"MAT_FinishAnimControl", static_cast<ScriptObject*>(&troupe));
        put(figure, u"AnimTickArray", &make(u"AnimNodeSequenceBlendBase"));
        Expect(refused(begin), "other nodes are not written, and say so");
        Field<ScriptArray>(machine, figure, u"AnimTickArray").count = 1;

        const auto set_slot = [&](int32_t channel, const char16_t* called, float to, bool root) { machine.Tell(dancer, u"MAT_SetAnimPosition", name(u"Body"), channel, name(called), to, true, true, root); };
        set_slot(1, u"Bow", 5.0f, true), set_slot(2, u"Bow", 1.0f, true);
        Expect(in(second_channel, u"AnimSeq") == &bow && std::fabs(size(second_channel, u"CurrentTime") - 2.0001f) < 0.00001f && yes(second_channel, u"bLooping") && kind(figure, u"RootMotionMode") == 0 && kind(second_channel, u"RootBoneOption") == 2 && !in(first_channel, u"AnimSeq"),
            "a slot's channel plays a sequence, to its end at most");
        set_slot(0, u"Step", -1.0f, false);
        Expect(size(first_channel, u"CurrentTime") == 0.0f && kind(figure, u"RootMotionMode") == 2 && kind(first_channel, u"RootBoneOption") == 0, "and from its beginning at least");
        const auto weight = [&](int32_t i) { return InList(machine, slot, u"Children", Field<ScriptArray>(machine, slot, u"Children"), i).Get<float>(u"Weight"); };
        MixSlots(machine, dancer, { { name(u"Body"), { 0.5f, 0.25f } }, { name(u"Legs"), { 1.0f } } });
        Expect(weight(2) == 0.25f && weight(1) == 0.375f && weight(0) == 0.375f, "the last channel counts first");
        ScriptObject &boss = make(u"Controller"), &body = make(u"Pawn");
        MixSlots(machine, boss, { { name(u"Body"), { 1.0f } } });
        in(boss, u"Pawn") = &body, put(body, u"SlotNodes", &slot);
        MixSlots(machine, boss, { { name(u"Body"), { 2.0f } } });
        Expect(weight(2) == 0.0f && weight(1) == 1.0f && weight(0) == 0.0f, "a controller's pawn, and no more than all");
        key(steps, u"FloatTrack", 0.0f, 0.5f), yes(steps, u"bEnableRootMotion") = true;
        position(dance) = 0.0f;
        kind(figure, u"RootMotionMode") = 1;
        start(dance), tick(0.125f);
        Expect(weight(1) == 0.5f && weight(0) == 0.5f, "the film mixes them");
        over(dance);
        Expect(kind(figure, u"RootMotionMode") == 2, "the root bone is let go");

        // What a sequence sets off
        ScriptObject &tap = make(u"AnimNotify_Sound"), &silent = make(u"AnimNotify"), &lasting_one = make(u"AnimNotify_Script");
        in(tap, u"SoundCue") = &dong, size(tap, u"PercentToPlay") = 1.0f, size(tap, u"VolumeMultiplier") = 0.5f, size(tap, u"PitchMultiplier") = 0.75f;
        const auto mark = [&](float time, ScriptObject* what, float lasts = 0.0f) {
            const Members k = link(step, u"Notifies");
            k.Get<float>(u"Time") = time, k.Get<ScriptObject*>(u"Notify") = what, k.Get<float>(u"Duration") = lasts;
        };
        mark(0.25f, &silent), mark(0.5f, &tap), mark(0.75f, nullptr);
        yes(engine, u"bUseSound") = state.audible = true, state.sounds.clear();
        Field<Matrix>(machine, figure, u"LocalToWorld").m[3] = { 1.0f, 2.0f, 3.0f, 1.0f };
        const auto go = [&](float from, float to) {
            state.sounds.clear();
            size(base, u"CurrentTime") = from;
            SetSequencePosition(machine, state, base, to, true);
            return state.sounds.size();
        };
        Expect(go(0.0f, 0.375f) == 0 && go(0.0f, 0.625f) == 1 && go(0.625f, 0.875f) == 0 && !yes(base, u"bIsIssuingNotifies"), "a sequence sets off what it passes");
        Expect(go(0.625f, 0.375f) == 1 && go(0.875f, 0.625f) == 0, "backwards too");
        ScriptObject* const tapped = go(0.0f, 1.0f) ? state.sounds.back() : nullptr;
        Expect(tapped && size(*tapped, u"VolumeMultiplier") == 0.5f && size(*tapped, u"PitchMultiplier") == 0.75f && yes(*tapped, u"bAutoDestroy") && yes(*tapped, u"bIsUISound") == !state.playing && Field<Vector>(machine, *tapped, u"ComponentLocation") == Vector{ 1.0f, 2.0f, 3.0f },
            "a sound at the mesh");
        yes(base, u"bNoNotifies") = true;
        const size_t none = go(0.0f, 1.0f);
        yes(base, u"bNoNotifies") = false;
        yes(tap, u"bIgnoreIfActorHidden") = yes(dancer, u"bHidden") = true;
        Expect(none == 0 && go(0.0f, 1.0f) == 0, "but not for a node without them, or at a hidden actor");
        yes(dancer, u"bHidden") = false;
        size(tap, u"PercentToPlay") = 0.5f;
        Expect(refused([&] { go(0.0f, 1.0f); }), "chance is not written, and says so");
        size(tap, u"PercentToPlay") = 1.0f, Field<ScriptName>(machine, tap, u"BoneName") = name(u"Foot");
        yes(base, u"bIsIssuingNotifies") = false;
        Expect(refused([&] { go(0.0f, 1.0f); }), "nor a sound at a bone");
        Field<ScriptName>(machine, tap, u"BoneName") = ScriptName{}, yes(base, u"bIsIssuingNotifies") = false;
        mark(0.8125f, &lasting_one, 0.125f);
        Expect(refused([&] { go(0.0f, 0.875f); }) && refused([&] { go(0.875f, 0.9f); }), "nor what lasts");
        SetSequence(machine, state, base, bowing);
        Expect(in(base, u"AnimSeq") == &step, "no other sequence while one sets something off");
        yes(base, u"bIsIssuingNotifies") = false;
        {
            // Particles: the actor makes them, or its mesh.
            std::vector<ScriptObject*> made;
            bool takes = true;
            machine.Register(u"Engine.SkeletalMeshActor.PlayParticleEffect", [&](NativeCall& call) { made.push_back(call.Get<ScriptObject*>(0)), made.push_back(call.self), call.Return(takes); });
            machine.Register(u"Engine.SkeletalMeshComponent.PlayParticleEffect", [&](NativeCall& call) { made.push_back(call.Get<ScriptObject*>(0)), made.push_back(call.self), call.Return(false); });
            ScriptObject &sparks = make(u"AnimNotify_PlayParticleEffect"), &world_info = *state.levels[0].actors[0];
            Field<ScriptArray>(machine, step, u"Notifies").count = 0, mark(0.5f, &sparks);
            const auto makes = [&] { return made.clear(), go(0.0f, 1.0f), made; };
            using Made = std::vector<ScriptObject*>;
            const bool nothing = makes().empty();
            in(sparks, u"PSTemplate") = &dong;
            const bool begun = std::exchange(yes(world_info, u"bBegunPlay"), true);
            const bool actor_does = makes() == Made{ &sparks, &dancer };
            takes = false;
            const bool both = makes() == Made{ &sparks, &dancer, &sparks, &figure };
            yes(world_info, u"bBegunPlay") = false;
            const bool early = makes() == Made{ &sparks, &figure };
            in(figure, u"Owner") = nullptr;
            const bool nobody = makes() == Made{ &sparks, &figure };
            in(figure, u"Owner") = &dancer, yes(world_info, u"bBegunPlay") = begun;
            Expect(nothing && actor_does && both && early && nobody, "particles, by its actor or its mesh");
            yes(figure, u"HiddenGame") = true;
            const bool still = !makes().empty() && !yes(sparks, u"bSkipIfOwnerIsHidden");
            yes(sparks, u"bSkipIfOwnerIsHidden") = true;
            const bool no_mesh = makes().empty();
            yes(figure, u"HiddenGame") = false;
            const bool seen = !makes().empty();
            yes(dancer, u"bHidden") = true;
            const bool hidden = makes().empty();
            yes(sparks, u"bSkipIfOwnerIsHidden") = false;
            const bool once = !makes().empty() && yes(sparks, u"bSkipIfOwnerIsHidden") && makes().empty();
            yes(dancer, u"bHidden") = false;
            in(base, u"SkelComponent") = nullptr;
            const bool of_nothing = refused([&] { go(0.0f, 1.0f); });
            in(base, u"SkelComponent") = &figure, yes(base, u"bIsIssuingNotifies") = false;
            Expect(still && no_mesh && seen && hidden && once && of_nothing, "not where nobody sees them");
        }
        SetSequence(machine, state, base, name(u"Nothing"));
        Expect(!in(base, u"AnimSeq") && Field<int32_t>(machine, base, u"AnimLinkupIndex") == -1 && go(0.0f, 1.0f) == 0, "a sequence that nobody has");
        put(bow, u"MetaData", &make(u"AnimMetaData_SkelControl"));
        Expect(refused([&] { SetSequence(machine, state, base, bowing); }), "steering bones is not written, and says so");
        Field<ScriptArray>(machine, bow, u"MetaData").count = 0;
        state.audible = false, state.sounds.clear();

        // The game's node, which comes from one sequence to the next slowly
        const auto game_thing = [&](const char16_t* cls) -> ScriptObject& { return *world.Create(program.Find(std::u16string(u"OurGameAnim.") + cls), std::u16string(cls) + u"_made"); };
        ScriptObject &easy = game_thing(u"AnimNodeCustomSequence"), &speed = game_thing(u"AnimNotifySpeedInfo"), &blend_out = game_thing(u"AnimMetaData_SetBlendOut");
        in(easy, u"SkelComponent") = &figure, size(easy, u"SwitchAnimBlendTime") = 0.25f, size(speed, u"Speed") = 3.0f, size(blend_out, u"BlendOutTime") = 1.25f;
        {
            const Members k = link(bow, u"Notifies");
            k.Get<ScriptObject*>(u"Notify") = &speed;
        }
        put(bow, u"MetaData", &blend_out), yes(bow, u"bIsAdditive") = true;
        SetSequence(machine, state, easy, stepping);
        Expect(in(easy, u"AnimSeq") == &step && !in(easy, u"OldAnimSeq"), "the first at once");
        size(easy, u"NodeTotalWeight") = 1.0f, size(easy, u"CurrentTime") = 0.5f, size(easy, u"PreviousTime") = 0.25f, size(easy, u"AnimEndDeltaTime") = 0.125f;
        size(step, u"SequenceLength") = 2.0f, size(bow, u"SequenceLength") = 4.0f;
        SetSequence(machine, state, easy, bowing);
        Expect(in(easy, u"AnimSeq") == &bow && in(easy, u"OldAnimSeq") == &step && size(easy, u"SwitchAnimBlendTime2Go") == 0.25f && size(easy, u"CurrentTime") == 1.0f && size(easy, u"PreviousTime") == 0.5f && Field<int32_t>(machine, easy, u"OldAnimLinkupIndex") == 1,
            "the next from the same part of its way");
        Expect(size(easy, u"Speed") == 3.0f && yes(easy, u"bAdditiveSequence") && !yes(easy, u"bForceAnimEndNotify"), "with its speed");
        size(easy, u"AnimEndDeltaTime") = 1.75f;
        SetSequence(machine, state, easy, stepping);
        Expect(size(easy, u"CurrentTime") == 0.5f && yes(easy, u"bForceAnimEndNotify") && !yes(easy, u"bAdditiveSequence"), "past the end of the next one at once");
        SetSequence(machine, state, easy, bowing);
        yes(easy, u"bKeepOldAnimSequence") = true;
        SetSequence(machine, state, easy, name(u"Nothing"));
        Expect(in(easy, u"AnimSeq") == &bow && Field<ScriptName>(machine, easy, u"AnimSeqName") == bowing && yes(easy, u"bRemoveSeqOnCeaseRelevant"), "it keeps the old one where there is no other");
        SetSequencePosition(machine, state, easy, 1.5f, false);
        Expect(size(easy, u"CurrentTime") == 1.5f && size(easy, u"PreviousTime") == 1.5f && yes(easy, u"bKeepPreviousTime"), "its position");
        ScriptArray& one_by_one = Field<ScriptArray>(machine, easy, u"CustomSequenceQueue");
        InsertInArray(ElementOf(machine, easy, u"CustomSequenceQueue"), one_by_one, 0, 2);
        const auto then = [&](int32_t i, const char16_t* what) -> float& { return InList(machine, easy, u"CustomSequenceQueue", one_by_one, i).Get<float>(what); };
        then(1, u"CurrentTime") = 0.25f, yes(easy, u"bUseBlendingQueue") = true;
        SetSequencePosition(machine, state, easy, 0.75f, false);
        Expect(size(easy, u"CurrentTime") == 0.75f && then(1, u"CurrentTime") == 0.75f && then(1, u"PreviousTime") == 0.75f && then(0, u"CurrentTime") == 0, "of several one after the other the last one's");
        yes(easy, u"bUseBlendingQueue") = false;
        yes(easy, u"bExtractSpeedFromRootMotion") = true;
        Expect(refused([&] { SetSequence(machine, state, easy, stepping); }), "the root bone's speed is not written, and says so");

        ScriptObject& star = actor_of(u"Actor", { 0.0f, 0.0f, 0.0f });
        const Film walk = film_of({ { u"Eye", { &eye } }, { u"Star", { &star } } });
        ScriptObject& path = mover(group_at(walk, 0), 0, { 40.0f, 0.0f, 0.0f }, {});
        start(walk), tick(0.1f), moves(eye, 0.1f);
        Expect(near(at(eye).x, 20.0f * position(walk)), "a movement in the world");
        kind(path, u"RotMode") = 1;
        const auto faces = [&] { return Field<Rotator>(machine, eye, u"Rotation"); };
        moves(eye, 0.1f);
        Expect(faces().yaw == 0, "without a name it looks at nothing");
        Field<ScriptName>(machine, path, u"LookAtGroupName") = name(u"Star");
        at(star) = { at(eye).x, at(eye).y + 100.0f, at(eye).z }, moves(eye, 0.1f);
        const bool aside = std::abs(faces().yaw - 16384) <= 1 && faces().pitch == 0;
        at(star) = { at(eye).x, at(eye).y, at(eye).z + 100.0f }, moves(eye, 0.1f);
        Expect(aside && std::abs(faces().pitch - 16384) <= 1, "it looks at another of the film");
        at(star) = at(eye), moves(eye, 0.1f);
        Expect(faces() == Rotator{}, "from its own place it looks ahead");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}

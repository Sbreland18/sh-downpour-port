// How animation trees and the stages in them begin, on small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "animation_stages.h"
#include "test_types.h"
#include "tree_copies.h"

#include <algorithm>
#include <array>
#include <bit>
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
    using Events = std::vector<std::pair<const char*, uint32_t>>;

    // A class whose events tell a number to the native function `note`.
    int32_t Telling(Types& t, const char* name, int32_t parent, std::vector<Member> variables, const Events& events, int32_t note, bool with_parameter)
    {
        const int32_t object = t.m.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> functions;
        for (const auto& [event, number] : events)
        {
            std::vector<Member> parameters;
            if (with_parameter)
                parameters.push_back({ "What", "ObjectProperty", kParameter, t.anything });
            const auto write = [&, n = number](Code& c, const std::vector<Member>&) { c.Variable(Op::FinalFunction, note).Int(n).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); };
            functions.push_back({ event, t.build.Add(object, event, 0, kDefined, parameters, write).object });
        }
        const Builder::Class c = t.build.AddClass(name, parent, variables, functions, 0, "None", object);
        t.m.PutName(t.m.Data(c.defaults), "None");
        return c.object;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t note = build.Add(root, "Note", 0, kDefined | kNative, { { "Number", "IntProperty", kParameter } }, nullptr).object;
        std::vector<Member> own{ One("Outer", root), Named("Name"), One("ObjectArchetype", root) };
        m.PutName(m.Data(build.AddClass("Object", 0, own, { { "Note", note } }, 0, "None", root).defaults), "None");
        const int32_t turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Quat", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", four), Of("Translation", place), Real("Scale") }), guid = t.Structure("QWord", { Whole("A"), Whole("B") });
        const int32_t controls = t.Structure("SkelControlListHead", { Named("BoneName"), One("ControlHead", root) });
        const int32_t child = t.Structure("AnimBlendChild", { Named("Name"), One("Anim", root), Real("Weight"), Flag("bIsAdditive") });
        const int32_t linkup = t.Structure("AnimSetMeshLinkup", { Of("SkelMeshLinkupRUID", guid), t.List("BoneToTrackTable", "IntProperty") });
        const int32_t notify = t.Structure("AnimNotifyEvent", { One("Notify", root) });
        const int32_t actor = Telling(t, "Actor", root, { Of("Rotation", turns), Of("Location", place), Of("DrawScale3D", place), Of("PrePivot", place), Real("DrawScale"), Flag("bStatic"), Flag("bTickIsDisabled"), Flag("bDeleteMe"), Flag("bCollideWorld"), Flag("bBlockActors"), One("Mesh", root) },
            { { "PostInitAnimTree", 1 }, { "OnAnimPlay", 2 }, { "AnimTreeUpdated", 4 } }, note, true);
        const int32_t pawn = m.Add("Class", "Pawn", 0);
        std::vector<Member> slots{ t.Things("SlotNodes") };
        const int32_t cache = build.Add(pawn, "CacheAnimNodes", 0, kDefined | kNative, {}, nullptr).object;
        m.PutName(m.Data(build.AddClass("Pawn", actor, slots, { { "CacheAnimNodes", cache } }, 0, "None", pawn).defaults), "None");
        t.Class("SkeletalMesh", root, { Of("SkelMeshRUID", guid), Of("Origin", place), Of("RotOrigin", turns) });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        t.Class("SkeletalMeshComponent", root, { One("Owner", root), Of("LocalToWorld", matrix), Of("CachedParentToWorld", matrix), Of("LocalToWorldBoneAtom", atom), Of("Scale3D", place), Of("Translation", place), Of("Rotation", turns), Real("Scale"), Real("LocalToWorldDeterminant"),
            Flag("AbsoluteTranslation"), Flag("AbsoluteRotation"), Flag("AbsoluteScale"), Whole("bForceRawOffset"), Whole("bTransformFromAnimParent"), One("AttachedToSkelComponent", root), One("ParentAnimComponent", root), One("SkeletalMesh", root), One("Animations", root), One("AnimTreeTemplate", root), t.Things("ActiveMorphs"), t.Things("ActiveCurveMorphs"), t.List("SpaceBases", "StructProperty", atom), t.Things("AnimSets"), t.Things("AnimTickArray"), t.Things("AnimAlwaysTickArray"),
            t.List("AnimTickRelevancyArray", "IntProperty"), t.List("AnimTickWeightsArray", "FloatProperty"), t.Things("SkelControlTickArray"), t.Bytes_("SkelControlIndex"), t.Bytes_("PostPhysSkelControlIndex"),
            Flag("bAnimTreeInitialised"), Flag("bNeedsInstanceWeightUpdate"), Flag("bRecentlyRendered"), Flag("bUseRawData"), Flag("bNeedsReattach"), Whole("bForceRefpose"), Whole("TickTag"), Whole("InitTag"), Byte("RootMotionMode"), Byte("RootMotionRotationMode") });
        const int32_t control = t.Class("SkelControlBase", root, { Named("ControlName"), One("NextControl", root), Real("ControlStrength"), Real("StrengthTarget"), Real("BlendInTime"), Real("BlendOutTime"), Real("BlendTimeToGo"), Whole("ControlTickTag"),
            Flag("bPostPhysicsController"), Flag("bPropagateSetActive") });
        t.Class("SkelControlLookAt", control, {});
        t.Class("AnimSet", root, { t.Things("Sequences"), t.List("LinkupCache", "StructProperty", linkup) });
        t.Class("AnimSequence", root, { Named("SequenceName"), Real("SequenceLength"), Flag("bIsAdditive"), Real("RateScale"), Whole("NumFrames"), Flag("bNoLoopingInterpolation"), Byte("TranslationCompressionFormat"), Byte("RotationCompressionFormat"), Byte("KeyEncodingFormat"),
            t.List("CompressedTrackOffsets", "IntProperty"), t.Bytes_("CompressedByteStream"), t.Things("CurveData"), t.Things("MetaData"), t.List("Notifies", "StructProperty", notify) });
        const int32_t node = Telling(t, "AnimNode", root, { One("SkelComponent", root), t.Things("ParentNodes"), Named("NodeName"), t.List("CachedBoneAtoms", "StructProperty", atom), Byte("CachedNumDesiredBones"), Real("NodeTotalWeight"),
            Whole("NodeTickTag"), Whole("TickArrayIndex"), { "Passing", "IntProperty", 0x2000 }, Whole("SearchTag"), Flag("bJustBecameRelevant"), Flag("bCallScriptEventOnInit") }, { { "OnInit", 3 } }, note, false);
        t.Class("AnimNodeSequence", node, { Named("AnimSeqName"), One("AnimSeq", root), Whole("AnimLinkupIndex"), Real("CurrentTime"), Real("PreviousTime"), Real("Rate"), Named("SynchGroupName"), Flag("bPlaying"), Flag("bLooping"), Flag("bIsIssuingNotifies"),
            Flag("bForceRefposeWhenNotPlaying"), Flag("bCauseActorAnimPlay"), One("CameraAnim", root), One("ActiveCameraAnimInstance", root) });
        t.Class("InterpGroupInst", root, { One("Group", root) });
        t.Class("CameraAnimInst", root, { One("InterpGroupInst", root), One("SourceAnimNode", root), One("MoveTrack", root), One("MoveInst", root), Real("BlendOutTime"), Real("CurBlendOutTime"), Flag("bFinished"), Flag("bBlendingOut"), Flag("bAutoReleaseWhenFinished") });
        const int32_t blend = t.Class("AnimNodeBlendBase", node, { t.List("Children", "StructProperty", child), Byte("BlendType") });
        t.Class("AnimNodeAdditiveBlending", blend, {});
        t.Class("AnimNodeCrossfader", blend, {});
        t.Class("AnimNodeBlendPerBone", blend, { t.List("BranchStartBoneName", "NameProperty"), t.List("Child2PerBoneWeight", "FloatProperty"), t.Bytes_("LocalToCompReqBones") });
        const int32_t list = t.Class("AnimNodeBlendList", blend, { t.List("TargetWeight", "FloatProperty"), Real("BlendTimeToGo"), Whole("ActiveChildIndex"), Flag("bPlayActiveChild"), Flag("bForceChildFullWeightWhenBecomingRelevant"), Flag("bSkipBlendWhenNotRendered") });
        const int32_t range = t.Structure("Vector2D", { Real("X"), Real("Y") });
        const int32_t chance = t.Structure("RandomAnimInfo", { Real("Chance"), Byte("LoopCountMin"), Byte("LoopCountMax"), Of("PlayRateRange", range), Flag("bStillFrame"), Byte("LoopCount") });
        t.Class("AnimNodeRandom", list, { t.List("RandomInfo", "StructProperty", chance), One("PlayingSeqNode", root), Whole("PendingChildIndex"), Flag("bPickedPendingChildIndex") });
        const int32_t slot = t.Class("AnimNodeSlot", blend, {});
        t.Class("AnimNodeSpecialSlot", slot, {});
        t.Class("AnimNodeAimOffset", blend, {});
        const int32_t group = t.Structure("AnimGroup", { t.Things("SeqNodes"), One("SynchMaster", root), One("NotifyMaster", root), Real("RateScale") });
        t.Class("AnimTree", blend, { { "Passing2", "IntProperty", 0x2000 }, t.List("AnimGroups", "StructProperty", group), t.Things("AnimTickArray"), t.Things("RootMorphNodes"), t.List("SkelControlLists", "StructProperty", controls), Flag("bParentNodeArrayBuilt") });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), blend = m.Import("Engine", "AnimNodeBlendBase"), atom = m.Import("Engine", "BoneAtom"), turns = m.Import("Engine", "Rotator");
        Types t{ m, build, anything };
        const int32_t item = t.Structure("CustomSequenceQueueItem", { Real("BlendTime"), Real("BlendTime2Go"), Real("CurrentTime"), Real("PreviousTime"), Flag("bPlaying") });
        t.Class("AnimNodeCustomSequence", m.Import("Engine", "AnimNodeSequence"), { Real("AnimEndPct"), Real("AnimStartOffset"), Real("BlendingQueueTime"), Real("SwitchAnimBlendTime"), Real("SwitchAnimBlendTime2Go"), Real("Speed"), Real("AnimEndDeltaTime"), One("OldAnimSeq", anything),
            Flag("bTickWhenZeroWeight"), Flag("bStopTickingOnStop"), Flag("bUseBlendingQueue"), Flag("bForceAnimEndNotify"), Flag("bKeepOldAnimSequence"), Flag("bRemoveSeqOnCeaseRelevant"), Flag("bExtractSpeedFromRootMotion"),
            t.List("CustomSequenceQueue", "StructProperty", item) });
        t.Class("AnimMetaData_SetBlendTime", anything, { Real("BlendTime") });
        const int32_t listed = t.Structure("BoneNameIndexPair", { Named("BoneName"), Whole("BoneIndex") });
        const int32_t branch = t.Structure("SubTreeInfo", { Named("StartBoneName"), Whole("StartBoneIndex"), Flag("bAdditiveBlend"), Flag("bConnectFreeInputs"), Flag("bBlendRootMotion"), Real("BlendTime"), Byte("BlendType"), t.List("BonesToBlend", "StructProperty", listed) });
        t.Class("AnimSubTreeNode", blend, { t.List("SubTreeInfos", "StructProperty", branch), Whole("ActiveChildIndex") });
        const int32_t by = t.Class("AnimNodeBlendBy", blend, { t.List("BlendTimes", "FloatProperty"), Real("TimeToBlend"), Whole("ActiveChild"), Real("SliderPosition"), Real("ForcedBlendTime"), Flag("bUseForcedBlendTime"), Flag("bTickWhenZeroWeight") });
        t.Class("AnimNodeBlendByAngularVelocity", by, { Of("PreviousPawnRotation", turns) });
        t.Class("AnimNodeBlendTurn", blend, { Flag("bProcessTurnNodeExists") });
        t.Class("AnimNodeProcessTurn", blend, {});
        t.Class("AnimNodeUV", m.Import("Engine", "AnimNode"), { Named("AnimNameLU"), Named("AnimNameLC"), Named("AnimNameLD"), Named("AnimNameCU"), Named("AnimNameCC"), Named("AnimNameCD"), Named("AnimNameRU"), Named("AnimNameRC"), Named("AnimNameRD"),
            Real("U"), Real("V"), Flag("bAdditiveBlend"), Flag("bPosesOnly"), Flag("m_Valid"), Flag("bCached"), Flag("bEnableCaching"), { "m_AnimSequences", "ObjectProperty", 0, anything, 0, 9 }, t.List("m_BoneAtoms", "StructProperty", atom), Whole("m_AnimLinkupIndex"),
            Real("m_MaxAnimSeqTime"), Real("m_Time") });
        const int32_t fan = t.Structure("UVAnimation", { Real("Yaw"), Real("PitchDown"), Real("PitchUp"), Named("AnimNameDown"), Named("AnimNameCenter"), Named("AnimNameUp"), One("AnimSeqUp", anything), One("AnimSeqCenter", anything), One("AnimSeqDown", anything),
            Whole("AnimLinkupIndexUp"), Whole("AnimLinkupIndexCenter"), Whole("AnimLinkupIndexDown") });
        t.Class("AnimNodeUVMulti", m.Import("Engine", "AnimNode"), { t.List("Animations", "StructProperty", fan), Flag("bValid"), Flag("bCached"), Flag("bEnableCaching"), Flag("bAdditive"), Real("MaxAnimSeqLength"), t.List("SortedAnimations", "IntProperty"),
            Real("YawMin"), Real("YawMax"), Real("PitchMin"), Real("PitchMax"), Named("ReferenceAnimName"), One("ReferenceAnimSeq", anything), Whole("ReferenceAnimLinkupIndex") });
        const int32_t state = t.Class("AnimState", anything, { Named("m_Name"), One("m_AnimStageNode", anything), Whole("m_TraverseTag") });
        const int32_t over = t.Class("AnimStateTransition", state, { One("m_PrevState", anything), One("m_NextState", anything) });
        t.Class("AnimStateVolatile", state, { t.List("m_SupportedRequest", "IntProperty"), t.Things("m_OutputStates"), t.List("m_OutputDrawY", "IntProperty"), t.List("m_OutputKnotX", "IntProperty"), t.List("m_OutputKnotY", "IntProperty") });
        t.Class("AnimGraph", state, { One("m_InitialState", anything) });
        t.Class("AnimStatePlay", over, { Named("SubTreeName"), Named("LinkName"), Real("BlendTime"), Flag("bFinishState"), Flag("bAnimFinished"), Byte("RootMotionMode"), Byte("RootMotionRotationMode"), Byte("CollideWorld"), Byte("CollideActors"), One("AnimSubTreeNode", anything) });
        const int32_t active = t.Structure("ActiveChildBlend", { Whole("Index"), Whole("LinkIndex"), Real("BlendTime"), Real("BlendWeight"), Real("TargetWeight"), Byte("BlendType") });
        t.Class("AnimStageNode", blend, { One("m_AnimGraph", anything), One("m_ActiveState", anything), One("m_TransitionState", anything), One("m_PendingState", anything), One("m_PreviousState", anything), One("m_ActiveAction", anything), t.List("ActiveChild", "StructProperty", active) });
        t.Class("CustomAnimTree", m.Import("Engine", "AnimTree"), {});
        t.Class("AnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), {});
        t.Class("AnimNodeIK", m.Import("Engine", "AnimNode"), { One("Skeleton", anything) });
        const int32_t matrix = m.Import("Engine", "Matrix"), place = m.Import("Engine", "Vector");
        t.Class("IKSkeleton", anything, { One("Solver", anything), t.Things("Bones"), t.Things("Tasks") });
        t.Class("IKBone", anything, { One("Skeleton", anything), One("Parent", anything), t.Things("Children"), Whole("TaskMask"), Named("MeshBoneName"), Of("FrameMatrix", matrix), Of("WorldMatrix", matrix), t.Things("Limits"), Whole("MeshBoneIdx"), Of("TransformToMeshBone", matrix) });
        const int32_t task = t.Class("IKTask", anything, { Flag("bEnabled"), Whole("Index"), Whole("IdMask"), One("Skeleton", anything) });
        t.Class("IKTaskPosition", task, { Named("BoneName"), Of("RelativeLocation", place), Of("GoalLocation", place), One("Bone", anything) });
        t.Class("IKTaskRotation", task, {});
        t.Class("IKTaskBalance", task, {});
        const int32_t solver = t.Class("IKSolver", anything, { Flag("bInitialized"), Real("VecF"), Whole("LDof"), Whole("RDof") });
        t.Class("IKSolverAnal", solver, {});
        const int32_t likely = t.Structure("AnimNodeBlendRandomInfo", { Real("Chance"), Real("BlendTime") });
        t.Class("AnimNodeBlendRandom", m.Import("Engine", "AnimNodeBlendList"), { t.List("RandomInfo", "StructProperty", likely), Flag("bNeverPlaySameLinkTwice") });
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), by = m.Import("OurGameAnim", "AnimNodeBlendBy"), vector = m.Import("Engine", "Vector"), wait = m.Import("OurGameAnim", "AnimStateVolatile"), over = m.Import("OurGameAnim", "AnimStateTransition");
        Types t{ m, build, anything };
        const int32_t point = t.Structure("AttachPoint", { One("m_Item", anything), One("m_Weapon", anything) }), animation = t.Structure("WpnSpec_Animation", { Byte("m_UseIK") }), bits = m.Import("Engine", "QWord");
        t.Class("SHInventoryController", anything, { t.List("m_AttachPoints", "StructProperty", point) });
        t.Class("SHInventory_Weapon", anything, { One("m_WeaponSpec", anything) });
        t.Class("SHInventoryDef_WeaponSpec", anything, { Of("m_20Animation", animation) });
        t.Class("SHPawn", m.Import("Engine", "Pawn"), { Of("LookDirection", vector), Of("AimDirection", vector), One("m_InventoryController", anything), Of("m_PawnState", bits), { "m_PawnStateData", "ObjectProperty", 0, anything, 0, 64 } });
        t.Class("LocomotionStyle", anything, { Named("StyleName"), Flag("bLooking"), Flag("bNoLeftHandIK") });
        t.Class("SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"), { One("LocomotionStyle", anything), Flag("bIsAiming"), Flag("bIsLooking"), Flag("bIsLookingOld"), Flag("bReverseCamera"), Flag("bIsLeftHandIK"), Byte("AimingItemType") });
        t.Class("AnimNotifyLookInfo", anything, { Real("LeftRightLookAngle"), Real("UpDownLookAngle") });
        t.Class("AnimNodeBlendByHealth", by, {});
        t.Class("AnimNodeBlendByStamina", by, {});
        t.Class("AnimNodeBlendByLocomotionStyle", by, { One("LocomotionStyle", anything) });
        const int32_t four = m.Import("Engine", "Quat");
        t.Class("AnimNodeStrafeByDirection", by, { Whole("CurrentStrafeZone"), { "DesiredWeights", "FloatProperty", 0, 0, 0, 4 }, Of("MoveSmooth", vector), Of("RawMoveDirection", vector), Of("MoveDirection", vector), Of("MoveErrorFeedback", four), Of("MoveErrorFeedbackSmoothed", four) });
        t.Class("AnimNodeLook", m.Import("OurGameAnim", "AnimNodeUV"), { Byte("LookType"), Named("ReferenceBoneName"), Real("LeftRightLookAngle"), Real("UpDownLookAngle"), Real("StoredLeftRightLookAngle"), Real("StoredUpDownLookAngle"), Real("TargetU"), Real("TargetV"),
            Real("PreviousLongitude"), Real("PreviousAltitude"), Flag("bAimFlipInProgress") });
        t.Class("AnimNodeLookMulti", m.Import("OurGameAnim", "AnimNodeUVMulti"), { Byte("LookType"), Named("ReferenceBoneName"), Real("TargetYaw"), Real("TargetPitch"), Real("ActualYaw"), Real("ActualPitch"), Real("PreviousYaw"), Real("PreviousPitch") });
        const int32_t stand = m.Add("Class", "AnimStateStand", 0), turn = t.Structure("TurnInfo", { Byte("TurnState"), Real("TurnAngle") }, stand);
        t.Class("AnimStateStand", wait, { One("StandTreeNode", anything), Of("StandTurnInfo", turn), Of("TurnParams", t.Structure("TurnParams", { Real("TurnAngle") }, stand)), Flag("bTurnEndNotify"), Real("PawnMovingTime") }, stand);
        t.Class("AnimStateLocomotion", wait, { Byte("PawnState"), Byte("LocomotionState"), One("LocomotionTreeNode", anything), One("AttackAction", anything), Flag("CanChangeState"), Flag("ShouldClearPawnState") });
        t.Class("AnimStateLocomotionStyle", over, {});
        t.Class("AnimStateTrajectory", over, {});
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAnim", Game() }, std::pair{ u"SHGame", Title() } })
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
        EngineState state;
        std::vector<int32_t> heard;
        machine.Register(u"Engine.Object.Note", [&](NativeCall& call) { heard.push_back(call.Get<int32_t>(0)); });
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto kind = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto fill = [&]<typename T>(ScriptObject& o, const char16_t* n, const std::vector<T>& what) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            ResizeArray(ElementOf(machine, o, n), a, int32_t(what.size()));
            std::copy(what.begin(), what.end(), reinterpret_cast<T*>(a.data));
        };
        const auto list = [&]<typename T>(ScriptObject& o, const char16_t* n, T) { // all of a list; the last argument only says what is in it
            const ScriptArray& a = Field<ScriptArray>(machine, o, n);
            const T* first = reinterpret_cast<const T*>(a.data);
            return std::vector<T>(first, first + a.count);
        };
        using Objects = std::vector<ScriptObject*>;
        ScriptObject* const object = nullptr;
        const auto at = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, Field<ScriptArray>(machine, o, n), i); };
        const auto more = [&](ScriptObject& o, const char16_t* n) { // one more structure in a list
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return at(o, n, a.count - 1);
        };
        const auto children = [&](ScriptObject& node, const Objects& all) {
            for (ScriptObject* one : all)
                more(node, u"Children").Get<ScriptObject*>(u"Anim") = one;
        };
        const auto weights = [&](ScriptObject& node) {
            std::vector<float> r;
            for (int32_t i = 0; i < Field<ScriptArray>(machine, node, u"Children").count; i++)
                r.push_back(at(node, u"Children", i).Get<float>(u"Weight"));
            return r;
        };
        const auto weigh = [&](ScriptObject& node, const std::vector<float>& all) {
            for (int32_t i = 0; i < int32_t(all.size()); i++)
                at(node, u"Children", i).Get<float>(u"Weight") = all[size_t(i)];
        };
        const auto refused = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return 1;
            }
            catch (const ScriptError&)
            {
                return 2;
            }
            return 0;
        };
        using Floats = std::vector<float>;

        // A person with a mesh of four bones: root, body, arm (on the body) and leg (on the root)
        ScriptObject &person = make(u"SHGame.SHPawn"), &skin = make(u"Engine.SkeletalMesh"), &mesh = make(u"SHGame.SHAnimSkelMeshComponent");
        in(mesh, u"Owner") = &person, in(mesh, u"SkeletalMesh") = &skin, in(person, u"Mesh") = &mesh;
        Skeleton& skeleton = state.skeletons[&skin];
        skeleton.bones = { name(u"root"), name(u"body"), name(u"arm"), name(u"leg") }, skeleton.parents = { 0, 0, 1, 0 };
        skeleton.rest = { {}, { { 0, 0, 0, 1 }, { 0, 0, 5 }, 1 }, { { 0, 0, 0, 1 }, { 3, 0, 0 }, 1 }, { { 0, 0, 0, 1 }, { 0, 0, -5 }, 1 } };
        const auto start = [&](ScriptObject& node) {
            in(node, u"SkelComponent") = &mesh, heard.clear();
            StartNode(machine, state, mesh, node);
        };

        // Animations, all of one set that knows the mesh. Its tracks: root, body; the second is where the body goes.
        ScriptObject& set = make(u"Engine.AnimSet");
        fill(mesh, u"AnimSets", Objects{ nullptr, &set });
        const Members link = more(set, u"LinkupCache");
        {
            ScriptArray& tracks = link.Get<ScriptArray>(u"BoneToTrackTable");
            ResizeArray(*link.Type().by_name.at({ world.Names().Index(u"BoneToTrackTable"), 0 })->element, tracks, 4);
            const int32_t of[] = { 0, 1, -1, -1 };
            std::copy(of, of + 4, reinterpret_cast<int32_t*>(tracks.data));
        }
        Objects sequences;
        const auto animation = [&](const char16_t* n, float length, float x) -> ScriptObject& {
            ScriptObject& a = make(u"Engine.AnimSequence");
            named(a, u"SequenceName") = name(n), in(a, u"Outer") = &set, size(a, u"SequenceLength") = length, size(a, u"RateScale") = 1, count(a, u"NumFrames") = 1;
            Bytes b;
            for (const float v : { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, x, 2.0f, 3.0f, 0.0f, 0.0f, 0.70710678f })
                b.U32(std::bit_cast<uint32_t>(v));
            kind(a, u"RotationCompressionFormat") = 1; // three numbers, the fourth from their lengths
            fill(a, u"CompressedTrackOffsets", std::vector<int32_t>{ 0, 1, 12, 1, 24, 1, 36, 1 }), fill(a, u"CompressedByteStream", b.data);
            sequences.push_back(&a), fill(set, u"Sequences", sequences);
            return a;
        };
        ScriptObject &walk = animation(u"walk", 2, 7), &run = animation(u"run", 1, 9);
        const auto playing = [&](const char16_t* cls, const char16_t* n) -> ScriptObject& {
            ScriptObject& node = make(cls);
            named(node, u"AnimSeqName") = name(n), size(node, u"Rate") = 1;
            return node;
        };

        // ---- One node ----
        ScriptObject& one = playing(u"Engine.AnimNodeSequence", u"walk");
        in(one, u"AnimSeq") = &walk, count(one, u"AnimLinkupIndex") = 0, size(one, u"NodeTotalWeight") = 0.5f, count(mesh, u"TickTag") = 9, yes(one, u"bCallScriptEventOnInit") = true;
        start(one);
        Expect(!in(one, u"AnimSeq") && count(one, u"AnimLinkupIndex") == -1 && named(one, u"AnimSeqName") == name(u"walk") && size(one, u"NodeTotalWeight") == 0 && count(one, u"NodeTickTag") == 9 && heard == std::vector<int32_t>{ 3 },
            "a sequence forgets what it played, but not the name, and tells scripts");
        ScriptObject& film = make(u"Engine.CameraAnimInst");
        in(film, u"InterpGroupInst") = &make(u"Engine.InterpGroupInst");
        const auto ends = [&](ScriptObject& node, const auto& how) { // its film for the camera too
            in(node, u"ActiveCameraAnimInstance") = &film, yes(film, u"bFinished") = yes(film, u"bAutoReleaseWhenFinished") = false, how();
            return !in(node, u"ActiveCameraAnimInstance") && yes(film, u"bFinished") && yes(film, u"bAutoReleaseWhenFinished");
        };
        Expect(ends(one, [&] { start(one); }), "one that begins anew has no film any more");
        yes(one, u"bCallScriptEventOnInit") = false;

        ScriptObject& own = playing(u"OurGameAnim.AnimNodeCustomSequence", u"walk");
        size(own, u"AnimEndPct") = 1.5f, more(own, u"CustomSequenceQueue");
        start(own);
        const bool most = size(own, u"AnimEndPct") == 1 && Field<ScriptArray>(machine, own, u"CustomSequenceQueue").count == 0 && list(mesh, u"AnimAlwaysTickArray", object).empty();
        size(own, u"AnimEndPct") = -0.5f, yes(own, u"bTickWhenZeroWeight") = true;
        start(own), start(own);
        Expect(most && size(own, u"AnimEndPct") == 0 && list(mesh, u"AnimAlwaysTickArray", object) == Objects{ &own }, "the title's own kind, and one that always ticks");
        size(own, u"AnimEndPct") = 0.75f, start(own);
        Expect(size(own, u"AnimEndPct") == 0.75f && refused([&] { start(make(u"Engine.AnimNodeCrossfader")); }) == 1 && refused([&] { StartNode(machine, state, mesh, skin); }) == 2, "what is not written or is no node");

        ScriptObject& added = make(u"Engine.AnimNodeAdditiveBlending");
        children(added, { &one, &own }), weigh(added, { 0.2f, 0.3f }), start(added);
        Expect(weights(added) == Floats{ 1, 0.3f }, "a node that adds");
        ScriptObject& parted = make(u"Engine.AnimNodeBlendPerBone");
        children(parted, { &one, &own }), fill(parted, u"BranchStartBoneName", std::vector<ScriptName>{ name(u"tail"), name(u"body") }), start(parted);
        Expect(weights(parted) == Floats{ 1, 0 } && list(parted, u"Child2PerBoneWeight", 0.0f) == Floats{ 0, 1, 1, 0 } && list(parted, u"LocalToCompReqBones", uint8_t(0)) == std::vector<uint8_t>{ 0, 1 }, "a node that takes the body from its second child");
        in(mesh, u"SkeletalMesh") = nullptr, fill(parted, u"LocalToCompReqBones", std::vector<uint8_t>{ 7 }), start(parted);
        Expect(list(parted, u"LocalToCompReqBones", uint8_t(0)) == std::vector<uint8_t>{ 7 }, "without a mesh it stays");
        in(mesh, u"SkeletalMesh") = &skin;

        // ---- Lists ----
        ScriptObject& choice = make(u"Engine.AnimNodeBlendList");
        children(choice, { &one, &own, nullptr });
        count(choice, u"ActiveChildIndex") = 1, size(choice, u"BlendTimeToGo") = 4, start(choice);
        Expect(weights(choice) == Floats{ 0, 1, 0 } && list(choice, u"TargetWeight", 0.0f) == Floats{ 0, 1, 0 } && size(choice, u"BlendTimeToGo") == 0, "a list without weights goes to its child at once");
        weigh(choice, { 0.4f, 0.6f, 0 }), fill(choice, u"TargetWeight", Floats{ 1, 0, 0 }), start(choice);
        const bool as_it_was = weights(choice) == Floats{ 0.4f, 0.6f, 0 } && list(choice, u"TargetWeight", 0.0f) == Floats{ 1, 0, 0 };
        fill(choice, u"TargetWeight", Floats{ 5, 5 }), start(choice);
        Expect(as_it_was && list(choice, u"TargetWeight", 0.0f) == Floats{ 1, 0, 0 } && weights(choice) == Floats{ 0.4f, 0.6f, 0 }, "with weights it stays, with as many places as children");
        weigh(choice, { 1, 0, 0 }), at(choice, u"Children", 0).Get<bool>(u"bIsAdditive") = true, count(choice, u"ActiveChildIndex") = 7, yes(choice, u"bPlayActiveChild") = true, size(one, u"CurrentTime") = 1, start(choice);
        Expect(weights(choice) == Floats{ 1, 0, 0 } && count(choice, u"ActiveChildIndex") == 0 && yes(one, u"bPlaying") && !yes(one, u"bLooping") && size(one, u"CurrentTime") == 0, "one that adds does not count, and the child plays");

        // ---- Playing and stopping ----
        in(one, u"AnimSeq") = &walk, yes(one, u"bForceRefposeWhenNotPlaying") = true, count(mesh, u"bForceRefpose") = 1, yes(one, u"bCauseActorAnimPlay") = true, heard.clear();
        PlayAnimation(machine, state, one, true, -2, 0.5f);
        Expect(size(one, u"CurrentTime") == 1.5f && size(one, u"PreviousTime") == 1.5f && size(one, u"Rate") == -2 && yes(one, u"bLooping") && yes(one, u"bPlaying") && count(mesh, u"bForceRefpose") == 0 && yes(mesh, u"bNeedsReattach")
                && heard == std::vector<int32_t>{ 2 }, "played backwards, from its end");
        ScriptObject& both = make(u"Engine.AnimNodeAdditiveBlending");
        children(both, { &one, nullptr, &own }), yes(mesh, u"bNeedsReattach") = false;
        PlayAnimation(machine, state, both, false, 1, 0.25f);
        Expect(size(one, u"CurrentTime") == 0.25f && !yes(one, u"bLooping") && yes(own, u"bPlaying") && size(own, u"CurrentTime") == 0.25f && !yes(mesh, u"bNeedsReattach"), "all below a node");
        StopAnimation(machine, state, both);
        Expect(!yes(one, u"bPlaying") && !yes(own, u"bPlaying") && size(own, u"CurrentTime") == 0.25f, "and stopped");
        in(own, u"AnimSeq") = &walk, size(own, u"AnimStartOffset") = 0.75f;
        PlayAnimation(machine, state, own, true, 1, 1);
        const float around = size(own, u"CurrentTime");
        PlayAnimation(machine, state, own, false, 1, 1);
        const float held = size(own, u"CurrentTime");
        size(own, u"AnimStartOffset") = 3, PlayAnimation(machine, state, own, true, 1, 0);
        Expect(around == 0.5f && held == 2 && size(own, u"CurrentTime") == 2, "from a part of its length on");
        size(own, u"AnimStartOffset") = 0, yes(own, u"bLooping") = false, yes(own, u"bPlaying") = true, yes(own, u"bUseBlendingQueue") = true, size(own, u"NodeTotalWeight") = 0.5f, size(own, u"BlendingQueueTime") = 0.3f, size(own, u"CurrentTime") = 1.75f, size(own, u"PreviousTime") = 1.5f;
        yes(own, u"bForceAnimEndNotify") = true;
        PlayAnimation(machine, state, own, false, 1, 0);
        const auto queued = [&](int32_t i) { return at(own, u"CustomSequenceQueue", i); };
        const auto queue = [&] { return Field<ScriptArray>(machine, own, u"CustomSequenceQueue").count; };
        Expect(queue() == 2 && queued(0).Get<float>(u"CurrentTime") == 1.75f && queued(0).Get<float>(u"PreviousTime") == 1.5f && queued(0).Get<bool>(u"bPlaying") && queued(0).Get<float>(u"BlendTime") == 0.3f && queued(0).Get<float>(u"BlendTime2Go") == 0
                && queued(1).Get<float>(u"CurrentTime") == 0 && queued(1).Get<float>(u"BlendTime2Go") == 0.3f && !yes(own, u"bForceAnimEndNotify"), "again, while the last time fades out");
        size(own, u"BlendingQueueTime") = -1, PlayAnimation(machine, state, own, false, 1, 0);
        const bool third = queue() == 3 && queued(2).Get<float>(u"BlendTime") == 0;
        size(own, u"NodeTotalWeight") = 0, PlayAnimation(machine, state, own, false, 1, 0);
        const bool unseen = queue() == 3;
        PlayAnimation(machine, state, own, true, 1, 0);
        const bool emptied = queue() == 0;
        size(own, u"NodeTotalWeight") = 1, PlayAnimation(machine, state, own, false, 1, 0);
        Expect(third && unseen && emptied && queue() == 0, "not if nobody sees it, and nothing waits behind one that loops");
        fill(mesh, u"AnimAlwaysTickArray", Objects{ &one }), yes(own, u"bStopTickingOnStop") = true;
        PlayAnimation(machine, state, own, false, 1, 0);
        const bool ticks = list(mesh, u"AnimAlwaysTickArray", object) == Objects{ &one, &own };
        StopAnimation(machine, state, own);
        Expect(ticks && list(mesh, u"AnimAlwaysTickArray", object) == Objects{ &one }, "one that only ticks while it plays");
        PlayAnimation(machine, state, make(u"OurGameAnim.AnimNodeUV"), true, 1, 0);
        size(own, u"AnimStartOffset") = 1, size(walk, u"SequenceLength") = 0;
        Expect(ends(own, [&] { StopAnimation(machine, state, own); }) && refused([&] { PlayAnimation(machine, state, own, true, 1, 1); }) == 2, "cameras, and one without a length");
        size(own, u"AnimStartOffset") = 0, size(walk, u"SequenceLength") = 2;

        // ---- By chance ----
        ScriptObject &chance = make(u"Engine.AnimNodeRandom"), &first = playing(u"Engine.AnimNodeSequence", u"walk"), &second = playing(u"Engine.AnimNodeSequence", u"run"), &third_one = playing(u"Engine.AnimNodeSequence", u"run");
        children(chance, { &first, &second, &third_one });
        const auto odds = [&](int32_t i) { return at(chance, u"RandomInfo", i); };
        count(chance, u"PendingChildIndex") = 1, start(chance);
        Expect(Field<ScriptArray>(machine, chance, u"RandomInfo").count == 3 && in(chance, u"PlayingSeqNode") == &second && weights(chance) == Floats{ 0, 1, 0 } && yes(second, u"bPlaying") && size(second, u"Rate") == 1 && yes(chance, u"bPickedPendingChildIndex")
                && count(chance, u"PendingChildIndex") == 1, "the one that was picked before, at a rate that is one if it would be none; without chances it goes on");
        odds(0).Get<float>(u"Chance") = 0.0001f, odds(2).Get<float>(u"Chance") = 1, odds(2).Get<uint8_t>(u"LoopCountMin") = 2, odds(2).Get<uint8_t>(u"LoopCountMax") = 1;
        in(chance, u"PlayingSeqNode") = nullptr, count(chance, u"PendingChildIndex") = -1, odds(2).Get<std::array<float, 2>>(u"PlayRateRange") = { 3, 3 }, machine.random.seed = 5, start(chance);
        Expect(in(chance, u"PlayingSeqNode") == &third_one && size(third_one, u"Rate") == 3 && count(chance, u"ActiveChildIndex") == 2 && odds(2).Get<uint8_t>(u"LoopCount") == 1 && count(chance, u"PendingChildIndex") == 2, "the likely one, and the same again as often as it is to loop");
        const float before = size(third_one, u"CurrentTime") = 0.5f;
        count(chance, u"SearchTag") = 0, fill(third_one, u"ParentNodes", Objects{ &chance }), start(chance);
        const bool goes_on = size(third_one, u"CurrentTime") == before;
        in(chance, u"PlayingSeqNode") = &first, start(chance);
        Expect(goes_on && in(chance, u"PlayingSeqNode") == &third_one && size(third_one, u"CurrentTime") == 0, "what plays below its child goes on, another does not");
        yes(third_one, u"bPlaying") = false, size(third_one, u"CurrentTime") = 0.5f, odds(2).Get<bool>(u"bStillFrame") = true, start(chance);
        const bool rests = size(third_one, u"CurrentTime") == 0.5f;
        in(chance, u"PlayingSeqNode") = nullptr, count(chance, u"PendingChildIndex") = 2, yes(third_one, u"bPlaying") = true, start(chance);
        Expect(rests && !yes(third_one, u"bPlaying") && size(third_one, u"CurrentTime") == 0.5f, "one that stands still");
        in(chance, u"PlayingSeqNode") = nullptr, count(chance, u"PendingChildIndex") = 2, named(third_one, u"SynchGroupName") = name(u"steps");
        const int alone = refused([&] { start(chance); });
        in(chance, u"PlayingSeqNode") = nullptr, count(chance, u"PendingChildIndex") = 2, yes(third_one, u"bLooping") = true, yes(third_one, u"bPlaying") = false, size(third_one, u"CurrentTime") = 0.25f;
        const int in_step = refused([&] { start(chance); });
        Expect(alone == 0 && in_step == 0 && yes(third_one, u"bPlaying") && size(third_one, u"CurrentTime") == 0.25f, "one that keeps step goes on where it is");
        ScriptObject& no_chance = make(u"Engine.AnimNodeRandom");
        count(no_chance, u"PendingChildIndex") = 3, start(no_chance);
        Expect(count(no_chance, u"PendingChildIndex") == -1, "a node without children");
        // How often each: chances 1 and 3, loops 1 to 3
        odds(2).Get<bool>(u"bStillFrame") = false, yes(third_one, u"bLooping") = false, odds(0).Get<float>(u"Chance") = 1, odds(1).Get<float>(u"Chance") = 3, odds(1).Get<uint8_t>(u"LoopCountMin") = 1, odds(1).Get<uint8_t>(u"LoopCountMax") = 3;
        int twos = 0;
        std::array<int, 4> loops{};
        for (int i = 0; i < 400; i++)
        {
            in(chance, u"PlayingSeqNode") = nullptr, count(chance, u"PendingChildIndex") = -1, count(chance, u"ActiveChildIndex") = 2, weigh(chance, { 1, 1, 1 });
            odds(0).Get<uint8_t>(u"LoopCount") = odds(1).Get<uint8_t>(u"LoopCount") = 0;
            in(chance, u"PlayingSeqNode") = nullptr, start(chance);
            if (count(chance, u"ActiveChildIndex") == 1)
                twos++, loops[size_t(odds(1).Get<uint8_t>(u"LoopCount") + (count(chance, u"PendingChildIndex") == 1))]++;
        }
        Expect(twos > 270 && twos < 330 && loops[1] > 60 && loops[2] > 60 && loops[3] > 60 && loops[1] + loops[2] + loops[3] == twos, "each as often as its chance says");

        // Of three others, the last one by its chance too
        ScriptObject& four_ways = make(u"Engine.AnimNodeRandom");
        children(four_ways, { &first, &first, &second, &third_one }), start(four_ways);
        for (int32_t i = 1; i < 4; i++)
            at(four_ways, u"RandomInfo", i).Get<float>(u"Chance") = i == 3 ? 2.0f : 1.0f;
        std::array<int, 4> ways{};
        for (int i = 0; i < 400; i++)
        {
            in(four_ways, u"PlayingSeqNode") = nullptr, count(four_ways, u"PendingChildIndex") = -1, count(four_ways, u"ActiveChildIndex") = 0, start(four_ways);
            ways[size_t(count(four_ways, u"ActiveChildIndex"))]++;
        }
        Expect(ways[0] == 0 && ways[1] > 70 && ways[1] < 130 && ways[2] > 70 && ways[2] < 130 && ways[3] > 170 && ways[3] < 230, "and each of several others");
        // What plays is deep below its child, and has to play still
        ScriptObject &over = make(u"Engine.AnimNodeAdditiveBlending"), &deep = playing(u"Engine.AnimNodeSequence", u"walk"), &single = make(u"Engine.AnimNodeRandom");
        children(over, { &deep }), children(single, { &over }), fill(deep, u"ParentNodes", Objects{ &over }), fill(over, u"ParentNodes", Objects{ &single });
        start(single), in(single, u"PlayingSeqNode") = &deep, yes(deep, u"bPlaying") = true, start(single);
        const bool deep_goes_on = in(single, u"PlayingSeqNode") == &deep;
        yes(deep, u"bPlaying") = false, start(single);
        Expect(deep_goes_on && !in(single, u"PlayingSeqNode"), "deep below its child, while it plays");

        // ---- Nodes that follow a value ----
        ScriptObject& by = make(u"OurGameAnim.AnimNodeBlendBy");
        children(by, { &one, &own, &first }), weigh(by, { 0, 0.5f, 0.5f }), count(by, u"ActiveChild") = 2, size(by, u"TimeToBlend") = 1, start(by);
        const bool quarter = list(by, u"BlendTimes", 0.0f) == Floats{ 0.25f, 0.25f, 0.25f } && weights(by) == Floats{ 1, 0, 0 } && count(by, u"ActiveChild") == 0 && size(by, u"TimeToBlend") == 0;
        fill(by, u"BlendTimes", Floats{ 0.5f, 0.75f }), yes(by, u"bTickWhenZeroWeight") = true, fill(mesh, u"AnimAlwaysTickArray", Objects{}), start(by);
        Expect(quarter && list(by, u"BlendTimes", 0.0f) == Floats{ 0.5f, 0.75f, 0.75f } && list(mesh, u"AnimAlwaysTickArray", object) == Objects{ &by }, "one that goes by a value begins with the first child");
        ScriptObject& spin = make(u"OurGameAnim.AnimNodeBlendByAngularVelocity");
        Field<Rotator>(machine, person, u"Rotation") = { 1, 2, 3 }, start(spin);
        Expect(Field<Rotator>(machine, spin, u"PreviousPawnRotation").yaw == 2 && size(spin, u"SliderPosition") == 0.5f, "how fast a person turns");
        ScriptObject& well = make(u"SHGame.AnimNodeBlendByHealth");
        const int without = refused([&] { start(well); });
        children(well, { &one, &own, &first }), start(well);
        Expect(without == 2 && weights(well) == Floats{ 0, 1, 0 } && count(well, u"ActiveChild") == 1, "how well a person is");
        ScriptObject& strafe = make(u"SHGame.AnimNodeStrafeByDirection");
        children(strafe, Objects(8, &one)), at(strafe, u"Children", 2).Get<bool>(u"bIsAdditive") = true, Field<Vector>(machine, strafe, u"MoveSmooth") = { 1, 1, 1 }, start(strafe);
        bool halves = true;
        for (int32_t i = 0; i < 8; i++)
            halves = halves && at(strafe, u"Children", i).Get<bool>(u"bIsAdditive") == (i >= 4);
        Expect(halves && count(strafe, u"CurrentStrafeZone") == -1 && Field<Vector>(machine, strafe, u"MoveSmooth").x == 0 && Field<Quaternion>(machine, strafe, u"MoveErrorFeedback").w == 1 && weights(strafe)[0] == 1, "to which side a person goes");

        // The way a person walks: the class says its name
        ScriptObject &way = make(u"SHGame.AnimNodeBlendByLocomotionStyle"), *const style = machine.Use(world.Refer(program.Find(u"SHGame.LocomotionStyle").package, program.Find(u"SHGame.LocomotionStyle").object));
        ScriptObject& style_says = *machine.DefaultObject(style);
        const int no_ways = refused([&] { start(way); });
        children(way, { &one, &own, nullptr, &first }), named(style_says, u"StyleName") = name(u"Combat");
        at(way, u"Children", 2).Get<ScriptName>(u"Name") = at(way, u"Children", 1).Get<ScriptName>(u"Name") = name(u"Combat");
        start(way);
        const bool nothing = !in(way, u"LocomotionStyle") && count(way, u"ActiveChild") == 0;
        in(mesh, u"LocomotionStyle") = style, start(way);
        const bool slowly = in(way, u"LocomotionStyle") == style && count(way, u"ActiveChild") == 1 && size(way, u"TimeToBlend") == 0.25f && weights(way) == Floats{ 1, 0, 0, 0 };
        yes(way, u"bUseForcedBlendTime") = true, size(way, u"ForcedBlendTime") = 0, start(way);
        Expect(no_ways == 1 && nothing && slowly && size(way, u"TimeToBlend") == 0 && weights(way) == Floats{ 0, 1, 0, 0 } && !yes(way, u"bUseForcedBlendTime"), "the way a person walks");
        at(way, u"Children", 1).Get<ScriptName>(u"Name") = {}, at(way, u"Children", 0).Get<ScriptName>(u"Name") = name(u"Combat"), start(way);
        Expect(count(way, u"ActiveChild") == 0 && size(way, u"TimeToBlend") == 0 && weights(way) == Floats{ 1, 0, 0, 0 }, "no time is needed to stay with the first");
        ScriptObject& plain_mesh = make(u"Engine.SkeletalMeshComponent");
        in(way, u"LocomotionStyle") = &one, StartNode(machine, state, plain_mesh, way);
        Expect(in(way, u"LocomotionStyle") == &one && count(way, u"ActiveChild") == 0, "for other meshes there is none");

        // ---- Branches of the body ----
        ScriptObject &stage = make(u"OurGameAnim.AnimStageNode"), &branches = make(u"OurGameAnim.AnimSubTreeNode"), &turning = make(u"OurGameAnim.AnimNodeBlendTurn"), &upper = make(u"Engine.AnimNodeAdditiveBlending"), &free = make(u"Engine.AnimNodeAdditiveBlending");
        ScriptObject &inner = make(u"OurGameAnim.AnimStageNode"), &below_inner = make(u"Engine.AnimNodeAdditiveBlending");
        children(stage, { &branches }), children(branches, { &upper, &free, nullptr }), children(upper, { &turning, &stage }), children(free, { nullptr, &inner }), children(turning, { &one }), children(inner, { &below_inner }), children(below_inner, { &stage });
        fill(branches, u"ParentNodes", Objects{ &stage }), fill(upper, u"ParentNodes", Objects{ &branches }), fill(turning, u"ParentNodes", Objects{ &upper });
        const auto says = [&](int32_t i) { return at(branches, u"SubTreeInfos", i); };
        more(branches, u"SubTreeInfos").Get<bool>(u"bConnectFreeInputs") = true, more(branches, u"SubTreeInfos");
        says(0).Get<ScriptName>(u"StartBoneName") = name(u"arm"), count(branches, u"ActiveChildIndex") = 1;
        {
            ScriptArray& bones = says(1).Get<ScriptArray>(u"BonesToBlend");
            const ObjectVariable& element = *says(1).Type().by_name.at({ world.Names().Index(u"BonesToBlend"), 0 })->element;
            ResizeArray(element, bones, 2);
            Members(machine, *element.structure, bones.data).Get<ScriptName>(u"BoneName") = name(u"leg");
            Members(machine, *element.structure, bones.data + element.element_size).Get<ScriptName>(u"BoneName") = name(u"tail");
        }
        start(branches);
        const auto bone = [&](int32_t i) {
            const ObjectVariable& element = *says(1).Type().by_name.at({ world.Names().Index(u"BonesToBlend"), 0 })->element;
            return Members(machine, *element.structure, says(1).Get<ScriptArray>(u"BonesToBlend").data + i * element.element_size).Get<int32_t>(u"BoneIndex");
        };
        Expect(Field<ScriptArray>(machine, branches, u"SubTreeInfos").count == 3 && says(0).Get<int32_t>(u"StartBoneIndex") == 2 && says(1).Get<int32_t>(u"StartBoneIndex") == -1 && bone(0) == 3 && bone(1) == -1 && count(branches, u"ActiveChildIndex") == -1,
            "where the branches of the body begin");
        const auto node_at = [&](ScriptObject& node, int32_t i) { return at(node, u"Children", i).Get<ScriptObject*>(u"Anim"); };
        Expect(node_at(upper, 1) == &stage && !node_at(free, 0) && !node_at(free, 1) && node_at(below_inner, 0) == &stage && node_at(inner, 0) == &below_inner, "free places lead back to the stage where that is wanted, and nowhere else; what another stage carries stays");
        for (int32_t i = 0; i < 2; i++)
            says(i).Get<bool>(u"bBlendRootMotion") = true;
        start(turning);
        Expect(!says(0).Get<bool>(u"bBlendRootMotion") && says(1).Get<bool>(u"bBlendRootMotion") && !yes(turning, u"bProcessTurnNodeExists"), "a node that turns takes the root's way for itself");
        ScriptObject& process = make(u"OurGameAnim.AnimNodeProcessTurn");
        children(process, { &turning }), fill(turning, u"ParentNodes", Objects{ &process }), fill(process, u"ParentNodes", Objects{ &upper }), start(turning);
        at(upper, u"Children", 0).Get<ScriptObject*>(u"Anim") = &process, says(0).Get<bool>(u"bBlendRootMotion") = true;
        start(process);
        const bool cleared = !says(0).Get<bool>(u"bBlendRootMotion");
        ResizeArray(ElementOf(machine, branches, u"SubTreeInfos"), Field<ScriptArray>(machine, branches, u"SubTreeInfos"), 0);
        Expect(yes(turning, u"bProcessTurnNodeExists") && cleared && refused([&] { start(process); }) == 2, "and another turns the person");
        for (int32_t i = 0; i < 3; i++)
            more(branches, u"SubTreeInfos");

        // ---- Nodes that point somewhere ----
        ScriptObject& look = make(u"SHGame.AnimNodeLook");
        fill(look, u"ParentNodes", Objects{ &upper }), at(upper, u"Children", 1).Get<ScriptObject*>(u"Anim") = &look;
        const char16_t* const nine[] = { u"AnimNameLU", u"AnimNameLC", u"AnimNameLD", u"AnimNameCU", u"AnimNameCC", u"AnimNameCD", u"AnimNameRU", u"AnimNameRC", u"AnimNameRD" };
        for (const char16_t* n : nine)
            named(look, n) = name(u"walk");
        named(look, u"AnimNameCC") = name(u"run"), size(look, u"StoredLeftRightLookAngle") = 30, size(look, u"StoredUpDownLookAngle") = 40, yes(look, u"bAimFlipInProgress") = true, size(look, u"TargetU") = 1;
        Field<Vector>(machine, person, u"LookDirection") = { 0, 1, 1 }, fill(mesh, u"AnimAlwaysTickArray", Objects{});
        state.playing = true;
        Field<Vector>(machine, person, u"DrawScale3D") = Field<Vector>(machine, mesh, u"Scale3D") = { 1, 1, 1 }, size(person, u"DrawScale") = size(mesh, u"Scale") = 1;
        Field<Rotator>(machine, person, u"Rotation") = {}, start(look);
        Expect(yes(look, u"m_Valid") && !yes(look, u"bEnableCaching") && std::fabs(size(look, u"m_MaxAnimSeqTime") - 2) < 0.001f && size(look, u"LeftRightLookAngle") == 30 && size(look, u"UpDownLookAngle") == 40 && !yes(look, u"bAimFlipInProgress")
                && size(look, u"TargetU") == 0 && list(mesh, u"AnimAlwaysTickArray", object) == Objects{ &look }, "a node that looks somewhere finds its nine animations");
        Expect(std::fabs(size(look, u"PreviousLongitude") - 1.5708f) < 0.001f && std::fabs(size(look, u"PreviousAltitude") - 0.7854f) < 0.001f && size(look, u"StoredLeftRightLookAngle") == 30, "and where the person looks");
        ScriptObject &limits = make(u"SHGame.AnimNotifyLookInfo"), &other_limits = make(u"SHGame.AnimNotifyLookInfo");
        size(limits, u"LeftRightLookAngle") = 50, size(limits, u"UpDownLookAngle") = 60, size(other_limits, u"UpDownLookAngle") = 70;
        more(run, u"Notifies"), more(run, u"Notifies").Get<ScriptObject*>(u"Notify") = &limits, more(run, u"Notifies").Get<ScriptObject*>(u"Notify") = &other_limits;
        yes(look, u"bPosesOnly") = true, yes(look, u"bAdditiveBlend") = true, yes(look, u"bAimFlipInProgress") = true, start(look);
        const std::vector<BoneAtom> begins = list(look, u"m_BoneAtoms", BoneAtom{});
        const auto is_atom = [](const BoneAtom& a, Vector place, float w) { return std::fabs(a.place.x - place.x) + std::fabs(a.place.y - place.y) + std::fabs(a.place.z - place.z) + std::fabs(std::fabs(a.turn.w) - w) < 0.001f; };
        Expect(size(look, u"LeftRightLookAngle") == 50 && size(look, u"UpDownLookAngle") == 60 && size(look, u"StoredLeftRightLookAngle") == 50 && yes(look, u"bAimFlipInProgress") && yes(look, u"bEnableCaching"), "its limits from the first animation that has some");
        Expect(begins.size() == 36 && is_atom(begins[1], { -2, 0, 0 }, 1) && is_atom(begins[17], {}, 1) && is_atom(begins[2], {}, 1) && says(0).Get<bool>(u"bAdditiveBlend") && !says(1).Get<bool>(u"bAdditiveBlend"), "how they begin, as what they add to the one in the middle");
        yes(look, u"bAdditiveBlend") = false, start(look);
        const std::vector<BoneAtom> whole = list(look, u"m_BoneAtoms", BoneAtom{});
        Expect(is_atom(whole[1], { 7, 2, 3 }, 0.70711f) && is_atom(whole[17], { 9, 2, 3 }, 0.70711f) && !says(0).Get<bool>(u"bAdditiveBlend"), "or as they are");
        ScriptObject& other_set = make(u"Engine.AnimSet");
        in(run, u"Outer") = &other_set, start(look);
        const bool mixed = yes(look, u"m_Valid");
        in(run, u"Outer") = &set, named(look, u"AnimNameRD") = name(u"fly"), start(look);
        const bool missing = yes(look, u"m_Valid");
        in(mesh, u"SkeletalMesh") = nullptr, start(look);
        Expect(!mixed && !missing && !yes(look, u"m_Valid"), "not of two sets, nor without one of them or without a mesh");
        in(mesh, u"SkeletalMesh") = &skin;
        ScriptObject& square = make(u"OurGameAnim.AnimNodeUV");
        for (const char16_t* n : nine)
            named(square, n) = name(u"run");
        size(run, u"SequenceLength") = 0, size(square, u"U") = 0.5f, start(square);
        Expect(yes(square, u"m_Valid") && yes(square, u"bEnableCaching") && std::fabs(size(square, u"m_MaxAnimSeqTime") - 0.0001f) < 1e-7f && size(square, u"U") == 0.5f, "a plain one, with animations of one moment");

        ScriptObject& aim = make(u"SHGame.AnimNodeLookMulti");
        const auto turn_to = [&](ScriptObject& node, float yaw, const char16_t* down, const char16_t* centre, const char16_t* up) {
            const Members e = more(node, u"Animations");
            e.Get<float>(u"Yaw") = yaw, e.Get<float>(u"PitchDown") = -100, e.Get<float>(u"PitchUp") = 95;
            e.Get<ScriptName>(u"AnimNameDown") = name(down), e.Get<ScriptName>(u"AnimNameCenter") = name(centre), e.Get<ScriptName>(u"AnimNameUp") = name(up);
        };
        start(aim);
        const bool empty = !yes(aim, u"bValid");
        turn_to(aim, 200, u"walk", u"walk", u"walk"), turn_to(aim, -30, u"run", u"walk", u"run"), turn_to(aim, 10, u"walk", u"walk", u"walk");
        Field<Vector>(machine, person, u"LookDirection") = { 1, 1, 0 }, start(aim);
        const auto entry = [&](int32_t i) { return at(aim, u"Animations", i); };
        Expect(empty && yes(aim, u"bValid") && list(aim, u"SortedAnimations", int32_t(0)) == std::vector<int32_t>{ 1, 2, 0 } && size(aim, u"YawMin") == -30 && size(aim, u"YawMax") == 180 && size(aim, u"PitchMin") == -90 && size(aim, u"PitchMax") == 90
                && size(aim, u"MaxAnimSeqLength") == 2 && !yes(aim, u"bEnableCaching"), "a node with animations side by side, from left to right");
        Expect(entry(1).Get<float>(u"PitchDown") == -70 && entry(1).Get<float>(u"PitchUp") == 70 && entry(0).Get<float>(u"PitchDown") == -90 && entry(1).Get<ScriptObject*>(u"AnimSeqDown") == &run && entry(1).Get<ScriptObject*>(u"AnimSeqCenter") == &walk
                && entry(1).Get<int32_t>(u"AnimLinkupIndexUp") == 0 && std::fabs(size(aim, u"TargetYaw") - 45) < 0.01f && size(aim, u"PreviousYaw") == size(aim, u"ActualYaw"), "with the limits of the last word that they have");
        yes(aim, u"bAdditive") = true, named(aim, u"ReferenceAnimName") = name(u"run"), start(aim);
        const bool compared = in(aim, u"ReferenceAnimSeq") == &run && count(aim, u"ReferenceAnimLinkupIndex") == 0 && yes(aim, u"bValid");
        yes(run, u"bIsAdditive") = true, start(aim);
        const bool unlike = !yes(aim, u"bValid");
        entry(1).Get<ScriptName>(u"AnimNameDown") = entry(1).Get<ScriptName>(u"AnimNameUp") = name(u"walk"), start(aim);
        const bool no_reference = yes(aim, u"bValid") && !in(aim, u"ReferenceAnimSeq");
        yes(walk, u"bIsAdditive") = true, yes(run, u"bIsAdditive") = false, start(aim);
        Expect(compared && unlike && no_reference && yes(aim, u"bValid") && !in(aim, u"ReferenceAnimSeq"), "all or none add, and those that do need nothing to compare with");
        entry(2).Get<ScriptName>(u"AnimNameUp") = name(u"fly"), start(aim);
        const bool lost = yes(aim, u"bValid");
        entry(2).Get<ScriptName>(u"AnimNameUp") = {}, start(aim);
        Expect(!lost && !yes(aim, u"bValid"), "nor without one of them");
        yes(walk, u"bIsAdditive") = false, size(run, u"SequenceLength") = 1;
        ScriptObject& plain_fan = make(u"OurGameAnim.AnimNodeUVMulti");
        turn_to(plain_fan, -200, u"run", u"run", u"run"), start(plain_fan);
        Expect(yes(plain_fan, u"bValid") && size(plain_fan, u"YawMin") == -180 && at(plain_fan, u"Animations", 0).Get<float>(u"PitchDown") == -90, "a plain one does not ask the animations");

        state.playing = false;

        // ---- Controls ----
        ScriptObject &hand = make(u"Engine.SkelControlBase"), &fingers = make(u"Engine.SkelControlBase"), &late = make(u"Engine.SkelControlBase");
        size(hand, u"BlendInTime") = 2, size(hand, u"BlendOutTime") = 4, size(hand, u"ControlStrength") = 0.25f, in(hand, u"NextControl") = &fingers, in(fingers, u"NextControl") = &late, size(late, u"ControlStrength") = 0.5f;
        SetControl(machine, hand, true);
        const bool only = size(hand, u"StrengthTarget") == 1 && size(hand, u"BlendTimeToGo") == 1.5f && size(hand, u"ControlStrength") == 0.25f && size(fingers, u"StrengthTarget") == 0;
        yes(hand, u"bPropagateSetActive") = true, SetControl(machine, hand, true);
        const bool followed = size(fingers, u"ControlStrength") == 1 && size(fingers, u"BlendTimeToGo") == 0 && size(late, u"StrengthTarget") == 0;
        SetControl(machine, hand, false);
        Expect(only && followed && size(hand, u"BlendTimeToGo") == 1 && size(hand, u"StrengthTarget") == 0 && size(fingers, u"ControlStrength") == 0, "a control takes hold and lets go");

        // ---- A whole tree ----
        ScriptObject &tree = make(u"OurGameAnim.CustomAnimTree"), &left = make(u"Engine.AnimNodeAdditiveBlending"), &right = make(u"Engine.AnimNodeAdditiveBlending"), &shared = playing(u"Engine.AnimNodeSequence", u"walk"), &alone_node = playing(u"Engine.AnimNodeSequence", u"run");
        children(tree, { &left, &right }), children(left, { &shared, &alone_node }), children(right, { &shared, nullptr });
        in(mesh, u"Animations") = &tree, count(mesh, u"TickTag") = 20, count(mesh, u"InitTag") = 3, state.search = 5;
        fill(mesh, u"AnimTickArray", Objects{ &one }), fill(mesh, u"AnimTickWeightsArray", Floats{ 0.5f }), fill(mesh, u"AnimTickRelevancyArray", std::vector<int32_t>{ 8 });
        for (const auto& [on, control] : { std::pair{ u"arm", &hand }, std::pair{ u"tail", &late }, std::pair{ u"arm", &late }, std::pair{ u"leg", &late } })
        {
            const Members head = more(tree, u"SkelControlLists");
            head.Get<ScriptName>(u"BoneName") = name(on), head.Get<ScriptObject*>(u"ControlHead") = control;
        }
        yes(fingers, u"bPostPhysicsController") = true;
        heard.clear(), StartTree(machine, state, mesh, false);
        const Objects in_order{ &tree, &left, &alone_node, &right, &shared };
        Expect(list(mesh, u"AnimTickArray", object) == in_order && list(tree, u"AnimTickArray", object) == in_order && count(shared, u"TickArrayIndex") == 4 && list(shared, u"ParentNodes", object) == Objects{ &left, &right } && list(tree, u"ParentNodes", object).empty()
                && in(alone_node, u"SkelComponent") == &mesh && yes(tree, u"bParentNodeArrayBuilt") && state.search == 6 && count(shared, u"SearchTag") == 6, "a tree lists each node after all of its parents");
        Expect(yes(mesh, u"bAnimTreeInitialised") && yes(mesh, u"bNeedsInstanceWeightUpdate") && count(mesh, u"InitTag") == 4 && count(mesh, u"TickTag") == 22 && count(shared, u"NodeTickTag") == 21 && heard == std::vector<int32_t>{ 1 } && weights(left) == Floats{ 1, 0 }
                && list(mesh, u"AnimTickRelevancyArray", 0) == std::vector<int32_t>(5) && list(mesh, u"AnimTickWeightsArray", 0.0f) == Floats{ 0.5f, 0, 0, 0, 0 }, "starts them, and tells its owner");
        const std::vector<uint8_t> steered{ 255, 255, 0, 3 }, after{ 255, 255, 0, 255 };
        Expect(list(mesh, u"SkelControlIndex", uint8_t(0)) == steered && list(mesh, u"PostPhysSkelControlIndex", uint8_t(0)) == after && list(mesh, u"SkelControlTickArray", object) == Objects{ &hand, &fingers, &late }, "which control steers which bone, some only after the physics");
        weigh(left, { 0.5f, 0.5f }), StartTree(machine, state, mesh, false);
        const bool not_again = weights(left)[0] == 0.5f && count(mesh, u"InitTag") == 4;
        fill(mesh, u"AnimTickArray", Objects{}), fill(tree, u"SkelControlLists", std::vector<std::byte>{});
        state.playing = true, StartTree(machine, state, mesh, true);
        Expect(not_again && weights(left)[0] == 1 && list(mesh, u"AnimTickArray", object) == in_order && count(mesh, u"TickTag") == 22 && state.search == 6 && list(mesh, u"SkelControlIndex", uint8_t(0)).empty(), "once, or again with what the tree knows already");
        fill(tree, u"RootMorphNodes", Objects{ nullptr }), StartTree(machine, state, mesh, true);
        fill(tree, u"RootMorphNodes", Objects{ &one });
        Expect(refused([&] { StartTree(machine, state, mesh, true); }) == 1, "not one that changes the mesh's shape");
        fill(tree, u"RootMorphNodes", Objects{}), state.playing = false;
        in(mesh, u"Animations") = &shared, heard.clear(), StartTree(machine, state, mesh, true);
        Expect(list(mesh, u"AnimTickArray", object) == Objects{ &shared } && list(shared, u"ParentNodes", object).empty() && heard.empty(), "a single animation in place of a tree");
        in(mesh, u"Animations") = nullptr, StartTree(machine, state, mesh, true);
        Expect(count(shared, u"NodeTickTag") == count(mesh, u"TickTag"), "or none");

        // ---- Stages ----
        ScriptObject &body = make(u"OurGameAnim.AnimSubTreeNode"), &stand = make(u"OurGameAnim.AnimSubTreeNode"), &graph = make(u"OurGameAnim.AnimGraph"), &scene = make(u"OurGameAnim.AnimStageNode");
        named(body, u"NodeName") = name(u"Body"), named(stand, u"NodeName") = name(u"Stand");
        ScriptObject &idle = playing(u"Engine.AnimNodeSequence", u"walk"), &wave = playing(u"Engine.AnimNodeSequence", u"run");
        children(body, { &idle, &wave }), children(stand, { &idle, nullptr }), children(scene, { &one, &body, &stand }), weigh(body, { 1, 1 }), weigh(scene, { 1, 1, 1 });
        for (const auto& [i, n] : { std::pair{ 0, u"Idle" }, std::pair{ 1, u"Wave" } })
            at(body, u"Children", i).Get<ScriptName>(u"Name") = at(stand, u"Children", i).Get<ScriptName>(u"Name") = name(n);
        ScriptObject &rest_state = make(u"OurGameAnim.AnimStateVolatile"), &plays = make(u"OurGameAnim.AnimStatePlay");
        in(scene, u"m_AnimGraph") = &graph, in(graph, u"m_InitialState") = &rest_state, in(plays, u"m_NextState") = &rest_state, in(plays, u"m_PrevState") = &one;
        fill(rest_state, u"m_OutputStates", Objects{ nullptr, &plays, nullptr }), fill(rest_state, u"m_SupportedRequest", std::vector<int32_t>{ 4, 5 }), fill(rest_state, u"m_OutputDrawY", std::vector<int32_t>{ 1, 2, 3, 4 });
        for (const char16_t* n : { u"m_ActiveState", u"m_TransitionState", u"m_PendingState", u"m_PreviousState", u"m_ActiveAction" })
            in(scene, n) = &one;
        more(scene, u"ActiveChild"), start(scene);
        Expect(in(scene, u"m_ActiveState") == &rest_state && !in(scene, u"m_TransitionState") && !in(scene, u"m_PendingState") && !in(scene, u"m_PreviousState") && !in(scene, u"m_ActiveAction") && Field<ScriptArray>(machine, scene, u"ActiveChild").count == 0
                && weights(scene) == Floats{ 0, 0, 0 } && weights(body) == Floats{ 0, 0 }, "a stage begins in the first state, and nothing on it moves the bones yet");
        Expect(in(plays, u"m_AnimStageNode") == &scene && in(rest_state, u"m_AnimStageNode") == &scene && in(graph, u"m_AnimStageNode") == &scene && !in(plays, u"m_PrevState") && list(rest_state, u"m_OutputStates", object) == Objects{ &plays }
                && list(rest_state, u"m_SupportedRequest", 0) == std::vector<int32_t>{ 5 } && list(rest_state, u"m_OutputDrawY", 0) == std::vector<int32_t>{ 1 } && Field<ScriptArray>(machine, rest_state, u"m_OutputKnotY").count == 1, "all states that lead from it know the stage, without ways to nowhere");

        // One that plays an animation and then goes on to another
        in(graph, u"m_InitialState") = &plays, named(plays, u"SubTreeName") = name(u"Body"), named(plays, u"LinkName") = name(u"Wave"), size(plays, u"BlendTime") = 0.5f, size(wave, u"CurrentTime") = 0.5f;
        kind(plays, u"RootMotionMode") = 1, kind(plays, u"RootMotionRotationMode") = 2, kind(plays, u"CollideWorld") = 1, kind(plays, u"CollideActors") = 2, yes(person, u"bBlockActors") = true, kind(mesh, u"RootMotionRotationMode") = 7;
        start(scene);
        const auto active = [&](int32_t i) { return at(scene, u"ActiveChild", i); };
        Expect(in(scene, u"m_TransitionState") == &plays && in(scene, u"m_PendingState") == &rest_state && !in(scene, u"m_ActiveState") && in(plays, u"AnimSubTreeNode") == &body && yes(wave, u"bPlaying") && size(wave, u"CurrentTime") == 0 && !yes(idle, u"bPlaying")
                && count(body, u"ActiveChildIndex") == 1 && !yes(plays, u"bAnimFinished"), "a first state that plays an animation");
        Expect(active(0).Get<int32_t>(u"Index") == 1 && active(0).Get<int32_t>(u"LinkIndex") == 1 && active(0).Get<float>(u"BlendTime") == 0.5f && active(0).Get<float>(u"BlendWeight") == 0 && active(0).Get<float>(u"TargetWeight") == 1, "which comes in within its time");
        Expect(kind(mesh, u"RootMotionMode") == 2 && kind(mesh, u"RootMotionRotationMode") == 1 && yes(person, u"bCollideWorld") && !yes(person, u"bBlockActors"), "and what may stop or move the person meanwhile");
        named(plays, u"LinkName") = {}, yes(idle, u"bLooping") = true, kind(plays, u"RootMotionMode") = 2, kind(plays, u"RootMotionRotationMode") = 1, kind(plays, u"CollideWorld") = kind(plays, u"CollideActors") = 0, start(scene);
        const bool first_link = active(0).Get<int32_t>(u"LinkIndex") == 0 && yes(plays, u"bAnimFinished") && kind(mesh, u"RootMotionMode") == 0 && kind(mesh, u"RootMotionRotationMode") == 0 && yes(person, u"bCollideWorld");
        yes(idle, u"bLooping") = false, yes(plays, u"bFinishState") = true, kind(plays, u"RootMotionMode") = 3, kind(plays, u"RootMotionRotationMode") = 0, start(scene);
        Expect(first_link && yes(plays, u"bAnimFinished") && kind(mesh, u"RootMotionMode") == 3 && kind(mesh, u"RootMotionRotationMode") == 0, "the first animation if it has no name; one that loops is never waited for");
        const auto nothing_plays = [&] { start(scene); return Field<ScriptArray>(machine, scene, u"ActiveChild").count == 0 && yes(plays, u"bAnimFinished"); };
        named(plays, u"SubTreeName") = name(u"Stand"), named(plays, u"LinkName") = name(u"Wave");
        const bool no_animation = nothing_plays();
        named(plays, u"SubTreeName") = name(u"Tail");
        const bool no_branch = nothing_plays() && !in(plays, u"AnimSubTreeNode");
        named(plays, u"SubTreeName") = {};
        const bool no_name = nothing_plays();
        named(plays, u"SubTreeName") = name(u"Body"), in(mesh, u"Owner") = nullptr;
        Expect(no_animation && no_branch && no_name && nothing_plays(), "nothing without an animation, a branch, a name or a person");
        in(mesh, u"Owner") = &person;

        // Going over to another animation
        fill(scene, u"ActiveChild", std::vector<std::byte>{});
        ScriptObject& data = make(u"OurGameAnim.AnimMetaData_SetBlendTime");
        const auto go = [&](int32_t branch, int32_t child, float seconds, bool anew = true, bool exact = false, bool plays_it = true) {
            PlayBranch(machine, state, scene, branch, child, seconds, plays_it, anew, exact);
            const int32_t n = Field<ScriptArray>(machine, scene, u"ActiveChild").count;
            return n ? active(n - 1).Get<float>(u"BlendTime") : -1.0f;
        };
        Expect(go(-1, 0, 1) == -1 && go(3, 0, 1) == -1 && go(0, 0, 1) == -1 && go(1, 2, 1) == -1 && go(1, -1, 1) == -1, "nowhere else than to a child of a branch");
        for (int i = 0; i < 2; i++)
            more(body, u"SubTreeInfos");
        const auto described = [&](int32_t i) { return at(body, u"SubTreeInfos", i); };
        described(0).Get<float>(u"BlendTime") = 0.7f, described(0).Get<uint8_t>(u"BlendType") = 3, kind(body, u"BlendType") = 4, kind(stand, u"BlendType") = 5;
        const float told = go(1, 0, 1), exact = go(1, 1, 1, true, true);
        const uint8_t curve = active(0).Get<uint8_t>(u"BlendType");
        const float exactly = go(1, 0, 1, true, true);
        fill(scene, u"ActiveChild", std::vector<std::byte>{}), (void)go(1, 0, 1), (void)go(1, 1, 1, true, true);
        described(0).Get<float>(u"BlendTime") = 0;
        (void)go(2, 0, 1);
        Expect(told == 0.7f && exact == 1 && exactly == 1 && curve == 3 && active(2).Get<uint8_t>(u"BlendType") == 5, "the time and curve that the branch says");
        in(wave, u"AnimSeq") = &run, fill(run, u"MetaData", Objects{ nullptr, &one, &data }), size(data, u"BlendTime") = 0.9f;
        const float by_animation = go(1, 1, 1);
        active(3).Get<float>(u"BlendWeight") = 0.25f, active(0).Get<float>(u"BlendWeight") = 0.5f;
        const float on_its_way = go(1, 1, 1, true, true);
        const int32_t four = Field<ScriptArray>(machine, scene, u"ActiveChild").count;
        active(3).Get<float>(u"TargetWeight") = 0, described(1).Get<bool>(u"bAdditiveBlend") = true;
        const float back = go(1, 1, 2, true, true);
        const bool returns = active(3).Get<float>(u"TargetWeight") == 1 && Field<ScriptArray>(machine, scene, u"ActiveChild").count == 4;
        active(3).Get<float>(u"TargetWeight") = 0, described(1).Get<bool>(u"bAdditiveBlend") = false;
        (void)go(1, 1, 2, true, true);
        Expect(by_animation == 0.9f && on_its_way == 0.75f && four == 4 && back == 1.5f && returns && Field<ScriptArray>(machine, scene, u"ActiveChild").count == 5, "or the animation; one that is on its way already goes on, one on its way out only if it adds");
        Expect(active(0).Get<float>(u"TargetWeight") == 0 && active(0).Get<float>(u"BlendTime") == 0.5f * 0.2f && active(1).Get<float>(u"TargetWeight") == 1, "the oldest has to go when there are too many");
        yes(wave, u"bLooping") = true, size(wave, u"CurrentTime") = 0.75f, size(wave, u"PreviousTime") = 0.5f, yes(wave, u"bPlaying") = false;
        (void)go(1, 1, 1, true, true, false);
        const bool silent = !yes(wave, u"bPlaying");
        (void)go(1, 1, 1, false);
        const bool goes_on_looping = size(wave, u"CurrentTime") == 0.75f && size(wave, u"PreviousTime") == 0.5f && yes(wave, u"bPlaying");
        (void)go(1, 1, 1);
        const float from_start = size(wave, u"CurrentTime");
        yes(wave, u"bLooping") = false, size(wave, u"CurrentTime") = 0.75f, (void)go(1, 1, 1, false);
        Expect(from_start == 0 && silent && goes_on_looping && size(wave, u"CurrentTime") == 0, "one that loops goes on from where it was, if it need not begin anew");

        // Standing, with the left hand on a weapon
        ScriptObject &standing = make(u"SHGame.AnimStateStand"), &hands = make(u"SHGame.SHInventoryController"), &weapon = make(u"SHGame.SHInventory_Weapon"), &spec = make(u"SHGame.SHInventoryDef_WeaponSpec"), &grip = make(u"Engine.SkelControlBase");
        in(graph, u"m_InitialState") = &standing, yes(standing, u"bTurnEndNotify") = true, size(standing, u"PawnMovingTime") = 3, Inside(machine, standing, u"StandTurnInfo").Get<uint8_t>(u"TurnState") = 2;
        named(grip, u"ControlName") = name(u"LeftHandIK"), size(grip, u"BlendInTime") = 0.5f;
        {
            const Members head = more(tree, u"SkelControlLists");
            head.Get<ScriptObject*>(u"ControlHead") = &late, in(late, u"NextControl") = &grip;
        }
        in(mesh, u"Animations") = &tree, in(mesh, u"LocomotionStyle") = nullptr, start(scene);
        Expect(in(standing, u"StandTreeNode") == &stand && kind(mesh, u"RootMotionMode") == 3 && kind(mesh, u"RootMotionRotationMode") == 1 && !yes(standing, u"bTurnEndNotify") && size(standing, u"PawnMovingTime") == 0
                && Inside(machine, standing, u"StandTurnInfo").Get<uint8_t>(u"TurnState") == 0 && !yes(mesh, u"bIsLeftHandIK"), "a person who stands");
        in(person, u"m_InventoryController") = &hands, start(scene);
        const Members held_there = more(hands, u"m_AttachPoints");
        start(scene);
        held_there.Get<ScriptObject*>(u"m_Weapon") = &weapon;
        const int no_spec = refused([&] { start(scene); });
        in(weapon, u"m_WeaponSpec") = &spec;
        const auto uses = [&](uint8_t use) { Inside(machine, spec, u"m_20Animation").Get<uint8_t>(u"m_UseIK") = use; start(scene); return yes(mesh, u"bIsLeftHandIK"); };
        const bool never = uses(0), not_aiming = uses(1);
        size(late, u"StrengthTarget") = 0.125f;
        const bool always = uses(2), taken = size(grip, u"BlendTimeToGo") == 0.5f && size(grip, u"StrengthTarget") == 1 && size(late, u"StrengthTarget") == 0.125f;
        yes(mesh, u"bIsAiming") = true;
        const bool aiming = uses(1);
        in(mesh, u"LocomotionStyle") = style, yes(style_says, u"bNoLeftHandIK") = true;
        const bool not_this_way = uses(2), let_go = size(grip, u"StrengthTarget") == 0;
        yes(style_says, u"bNoLeftHandIK") = false;
        Expect(no_spec == 2 && !never && !not_aiming && always && taken && aiming && !not_this_way && let_go, "and holds a weapon with both hands if it is that kind");
        size(grip, u"StrengthTarget") = 0.5f, yes(mesh, u"bIsLeftHandIK") = true, SetLeftHand(machine, mesh, true, false);
        const bool same = size(grip, u"StrengthTarget") == 0.5f;
        SetLeftHand(machine, mesh, true, true);
        Expect(same && size(grip, u"StrengthTarget") == 1, "again only if it must be");

        // States that keep the hands or the eyes busy: from the tree's first stage on through the last child of each
        at(tree, u"Children", 0).Get<ScriptObject*>(u"Anim") = &stage, at(stage, u"Children", 0).Get<ScriptObject*>(u"Anim") = &scene;
        ScriptObject &busy = make(u"SHGame.AnimStateTrajectory"), &styled = make(u"SHGame.AnimStateLocomotionStyle");
        in(stage, u"m_ActiveState") = &rest_state, in(stage, u"m_TransitionState") = &styled, in(scene, u"m_ActiveState") = &busy, in(scene, u"m_TransitionState") = &plays;
        yes(style_says, u"bLooking") = true;
        const int through = refused([&] { LetLook(machine, mesh, false); });
        in(scene, u"m_TransitionState") = nullptr;
        Expect(through == 0 && refused([&] { LetLook(machine, mesh, false); }) == 1, "what other states forbid is not known for all");
        in(scene, u"m_ActiveState") = &standing;

        // Walking about
        ScriptObject& walking = make(u"SHGame.AnimStateLocomotion");
        in(graph, u"m_InitialState") = &walking, named(walking, u"m_Name") = name(u"Body"), kind(walking, u"PawnState") = 33, kind(walking, u"LocomotionState") = 4, in(walking, u"AttackAction") = &one;
        struct Bits
        {
            uint32_t high, low;
        };
        const ObjectVariable& state_data = *person.type->by_name.at({ world.Names().Index(u"m_PawnStateData"), 0 });
        ScriptObject** const all_data = reinterpret_cast<ScriptObject**>(person.data + state_data.offset);
        std::fill(all_data, all_data + 64, &one), Field<Bits>(machine, person, u"m_PawnState") = { 1, 0xFFFFFFFF };
        yes(style_says, u"bLooking") = false, yes(mesh, u"bIsLooking") = false, kind(mesh, u"RootMotionMode") = 0, start(scene);
        const Bits now = Field<Bits>(machine, person, u"m_PawnState");
        Expect(now.high == 3 && now.low == 0xFF87FFFF && !all_data[19] && !all_data[22] && !all_data[33] && all_data[18] == &one && all_data[23] == &one, "a person who walks about is in one state and no longer in others");
        Expect(in(walking, u"LocomotionTreeNode") == &body && kind(walking, u"LocomotionState") == 0 && !in(walking, u"AttackAction") && yes(walking, u"CanChangeState") && yes(walking, u"ShouldClearPawnState") && kind(mesh, u"RootMotionMode") == 3 && !yes(mesh, u"bIsLooking"), "and has a branch of the body for it");
        yes(style_says, u"bLooking") = true, yes(mesh, u"bReverseCamera") = true, LetLook(machine, mesh, false);
        const bool later = yes(mesh, u"bIsLookingOld") && !yes(mesh, u"bIsLooking");
        yes(mesh, u"bReverseCamera") = false, LetLook(machine, mesh, false);
        const bool looks = yes(mesh, u"bIsLooking");
        in(late, u"NextControl") = &make(u"Engine.SkelControlLookAt");
        Expect(later && looks && refused([&] { LetLook(machine, mesh, true); }) == 0 && size(*in(late, u"NextControl"), u"StrengthTarget") == 1, "the eyes");
        in(late, u"NextControl") = nullptr;
        kind(walking, u"PawnState") = 11;
        const int special = refused([&] { start(scene); });
        in(graph, u"m_InitialState") = &busy;
        const int thrown = refused([&] { start(scene); });
        Expect(special == 0 && thrown == 1, "a state for somebody who is not there");
        in(graph, u"m_InitialState") = nullptr, start(scene);
        const bool no_first = !in(scene, u"m_ActiveState") && !in(scene, u"m_TransitionState");
        in(scene, u"m_AnimGraph") = nullptr, start(scene);
        Expect(no_first && !in(scene, u"m_ActiveState"), "a stage without states");

        // ---- Hands and feet on objects ----
        {
            const auto places = [&](ScriptObject& o, const char16_t* n) -> Matrix& { return Field<Matrix>(machine, o, n); };
            const auto place = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
            const auto moved = [](Vector v) { return ToMatrix({ 0, 0, 0, 1 }, v); };
            const auto is_at = [](const Matrix& a, float x, float y, float z) { return a.m[3][0] == x && a.m[3][1] == y && a.m[3][2] == z; };
            ScriptObject &reach = make(u"OurGameAnim.AnimNodeIK"), &frame = make(u"OurGameAnim.IKSkeleton"), &hand = make(u"OurGameAnim.IKBone"), &trunk = make(u"OurGameAnim.IKBone"), &foot = make(u"OurGameAnim.IKBone"), &stray = make(u"OurGameAnim.IKBone"), &nameless = make(u"OurGameAnim.IKBone");
            ScriptObject &grip = make(u"OurGameAnim.IKTaskPosition"), &lost = make(u"OurGameAnim.IKTaskPosition"), &balance = make(u"OurGameAnim.IKTaskBalance"), &solver = make(u"OurGameAnim.IKSolverAnal");
            start(reach);
            in(reach, u"Skeleton") = &frame, in(frame, u"Solver") = &solver;
            fill(frame, u"Bones", Objects{ &trunk, &hand, &foot, &stray, &nameless }), fill(frame, u"Tasks", Objects{ nullptr, &grip, &lost, &balance });
            named(trunk, u"MeshBoneName") = name(u"root"), named(hand, u"MeshBoneName") = name(u"arm"), named(foot, u"MeshBoneName") = name(u"leg"), named(stray, u"MeshBoneName") = name(u"tail");
            for (ScriptObject* bone : { &trunk, &hand, &foot, &stray })
                places(*bone, u"TransformToMeshBone") = moved({ 0, 0, 0 });
            places(hand, u"TransformToMeshBone") = moved({ 0, 1, 0 }), places(foot, u"TransformToMeshBone").m[0][0] = 3, count(nameless, u"MeshBoneIdx") = 5;
            in(hand, u"Parent") = &foot, places(foot, u"WorldMatrix") = moved({ 0, 0, 0 }), fill(hand, u"Children", Objects{ &trunk });
            named(grip, u"BoneName") = name(u"arm"), place(grip, u"RelativeLocation") = { 1, 2, 3 }, yes(grip, u"bEnabled") = yes(lost, u"bEnabled") = true, named(lost, u"BoneName") = name(u"tail2");
            size(solver, u"VecF") = 2, count(solver, u"LDof") = count(solver, u"RDof") = 3, count(foot, u"TaskMask") = 64;
            places(mesh, u"LocalToWorld") = moved({ 100, 0, 0 });
            fill(mesh, u"SpaceBases", std::vector<BoneAtom>{ { { 0, 0, 0, 1 }, { 0, 0, 1 }, 1 }, { { 0, 0, 0, 1 }, { 0, 0, 5 }, 1 }, { { 0, 0, 0, 1 }, { 3, 0, 5 }, 2 } });
            start(reach);
            Expect(count(hand, u"MeshBoneIdx") == 2 && count(stray, u"MeshBoneIdx") == -1 && count(nameless, u"MeshBoneIdx") == -1 && in(hand, u"Parent") == nullptr && in(stray, u"Skeleton") == &frame && list(hand, u"Children", object).empty(), "the bones find theirs in the mesh; the root carries none");
            Expect(is_at(places(trunk, u"WorldMatrix"), 100, 0, 1) && is_at(places(hand, u"WorldMatrix"), 103, 2, 5) && places(hand, u"WorldMatrix").m[0][0] == 2 && is_at(places(hand, u"FrameMatrix"), 103, 2, 5), "where the pose has them");
            Expect(is_at(places(foot, u"FrameMatrix"), 0, 0, -5) && places(foot, u"WorldMatrix").m[3][3] == 0, "or the rest, if the pose does not know the bone");
            Expect(places(foot, u"FrameMatrix").m[0][0] == 3, "with its own turn and size");
            const Vector goal = place(grip, u"GoalLocation");
            Expect(goal.x == 105 && goal.y == 6 && goal.z == 11 && in(grip, u"Bone") == &hand && yes(grip, u"bEnabled") && !yes(lost, u"bEnabled") && !in(lost, u"Bone") && in(lost, u"Skeleton") == &frame, "the tasks hold on to where their bones are");
            Expect(count(grip, u"Index") == 1 && count(grip, u"IdMask") == 2 && count(hand, u"TaskMask") == 10 && count(foot, u"TaskMask") == 8, "and each bone knows its tasks");
            Expect(yes(solver, u"bInitialized") && size(solver, u"VecF") == 0 && count(solver, u"LDof") == 0 && count(solver, u"RDof") == 0, "the solver");
            // A chain: the body carries the arm
            skeleton.parents = { 0, 0, 1, 2 }, named(trunk, u"MeshBoneName") = name(u"body"), size(solver, u"VecF") = 4;
            fill(frame, u"Bones", Objects{ &trunk, &foot });
            start(reach);
            Expect(in(foot, u"Parent") == &trunk && list(trunk, u"Children", object) == Objects{ &foot } && is_at(places(foot, u"FrameMatrix"), 0, 0, -5) && size(solver, u"VecF") == 4, "a bone above that is not the nearest");
            named(grip, u"BoneName") = name(u"leg");
            start(reach);
            Expect(is_at(places(foot, u"WorldMatrix"), 100, 0, 0) && place(grip, u"GoalLocation").z == 3 && count(trunk, u"TaskMask") == 10 && count(foot, u"TaskMask") == 10, "a place worked out from the bone above, and a task for both");
            fill(mesh, u"SpaceBases", std::vector<BoneAtom>{ {}, { { 0, 0, 0, 1 }, { 0, 0, 5 }, 1 }, {}, { { 0, 0, 0, 1 }, { 1, 0, 0 }, 1 } });
            start(reach);
            Expect(is_at(places(foot, u"WorldMatrix"), 101, 0, 0) && is_at(places(foot, u"FrameMatrix"), 1, 0, -5), "as the bone above sees it");
            ScriptObject& turned = make(u"OurGameAnim.IKTaskRotation");
            fill(frame, u"Tasks", Objects{ &turned });
            const int turning = refused([&] { start(reach); });
            fill(frame, u"Tasks", Objects{}), fill(foot, u"Limits", Objects{ &turned });
            Expect(turning == 1 && refused([&] { start(reach); }) == 1, "what no skeleton of the title has");
            in(mesh, u"SkeletalMesh") = nullptr, count(foot, u"MeshBoneIdx") = 77, start(reach);
            Expect(count(foot, u"MeshBoneIdx") == 77, "not without a mesh");
            in(mesh, u"SkeletalMesh") = &skin, skeleton.parents = { 0, 0, 1, 0 };
        }

        // ---- Choices ----
        {
            ScriptObject& maybe = make(u"OurGameAnim.AnimNodeBlendRandom");
            children(maybe, { nullptr, nullptr, nullptr });
            {
                const Members first = more(maybe, u"RandomInfo");
                first.Get<float>(u"Chance") = 2, first.Get<float>(u"BlendTime") = 0;
            }
            const auto chosen = [&](float least, float most) { // with a roll in this part of 0..1
                for (machine.random.seed = 1;; machine.random.seed++)
                {
                    const auto seed = machine.random.seed;
                    const float roll = float(machine.random.Next()) * 0x1.0002p-15f;
                    machine.random.seed = seed;
                    if (roll > least && roll < most)
                        break;
                }
                start(maybe);
                return count(maybe, u"ActiveChildIndex");
            };
            const int32_t first_of = chosen(0.1f, 0.45f), second_of = chosen(0.55f, 0.7f), third_of = chosen(0.8f, 0.95f);
            const Members new_one = at(maybe, u"RandomInfo", 2);
            Expect(first_of == 0 && second_of == 1 && third_of == 2 && new_one.Get<float>(u"Chance") == 1 && new_one.Get<float>(u"BlendTime") == 0.25f, "one of several, by their chances");
            for (int32_t i = 0; i < 3; i++)
                at(maybe, u"RandomInfo", i).Get<float>(u"Chance") = 0;
            Expect(refused([&] { start(maybe); }) == 2, "but not without any");
        }

        // ---- Copies ----
        {
            ScriptObject &first_tree = make(u"OurGameAnim.CustomAnimTree"), &play_stage = make(u"OurGameAnim.AnimStageNode"), &body_parts = make(u"OurGameAnim.AnimSubTreeNode"), &last_stage = make(u"OurGameAnim.AnimStageNode"), &mix = make(u"Engine.AnimNodeAdditiveBlending");
            ScriptObject &stands = playing(u"Engine.AnimNodeSequence", u"walk"), &slot = make(u"Engine.AnimNodeSpecialSlot"), &outside = playing(u"Engine.AnimNodeSequence", u"run"), &shared = make(u"Engine.AnimNodeAdditiveBlending");
            children(first_tree, { &play_stage }), children(play_stage, { &body_parts, &last_stage }), children(body_parts, { &mix, nullptr, &shared }), children(shared, { nullptr }), children(mix, { &stands, nullptr, nullptr }), children(last_stage, { &slot, &shared });
            more(body_parts, u"SubTreeInfos").Get<bool>(u"bConnectFreeInputs") = true, more(body_parts, u"SubTreeInfos"), more(body_parts, u"SubTreeInfos");
            fill(play_stage, u"ParentNodes", Objects{ &first_tree }), fill(body_parts, u"ParentNodes", Objects{ &play_stage }), fill(stands, u"ParentNodes", Objects{ &mix, &outside });
            fill(first_tree, u"AnimTickArray", Objects{ &play_stage, &stands, &outside }), yes(first_tree, u"bParentNodeArrayBuilt") = true;
            count(stands, u"Passing") = 5, count(first_tree, u"Passing2") = 6, count(first_tree, u"Passing") = 6;
            {
                const Members group = more(first_tree, u"AnimGroups");
                group.Get<ScriptObject*>(u"SynchMaster") = group.Get<ScriptObject*>(u"NotifyMaster") = &stands, group.Get<float>(u"RateScale") = 3;
                ResizeArray(*group.Type().by_name.at({ world.Names().Index(u"SeqNodes"), 0 })->element, group.Get<ScriptArray>(u"SeqNodes"), 2);
            }
            ScriptObject &wrist = make(u"Engine.SkelControlBase"), &elbow = make(u"Engine.SkelControlBase"), &shoulder = make(u"Engine.SkelControlBase");
            in(wrist, u"NextControl") = &elbow, in(elbow, u"NextControl") = &shoulder;
            more(first_tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &wrist, more(first_tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &elbow, more(first_tree, u"SkelControlLists");
            ScriptObject &plan = make(u"OurGameAnim.AnimGraph"), &standing = make(u"SHGame.AnimStateStand"), &going = make(u"OurGameAnim.AnimStateTransition"), &there = make(u"OurGameAnim.AnimStateVolatile");
            in(play_stage, u"m_AnimGraph") = &plan, in(plan, u"m_InitialState") = &standing, fill(standing, u"m_OutputStates", Objects{ &going, nullptr }), in(going, u"m_NextState") = &there, fill(there, u"m_OutputStates", Objects{ &standing });
            Inside(machine, standing, u"StandTurnInfo").Get<float>(u"TurnAngle") = 9, size(standing, u"PawnMovingTime") = 8, Inside(machine, standing, u"TurnParams").Get<float>(u"TurnAngle") = 7;
            ScriptObject &plan_too = make(u"OurGameAnim.AnimGraph"), &alone = make(u"OurGameAnim.AnimStateVolatile");
            in(last_stage, u"m_AnimGraph") = &plan_too, in(plan_too, u"m_InitialState") = &alone;

            const size_t before_copy = world.Made().size();
            ScriptObject& copy = CopyTree(machine, state, first_tree, nullptr);
            const auto below = [&](ScriptObject& node, int32_t i) -> ScriptObject& { return *at(node, u"Children", i).Get<ScriptObject*>(u"Anim"); };
            ScriptObject &new_stage = below(copy, 0), &new_parts = below(new_stage, 0), &new_mix = below(new_parts, 0), &new_stands = below(new_mix, 0), &new_last = below(new_stage, 1);
            const auto is_new = [&](ScriptObject& o, ScriptObject& of, ScriptObject& outer) { return &o != &of && o.type == of.type && in(o, u"Outer") == &outer && o.object_template && o.object_template == in(o, u"ObjectArchetype") && o.object_template != &of; };
            Expect(world.Made().size() - before_copy == 8 + 3 + 6 && copy.object_template == &first_tree && in(copy, u"ObjectArchetype") == &first_tree && in(copy, u"Outer") && in(copy, u"Outer") != &first_tree, "a new tree with all that belongs to it");
            Expect(is_new(new_stage, play_stage, copy) && is_new(new_parts, body_parts, copy) && is_new(new_mix, mix, copy) && is_new(new_stands, stands, copy) && is_new(new_last, last_stage, copy) && is_new(below(new_last, 0), slot, copy), "each node once");
            Expect(&below(new_parts, 2) == &below(new_last, 1) && !at(below(new_parts, 2), u"Children", 0).Get<ScriptObject*>(u"Anim"), "also one with two parents; its place stays free");
            Expect(&below(new_mix, 1) == &new_stage && &below(new_mix, 2) == &new_stage && at(mix, u"Children", 2).Get<ScriptObject*>(u"Anim") == &play_stage && !at(new_parts, u"Children", 1).Get<ScriptObject*>(u"Anim"), "with branches that lead to the new stage");
            Expect(named(new_stands, u"AnimSeqName") == name(u"walk") && count(new_stands, u"Passing") == 5 && count(copy, u"Passing") == 0 && count(copy, u"Passing2") == 0, "the tree starts afresh and its nodes do not");
            Expect(list(new_stage, u"ParentNodes", object) == Objects{ &copy } && list(new_stands, u"ParentNodes", object) == Objects{ &new_mix, nullptr } && list(copy, u"AnimTickArray", object) == Objects{ &new_stage, &new_stands, nullptr } && yes(copy, u"bParentNodeArrayBuilt"), "parents and order");
            const Members new_group = at(copy, u"AnimGroups", 0);
            Expect(!new_group.Get<ScriptObject*>(u"SynchMaster") && !new_group.Get<ScriptObject*>(u"NotifyMaster") && new_group.Get<ScriptArray>(u"SeqNodes").count == 0 && new_group.Get<float>(u"RateScale") == 3, "nobody leads a group yet");
            const auto head = [&](ScriptObject& tree, int32_t i) { return at(tree, u"SkelControlLists", i).Get<ScriptObject*>(u"ControlHead"); };
            Expect(is_new(*head(copy, 0), wrist, copy) && in(*head(copy, 0), u"NextControl") == head(copy, 1) && is_new(*head(copy, 1), elbow, copy) && is_new(*in(*head(copy, 1), u"NextControl"), shoulder, copy) && !head(copy, 2) && head(first_tree, 0) == &wrist && in(wrist, u"NextControl") == &elbow, "controls");
            ScriptObject &new_plan = *in(new_stage, u"m_AnimGraph"), &new_standing = *in(new_plan, u"m_InitialState");
            const Objects out = list(new_standing, u"m_OutputStates", object);
            Expect(is_new(new_plan, plan, new_stage) && is_new(new_standing, standing, new_stage) && out.size() == 2 && !out[1] && is_new(*out[0], going, new_stage) && list(*in(*out[0], u"m_NextState"), u"m_OutputStates", object) == Objects{ &new_standing }, "states, in a circle");
            Expect(Inside(machine, new_standing, u"StandTurnInfo").Get<float>(u"TurnAngle") == 0 && size(new_standing, u"PawnMovingTime") == 8 && Inside(machine, new_standing, u"TurnParams").Get<float>(u"TurnAngle") == 7 && Inside(machine, standing, u"StandTurnInfo").Get<float>(u"TurnAngle") == 9, "which forget only how the person was turning");
            Expect(is_new(*in(new_last, u"m_AnimGraph"), plan_too, new_last) && is_new(*in(*in(new_last, u"m_AnimGraph"), u"m_InitialState"), alone, new_last), "also those of the stage at the end");
            yes(first_tree, u"bParentNodeArrayBuilt") = false;
            Expect(!yes(CopyTree(machine, state, first_tree, &mesh), u"bParentNodeArrayBuilt") && refused([&] { fill(first_tree, u"RootMorphNodes", Objects{ &outside }), CopyTree(machine, state, first_tree, nullptr); }) == 1, "no shapes yet");
            fill(first_tree, u"RootMorphNodes", Objects{ nullptr });
            Expect(refused([&] { CopyTree(machine, state, first_tree, nullptr); }) == 0, "but a place without one");
            ScriptObject& aims = make(u"Engine.AnimNodeAimOffset");
            at(mix, u"Children", 2).Get<ScriptObject*>(u"Anim") = &aims;
            Expect(refused([&] { CopyTree(machine, state, first_tree, nullptr); }) == 1, "and no aiming by profiles");
            ScriptObject& plain = make(u"Engine.AnimTree");
            children(plain, { &play_stage }), at(mix, u"Children", 2).Get<ScriptObject*>(u"Anim") = nullptr;
            Expect(in(below(CopyTree(machine, state, plain, nullptr), 0), u"m_AnimGraph") == &plan, "a plain tree does not look after states");

            // The slots of a person's tree
            RegisterTrees(machine, state);
            fill(mesh, u"AnimTickArray", Objects{ &slot, &mix, nullptr });
            for (int i = 0; i < 2; i++)
            {
                std::byte block[16] = {};
                machine.Call(person, *machine.FindFunction(person, name(u"CacheAnimNodes")), block, nullptr);
            }
            Expect(list(person, u"SlotNodes", object) == Objects{ &slot, nullptr, &slot, nullptr }, "slots");

            // A mesh gets one
            ScriptObject &small = make(u"Engine.AnimTree"), &waits = playing(u"Engine.AnimNodeSequence", u"walk"), &gap = make(u"Engine.AnimNodeSpecialSlot");
            children(small, { &waits }), in(waits, u"AnimSeq") = &walk;
            const char16_t* const lists[] = { u"AnimTickArray", u"AnimAlwaysTickArray", u"SkelControlTickArray", u"ActiveMorphs", u"ActiveCurveMorphs" };
            for (const char16_t* n : lists)
                fill(mesh, n, Objects{ &gap });
            in(mesh, u"Animations") = &first_tree, yes(mesh, u"bAnimTreeInitialised") = true, heard.clear();
            GiveTree(machine, state, mesh, &small);
            ScriptObject* const given = in(mesh, u"Animations");
            Expect(given && is_new(below(*given, 0), waits, *given) && in(*given, u"Outer") == &mesh && in(mesh, u"AnimTreeTemplate") == &small && yes(mesh, u"bAnimTreeInitialised") && in(below(*given, 0), u"SkelComponent") == &mesh && !in(below(*given, 0), u"AnimSeq") && in(waits, u"AnimSeq") == &walk, "a mesh gets a tree of its own, which has started");
            Expect(list(mesh, u"AnimTickArray", object).size() == 2 && list(mesh, u"AnimAlwaysTickArray", object).empty() && list(mesh, u"ActiveMorphs", object).empty() && list(mesh, u"ActiveCurveMorphs", object).empty() && !heard.empty() && heard.back() == 4, "nothing is left of the one before, and its owner hears of it");
            fill(mesh, u"SkelControlTickArray", Objects{ &gap }), heard.clear();
            GiveTree(machine, state, mesh, nullptr);
            Expect(!in(mesh, u"Animations") && !in(mesh, u"AnimTreeTemplate") && !yes(mesh, u"bAnimTreeInitialised") && list(mesh, u"AnimTickArray", object).empty() && list(mesh, u"SkelControlTickArray", object).empty() && heard == std::vector<int32_t>{ 4 }, "or none");
            in(mesh, u"Owner") = nullptr, heard.clear(), GiveTree(machine, state, mesh, nullptr), in(mesh, u"Owner") = &person;
            fill(mesh, u"AnimTickArray", Objects{ &gap, nullptr, &waits });
            Expect(heard.empty() && ends(waits, [&] { GiveTree(machine, state, mesh, nullptr); }), "nobody to tell, and a film for the camera that ends");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        g_failures++;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

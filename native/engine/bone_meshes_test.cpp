// Meshes with bones in the world, made here: a person with a mesh that moves by an animation, something in its hand and a rider on its back.

#include "animation_trees.h"
#include "animations.h"
#include "bone_meshes.h"
#include "components.h"
#include "face_meshes.h"
#include "poses.h"
#include "test_types.h"

#include <algorithm>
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

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const auto with = [&](std::vector<Member> all, std::initializer_list<const char*> flags, std::initializer_list<const char*> objects = {}, std::initializer_list<const char*> lists = {}, std::initializer_list<const char*> reals = {}) {
            for (const char* n : flags)
                all.push_back(Flag(n));
            for (const char* n : objects)
                all.push_back(One(n, root));
            for (const char* n : lists)
                all.push_back(t.Things(n));
            for (const char* n : reals)
                all.push_back(Real(n));
            return all;
        };
        const int32_t note = build.Add(root, "Note", 0, kDefined | kNative, { { "Number", "IntProperty", kParameter } }, nullptr).object;
        std::vector<Member> outer{ One("Outer", root), Named("Name"), One("ObjectArchetype", root) };
        m.PutName(m.Data(build.AddClass("Object", 0, outer, { { "Note", note } }, 0, "None", root).defaults), "None");
        const int32_t turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Quat", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", four), Of("Translation", place), Real("Scale") }), guid = t.Structure("QWord", { Whole("A"), Whole("B") });
        const int32_t bounds = t.Structure("BoxSphereBounds", { Of("Origin", place), Of("BoxExtent", place), Real("SphereRadius") }), pointer = t.Structure("Pointer", { Whole("Dummy") });
        const int32_t channels = t.Structure("LightingChannelContainer", { Flag("bInitialized"), Flag("Static"), Flag("Dynamic"), Flag("CompositeDynamic") });
        const int32_t controls = t.Structure("SkelControlListHead", { Named("BoneName"), One("ControlHead", root) });
        const int32_t child = t.Structure("AnimBlendChild", { Named("Name"), One("Anim", root), Real("Weight"), Real("BlendWeight"), Whole("bHasRootMotion"), Of("RootMotion", atom), Flag("bMirrorSkeleton"), Flag("bIsAdditive") });
        const int32_t linkup = t.Structure("AnimSetMeshLinkup", { Of("SkelMeshLinkupRUID", guid), t.List("BoneToTrackTable", "IntProperty"), t.Bytes_("BoneUseAnimTranslation"), t.Bytes_("ForceUseMeshTranslation") });
        const int32_t part = t.Structure("Attachment", { One("Component", root), Named("BoneName"), Of("RelativeLocation", place), Of("RelativeRotation", turns), Of("RelativeScale", place) });
        const int32_t detail = t.Structure("SkelMeshComponentLODInfo", { Flag("bNeedsInstanceWeightUpdate"), Flag("bAlwaysUseInstanceWeights"), Byte("InstanceWeightUsage"), Whole("InstanceWeightIdx") });

        const int32_t actor = t.Class("Actor", root, with({ Of("Rotation", turns), Of("Location", place), Of("DrawScale3D", place), Of("PrePivot", place), Of("RelativeLocation", place), Of("RelativeRotation", turns), Of("Velocity", place), Real("DrawScale"), Byte("Physics"),
                Named("BaseBoneName"), Byte("CollisionType") },
            { "bStatic", "bTickIsDisabled", "bDeleteMe", "bCollideWorld", "bBlockActors", "bHidden", "bCollideActors", "bShadowParented", "bForceOctreeSNFilter", "bComponentOutsideWorld", "bIgnoreBaseRotation", "bHardAttach", "bMovable", "bCollideComplex", "bWorldGeometry", "bNetDirty",
              "bJustTeleported", "bNoEncroachCheck", "bCollideAsEncroacher", "bIsMoving", "bIgnoreEncroachers", "bProjTarget", "bCallRigidBodyWakeEvents" },
            { "Base", "BaseSkelComponent", "CollisionComponent", "PhysicsVolume", "WorldInfo", "Owner", "PendingTouch" }, { "Components", "AllComponents", "Attached", "Touching", "GeneratedEvents" }));
        const int32_t pawn = m.Add("Class", "Pawn", 0);
        std::vector<std::pair<const char*, int32_t>> events;
        for (const auto& [event, number] : { std::pair{ "PostInitAnimTree", 1u }, { "AnimTreeUpdated", 2u }, { "RootMotionModeChanged", 3u } })
            events.push_back({ event, build.Add(pawn, event, 0, kDefined, { { "What", "ObjectProperty", kParameter, root } }, [&, n = number](Code& c, const std::vector<Member>&) { c.Variable(Op::FinalFunction, note).Int(n).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }).object });
        std::vector<Member> person = with({}, { "bRootMotionFromInterpCurve" }, { "Mesh" });
        m.PutName(m.Data(build.AddClass("Pawn", actor, person, events, 0, "None", pawn).defaults), "None");
        t.Class("WorldInfo", actor, { Real("TimeSeconds") });
        t.Class("SkeletalMesh", root, with({ Of("SkelMeshRUID", guid), Of("Bounds", bounds), Of("Origin", place), Of("RotOrigin", turns) }, {}, { "BoundsPreviewAsset", "FaceFXAsset" }, { "Sockets", "SkelMirrorTable", "PerPolyCollisionBones" }));
        t.Class("FaceFXAsset", root, { Of("FaceFXActor", pointer) });
        t.Class("SkeletalMeshSocket", root, { Named("SocketName"), Named("BoneName"), Of("RelativeLocation", place), Of("RelativeRotation", turns), Of("RelativeScale", place) });
        const int32_t primitive = t.Class("PrimitiveComponent", root,
            with({ Of("LocalToWorld", matrix), Of("CachedParentToWorld", matrix), Of("Bounds", bounds), Of("Translation", place), Of("Scale3D", place), Of("Rotation", turns), Of("LightingChannels", channels), Whole("Scene"), Byte("TickGroup"), Byte("DetailMode") },
                { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "CollideActors", "BlockActors", "AbsoluteTranslation", "AbsoluteRotation", "AbsoluteScale", "bAcceptsLights", "bUsePrecomputedShadows", "bDontForceEnableDynamicChannel", "bHasExplicitShadowParent",
                  "CastShadow", "bCastDynamicShadow", "bWasSNFiltered", "HiddenGame", "bIgnoreOwnerHidden", "bCastHiddenShadow", "BlockRigidBody" },
                { "Owner", "FogVolumeComponent", "LightEnvironment", "PreviousLightEnvironment", "ShadowParent", "BodyInstance" }, { "DecalList", "DecalsToReattach" },
                { "Scale", "BoundsScale", "LocalToWorldDeterminant", "CachedMaxDrawDistance", "MaxDrawDistance", "LastRenderTime" }));
        std::vector<Member> own = with({ Of("ClothSim", pointer), Of("SoftBodySim", pointer), Of("MeshObject", pointer), Of("FaceFXActorInstance", pointer), Of("RootBoneTranslation", place), Of("RootMotionVelocity", place), Of("RootMotionDelta", atom), Of("LocalToWorldBoneAtom", atom),
                                               t.List("SpaceBases", "StructProperty", atom), t.List("LocalAtoms", "StructProperty", atom), t.List("ParentBoneMap", "IntProperty"), t.Bytes_("RequiredBones"), t.Bytes_("ComposeOrderedRequiredBones"), t.Bytes_("BoneVisibility"),
                                               t.List("Attachments", "StructProperty", part), t.List("LODInfo", "StructProperty", detail), t.List("InstanceVertexWeightBones", "IntProperty"), t.List("AnimTickRelevancyArray", "IntProperty"), t.List("AnimTickWeightsArray", "FloatProperty"),
                                               t.Bytes_("SkelControlIndex"), t.Bytes_("PostPhysSkelControlIndex"), Byte("RootMotionMode"), Byte("PreviousRMM"), Byte("PendingRMM"), Byte("OldPendingRMM"), Byte("RootMotionRotationMode") },
            { "bAnimTreeInitialised", "bRecentlyRendered", "bUseRawData", "bConsiderAllBodiesForBounds", "bNeedsInstanceWeightUpdate", "bAlwaysUseInstanceWeights", "bUpdateComposeSkeletonPasses", "bUpdatedFixedClothVerts", "bForceMeshObjectUpdate", "bForceDiscardRootMotion",
              "bRootMotionModeChangeNotify", "bHasHadPhysicsBlendedIn", "bNotUpdatingKinematicDueToDistance", "bUpdateSkelWhenNotRendered", "bSkipAllUpdateWhenPhysicsAsleep", "bForceUpdateAttachmentsInTick", "bOverrideAttachmentOwnerVisibility", "bNeedsToDeleteHitMask",
              "bIgnoreControllersWhenNotRendered", "bUpdateJointsFromAnimation", "bPauseAnims" },
            { "SkeletalMesh", "PhysicsAsset", "PhysicsAssetInstance", "ParentAnimComponent", "AttachedToSkelComponent", "Animations", "AnimTreeTemplate" }, { "ActiveMorphs", "ActiveCurveMorphs", "AnimSets", "AnimTickArray", "AnimAlwaysTickArray", "SkelControlTickArray" },
            { "GlobalAnimRateScale", "MinDistFactorForKinematicUpdate", "MaxDistanceFactor" });
        for (const char* n : { "bForceRawOffset", "bTransformFromAnimParent", "bUseSingleBodyPhysics", "FramesPhysicsAsleep", "bForceRefpose", "bIgnoreControllers", "TickTag", "InitTag", "CachedAtomsTag", "bRequiredBonesUpToDate", "LowUpdateFrameRate", "ForcedLodModel", "MinLodModel",
                               "PredictedLODLevel", "OldPredictedLODLevel", "bRMMOneFrameDelay" })
            own.push_back(Whole(n));
        own.push_back(Byte("FaceFXBlendMode"));
        const int32_t bones = m.Add("Class", "SkeletalMeshComponent", 0);
        const auto given = [](Member v) { return v.flags |= kParameter, v; };
        std::vector<std::pair<const char*, int32_t>> functions;
        const auto add = [&](const char* name, std::vector<Member> parameters) { functions.push_back({ name, build.Add(bones, name, 0, kDefined | kNative, std::move(parameters), nullptr).object }); };
        const Member what = given(One("Component", root)), bone = given(Named("BoneName"));
        add("AttachComponent", { what, bone, given(Of("RelativeLocation", place)), given(Of("RelativeRotation", turns)), given(Of("RelativeScale", place)) });
        add("AttachComponentToSocket", { what, bone }), add("DetachComponent", { what }), add("SetParentAnimComponent", { what }), add("UpdateParentBoneMap", {});
        add("SetSkeletalMesh", { given(One("NewMesh", root)), given(Flag("bKeepSpaceBases")) });
        m.PutName(m.Data(build.AddClass("SkeletalMeshComponent", primitive, own, functions, 0, "None", bones).defaults), "None");
        t.Class("DynamicLightEnvironmentComponent", root, { t.Things("AffectedComponents") });
        t.Class("AnimSet", root, { Flag("bAnimRotationOnly"), t.Things("Sequences"), t.List("LinkupCache", "StructProperty", linkup), t.List("TrackBoneNames", "NameProperty"), t.List("UseTranslationBoneNames", "NameProperty"), t.List("ForceMeshTranslationBoneNames", "NameProperty") });
        t.Class("AnimSequence", root, { Named("SequenceName"), Real("SequenceLength"), Flag("bIsAdditive"), Real("RateScale"), Whole("NumFrames"), Flag("bNoLoopingInterpolation"), Byte("TranslationCompressionFormat"), Byte("RotationCompressionFormat"), Byte("KeyEncodingFormat"),
            t.List("CompressedTrackOffsets", "IntProperty"), t.Bytes_("CompressedByteStream"), t.Things("CurveData"), t.Things("MetaData") });
        const int32_t node = t.Class("AnimNode", root, { One("SkelComponent", root), t.Things("ParentNodes"), Named("NodeName"), t.List("CachedBoneAtoms", "StructProperty", atom), t.Things("CachedCurveKeys"), Flag("bTickDuringPausedAnims"), Of("CachedRootMotionDelta", atom), Whole("bCachedHasRootMotion"), Byte("CachedNumDesiredBones"),
            Real("NodeTotalWeight"), Whole("NodeTickTag"), Whole("NodeInitTag"), Whole("NodeCachedAtomsTag"), Whole("TickArrayIndex"), Whole("SearchTag"), Flag("bJustBecameRelevant"), Flag("bCallScriptEventOnInit"), Flag("bDisableCaching"), Flag("bRelevant") });
        const int32_t sequence = t.Class("AnimNodeSequence", node, { Named("AnimSeqName"), One("AnimSeq", root), Whole("AnimLinkupIndex"), Real("CurrentTime"), Real("PreviousTime"), Real("Rate"), Named("SynchGroupName"), Flag("bPlaying"), Flag("bLooping"), Flag("bIsIssuingNotifies"),
            Flag("bForceRefposeWhenNotPlaying"), Flag("bCauseActorAnimPlay"), Flag("bNoNotifies"), Flag("bZeroRootRotation"), Flag("bZeroRootTranslation"), Flag("bDisableWarningWhenAnimNotFound"), One("CameraAnim", root), One("ActiveCameraAnimInstance", root), Byte("RootBoneOption", 3), Byte("RootRotationOption", 3) });
        t.Class("AnimNodeSequenceBlendBase", sequence, {});
        const int32_t blend = t.Class("AnimNodeBlendBase", node, { t.List("Children", "StructProperty", child), Byte("BlendType") });
        const int32_t group = t.Structure("AnimGroup", { t.Things("SeqNodes"), One("SynchMaster", root), One("NotifyMaster", root), Real("RateScale") });
        t.Class("AnimTree", blend, { t.List("AnimGroups", "StructProperty", group), t.Things("AnimTickArray"), t.Things("RootMorphNodes"), t.List("SkelControlLists", "StructProperty", controls), t.List("ComposePrePassBoneNames", "NameProperty"), t.List("ComposePostPassBoneNames", "NameProperty"),
            t.List("SavedPose", "StructProperty", atom), Flag("bParentNodeArrayBuilt"), Flag("bUseSavedPose"), Flag("bBeingEdited") });
        return m.Finish();
    }

    // The title's own kinds
    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        t.Class("AnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), { Flag("bInUpdateTransform") });
        t.Class("CustomAnimTree", m.Import("Engine", "AnimTree"), {});
        t.Class("AnimStageNode", m.Import("Engine", "AnimNodeBlendBase"), { One("m_ActiveState", anything), One("m_TransitionState", anything) });
        t.Class("AnimState", anything, {});
        return m.Finish();
    }
    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), state = m.Import("OurGameAnim", "AnimState");
        Types t{ m, build, anything };
        t.Class("SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"), { t.Things("SocketsData"), t.Things("MeshesToTick"), Flag("SocketsDataInitialized"), Flag("bMeshTraslationUpdated"), Flag("bTranslateMesh") });
        for (const char* n : { "AnimStateActionPoint", "AnimStateCloseCombat", "AnimStateSlide" })
            t.Class(n, state, {});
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
        RegisterBoneMeshes(machine, state);
        std::vector<int32_t> heard;
        machine.Register(u"Engine.Object.Note", [&](NativeCall& call) { heard.push_back(call.Get<int32_t>(0)); });
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto kind = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto place = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto fill = [&]<typename T>(ScriptObject& o, const char16_t* n, const std::vector<T>& what) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(what.size()));
            std::copy(what.begin(), what.end(), reinterpret_cast<T*>(list(o, n).data));
        };
        const auto more = [&](ScriptObject& o, const char16_t* n) {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return at(o, n, list(o, n).count - 1);
        };
        const auto pointer = [&](ScriptObject& o, const char16_t* n) -> uint32_t& { return Field<uint32_t>(machine, o, n); };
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
        const auto near = [](const Vector& a, const Vector& b) {
            const bool ok = std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f;
            if (!ok)
                std::printf("      at %g %g %g, not %g %g %g\n", double(a.x), double(a.y), double(a.z), double(b.x), double(b.y), double(b.z));
            return ok;
        };
        const auto of = [&](ScriptObject& c, int32_t bone) { return at(c, u"SpaceBases", bone).Get<Vector>(u"Translation"); };
        const auto where = [&](ScriptObject& c) {
            const Matrix& to = Field<Matrix>(machine, c, u"LocalToWorld");
            return Vector{ to.m[3][0], to.m[3][1], to.m[3][2] };
        };
        const auto call = [&](ScriptObject& o, const char16_t* function, const auto& arguments) {
            std::byte block[128] = {};
            arguments(block);
            machine.Call(o, *machine.FindFunction(o, name(function)), block, nullptr);
        };
        using Objects = std::vector<ScriptObject*>;

        ScriptObject &info = make(u"Engine.WorldInfo"), &person = make(u"Engine.Pawn");
        state.levels.push_back({ nullptr, { &info, &person } });
        state.playing = true, state.scene = 1, size(info, u"TimeSeconds") = 100, in(info, u"PhysicsVolume") = &info;
        const auto component = [&]() -> ScriptObject& {
            ScriptObject& c = make(u"Engine.SkeletalMeshComponent");
            place(c, u"Scale3D") = { 1, 1, 1 }, size(c, u"Scale") = size(c, u"BoundsScale") = 1, kind(c, u"RootMotionMode") = kind(c, u"PreviousRMM") = kind(c, u"PendingRMM") = kind(c, u"OldPendingRMM") = 2;
            return c;
        };
        for (ScriptObject* o : { &person })
            place(*o, u"DrawScale3D") = { 1, 1, 1 }, size(*o, u"DrawScale") = 1;
        place(person, u"Location") = { 100, 0, 0 };

        // Three bones, 5 and then 3 apart; its second level of detail needs only two of them and has other weights
        ScriptObject &skin = make(u"Engine.SkeletalMesh"), &body = component(), &tool_skin = make(u"Engine.SkeletalMesh"), &tool = component();
        Skeleton& skeleton = state.skeletons[&skin];
        const Quaternion straight{ 0, 0, 0, 1 };
        skeleton.bones = { name(u"root"), name(u"back"), name(u"hand") }, skeleton.parents = { 0, 0, 1 };
        skeleton.rest = { {}, { straight, { 0, 0, 5 }, 1 }, { straight, { 3, 0, 0 }, 1 } };
        skeleton.details = { { { 0, 1, 2 }, {}, false }, { { 0, 1 }, { { 0 } }, true } };
        Skeleton& simple = state.skeletons[&tool_skin];
        simple.bones = { name(u"root") }, simple.parents = { 0 }, simple.rest = { {} }, simple.details = { { { 0 }, {}, false } };
        in(body, u"SkeletalMesh") = &skin, in(tool, u"SkeletalMesh") = &tool_skin, in(person, u"Mesh") = &body;
        fill(person, u"Components", std::vector<ScriptObject*>{ &body });

        // ---- Into the world ----
        const auto enters = [&] {
            if (yes(body, u"bAttached"))
                DetachComponent(machine, state, body);
            AttachComponent(machine, state, body, &person, ActorToWorld(machine, person));
        };
        size(body, u"MaxDistanceFactor") = 3, count(body, u"OldPredictedLODLevel") = 1, yes(body, u"bUpdatedFixedClothVerts") = yes(body, u"bHasHadPhysicsBlendedIn") = true, pointer(body, u"FaceFXActorInstance") = 5, count(body, u"bIgnoreControllers") = 7;
        enters();
        Expect(yes(body, u"bAttached") && pointer(body, u"MeshObject") && !pointer(body, u"FaceFXActorInstance") && list(body, u"LODInfo").count == 2 && at(body, u"LODInfo", 0).Get<int32_t>(u"InstanceWeightIdx") == -1 &&
                   at(body, u"LODInfo", 1).Get<int32_t>(u"InstanceWeightIdx") == 0 && at(body, u"LODInfo", 1).Get<uint8_t>(u"InstanceWeightUsage") == 1,
            "a mesh enters and knows its levels of detail");
        Expect(count(body, u"PredictedLODLevel") == 0 && count(body, u"OldPredictedLODLevel") == 0 && size(body, u"MaxDistanceFactor") == 0 && !yes(body, u"bUpdatedFixedClothVerts") && !yes(body, u"bHasHadPhysicsBlendedIn") && !yes(body, u"bForceMeshObjectUpdate"), "it is drawn as well as it can be");
        Expect(list(body, u"RequiredBones").count == 3 && near(of(body, 0), {}) && near(of(body, 1), { 0, 0, 5 }) && near(of(body, 2), { 3, 0, 5 }) && list(body, u"BoneVisibility").count == 3 && list(body, u"BoneVisibility").data[2] == std::byte(1) && count(body, u"bIgnoreControllers") == 7 && near(where(body), { 100, 0, 0 }),
            "its bones are as it was built");

        // ---- Something in its hand ----
        const Members held = more(body, u"Attachments");
        held.Get<ScriptObject*>(u"Component") = &tool, held.Get<ScriptName>(u"BoneName") = name(u"hand"), held.Get<Vector>(u"RelativeLocation") = { 0, 2, 0 };
        in(tool, u"AttachedToSkelComponent") = &body;
        RenewParts(machine, state, body);
        Expect(yes(tool, u"bAttached") && in(tool, u"Owner") == &person && near(where(tool), { 103, 2, 5 }), "what hangs on a bone enters where the bone is");
        place(person, u"Location") = { 200, 0, 0 };
        MarkComponent(machine, state, body, Change::Place), UpdateActorComponents(machine, state, person);
        Expect(near(where(body), { 200, 0, 0 }) && near(where(tool), { 203, 2, 5 }) && !yes(tool, u"bNeedsUpdateTransform"), "and follows it");
        Field<Matrix>(machine, tool, u"LocalToWorld") = {};
        PutInPlace(machine, state, tool);
        const bool there = near(where(tool), { 203, 2, 5 });
        ScriptObject& ring = component();
        in(ring, u"SkeletalMesh") = &tool_skin, place(ring, u"Scale3D") = { 1, 1, 1 };
        const Members worn = more(tool, u"Attachments");
        worn.Get<ScriptObject*>(u"Component") = &ring, worn.Get<ScriptName>(u"BoneName") = name(u"root"), worn.Get<Vector>(u"RelativeLocation") = { 0, 1, 0 }, worn.Get<Vector>(u"RelativeScale") = { 2, 2, 2 };
        Field<Matrix>(machine, tool, u"LocalToWorld") = {}; // only its bone counts
        const Matrix on_tool = PlaceOnMesh(machine, state, tool, ring);
        Expect(there && near({ on_tool.m[3][0], on_tool.m[3][1], on_tool.m[3][2] }, { 203, 3, 5 }) && on_tool.m[0][0] == 2, "also something on that, with a size of its own");
        worn.Get<ScriptName>(u"BoneName") = name(u"tail");
        PutInPlace(machine, state, tool);
        Field<Matrix>(machine, ring, u"LocalToWorld").m[3][0] = 77;
        Expect(PlaceOnMesh(machine, state, tool, ring).m[3][0] == 77, "on a bone that is not there it stays where it is");
        worn.Get<ScriptName>(u"BoneName") = name(u"root"), RenewParts(machine, state, tool);
        const bool ring_in = yes(ring, u"bAttached");
        DetachFromAny(machine, state, ring);
        Expect(ring_in && !yes(ring, u"bAttached") && list(tool, u"Attachments").count == 0, "off the bones of what hangs on it");
        yes(body, u"bOverrideAttachmentOwnerVisibility") = true;
        const bool sees = refused([&] { RenewParts(machine, state, body); });
        yes(body, u"bOverrideAttachmentOwnerVisibility") = false;
        Expect(sees, "who sees it is not written");

        // ---- A rider on its back ----
        ScriptObject& rider = make(u"Engine.Actor");
        place(rider, u"DrawScale3D") = { 1, 1, 1 }, size(rider, u"DrawScale") = 1, yes(rider, u"bMovable") = true;
        state.levels[0].actors.push_back(&rider);
        in(rider, u"PhysicsVolume") = &info, in(rider, u"Base") = &person, in(rider, u"BaseSkelComponent") = &body, named(rider, u"BaseBoneName") = name(u"back"), place(rider, u"RelativeLocation") = { 0, 0, 1 }, Field<Rotator>(machine, rider, u"RelativeRotation") = { 0, 16384, 0 };
        fill(person, u"Attached", Objects{ nullptr, &info, &rider });
        MoveComponent(machine, state, body);
        Expect(near(place(rider, u"Location"), { 200, 0, 6 }) && Field<Rotator>(machine, rider, u"Rotation").yaw == 16384 && yes(tool, u"bNeedsUpdateTransform"), "it carries who sits on a bone");
        yes(rider, u"bIgnoreBaseRotation") = true, Field<Rotator>(machine, rider, u"Rotation") = { 0, 100, 0 }, place(person, u"Location") = { 210, 0, 0 };
        MarkComponent(machine, state, body, Change::Place), UpdateActorComponents(machine, state, person);
        Expect(near(place(rider, u"Location"), { 210, 0, 6 }) && Field<Rotator>(machine, rider, u"Rotation").yaw == 100, "who may keep a turn of its own");
        named(rider, u"BaseBoneName") = name(u"tail"), place(person, u"Location") = { 220, 0, 0 };
        MarkComponent(machine, state, body, Change::Place), UpdateActorComponents(machine, state, person);
        Expect(near(place(rider, u"Location"), { 210, 0, 6 }), "not on a bone that is not there");
        named(rider, u"BaseBoneName") = name(u"back"), yes(body, u"bForceUpdateAttachmentsInTick") = true;
        Expect(refused([&] { MoveComponent(machine, state, body); }), "what follows at once is not written");
        yes(body, u"bForceUpdateAttachmentsInTick") = false, list(person, u"Attached").count = 0;

        // ---- Out of the world ----
        pointer(body, u"FaceFXActorInstance") = 5;
        DetachComponent(machine, state, body, true);
        const bool kept = pointer(body, u"FaceFXActorInstance") == 5;
        Expect(kept && !yes(body, u"bAttached") && !pointer(body, u"MeshObject") && !yes(tool, u"bAttached") && !in(tool, u"Owner") && list(body, u"Attachments").count == 1, "it leaves, and what hangs on it too");
        enters(), pointer(body, u"FaceFXActorInstance") = 5;
        DetachComponent(machine, state, body);
        Expect(!pointer(body, u"FaceFXActorInstance"), "for good");
        enters(), yes(body, u"bNeedsToDeleteHitMask") = true;
        Expect(refused([&] { DetachComponent(machine, state, body); }), "marks of hits are not written");
        yes(body, u"bNeedsToDeleteHitMask") = false;

        // ---- Hidden, and its level of detail ----
        const auto drawn = [&] { return enters(), pointer(body, u"MeshObject") != 0; };
        yes(body, u"HiddenGame") = true;
        const bool a = drawn();
        const int32_t worst = count(body, u"PredictedLODLevel");
        yes(body, u"bCastHiddenShadow") = true;
        const bool b = drawn();
        yes(body, u"bCastHiddenShadow") = yes(body, u"HiddenGame") = false, yes(person, u"bHidden") = true;
        const bool c = drawn();
        yes(body, u"bIgnoreOwnerHidden") = true;
        const bool d = drawn();
        kind(body, u"DetailMode") = 3;
        const bool e = drawn();
        kind(body, u"DetailMode") = 0;
        Expect(!a && worst == 1 && b && !c && d && !e, "when it is drawn");
        const auto level = [&](int32_t forced, int32_t least) {
            count(body, u"ForcedLodModel") = forced, count(body, u"MinLodModel") = least;
            enters();
            return count(body, u"PredictedLODLevel");
        };
        const int32_t levels[] = { level(1, 0), level(2, 0), level(9, 0), level(0, 1), level(1, 1), level(0, 2) };
        Expect(std::ranges::equal(levels, std::initializer_list<int32_t>{ 0, 1, 1, 1, 1, 0 }), "a level that is chosen, or the least");
        level(2, 0);
        Expect(list(body, u"RequiredBones").count == 2, "with the bones it needs");
        level(0, 0);
        yes(body, u"bAlwaysUseInstanceWeights") = true, at(body, u"LODInfo", 0).Get<bool>(u"bAlwaysUseInstanceWeights") = at(body, u"LODInfo", 0).Get<bool>(u"bNeedsInstanceWeightUpdate") = at(body, u"LODInfo", 1).Get<bool>(u"bNeedsInstanceWeightUpdate") = true;
        enters();
        const bool only = !at(body, u"LODInfo", 0).Get<bool>(u"bNeedsInstanceWeightUpdate") && at(body, u"LODInfo", 1).Get<bool>(u"bNeedsInstanceWeightUpdate");
        fill(body, u"InstanceVertexWeightBones", std::vector<int32_t>{ 1 }), yes(body, u"HiddenGame") = true, enters();
        const bool unseen_too = at(body, u"LODInfo", 1).Get<bool>(u"bNeedsInstanceWeightUpdate");
        yes(body, u"HiddenGame") = false, enters();
        Expect(only && unseen_too && !at(body, u"LODInfo", 1).Get<bool>(u"bNeedsInstanceWeightUpdate"), "its other weights are up to date");

        // ---- An animation of the back: 7, 2, 3 ----
        ScriptObject &tree = make(u"Engine.AnimTree"), &walks = make(u"Engine.AnimNodeSequence"), &unused = make(u"Engine.AnimNodeSequence"), &set = make(u"Engine.AnimSet"), &walk = make(u"Engine.AnimSequence");
        for (ScriptObject* one : { &walks, &unused })
            named(*one, u"AnimSeqName") = name(u"walk"), size(*one, u"Rate") = 1;
        const Members first = more(tree, u"Children"), second = more(tree, u"Children");
        first.Get<ScriptObject*>(u"Anim") = &walks, first.Get<float>(u"Weight") = 1, second.Get<ScriptObject*>(u"Anim") = &unused;
        fill(body, u"AnimSets", Objects{ &set }), fill(set, u"Sequences", Objects{ &walk });
        const Members link = more(set, u"LinkupCache");
        {
            ScriptArray& tracks = link.Get<ScriptArray>(u"BoneToTrackTable");
            ResizeArray(*link.Type().by_name.at({ world.Names().Index(u"BoneToTrackTable"), 0 })->element, tracks, 3);
            const int32_t to[] = { 0, 1, -1 };
            std::copy(to, to + 3, reinterpret_cast<int32_t*>(tracks.data));
        }
        named(walk, u"SequenceName") = name(u"walk"), in(walk, u"Outer") = &set, size(walk, u"SequenceLength") = 2, size(walk, u"RateScale") = 1, count(walk, u"NumFrames") = 1;
        Bytes keys;
        for (const float v : { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 7.0f, 2.0f, 3.0f, 0.0f, 0.0f, 0.0f })
            keys.U32(std::bit_cast<uint32_t>(v));
        kind(walk, u"RotationCompressionFormat") = 1;
        fill(walk, u"CompressedTrackOffsets", std::vector<int32_t>{ 0, 1, 12, 1, 24, 1, 36, 1 }), fill(walk, u"CompressedByteStream", keys.data);
        in(body, u"AnimTreeTemplate") = &tree;
        const int32_t tag = count(body, u"CachedAtomsTag");
        enters();
        ScriptObject* const own = in(body, u"Animations");
        ScriptObject& playing = *at(*own, u"Children", 0).Get<ScriptObject*>(u"Anim");
        Expect(own != &tree && in(playing, u"AnimSeq") == &walk && count(playing, u"NodeInitTag") == count(body, u"InitTag") && !in(*at(*own, u"Children", 1).Get<ScriptObject*>(u"Anim"), u"AnimSeq") && count(body, u"CachedAtomsTag") == tag + 1, "with a tree of its own, whose nodes that count begin");
        Expect(near(of(body, 1), { 8, 2, 3 }) && near(of(body, 2), { 11, 2, 3 }) && near(place(body, u"RootBoneTranslation"), { 1, 0, 0 }), "the animation moves its bones");
        enters();
        Expect(in(body, u"Animations") == own, "the next time it has that tree already");
        yes(playing, u"bDisableCaching") = true, in(playing, u"AnimSeq") = nullptr, PoseMesh(machine, state, body, 0);
        Expect(!in(playing, u"AnimSeq") && near(of(body, 1), { 0, 0, 5 }), "nodes begin only once");
        in(playing, u"AnimSeq") = &walk;
        count(playing, u"AnimLinkupIndex") = 0;
        yes(body, u"bForceDiscardRootMotion") = true, PoseMesh(machine, state, body, 0);
        const bool discarded = near(of(body, 1), { 7, 2, 3 });
        yes(body, u"bForceDiscardRootMotion") = false, count(body, u"bForceRefpose") = 1, PoseMesh(machine, state, body, 0);
        Expect(discarded && near(of(body, 1), { 0, 0, 5 }), "without its root's place, or as it was built");
        count(body, u"bForceRefpose") = 0;

        // ---- When it was drawn, and how far it is ----
        size(body, u"LastRenderTime") = 99.5f, size(body, u"MinDistFactorForKinematicUpdate") = 0.5f, size(body, u"MaxDistanceFactor") = 0.6f;
        fill(body, u"ActiveMorphs", Objects{ &tree }), fill(body, u"ActiveCurveMorphs", Objects{ &tree });
        PoseMesh(machine, state, body, 0);
        const bool close = yes(body, u"bRecentlyRendered") && !yes(body, u"bNotUpdatingKinematicDueToDistance") && !list(body, u"ActiveMorphs").count && !list(body, u"ActiveCurveMorphs").count;
        size(body, u"MaxDistanceFactor") = 0.4f, PoseMesh(machine, state, body, 0);
        const bool far = yes(body, u"bNotUpdatingKinematicDueToDistance");
        size(body, u"MaxDistanceFactor") = 0.6f, size(body, u"LastRenderTime") = 98, PoseMesh(machine, state, body, 0);
        const bool unseen = yes(body, u"bNotUpdatingKinematicDueToDistance") && !yes(body, u"bRecentlyRendered");
        yes(body, u"bUpdateSkelWhenNotRendered") = true, PoseMesh(machine, state, body, 0);
        Expect(close && far && unseen && !yes(body, u"bNotUpdatingKinematicDueToDistance"), "how far it is matters for solid bodies");
        yes(body, u"bSkipAllUpdateWhenPhysicsAsleep") = true, count(body, u"FramesPhysicsAsleep") = 6, at(body, u"SpaceBases", 1).Get<Vector>(u"Translation").x = 55, PoseMesh(machine, state, body, 0);
        const bool rests = of(body, 1).x == 55;
        count(body, u"FramesPhysicsAsleep") = 5, PoseMesh(machine, state, body, 0);
        Expect(rests && near(of(body, 1), { 8, 2, 3 }), "a body that rests keeps its pose");

        // ---- Moving by an animation: only when none does ----
        const auto modes = [&](int now, int before, int next, int old, int waits) {
            kind(body, u"RootMotionMode") = uint8_t(now), kind(body, u"PreviousRMM") = uint8_t(before), kind(body, u"PendingRMM") = uint8_t(next), kind(body, u"OldPendingRMM") = uint8_t(old), count(body, u"bRMMOneFrameDelay") = waits;
        };
        const auto are = [&](int now, int before, int next, int old, int waits) {
            return kind(body, u"RootMotionMode") == now && kind(body, u"PreviousRMM") == before && kind(body, u"PendingRMM") == next && kind(body, u"OldPendingRMM") == old && count(body, u"bRMMOneFrameDelay") == waits;
        };
        const Members delta = Inside(machine, body, u"RootMotionDelta");
        delta.Get<Vector>(u"Translation") = place(body, u"RootMotionVelocity") = { 1, 1, 1 };
        modes(1, 2, 2, 1, 1), PoseMesh(machine, state, body, 0);
        const bool waits = are(1, 2, 2, 1, 1) && place(body, u"RootMotionVelocity").x == 1;
        PoseMesh(machine, state, body, 0.1f);
        Expect(waits && are(2, 2, 2, 2, 0) && place(body, u"RootMotionVelocity").x == 0 && delta.Get<Vector>(u"Translation").x == 0 && delta.Get<Quaternion>(u"Rotation").w == 1, "a new way to move, once time goes by");
        heard.clear(), modes(1, 2, 1, 2, 1), PoseMesh(machine, state, body, 0.1f);
        const bool quiet = heard.empty() && are(1, 1, 1, 1, 1);
        yes(body, u"bRootMotionModeChangeNotify") = true, modes(1, 2, 1, 1, 0), PoseMesh(machine, state, body, 0.1f);
        Expect(quiet && heard == std::vector<int32_t>{ 3 }, "one that it has already; its person may hear of it");
        in(person, u"Mesh") = &body, modes(2, 2, 2, 2, 0);

        // ---- Another mesh leads it ----
        call(tool, u"SetParentAnimComponent", [&](std::byte* v) { *reinterpret_cast<ScriptObject**>(v) = &body; });
        const auto map = [&](ScriptObject& o) { return std::vector<int32_t>(reinterpret_cast<int32_t*>(list(o, u"ParentBoneMap").data), reinterpret_cast<int32_t*>(list(o, u"ParentBoneMap").data) + list(o, u"ParentBoneMap").count); };
        const bool one_bone = in(tool, u"ParentAnimComponent") == &body && map(tool) == std::vector<int32_t>{ 0 };
        in(tool, u"ParentAnimComponent") = nullptr, in(body, u"ParentAnimComponent") = &tool;
        call(body, u"UpdateParentBoneMap", [](std::byte*) {});
        const bool others = map(body) == std::vector<int32_t>{ 0, -1, -1 };
        in(tool, u"SkeletalMesh") = &skin, MatchParentBones(machine, state, body);
        const bool all = map(body) == std::vector<int32_t>{ 0, 1, 2 };
        in(tool, u"SkeletalMesh") = &tool_skin, in(body, u"ParentAnimComponent") = nullptr, MatchParentBones(machine, state, body);
        Expect(one_bone && others && all && map(body).empty(), "which of its bones moves which");

        // ---- From scripts ----
        struct Hangs
        {
            ScriptObject* part;
            ScriptName bone;
            Vector place{};
            Rotator turn{};
            Vector scale{};
        };
        const auto attach = [&](ScriptObject& part, const char16_t* bone, const Vector& to) {
            call(body, u"AttachComponent", [&](std::byte* v) { new (v) Hangs{ &part, name(bone), to, {}, { 1, 1, 1 } }; });
        };
        list(body, u"Attachments").count = 0;
        in(tool, u"AttachedToSkelComponent") = nullptr;
        enters(), attach(tool, u"back", { 0, 0, 10 });
        Expect(list(body, u"Attachments").count == 1 && in(tool, u"AttachedToSkelComponent") == &body && yes(tool, u"bAttached") && near(where(tool), { 228, 2, 13 }), "a script hangs something on a bone");
        ScriptObject& socket = make(u"Engine.SkeletalMeshSocket");
        named(socket, u"SocketName") = name(u"Grip"), named(socket, u"BoneName") = name(u"hand"), place(socket, u"RelativeLocation") = { 1, 0, 0 }, place(socket, u"RelativeScale") = { 1, 1, 1 };
        fill(skin, u"Sockets", Objects{ nullptr, &socket });
        const auto to_socket = [&](const char16_t* n) {
            call(body, u"AttachComponentToSocket", [&](std::byte* v) { *reinterpret_cast<ScriptObject**>(v) = &tool, *reinterpret_cast<ScriptName*>(v + 8) = name(n); });
        };
        to_socket(u"Grip");
        const bool gripped = list(body, u"Attachments").count == 1 && near(where(tool), { 232, 2, 3 });
        to_socket(u"Ear");
        Expect(gripped && list(body, u"Attachments").count == 1, "or on a socket");
        call(body, u"DetachComponent", [&](std::byte* v) { *reinterpret_cast<ScriptObject**>(v) = &tool; });
        const bool off = list(body, u"Attachments").count == 0 && !yes(tool, u"bAttached") && !in(tool, u"AttachedToSkelComponent");
        Expect(off && !TakeOffMesh(machine, state, body, tool), "and takes it off");
        attach(tool, u"back", {}), attach(tool, u"tail", {});
        const bool nowhere = list(body, u"Attachments").count == 1 && !yes(tool, u"bAttached");
        in(body, u"ParentAnimComponent") = &ring, attach(tool, u"back", {});
        in(body, u"ParentAnimComponent") = nullptr;
        Expect(nowhere && list(body, u"Attachments").count == 1, "a bone that is not there, and a mesh that another one leads");
        list(body, u"Attachments").count = 0, body.pending_kill = true, attach(tool, u"back", {}), body.pending_kill = false;
        const bool gone = list(body, u"Attachments").count == 0;
        DetachComponent(machine, state, body), attach(tool, u"back", {});
        Expect(gone && list(body, u"Attachments").count == 1 && !yes(tool, u"bAttached"), "one that is about to go, and one that is not in the world");
        list(body, u"Attachments").count = 0;

        // ---- The light around its person: the last of what it lights takes its place ----
        ScriptObject& light = make(u"Engine.DynamicLightEnvironmentComponent");
        enters(), in(body, u"LightEnvironment") = &light, fill(light, u"AffectedComponents", Objects{ &body, &ring, &body, &tool });
        DetachComponent(machine, state, body);
        const auto lit = [&] { return Objects(reinterpret_cast<ScriptObject**>(list(light, u"AffectedComponents").data), reinterpret_cast<ScriptObject**>(list(light, u"AffectedComponents").data) + list(light, u"AffectedComponents").count); };
        const bool swapped = lit() == Objects{ &tool, &ring };
        enters(), in(body, u"PreviousLightEnvironment") = &light, in(body, u"LightEnvironment") = nullptr;
        const bool last = lit() == Objects{ &tool, &ring, &body };
        DetachComponent(machine, state, body);
        Expect(swapped && last && lit() == Objects{ &tool, &ring } && !in(body, u"PreviousLightEnvironment"), "what a light environment knows");

        // ---- The title's own kinds ----
        ScriptObject &grown = make(u"SHGame.SHAnimSkelMeshComponent"), &plain_kind = make(u"OurGameAnim.AnimSkelMeshComponent");
        for (ScriptObject* o : { &grown, &plain_kind })
            place(*o, u"Scale3D") = { 1, 1, 1 }, size(*o, u"Scale") = size(*o, u"BoundsScale") = 1, in(*o, u"SkeletalMesh") = &skin, kind(*o, u"RootMotionMode") = kind(*o, u"PreviousRMM") = kind(*o, u"PendingRMM") = kind(*o, u"OldPendingRMM") = 2;
        fill(grown, u"SocketsData", Objects{ nullptr });
        AttachComponent(machine, state, grown, &person, ActorToWorld(machine, person));
        AttachComponent(machine, state, plain_kind, &person, ActorToWorld(machine, person));
        const bool grew = list(grown, u"SocketsData").count == 3 && yes(grown, u"SocketsDataInitialized") && !yes(grown, u"bMeshTraslationUpdated") && yes(plain_kind, u"bAttached") && near(of(plain_kind, 1), { 0, 0, 5 });
        DetachComponent(machine, state, grown), AttachComponent(machine, state, grown, &person, ActorToWorld(machine, person));
        Expect(grew && list(grown, u"SocketsData").count == 3, "a title's mesh makes places for its sockets, once");
        in(person, u"Mesh") = &grown, MoveComponent(machine, state, grown);
        Expect(yes(grown, u"bMeshTraslationUpdated"), "its person's own mesh");
        yes(grown, u"bMeshTraslationUpdated") = false, yes(grown, u"bTranslateMesh") = true;
        const bool high = refused([&] { MoveComponent(machine, state, grown); });
        kind(person, u"Physics") = 10, MoveComponent(machine, state, grown);
        const bool solid = yes(grown, u"bMeshTraslationUpdated");
        yes(grown, u"bMeshTraslationUpdated") = false, kind(person, u"Physics") = 0, yes(grown, u"bInUpdateTransform") = true, MoveComponent(machine, state, grown);
        Expect(high && solid && !yes(grown, u"bMeshTraslationUpdated"), "how high it is, unless its person is a solid body, and not while that is going on");
        yes(grown, u"bInUpdateTransform") = yes(grown, u"bTranslateMesh") = false;
        fill(grown, u"MeshesToTick", Objects{ nullptr, &ring, &plain_kind }), Field<Matrix>(machine, plain_kind, u"CachedParentToWorld") = Matrix::FromRotationAndOrigin({}, { 7, 8, 9 });
        MoveComponent(machine, state, grown);
        Expect(near(where(plain_kind), { 7, 8, 9 }), "meshes that move with it");
        list(grown, u"MeshesToTick").count = 0;
        ScriptObject &own_tree = make(u"OurGameAnim.CustomAnimTree"), &stage = make(u"OurGameAnim.AnimStageNode"), &deeper = make(u"OurGameAnim.AnimStageNode"), &quiet_state = make(u"OurGameAnim.AnimState"), &fights = make(u"SHGame.AnimStateCloseCombat");
        more(own_tree, u"Children").Get<ScriptObject*>(u"Anim") = &stage, more(stage, u"Children").Get<ScriptObject*>(u"Anim") = &deeper, in(grown, u"Animations") = &own_tree;
        in(stage, u"m_ActiveState") = &quiet_state;
        const bool calm = !refused([&] { MoveComponent(machine, state, grown); });
        in(deeper, u"m_ActiveState") = &fights;
        const bool active = refused([&] { MoveComponent(machine, state, grown); });
        in(deeper, u"m_TransitionState") = &quiet_state;
        const bool passing = !refused([&] { MoveComponent(machine, state, grown); });
        in(grown, u"Animations") = nullptr;
        Expect(calm && active && passing, "states that place their person are not written");
        in(person, u"Mesh") = &body;

        // ---- A set of animations that meets a mesh for the first time ----
        {
            const std::vector<ScriptName>& bones = skeleton.bones;
            const Members id = Inside(machine, skin, u"SkelMeshRUID");
            const int32_t before = id.Get<int32_t>(u"A"), known = list(set, u"LinkupCache").count;
            id.Get<int32_t>(u"A") = 70, id.Get<int32_t>(u"B") = 71;
            fill(set, u"TrackBoneNames", std::vector<ScriptName>{ name(u"elsewhere"), bones.at(2), bones.at(0) });
            fill(set, u"UseTranslationBoneNames", std::vector<ScriptName>{ bones.at(1) }), fill(set, u"ForceMeshTranslationBoneNames", std::vector<ScriptName>{ name(u"elsewhere"), bones.at(2) });
            const int32_t made = LinkOf(machine, state, walk, skin);
            const Members meets = at(set, u"LinkupCache", made);
            const auto all = [&](const char16_t* of, auto kind) {
                const ScriptArray& a = meets.Get<ScriptArray>(of);
                const auto* from = reinterpret_cast<const decltype(kind)*>(a.data);
                return std::vector<int32_t>(from, from + a.count);
            };
            using Wants = std::vector<int32_t>;
            Expect(made == known && list(set, u"LinkupCache").count == known + 1 && meets.Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"A") == 70 && meets.Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"B") == 71, "a set of animations remembers whom it met");
            Expect(all(u"BoneToTrackTable", int32_t{}) == Wants{ 2, -1, 1 }, "which of its tracks moves which bone");
            Expect(all(u"BoneUseAnimTranslation", uint8_t{}) == Wants{ 0, 1, 0 } && all(u"ForceUseMeshTranslation", uint8_t{}) == Wants{ 0, 0, 1 }, "and whose place each bone has");
            Expect(LinkOf(machine, state, walk, skin) == made && list(set, u"LinkupCache").count == known + 1, "the next time it knows it");
            id.Get<int32_t>(u"B") = 72;
            Expect(LinkOf(machine, state, walk, skin) == made + 1, "another mesh is another one");
            id.Get<int32_t>(u"A") = before, id.Get<int32_t>(u"B") = 0;
        }

        // ---- What is not written, and a mesh with nothing ----
        const auto stops = [&](const auto& set_it, const auto& reset) {
            set_it();
            const bool r = refused([&] { PoseMesh(machine, state, body, 0.1f); });
            reset();
            return r;
        };
        Expect(stops([&] { count(body, u"LowUpdateFrameRate") = 1; }, [&] { count(body, u"LowUpdateFrameRate") = 0; }) &&
                   stops([&] { size(body, u"LastRenderTime") = 100, fill(*own, u"RootMorphNodes", Objects{ &ring }); }, [&] { list(*own, u"RootMorphNodes").count = 0; }),
            "fewer poses and shapes are not written, and say so");

        // ---- A face ----
        ScriptObject& looks = make(u"Engine.FaceFXAsset");
        pointer(looks, u"FaceFXActor") = 1, in(skin, u"FaceFXAsset") = &looks;
        const bool unread = refused([&] { enters(); });
        FaceActor head;
        head.bones.resize(1), head.bones[0].name = "hand", head.bones[0].rest = { { 7, -8, 9 }, straight }, head.bones[0].back = straight;
        FacesOf(state).faces[&looks] = std::make_shared<FaceActor>(head);
        size(body, u"LastRenderTime") = 100, enters();
        const WornFace* const moving = FaceOn(state, body);
        PoseMesh(machine, state, body, 0);
        const Vector before = of(body, 2), back = of(body, 1);
        PoseMesh(machine, state, body, 0, false);
        const Vector after = of(body, 2);
        Expect(unread && moving && pointer(body, u"FaceFXActorInstance") && std::fabs(before.x - after.x) > 1 && std::fabs(std::hypot(after.x - back.x, after.y - back.y, after.z - back.z) - std::hypot(7.0f, 8.0f, 9.0f)) < 0.01f, "a face moves the bones that it knows before they are put together");
        DetachComponent(machine, state, body);
        Expect(!FaceOn(state, body) && !pointer(body, u"FaceFXActorInstance"), "it is taken off when the mesh leaves"), in(skin, u"FaceFXAsset") = nullptr;

        // ---- Another mesh, with bones of its own and some of the same ----
        {
            ScriptObject& coat = make(u"Engine.SkeletalMesh");
            Skeleton& other = state.skeletons[&coat];
            other.bones = { name(u"root"), name(u"horn"), name(u"hand"), name(u"tip") }, other.parents = { 0, 0, 1, 2 };
            other.rest = { {}, { straight, { 0, 0, 9 }, 1 }, { straight, { 1, 0, 0 }, 1 }, { straight, { 0, 1, 0 }, 1 } }, other.details = { { { 0, 1, 2, 3 }, {}, false } };
            place(coat, u"Origin") = { 0, 0, 4 }, Field<Rotator>(machine, coat, u"RotOrigin") = { 0, 16384, 0 }, place(skin, u"Origin") = { 1, 0, 0 };
            ScriptObject& has = *in(body, u"Animations");
            const auto swap = [&](ScriptObject* to, bool keeps) {
                call(body, u"SetSkeletalMesh", [&](std::byte* v) { *reinterpret_cast<ScriptObject**>(v) = to, *reinterpret_cast<bool*>(v + 8) = keeps; });
            };
            const auto saved = [&](const std::vector<Vector>& places) {
                ResizeArray(ElementOf(machine, has, u"SavedPose"), list(has, u"SavedPose"), int32_t(places.size()));
                for (size_t i = 0; i < places.size(); i++)
                {
                    const Members one = at(has, u"SavedPose", int32_t(i));
                    one.Get<Vector>(u"Translation") = places[i], one.Get<Quaternion>(u"Rotation") = straight, one.Get<float>(u"Scale") = 1;
                }
                yes(has, u"bUseSavedPose") = !places.empty();
            };
            const auto keeps = [&](const std::vector<Vector>& places) {
                bool same = list(has, u"SavedPose").count == int32_t(places.size()) && yes(has, u"bUseSavedPose") == !places.empty();
                for (size_t i = 0; same && i < places.size(); i++)
                    same = near(at(has, u"SavedPose", int32_t(i)).Get<Vector>(u"Translation"), places[i]) && at(has, u"SavedPose", int32_t(i)).Get<float>(u"Scale") == 1;
                return same;
            };
            Field<Matrix>(machine, body, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 10, 20, 30 });
            saved({ { 1, 0, 0 }, { 2, 0, 0 }, { 3, 0, 0 } }), count(body, u"bRequiredBonesUpToDate") = 1, yes(body, u"bAnimTreeInitialised") = true, pointer(body, u"FaceFXActorInstance") = 5;
            swap(&coat, true);
            const Matrix& now = Field<Matrix>(machine, body, u"LocalToWorld");
            Expect(in(body, u"SkeletalMesh") == &coat && list(body, u"SpaceBases").count == 0 && list(body, u"LODInfo").count == 1 && !count(body, u"bRequiredBonesUpToDate") && !yes(body, u"bAnimTreeInitialised") && !pointer(body, u"FaceFXActorInstance"),
                "a mesh out of the world becomes another one, without its face");
            // The first mesh lies one to the side, the second four up and turned.
            Expect(near(where(body), { 9, 20, 34 }) && std::fabs(now.m[0][1] - 1) < 0.001f && std::fabs(now.m[1][0] + 1) < 0.001f && now.m[2][2] == 1, "its component stays where it was");
            Expect(keeps({ { 1, 0, 0 }, { 0, 0, 9 }, { 3, 0, 0 }, { 0, 1, 0 } }), "a pose that was kept: what both have stays, the rest is as it was built");
            in(body, u"ParentAnimComponent") = &tool, swap(&skin, true), swap(&coat, true);
            Expect(map(body) == std::vector<int32_t>{ 0, -1, -1, -1 }, "whose bones another mesh may move");
            in(body, u"ParentAnimComponent") = nullptr;
            yes(body, u"bAnimTreeInitialised") = true, swap(&coat, false);
            Expect(yes(body, u"bAnimTreeInitialised") && list(has, u"SavedPose").count == 4, "the same mesh again changes nothing");
            swap(nullptr, true);
            Expect(!in(body, u"SkeletalMesh") && near(where(body), { 9, 20, 30 }) && keeps({}), "no mesh");
            const bool was_none = (saved({}), swap(&skin, true), near(where(body), { 10, 20, 30 }));
            Expect(was_none && list(has, u"SavedPose").count == 3 && near(at(has, u"SavedPose", 1).Get<Vector>(u"Translation"), { 0, 0, 5 }), "and one out of none has the pose that it was built with");
            saved({ { 1, 0, 0 } }), swap(&coat, true);
            const bool too_few = keeps({});
            saved({ { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 } }), swap(&skin, false);
            Expect(too_few && keeps({}), "no pose of another number of bones, nor if it need not stay");

            place(skin, u"Origin") = {}, list(coat, u"Sockets").count = 0, list(body, u"AnimSets").count = 0, enters();
            const auto put_bone = [&](int32_t i, const Vector& v) { at(body, u"SpaceBases", i).Get<Vector>(u"Translation") = v; };
            put_bone(0, { 5, 5, 5 }), put_bone(1, { 6, 6, 6 }), put_bone(2, { 7, 7, 7 });
            swap(&coat, true);
            Expect(yes(body, u"bAttached") && in(body, u"Owner") == &person && list(body, u"SpaceBases").count == 4 && near(of(body, 0), { 5, 5, 5 }) && near(of(body, 1), { 0, 0, 9 }) && near(of(body, 2), { 7, 7, 7 }) && near(of(body, 3), { 1, 1, 9 }),
                "in the world, bones of the same name stay until the next pose");
            swap(&skin, false);
            Expect(near(of(body, 0), {}) && near(of(body, 1), { 0, 0, 5 }) && near(of(body, 2), { 3, 0, 5 }) && near(where(body), place(person, u"Location")), "or none do");
            in(body, u"ParentAnimComponent") = &tool, swap(&coat, false);
            const bool led = map(body) == std::vector<int32_t>{ 0, -1, -1, -1 };
            in(body, u"ParentAnimComponent") = nullptr, simple = {}, swap(&tool_skin, false);
            Expect(led && count(body, u"PredictedLODLevel") == -1 && list(body, u"LODInfo").count == 0, "another mesh leads it, and one without any level of detail");
            swap(&skin, false);

            // Its tree of animations begins again, or looks for them again
            fill(body, u"AnimSets", Objects{ &set });
            const int32_t begun = count(body, u"TickTag");
            RenewAnimations(machine, state, body);
            const bool looked = in(playing, u"AnimSeq") == &walk && count(body, u"TickTag") == begun;
            list(body, u"AnimSets").count = 0, yes(body, u"bAnimTreeInitialised") = false, list(has, u"AnimTickArray").count = 0;
            in(playing, u"AnimSeq") = nullptr, fill(body, u"AnimSets", Objects{ &set });
            RenewAnimations(machine, state, body);
            Expect(looked && count(body, u"TickTag") == begun + 1 && !in(playing, u"AnimSeq") && list(body, u"AnimTickArray").count == 3, "its animations are looked for again, or its tree begins, and they are when they count");
            in(body, u"Animations") = nullptr, RenewAnimations(machine, state, body);
            Expect(count(body, u"TickTag") == begun + 1, "nothing without a tree");
            in(body, u"Animations") = &has;
            DetachComponent(machine, state, body);
        }
        pointer(body, u"ClothSim") = 1;
        const bool cloth = refused([&] { enters(); });
        pointer(body, u"ClothSim") = 0, state.playing = false, yes(body, u"bAttached") = false, in(body, u"AnimTreeTemplate") = nullptr;
        Expect(cloth && refused([&] { enters(); }), "nor is cloth, nor an editor");
        state.playing = true, state.skeletons[&skin] = {}, PoseMesh(machine, state, body, 0);
        const bool none = list(body, u"SpaceBases").count == 0 && count(body, u"bIgnoreControllers") == 7;
        in(body, u"SkeletalMesh") = nullptr, size(body, u"LastRenderTime") = 0, yes(body, u"bRecentlyRendered") = true, PoseMesh(machine, state, body, 0);
        Expect(none && yes(body, u"bRecentlyRendered"), "a mesh without bones, and no mesh");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}

// Stored animations and the poses that nodes make of them, on small packages made here (no game data). The comparison with the
// original is native/parity/script_test.cpp.

#include "animation_keys.h"
#include "aims.h"
#include "animation_poses.h"
#include "poses.h"
#include "test_package.h"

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

    Member One(const char* name, int32_t of) { return { name, "ObjectProperty", 0, of }; }
    Member Flag(const char* name) { return { name, "BoolProperty" }; }
    Member Whole(const char* name) { return { name, "IntProperty" }; }
    Member Real(const char* name) { return { name, "FloatProperty" }; }
    Member Named(const char* name) { return { name, "NameProperty" }; }
    Member Byte(const char* name, int32_t count = 1) { return { name, "ByteProperty", 0, 0, 0, count }; }

    // A package's structures and lists
    struct Types
    {
        Maker& m;
        Builder& build;
        int32_t anything = 0; // the class Object

        int32_t Structure(const char* name, std::vector<Member> members)
        {
            const int32_t object = m.Add("ScriptStruct", name, 0), first = build.Variables(object, members, 0);
            Code none{ m, {} };
            build.Begin(object, false, first, &none);
            m.Data(object).U32(0), m.PutName(m.Data(object), "None");
            return object;
        }
        Member List(const char* name, const char* kind, int32_t detail = 0)
        {
            const int32_t object = m.Add(kind, std::string(name) + "_Element", 0);
            Bytes& b = m.Data(object);
            b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0);
            if (detail || std::strcmp(kind, "ByteProperty") == 0)
                b.U32(uint32_t(detail));
            return { name, "ArrayProperty", 0, object };
        }
        Member Bytes_(const char* name) { return List(name, "ByteProperty"); }
        Member Things(const char* name) { return List(name, "ObjectProperty", anything); }
        int32_t Class(const char* name, int32_t parent, std::vector<Member> variables, int32_t object = 0)
        {
            const Builder::Class c = build.AddClass(name, parent, variables, {}, 0, "None", object ? object : m.Add("Class", name, 0));
            m.PutName(m.Data(c.defaults), "None");
            return c.object;
        }
    };

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        t.Class("Object", 0, { One("Outer", root), Named("Name") }, root);
        const auto of = [](const char* name, int32_t kind) { return Member{ name, "StructProperty", 0, kind }; };
        const int32_t turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Quat", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t atom = t.Structure("BoneAtom", { of("Rotation", four), of("Translation", place), Real("Scale") });
        const int32_t detail = t.Structure("SkelMeshComponentLODInfo", { Flag("bAlwaysUseInstanceWeights"), Whole("InstanceWeightIdx") }), mirror = t.Structure("BoneMirrorInfo", { Whole("SourceIndex") });
        const int32_t controls = t.Structure("SkelControlListHead", { Named("BoneName"), One("ControlHead", root) });
        const int32_t child = t.Structure("AnimBlendChild", { Named("Name"), One("Anim", root), Real("Weight"), Real("BlendWeight"), Whole("bHasRootMotion"), of("RootMotion", atom), Flag("bMirrorSkeleton"), Flag("bIsAdditive") });
        const int32_t group = t.Structure("AnimGroup", { Named("GroupName"), Real("RateScale") });
        const int32_t linkup = t.Structure("AnimSetMeshLinkup", { t.List("BoneToTrackTable", "IntProperty"), t.Bytes_("BoneUseAnimTranslation"), t.Bytes_("ForceUseMeshTranslation") });
        t.Class("Actor", root, { Real("TimeSeconds"), Real("DeltaSeconds") });
        t.Class("SkeletalMesh", root, { of("RotOrigin", turns), t.List("SkelMirrorTable", "StructProperty", mirror), t.List("PerPolyCollisionBones", "NameProperty") });
        t.Class("RB_BodySetup", root, { Named("BoneName") });
        t.Class("PhysicsAsset", root, { t.Things("BodySetup") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { of("XPlane", plane), of("YPlane", plane), of("ZPlane", plane), of("WPlane", plane) });
        t.Class("SkeletalMeshComponent", root, { One("Owner", root), of("LocalToWorld", matrix), One("SkeletalMesh", root), One("Animations", root), One("PhysicsAsset", root), One("PhysicsAssetInstance", root), t.List("LODInfo", "StructProperty", detail),
            t.List("LocalAtoms", "StructProperty", atom), t.List("SpaceBases", "StructProperty", atom), t.Bytes_("RequiredBones"), t.Bytes_("ComposeOrderedRequiredBones"), t.Bytes_("BoneVisibility"),
            t.Bytes_("SkelControlIndex"), Flag("bNeedsInstanceWeightUpdate"), Flag("bIgnoreControllersWhenNotRendered"), Flag("bUseRawData"), Flag("bPauseAnims"), Flag("bRecentlyRendered"), Whole("bIgnoreControllers"),
            Whole("PredictedLODLevel"), Whole("CachedAtomsTag"), Real("LastRenderTime"), Real("GlobalAnimRateScale") });
        t.Class("SkelControlBase", root, { One("NextControl", root), Real("ControlStrength"), Real("AnimMetadataWeight"), Whole("IgnoreAtOrAboveLOD"), Flag("bControlledByAnimMetada"), Flag("bPostPhysicsController"), Flag("bIgnoreWhenNotRendered") });
        t.Class("AnimSet", root, { Flag("bAnimRotationOnly"), t.List("LinkupCache", "StructProperty", linkup) });
        t.Class("AnimSequence", root, { Real("SequenceLength"), Real("RateScale"), Whole("NumFrames"), Flag("bNoLoopingInterpolation"), Flag("bIsAdditive"), Byte("TranslationCompressionFormat"), Byte("RotationCompressionFormat"),
            Byte("KeyEncodingFormat"), t.List("CompressedTrackOffsets", "IntProperty"), t.Bytes_("CompressedByteStream"), t.Things("CurveData") });
        const int32_t node = t.Class("AnimNode", root, { One("SkelComponent", root), t.Things("ParentNodes"), t.List("CachedBoneAtoms", "StructProperty", atom), t.Things("CachedCurveKeys"), of("CachedRootMotionDelta", atom),
            Whole("NodeCachedAtomsTag"), Whole("bCachedHasRootMotion"), Byte("CachedNumDesiredBones"), Real("NodeTotalWeight"), Flag("bRelevant"), Flag("bDisableCaching"), Flag("bTickDuringPausedAnims") });
        t.Class("AnimNodeSequence", node, { One("AnimSeq", root), Whole("AnimLinkupIndex"), Real("CurrentTime"), Real("PreviousTime"), Real("Rate"), Named("SynchGroupName"), Flag("bPlaying"), Flag("bLooping"), Flag("bZeroRootRotation"),
            Flag("bZeroRootTranslation"), Byte("RootBoneOption", 3), Byte("RootRotationOption", 3) });
        const int32_t blend = t.Class("AnimNodeBlendBase", node, { t.List("Children", "StructProperty", child), Byte("BlendType") });
        t.Class("AnimNodeMirror", blend, {});
        t.Class("AnimNodeAdditiveBlending", blend, { Real("Child2Weight"), Flag("bPassThroughWhenNotRendered") });
        t.Class("AnimNodeBlendPerBone", blend, { Flag("bForceLocalSpaceBlend"), t.List("Child2PerBoneWeight", "FloatProperty"), t.Bytes_("LocalToCompReqBones") });
        t.Class("AnimTree", blend, { t.List("SavedPose", "StructProperty", atom), Flag("bUseSavedPose"), t.List("AnimGroups", "StructProperty", group), t.List("ComposePrePassBoneNames", "NameProperty"),
            t.List("ComposePostPassBoneNames", "NameProperty"), t.List("SkelControlLists", "StructProperty", controls) });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Core", "Object"), sequence = m.Import("Engine", "AnimNodeSequence"), blend = m.Import("Engine", "AnimNodeBlendBase"), tree = m.Import("Engine", "AnimTree"), atom = m.Import("Engine", "BoneAtom");
        Types t{ m, build, anything };
        const int32_t item = t.Structure("CustomSequenceQueueItem", { Real("BlendTime"), Real("BlendTime2Go"), Real("CurrentTime"), Real("PreviousTime"), Flag("bPlaying") });
        const int32_t listed = t.Structure("BoneNameIndexPair", { Named("BoneName"), Whole("BoneIndex") });
        const int32_t branch = t.Structure("SubTreeInfo", { Whole("StartBoneIndex"), Flag("bAdditiveBlend"), Flag("bBlendRootMotion"), Flag("bIgnoreChildBones"), t.List("BonesToBlend", "StructProperty", listed) });
        const int32_t active = t.Structure("ActiveChildBlend", { Whole("Index"), Whole("LinkIndex"), Real("BlendWeight"), Byte("BlendType") });
        const int32_t stored = t.Structure("StoredBoneAtom", { Named("BoneName"), { "BoneAtom", "StructProperty", 0, atom } });
        t.Class("AnimNodeCustomSequence", sequence, { One("OldAnimSeq", anything), Whole("OldAnimLinkupIndex"), Real("SwitchAnimBlendTime"), Real("SwitchAnimBlendTime2Go"), Flag("bAdditiveSequence"), Flag("bUseBlendingQueue"),
            Flag("bKeepPreviousTime"), Flag("bAbsoluteRootMotion"), t.List("CustomSequenceQueue", "StructProperty", item) });
        t.Class("AnimSubTreeNode", blend, { t.List("SubTreeInfos", "StructProperty", branch) });
        const int32_t four = m.Import("Engine", "Quat");
        const auto of = [](const char* name, int32_t kind) { return Member{ name, "StructProperty", 0, kind }; };
        t.Class("AnimNodeBlendByAngularVelocity", blend, { Real("BlendValue") });
        t.Class("AnimNodeBlendByDirection", blend, { Flag("bUseScale"), Real("Scale") });
        t.Class("AnimNodeBlendByVelocity", blend, {});
        t.Class("AnimNodeBlendTurn", blend, { Flag("bProcessTurnNodeExists"), of("AccRootRotation", four), of("AccBlendedRootRotation", four) });
        t.Class("AnimNodeProcessTurn", blend, { of("PreviousRootAtom", atom), of("AccRootRotation", four), of("AccBlendedRootRotation", four), of("RootMotionDeltaCached", atom), of("RootAtomCached", atom) });
        t.Class("AnimNodeUV", m.Import("Engine", "AnimNode"), { Real("U"), Real("V"), Flag("bAdditiveBlend"), Flag("bPosesOnly"), Flag("m_Valid"), Flag("bCached"), Flag("bEnableCaching"), { "m_AnimSequences", "ObjectProperty", 0, anything, 0, 9 },
            t.List("m_BoneAtoms", "StructProperty", atom), Whole("m_AnimLinkupIndex"), Real("m_MaxAnimSeqTime"), Real("m_Time"), Real("DeltaTime") });
        const int32_t fan = t.Structure("UVAnimation", { Real("Yaw"), Real("PitchDown"), Real("PitchUp"), One("AnimSeqUp", anything), One("AnimSeqCenter", anything), One("AnimSeqDown", anything), Whole("AnimLinkupIndexUp"), Whole("AnimLinkupIndexCenter"), Whole("AnimLinkupIndexDown") });
        t.Class("AnimNodeUVMulti", m.Import("Engine", "AnimNode"), { t.List("Animations", "StructProperty", fan), Flag("bValid"), Flag("bCached"), Flag("bEnableCaching"), Flag("bAdditive"), Real("Time"), Real("DeltaTime"), Real("MaxAnimSeqLength"),
            t.List("SortedAnimations", "IntProperty"), Real("YawMin"), Real("YawMax"), Real("PitchMin"), Real("PitchMax"), One("ReferenceAnimSeq", anything), Whole("ReferenceAnimLinkupIndex"), Real("ValueU"), Real("ValueV") });
        t.Class("AnimState", m.Import("Engine", "Object"), {});
        t.Class("AnimStageNode", blend, { One("m_ActiveState", anything), One("m_TransitionState", anything), Real("m_Weight"), t.List("ActiveChild", "StructProperty", active), t.List("BonesToStore", "StructProperty", stored) });
        t.Class("CustomAnimTree", tree, { Real("GlobalBlendTime"), Real("GlobalTime2Blend"), t.List("GlobalBlendAtoms", "StructProperty", atom) });
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Core", "Object"), state = m.Import("OurGameAnim", "AnimState");
        Types t{ m, build, anything };
        t.Class("AnimStateAttack", state, {});
        const int32_t vector = m.Import("Engine", "Vector");
        t.Class("SHInventoryController", m.Import("Engine", "Object"), { t.Things("m_AttachPoints") });
        t.Class("SHPawn", m.Import("Engine", "Actor"), { { "LookDirection", "StructProperty", 0, vector }, { "AimDirection", "StructProperty", 0, vector }, One("m_InventoryController", anything) });
        t.Class("AnimNodeLook", m.Import("OurGameAnim", "AnimNodeUV"), { Byte("LookType"), Real("LeftRightLookAngle"), Real("UpDownLookAngle"), Real("TargetU"), Real("TargetV"), Real("InterpolationSpeed"), Flag("bSetToZeroIfLimitExceeded"), Flag("bAimFlipInProgress"),
            Named("ReferenceBoneName"), Real("MaxAllowedHorizontalAngleChange"), Real("MaxAllowedVerticalAngleChange"), Real("PreviousLongitude"), Real("PreviousAltitude") });
        t.Class("AnimNodeLookMulti", m.Import("OurGameAnim", "AnimNodeUVMulti"), { Byte("LookType"), Real("TargetYaw"), Real("TargetPitch"), Real("InterpolationTime"), Flag("bSetToZeroIfLimitExceeded"), Flag("bAimFlipInProgress"), Named("ReferenceBoneName"),
            Real("MaxAllowedYawChange"), Real("MaxAllowedPitchChange"), Real("ActualYaw"), Real("ActualPitch"), Real("PreviousYaw"), Real("PreviousPitch") });
        t.Class("AnimNodeStrafeByDirection", m.Import("Engine", "AnimNodeBlendBase"), { Real("FeedbackScale"), Whole("CurrentStrafeZone"), Flag("HasMove"), { "RawMoveDirection", "StructProperty", 0, m.Import("Engine", "Vector") },
            { "MoveErrorFeedback", "StructProperty", 0, m.Import("Engine", "Quat") } });
        return m.Finish();
    }

    // The bytes of an animation, as the console stores them
    struct Stream
    {
        Bytes b;
        std::vector<int32_t> tracks;
        void Number(float v) { b.U32(std::bit_cast<uint32_t>(v)); }
        void Begin(int32_t keys) { tracks.push_back(int32_t(b.data.size())), tracks.push_back(keys); }
        void Times(const std::vector<int32_t>& frames, bool wide)
        {
            while (b.data.size() % 4)
                b.U8(0x55);
            for (const int32_t f : frames)
                wide ? b.U16(uint32_t(f)) : b.U8(uint32_t(f));
            while (b.data.size() % 4)
                b.U8(0x55);
        }
    };
    constexpr float kHalfTurn = 0.70710678f;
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
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto kind = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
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
        const auto more = [&](ScriptObject& o, const char16_t* n) { // one more structure in a list
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto bones_of = [&](ScriptObject& o, const char16_t* n) {
            const ScriptArray& a = Field<ScriptArray>(machine, o, n);
            const uint8_t* first = reinterpret_cast<const uint8_t*>(a.data);
            return std::vector<uint8_t>(first, first + a.count);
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
        const auto near = [](const Vector& a, const Vector& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.001f; };
        const auto turned = [](const Quaternion& a, const Quaternion& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) + std::fabs(a.w - b.w) < 0.001f; };
        const Quaternion about_z{ 0, 0, kHalfTurn, kHalfTurn }, still{ 0, 0, 0, 1 };
        const auto about = [](float degrees) { return Quaternion{ 0, 0, float(std::sin(double(degrees) * 3.14159265358979 / 360)), float(std::cos(double(degrees) * 3.14159265358979 / 360)) }; };

        // ---- Stored animations: 10 frames in 2 seconds ----
        const auto animation = [&](const Stream& s, uint8_t turns, bool uneven, int32_t frames = 10) -> ScriptObject& {
            ScriptObject& a = make(u"Engine.AnimSequence");
            size(a, u"SequenceLength") = 2.0f, size(a, u"RateScale") = 1.0f, count(a, u"NumFrames") = frames;
            kind(a, u"RotationCompressionFormat") = turns, kind(a, u"KeyEncodingFormat") = uneven;
            fill(a, u"CompressedTrackOffsets", s.tracks), fill(a, u"CompressedByteStream", s.b.data);
            return a;
        };
        // Places 0, 10, 20 and turns of 0, 60, 120 degrees, in each of the ways
        const auto three_keys = [&](uint8_t turns, bool uneven, const std::vector<int32_t>& frames, bool wide) {
            Stream s;
            s.Begin(3);
            for (const float x : { 0.0f, 10.0f, 20.0f })
                s.Number(x), s.Number(1), s.Number(2);
            if (uneven)
                s.Times(frames, wide);
            s.Begin(3);
            for (int i = 0; i < 6; i++)
                s.Number(99);
            for (const float degrees : { 0.0f, 60.0f, 120.0f })
            {
                const Quaternion q = about(degrees);
                if (turns == 2)
                    s.b.U16(32767), s.b.U16(32767), s.b.U16(uint32_t(32767 + std::lround(q.z * 32767)));
                else
                    s.Number(q.x), s.Number(q.y), s.Number(q.z);
                if (turns == 0)
                    s.Number(q.w);
            }
            if (uneven)
                s.Times(frames, wide);
            return s;
        };
        for (const uint8_t turns : { uint8_t(0), uint8_t(1), uint8_t(2) })
        {
            const AnimationKeys keys(machine, animation(three_keys(turns, false, {}, false), turns, false));
            const BoneAtom quarter = keys.At(0, 0.5f, false), end = keys.At(0, 2.0f, false), first = keys.At(0, -1.0f, true), round = keys.At(0, 1.6666667f, true);
            Expect(near(quarter.place, { 5, 1, 2 }) && turned(quarter.turn, about(30)) && near(end.place, { 20, 1, 2 }) && turned(end.turn, about(120)) && near(first.place, { 0, 1, 2 }), "keys at even times");
            Expect(near(round.place, { 10, 1, 2 }) && turned(round.turn, about(60)) && near(keys.At(0, 2.0f, true).place, { 0, 1, 2 }), "and one that begins again after its last");
        }
        for (const bool wide : { false, true })
        {
            const int32_t frames = wide ? 301 : 11;
            const AnimationKeys keys(machine, animation(three_keys(2, true, { 0, frames * 9 / 10 - (wide ? 0 : 0), frames - 1 }, wide), 2, true, frames));
            const float late = 2.0f * (float(frames * 9 / 10) + 0.5f) / float(frames - 1), early = 2.0f * float(frames * 9 / 20) / float(frames - 1);
            Expect(keys.Place(0, late, false).x > 10.0f && near(keys.Place(0, early, false), { 10.0f * float(frames * 9 / 20) / float(frames * 9 / 10), 1, 2 }), "keys at uneven times");
            Expect(keys.Place(0, 1.999f, true).x > 0.0f && near(keys.Place(0, 0.0f, true), { 0, 1, 2 }), "which go on to the first at the end");
            const AnimationKeys crowded(machine, animation(three_keys(2, true, { 0, 1, frames - 1 }, wide), 2, true, frames));
            Expect(crowded.Place(0, 0.5f, false).x > 10.0f && crowded.Place(0, 1.2f, false).x < 20.0f, "or are crowded at the beginning");
        }
        Stream one_key;
        one_key.Begin(1), one_key.Number(1), one_key.Number(2), one_key.Number(3);
        one_key.Begin(1), one_key.Number(0), one_key.Number(0), one_key.Number(kHalfTurn);
        ScriptObject& standing = animation(one_key, 2, false);
        const AnimationKeys single(machine, standing);
        Expect(near(single.Place(0, 1, false), { 1, 2, 3 }) && turned(single.Turn(0, 1, true), about_z), "a single key");
        Expect(refused([&] { single.At(1, 0, false); }) == 2 && refused([&] { single.Place(1, 0, false); }) == 2, "a track that is not there");
        Stream too_long;
        too_long.Begin(1), too_long.Begin(1);
        Expect(refused([&] { AnimationKeys(machine, animation(too_long, 0, false)).Place(0, 0, false); }) == 2, "a key that is not there");
        Expect(refused([&] { AnimationKeys(machine, animation(one_key, 5, false)); }) == 1 && refused([&] { AnimationKeys(machine, animation(Stream(), 0, false)); }) == 1, "ways of storing that are not written");
        Stream opposite;
        opposite.Begin(1), opposite.Number(0), opposite.Number(0), opposite.Number(0);
        opposite.Begin(2);
        for (const float v : { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, -1.0f })
            opposite.Number(v);
        Expect(turned(AnimationKeys(machine, animation(opposite, 0, false)).Turn(0, 1.0f, false), still), "two turns that are the same, the long way round");

        // ---- A mesh of four bones: hip, spine and head on each other, and a foot on the hip ----
        ScriptObject &info = make(u"Engine.Actor"), &skin = make(u"Engine.SkeletalMesh"), &mesh = make(u"Engine.SkeletalMeshComponent");
        state.levels.push_back({ nullptr, { &info } });
        in(mesh, u"SkeletalMesh") = &skin;
        size(mesh, u"GlobalAnimRateScale") = 1.0f, count(mesh, u"CachedAtomsTag") = 5;
        Skeleton& bones = state.skeletons[&skin];
        bones.bones = { name(u"Hip"), name(u"Spine"), name(u"Head"), name(u"Foot") }, bones.parents = { 0, 0, 1, 0 };
        bones.rest = { { still, { 0, 0, 1 } }, { still, { 0, 0, 10 } }, { still, { 5, 0, 0 } }, { still, { 0, 7, 0 } } };
        bones.details = { { { 0, 1, 2, 3 } }, { { 2 } } };
        const std::vector<BoneAtom> none(4);
        fill(mesh, u"LocalAtoms", none), fill(mesh, u"SpaceBases", none), fill(mesh, u"BoneVisibility", std::vector<uint8_t>{ 1, 1, 1, 1 });
        const auto needs = [&](int32_t detail) { return ChooseBones(machine, state, mesh, detail), bones_of(mesh, u"RequiredBones"); };
        using Bones = std::vector<uint8_t>;
        Expect(needs(0) == Bones{ 0, 1, 2, 3 } && needs(1) == Bones{ 0, 1, 2 }, "a bone needs those that carry it");
        ScriptObject &bodies = make(u"Engine.PhysicsAsset"), &foot = make(u"Engine.RB_BodySetup");
        Field<ScriptName>(machine, foot, u"BoneName") = name(u"Foot");
        fill(bodies, u"BodySetup", std::vector<ScriptObject*>{ &foot });
        in(mesh, u"PhysicsAsset") = &bodies;
        Expect(needs(1) == Bones{ 0, 1, 2, 3 }, "those with solid bodies are needed");
        in(mesh, u"PhysicsAsset") = nullptr;
        fill(skin, u"PerPolyCollisionBones", std::vector<ScriptName>{ name(u"Foot"), name(u"Tail") });
        Expect(needs(1) == Bones{ 0, 1, 2, 3 }, "and those with triangles to run into");
        fill(skin, u"PerPolyCollisionBones", std::vector<ScriptName>{});
        for (const int32_t from : { 0, 1, 3, 2 })
            more(skin, u"SkelMirrorTable").Get<int32_t>(u"SourceIndex") = from;
        Expect(needs(1) == Bones{ 0, 1, 2, 3 }, "and those that a mirrored pose takes");
        Field<ScriptArray>(machine, skin, u"SkelMirrorTable").count = 0;
        const Members detail = more(mesh, u"LODInfo");
        detail.Get<bool>(u"bAlwaysUseInstanceWeights") = true;
        bones.details[0].whole_weights = true, bones.details[0].of_weights = { { 3 } };
        Expect(needs(0) == Bones{ 0, 3 }, "a set of weights of its own needs others");
        bones.details[0].whole_weights = false, (void)needs(0);

        const auto placed = [&](int i) { return reinterpret_cast<BoneAtom*>(Field<ScriptArray>(machine, mesh, u"SpaceBases").data)[i]; };
        const auto local = [&](int i) -> BoneAtom& { return reinterpret_cast<BoneAtom*>(Field<ScriptArray>(machine, mesh, u"LocalAtoms").data)[i]; };
        RestPose(machine, state, mesh), ComposePose(machine, state, mesh);
        Expect(near(placed(2).place, { 5, 0, 11 }) && near(placed(3).place, { 0, 7, 1 }), "the resting pose, put together");
        local(0).turn = about_z, local(0).scale = 2.0f;
        Bones seen{ 1, 1, 1, 0 };
        fill(mesh, u"BoneVisibility", seen);
        ComposePose(machine, state, mesh);
        Expect(near(placed(2).place, { 0, 10, 21 }) && placed(3).scale == 0.0f && turned(placed(2).turn, about_z), "a hip that turns and grows takes the others along; a hidden bone has no size");

        ScriptObject& tree = make(u"Engine.AnimTree");
        in(tree, u"SkelComponent") = &mesh, in(mesh, u"Animations") = &tree;
        fill(tree, u"ComposePrePassBoneNames", std::vector<ScriptName>{ name(u"Foot") }), fill(tree, u"ComposePostPassBoneNames", std::vector<ScriptName>{ name(u"Spine"), name(u"Tail") });
        yes(mesh, u"bNeedsInstanceWeightUpdate") = true;
        ComposePose(machine, state, mesh);
        Expect(bones_of(mesh, u"ComposeOrderedRequiredBones") == Bones{ 0, 3, 1, 2 }, "branches that a tree wants first and last");
        ScriptObject& control = make(u"Engine.SkelControlBase");
        more(tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &control;
        fill(mesh, u"SkelControlIndex", Bones{ 255, 0, 255, 255 });
        size(control, u"ControlStrength") = 1.0f, count(control, u"IgnoreAtOrAboveLOD") = 9;
        const auto compose = [&] { return refused([&] { ComposePose(machine, state, mesh); }); };
        const bool moved = compose() == 1;
        yes(control, u"bControlledByAnimMetada") = true;
        const bool weak = !compose();
        yes(control, u"bControlledByAnimMetada") = false, state.playing = true, yes(mesh, u"bIgnoreControllersWhenNotRendered") = true, size(info, u"TimeSeconds") = 50.0f;
        const bool unseen = !compose();
        yes(mesh, u"bIgnoreControllersWhenNotRendered") = false, count(mesh, u"bIgnoreControllers") = 1;
        Expect(moved && weak && unseen && !compose(), "what moves a bone besides the animations is refused, but not when it does nothing");
        fill(mesh, u"SkelControlIndex", Bones{ 255, 7, 255, 255 }), count(mesh, u"bIgnoreControllers") = 0;
        Expect(compose() == 2, "a control that the tree does not have");
        fill(mesh, u"SkelControlIndex", Bones{});
        ScriptObject& other = make(u"Engine.SkeletalMesh");
        Expect(refused([&] { SkeletonOf(state, &other); }) == 1, "a mesh whose bones nobody knows");

        // ---- One animation ----
        ScriptObject& set = make(u"Engine.AnimSet");
        const Members link = more(set, u"LinkupCache");
        const auto put = [&](const char16_t* list, const auto& what) {
            ScriptArray& a = link.Get<ScriptArray>(list);
            const ObjectVariable& element = *link.Type().by_name.at(name(list))->element;
            ResizeArray(element, a, int32_t(what.size()));
            std::memcpy(a.data, what.data(), what.size() * element.element_size);
        };
        put(u"BoneToTrackTable", std::vector<int32_t>{ 0, 1, -1, 1 });
        put(u"BoneUseAnimTranslation", Bones{ 0, 1, 0, 0 }), put(u"ForceUseMeshTranslation", Bones{ 0, 0, 0, 1 });
        const auto walk = [&](float to) -> ScriptObject& { // the hip goes to a place in 2 seconds, the others turn
            Stream s;
            s.Begin(2);
            for (const float x : { 0.0f, to })
                s.Number(x), s.Number(0), s.Number(0);
            s.Begin(1), s.Number(0), s.Number(0), s.Number(kHalfTurn);
            s.Begin(1), s.Number(3), s.Number(3), s.Number(3);
            s.Begin(1), s.Number(0), s.Number(0), s.Number(-kHalfTurn);
            ScriptObject& a = animation(s, 1, false);
            in(a, u"Outer") = &set;
            return a;
        };
        ScriptObject &slow = walk(10), &fast = walk(20);
        const auto player = [&](const char16_t* cls, ScriptObject* what, float at) -> ScriptObject& {
            ScriptObject& n = make(cls);
            in(n, u"SkelComponent") = &mesh, in(n, u"AnimSeq") = what, size(n, u"CurrentTime") = at, size(n, u"Rate") = 1.0f;
            if (!what)
                count(n, u"AnimLinkupIndex") = -1;
            return n;
        };
        const Bones all{ 0, 1, 2, 3 };
        const auto pose = [&](ScriptObject& n) {
            Pose p(4);
            PoseOf(machine, state, n, all, p);
            return p;
        };
        ScriptObject& walking = player(u"Engine.AnimNodeSequence", &slow, 1.0f);
        yes(walking, u"bPlaying") = true;
        const Pose halfway = pose(walking);
        Expect(near(halfway.bones[0].place, { 5, 0, 0 }) && turned(halfway.bones[0].turn, about_z) && !halfway.moves_root, "a node with one animation");
        Expect(turned(halfway.bones[1].turn, { 0, 0, -kHalfTurn, -kHalfTurn }) && near(halfway.bones[1].place, { 3, 3, 3 }), "whose turns are stored the other way round, but for the root's");
        Expect(near(halfway.bones[2].place, { 5, 0, 0 }) && near(halfway.bones[3].place, { 0, 7, 0 }) && turned(halfway.bones[2].turn, still), "a bone without a track rests, and one may keep its place");
        yes(set, u"bAnimRotationOnly") = true, put(u"BoneUseAnimTranslation", Bones{ 0, 0, 0, 0 });
        const bool own_place = near(pose(walking).bones[1].place, { 0, 0, 10 });
        yes(slow, u"bIsAdditive") = true;
        const Pose added = pose(walking);
        Expect(own_place && near(added.bones[1].place, { 3, 3, 3 }) && near(added.bones[2].place, {}), "only turns of an animation, and all of one that is put on top of others");
        yes(slow, u"bIsAdditive") = false, yes(set, u"bAnimRotationOnly") = false;
        yes(walking, u"bZeroRootRotation") = yes(walking, u"bZeroRootTranslation") = true;
        const Pose no_root = pose(walking);
        Expect(near(no_root.bones[0].place, {}) && turned(no_root.bones[0].turn, still), "a root that is held still");
        yes(walking, u"bZeroRootRotation") = yes(walking, u"bZeroRootTranslation") = false;
        yes(mesh, u"bUseRawData") = true;
        Expect(refused([&] { pose(walking); }) == 1, "nor one that is not compressed");
        yes(mesh, u"bUseRawData") = false, count(walking, u"AnimLinkupIndex") = 3;
        Expect(refused([&] { pose(walking); }) == 2, "a set that does not know the mesh");
        count(walking, u"AnimLinkupIndex") = 0, put(u"BoneToTrackTable", std::vector<int32_t>{ 0, 1 });
        Expect(refused([&] { pose(walking); }) == 2, "or not all of its bones");
        put(u"BoneToTrackTable", std::vector<int32_t>{ 0, 1, -1, 1 });
        ScriptObject& lost = player(u"Engine.AnimNodeSequence", nullptr, 0);
        Expect(near(pose(lost).bones[1].place, { 0, 0, 10 }), "a node without an animation rests");

        // ---- One that moves its actor: along x 10 in 2 seconds, while it turns by 90 degrees ----
        Stream turning;
        turning.Begin(2);
        for (const float v : { 1.0f, 0.0f, 0.0f, 11.0f, 0.0f, 4.0f })
            turning.Number(v);
        turning.Begin(2);
        for (int i = 0; i < 6; i++)
            turning.Number(0);
        for (const float v : { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kHalfTurn })
            turning.Number(v);
        turning.Begin(1), turning.Number(3), turning.Number(3), turning.Number(3);
        turning.Begin(1), turning.Number(0), turning.Number(0), turning.Number(0);
        ScriptObject& steps = animation(turning, 1, false);
        in(steps, u"Outer") = &set;
        const auto options = [&](ScriptObject& n, const std::array<uint8_t, 3>& of_place, const std::array<uint8_t, 3>& of_turn) {
            for (const auto& [what, values] : { std::pair{ u"RootBoneOption", of_place }, std::pair{ u"RootRotationOption", of_turn } })
            {
                const ObjectVariable& v = *n.type->by_name.at(name(what));
                for (uint32_t i = 0; i < 3; i++)
                    n.data[v.offset + i * v.element_size] = std::byte(values[i]);
            }
        };
        using Three = std::array<uint8_t, 3>;
        constexpr Three all_axes{ 2, 2, 2 }, no_axes{}, drop{ 1, 1, 1 };
        for (const char16_t* cls : { u"Engine.AnimNodeSequence", u"OurGameAnim.AnimNodeCustomSequence" })
        {
            const bool own = std::u16string_view(cls) != u"Engine.AnimNodeSequence";
            const auto mover = [&](float from, float to, const Three& of_place, const Three& of_turn) -> ScriptObject& {
                ScriptObject& n = player(cls, &steps, to);
                size(n, u"PreviousTime") = from, yes(n, u"bPlaying") = true;
                if (own)
                    count(n, u"OldAnimLinkupIndex") = -1, yes(n, u"bKeepPreviousTime") = false;
                options(n, of_place, of_turn);
                return n;
            };
            const Pose along = pose(mover(0.0f, 1.0f, all_axes, no_axes));
            Expect(along.moves_root && near(along.root.place, { 5, 0, 2 }) && near(along.bones[0].place, { 1, 0, 0 }) && turned(along.bones[0].turn, about(45)), "an animation that moves its actor");
            const Pose flat = pose(mover(0.5f, 1.5f, { 2, 2, 0 }, no_axes));
            Expect(near(flat.root.place, { 5, 0, 0 }) && near(flat.bones[0].place, { 1, 0, 3 }), "but not up");
            const Pose dropped = pose(mover(0.5f, 1.5f, drop, drop));
            Expect(!dropped.moves_root && near(dropped.root.place, {}) && near(dropped.bones[0].place, { 1, 0, 0 }) && turned(dropped.bones[0].turn, still), "one whose way is dropped");
            const Pose turns = pose(mover(0.0f, 2.0f, no_axes, all_axes));
            Expect(turned(turns.root.turn, about_z) && near(turns.root.place, {}) && turned(turns.bones[0].turn, still) && near(turns.bones[0].place, { 11, 0, 4 }), "one that turns its actor");
            const Pose yaw = pose(mover(0.0f, 2.0f, no_axes, { 0, 0, 2 }));
            Expect(turned(yaw.root.turn, about_z) && turned(yaw.bones[0].turn, still), "around one axis alone");
            const Pose roll = pose(mover(0.0f, 2.0f, no_axes, { 2, 0, 0 }));
            Expect(turned(roll.root.turn, still) && turned(roll.bones[0].turn, about_z), "or around one where there is no turn");
            const Pose both_ways = pose(mover(1.0f, 2.0f, all_axes, all_axes));
            const float part = 5.0f * std::sqrt(0.5f);
            Expect(turned(both_ways.root.turn, about(45)) && near(both_ways.root.place, { part, -part, 2 }), "a way that is seen from where the actor looks by then");
            const Pose only_yaw = pose(mover(1.0f, 2.0f, all_axes, { 0, 0, 2 }));
            const Pose no_yaw = pose(mover(1.0f, 2.0f, all_axes, { 2, 0, 0 }));
            Expect(near(only_yaw.root.place, { part, -part, 2 }) && near(no_yaw.root.place, { 5, 0, 2 }) && no_yaw.root.scale == 0.0f, "also with one axis, and only by what the actor turns");
            ScriptObject& round = mover(1.0f, 0.0f, all_axes, all_axes);
            yes(round, u"bLooping") = true;
            const Pose again = pose(round);
            Expect(std::fabs(again.root.place.z - 2.0f) < 0.001f && turned(again.root.turn, about(45)), "one that begins again");
            ScriptObject& standing_still = mover(1.0f, 1.0f, all_axes, all_axes);
            yes(standing_still, u"bPlaying") = false;
            const Pose stands = pose(standing_still);
            Expect(!stands.moves_root && near(stands.root.place, {}), "one that stands still moves nobody");
            size(info, u"DeltaSeconds") = 0.5f;
            const bool late = near(pose(mover(1.0f, 1.0f, all_axes, no_axes)).root.place, { 2.5f, 0, 1 }), early = near(pose(mover(0.2f, 0.2f, all_axes, no_axes)).root.place, { 2.5f, 0, 1 });
            const bool at_the_end = near(pose(mover(1.9f, 1.9f, all_axes, no_axes)).root.place, { 2.5f, 0, 1 });
            size(info, u"DeltaSeconds") = 1.9f;
            const bool stops = near(pose(mover(1.0f, 1.0f, all_axes, no_axes)).root.place, { 5, 0, 2 });
            ScriptObject& goes_on = mover(1.0f, 1.0f, all_axes, no_axes);
            yes(goes_on, u"bLooping") = true;
            Expect(late && early && at_the_end && stops && near(pose(goes_on).root.place, { 9.5f, 0, 3.8f }), "one at the same moment as before moves by what this tick will bring");
            Field<Rotator>(machine, skin, u"RotOrigin") = { 0, 16384, 0 };
            const Pose sideways = pose(mover(0.5f, 1.5f, { 0, 2, 0 }, { 0, 0, 1 }));
            Expect(near(sideways.root.place, { 5, 0, 0 }) && near(sideways.bones[0].place, { 1, 0, 3 }) && turned(sideways.bones[0].turn, still), "in the axes of a mesh that is turned");
            Field<Rotator>(machine, skin, u"RotOrigin") = {};
            if (!own)
                continue;
            ScriptObject& whole_way = mover(0.5f, 1.0f, all_axes, all_axes);
            yes(whole_way, u"bAbsoluteRootMotion") = true;
            const Pose absolute = pose(whole_way);
            Expect(near(absolute.root.place, { 6, 0, 2 }) && turned(absolute.root.turn, about(45)), "the title's own kind can say where it is");
            yes(whole_way, u"bPlaying") = false;
            const bool while_standing = pose(whole_way).moves_root;
            count(mesh, u"CachedAtomsTag")++;
            const Pose later = pose(whole_way);
            Expect(while_standing && Field<ScriptArray>(machine, whole_way, u"CachedBoneAtoms").count == 4 && later.moves_root && near(later.root.place, { 6, 0, 2 }), "also from memory");
            ScriptObject& queue = mover(0.5f, 1.0f, all_axes, no_axes);
            yes(queue, u"bUseBlendingQueue") = true;
            for (const bool moves : { false, true })
            {
                const Members item = more(queue, u"CustomSequenceQueue");
                item.Get<float>(u"CurrentTime") = 1.0f, item.Get<float>(u"PreviousTime") = moves ? 0.5f : 1.0f, item.Get<float>(u"BlendTime") = 1.0f, item.Get<float>(u"BlendTime2Go") = 0.5f, item.Get<bool>(u"bPlaying") = moves;
            }
            Expect(pose(queue).moves_root, "the last in a row says whether the actor moves");
            ScriptObject& backwards = mover(0.0f, 1.0f, all_axes, all_axes);
            yes(backwards, u"bLooping") = true, size(backwards, u"Rate") = -1.0f;
            const Pose returns = pose(backwards);
            Expect(turned(returns.root.turn, about(-45)) && std::fabs(returns.root.place.z + 2.0f) < 0.001f, "and play backwards, on from the end");
        }

        // ---- What it remembers ----
        const auto kept = [&](ScriptObject& n) { return Field<ScriptArray>(machine, n, u"CachedBoneAtoms").count; };
        const bool playing = kept(walking) == 0;
        yes(walking, u"bPlaying") = false;
        (void)pose(walking);
        const bool stopped = kept(walking) == 4;
        size(walking, u"CurrentTime") = 2.0f;
        const bool same = near(pose(walking).bones[0].place, { 5, 0, 0 });
        yes(walking, u"bDisableCaching") = true;
        Expect(playing && stopped && same && near(pose(walking).bones[0].place, { 10, 0, 0 }), "a pose is remembered while the animation stands still");
        yes(walking, u"bDisableCaching") = false, yes(walking, u"bPlaying") = true, kind(walking, u"CachedNumDesiredBones") = 0;
        yes(mesh, u"bPauseAnims") = true;
        (void)pose(walking);
        const bool paused = kept(walking) == 4;
        yes(mesh, u"bPauseAnims") = false, count(slow, u"NumFrames") = 1, kind(walking, u"CachedNumDesiredBones") = 0;
        (void)pose(walking);
        const bool one_frame = kept(walking) == 4;
        count(slow, u"NumFrames") = 10, kind(walking, u"CachedNumDesiredBones") = 0;
        (void)pose(walking);
        Expect(paused && one_frame && kept(walking) == 0, "also when all are paused, or it has one frame");
        const Members group = more(tree, u"AnimGroups");
        group.Get<ScriptName>(u"GroupName") = name(u"Together"), group.Get<float>(u"RateScale") = 0.0f;
        Field<ScriptName>(machine, walking, u"SynchGroupName") = name(u"Together");
        (void)pose(walking);
        Expect(kept(walking) == 4, "or its group stands still");
        group.Get<float>(u"RateScale") = 1.0f, kind(walking, u"CachedNumDesiredBones") = 0;

        // ---- Several at once ----
        const auto parent = [&](const char16_t* cls, const std::vector<std::pair<ScriptObject*, float>>& children) -> ScriptObject& {
            ScriptObject& n = make(cls);
            in(n, u"SkelComponent") = &mesh, yes(n, u"bRelevant") = true, size(n, u"NodeTotalWeight") = 1.0f;
            for (const auto& [child, weight] : children)
            {
                const Members c = more(n, u"Children");
                c.Get<ScriptObject*>(u"Anim") = child, c.Get<float>(u"Weight") = weight;
            }
            return n;
        };
        const auto child = [&](ScriptObject& n, int32_t i) { return InList(machine, n, u"Children", Field<ScriptArray>(machine, n, u"Children"), i); };
        size(walking, u"CurrentTime") = 1.0f;
        ScriptObject &running = player(u"Engine.AnimNodeSequence", &fast, 1.0f), &mix = parent(u"Engine.AnimNodeBlendBase", { { &walking, 0.75f }, { &running, 0.25f } });
        yes(running, u"bPlaying") = true;
        const Pose mixed = pose(mix);
        Expect(near(mixed.bones[0].place, { 6.25f, 0, 0 }) && turned(mixed.bones[0].turn, about_z) && std::fabs(mixed.bones[1].scale - 1.0f) < 0.001f, "two mixed by their weights");
        for (const auto& [type, first] : { std::pair{ 1, 0.84375f }, std::pair{ 2, 0.853553f }, std::pair{ 3, 0.875f }, std::pair{ 4, 0.9375f }, std::pair{ 5, 0.96875f }, std::pair{ 6, 0.984375f } })
        {
            kind(mix, u"BlendType") = uint8_t(type), count(mesh, u"CachedAtomsTag")++;
            Expect(near(pose(mix).bones[0].place, { 5 * first + 10 * (1 - first), 0, 0 }), "a weight that goes up slowly at first");
        }
        kind(mix, u"BlendType") = 3, child(mix, 1).Get<float>(u"Weight") = 0.75f, count(mesh, u"CachedAtomsTag")++;
        Expect(near(pose(mix).bones[0].place, { 7.5f, 0, 0 }) && std::fabs(child(mix, 0).Get<float>(u"BlendWeight") - 0.5f) < 0.001f, "which make 1 together");
        kind(mix, u"BlendType") = 0, child(mix, 1).Get<float>(u"Weight") = 0.0f, count(mesh, u"CachedAtomsTag")++;
        const bool only_one = near(pose(mix).bones[0].place, { 5, 0, 0 });
        child(mix, 1).Get<float>(u"Weight") = 0.5f, child(mix, 0).Get<float>(u"Weight") = 0.5f, child(mix, 1).Get<ScriptObject*>(u"Anim") = nullptr, count(mesh, u"CachedAtomsTag")++;
        const bool half_rests = near(pose(mix).bones[0].place, { 2.5f, 0, 0.5f });
        child(mix, 0).Get<float>(u"Weight") = 0.0f, count(mesh, u"CachedAtomsTag")++;
        Expect(only_one && half_rests && near(pose(mix).bones[0].place, { 0, 0, 1 }), "one alone, and one that is nothing and so rests");
        child(mix, 0).Get<float>(u"Weight") = 1.0f, child(mix, 1).Get<ScriptObject*>(u"Anim") = &running, child(mix, 1).Get<bool>(u"bIsAdditive") = true, count(mesh, u"CachedAtomsTag")++;
        const Pose top = pose(mix);
        Expect(near(top.bones[0].place, { 10, 0, 0 }) && turned(top.bones[0].turn, about(135)), "one on top of another");
        child(mix, 0).Get<bool>(u"bMirrorSkeleton") = true, count(mesh, u"CachedAtomsTag")++;
        Expect(refused([&] { pose(mix); }) == 1, "a pose in a mirror is not written yet");
        child(mix, 0).Get<bool>(u"bMirrorSkeleton") = false;
        ScriptObject &nothing = parent(u"Engine.AnimNodeBlendBase", {}), &plain = make(u"Engine.AnimNode");
        in(plain, u"SkelComponent") = &mesh;
        Expect(near(pose(nothing).bones[1].place, { 0, 0, 10 }) && near(pose(plain).bones[1].place, { 0, 0, 10 }), "nodes with nothing to play rest");
        ScriptObject& mirrored = parent(u"Engine.AnimNodeMirror", { { &walking, 1.0f } });
        Expect(refused([&] { pose(mirrored); }) == 1 && refused([&] { pose(info); }) == 2, "other kinds of nodes are not written yet, and an actor is none");
        ScriptObject& nowhere = make(u"Engine.AnimNodeSequence");
        Expect(refused([&] { pose(nowhere); }) == 2, "a node of no mesh");

        // The root's way of one that moves its actor, as a node before it remembers it
        ScriptObject& mover = parent(u"Engine.AnimNodeBlendBase", { { &walking, 1.0f } });
        const auto remembers = [&](ScriptObject& n, const Vector& way) {
            fill(n, u"CachedBoneAtoms", std::vector<BoneAtom>(4));
            kind(n, u"CachedNumDesiredBones") = 4, count(n, u"NodeCachedAtomsTag") = count(mesh, u"CachedAtomsTag"), count(n, u"bCachedHasRootMotion") = 1;
            Field<BoneAtom>(machine, n, u"CachedRootMotionDelta") = { about_z, way, 1.0f };
        };
        count(mesh, u"CachedAtomsTag")++;
        ScriptObject& mover_too = parent(u"Engine.AnimNodeBlendBase", { { &walking, 1.0f } });
        remembers(mover, { 4, 0, 0 }), remembers(mover_too, { 8, 0, 0 });
        ScriptObject& both = parent(u"Engine.AnimNodeBlendBase", { { &mover, 0.25f }, { &running, 0.5f }, { &mover_too, 0.25f } });
        const Pose way = pose(both);
        Expect(way.moves_root && near(way.root.place, { 6, 0, 0 }) && turned(way.root.turn, about_z), "the root's way comes from those that move it");
        ScriptObject& on_top = parent(u"Engine.AnimNodeBlendBase", { { &running, 1.0f }, { &mover, 0.5f } });
        child(on_top, 1).Get<bool>(u"bIsAdditive") = true;
        const Pose top_way = pose(on_top);
        Expect(top_way.moves_root && near(top_way.root.place, { 2, 0, 0 }), "also from one that is put on top");

        // One that two parents want
        ScriptObject &first = parent(u"Engine.AnimNodeBlendBase", { { &walking, 1.0f } }), &second = parent(u"Engine.AnimNodeBlendBase", { { &walking, 1.0f } });
        fill(walking, u"ParentNodes", std::vector<ScriptObject*>{ &first, &second });
        (void)pose(walking);
        const bool shared = kept(walking) == 4;
        yes(second, u"bRelevant") = false, kind(walking, u"CachedNumDesiredBones") = 0;
        (void)pose(walking);
        Expect(shared && kept(walking) == 0, "a node that two others want remembers its pose");

        fill(tree, u"SavedPose", std::vector<BoneAtom>(4, { still, { 9, 9, 9 } })), yes(tree, u"bUseSavedPose") = true;
        const bool saved = near(pose(tree).bones[3].place, { 9, 9, 9 });
        yes(tree, u"bUseSavedPose") = false;
        Expect(saved && near(pose(tree).bones[3].place, { 0, 7, 0 }), "a tree with a pose of its own");

        // ---- The title's own node ----
        ScriptObject& custom = player(u"OurGameAnim.AnimNodeCustomSequence", &slow, 1.0f);
        count(custom, u"OldAnimLinkupIndex") = -1, yes(custom, u"bPlaying") = yes(custom, u"bKeepPreviousTime") = true;
        const bool alone = near(pose(custom).bones[0].place, { 5, 0, 0 }) && size(custom, u"PreviousTime") == 1.0f && !yes(custom, u"bKeepPreviousTime");
        in(custom, u"OldAnimSeq") = &fast, count(custom, u"OldAnimLinkupIndex") = 0, size(custom, u"SwitchAnimBlendTime") = 0.4f, size(custom, u"SwitchAnimBlendTime2Go") = 0.1f;
        Expect(alone && near(pose(custom).bones[0].place, { 6.25f, 0, 0 }) && size(custom, u"CurrentTime") == 1.0f, "the title's own node fades the animation before out");
        in(custom, u"OldAnimSeq") = nullptr, yes(custom, u"bUseBlendingQueue") = yes(custom, u"bKeepPreviousTime") = true;
        for (const float time : { 0.0f, 1.0f, 2.0f })
        {
            const Members item = more(custom, u"CustomSequenceQueue");
            item.Get<float>(u"CurrentTime") = time, item.Get<float>(u"BlendTime") = 1.0f, item.Get<float>(u"BlendTime2Go") = 0.5f, item.Get<bool>(u"bPlaying") = true;
        }
        const Pose queued = pose(custom);
        Expect(near(queued.bones[0].place, { 6.25f, 0, 0 }) && size(custom, u"CurrentTime") == 2.0f &&
                   InList(machine, custom, u"CustomSequenceQueue", Field<ScriptArray>(machine, custom, u"CustomSequenceQueue"), 2).Get<float>(u"PreviousTime") == 2.0f,
               "and plays several, each over those before it");
        ScriptObject &unknown = player(u"OurGameAnim.AnimNodeCustomSequence", nullptr, 0), &branch = parent(u"OurGameAnim.AnimSubTreeNode", { { nullptr, 0 }, { &unknown, 1.0f } });
        count(unknown, u"OldAnimLinkupIndex") = -1, count(unknown, u"NodeCachedAtomsTag") = -1;
        const auto again = [&] { return kind(unknown, u"CachedNumDesiredBones") = 0, pose(unknown); };
        const bool rests = near(again().bones[1].place, { 0, 0, 10 });
        yes(unknown, u"bAdditiveSequence") = true;
        const bool adds = near(again().bones[1].place, {});
        yes(unknown, u"bAdditiveSequence") = false;
        fill(unknown, u"ParentNodes", std::vector<ScriptObject*>{ &branch });
        more(branch, u"SubTreeInfos"), more(branch, u"SubTreeInfos").Get<bool>(u"bAdditiveBlend") = true;
        const bool in_branch = near(again().bones[1].place, {});
        ScriptObject& between = parent(u"Engine.AnimNodeBlendBase", { { &unknown, 1.0f } });
        fill(unknown, u"ParentNodes", std::vector<ScriptObject*>{ &between });
        Expect(rests && adds && in_branch && near(again().bones[1].place, { 0, 0, 10 }), "without an animation it rests, or adds nothing where it adds to others");

        // ---- One on top of another, and one for a part of the body ----
        const auto next_tick = [&] { count(mesh, u"CachedAtomsTag")++; };
        fill(walking, u"ParentNodes", std::vector<ScriptObject*>{}), kind(walking, u"CachedNumDesiredBones") = 0, next_tick();
        ScriptObject& over = parent(u"Engine.AnimNodeAdditiveBlending", { { &walking, 1.0f }, { &running, 1.0f } });
        size(over, u"Child2Weight") = 0.5f;
        const Pose half_over = pose(over);
        size(over, u"Child2Weight") = 1.0f, next_tick();
        const Pose all_over = pose(over);
        Expect(near(half_over.bones[0].place, { 10, 0, 0 }) && turned(half_over.bones[0].turn, about(135)) && near(all_over.bones[0].place, { 15, 0, 0 }) && turned(all_over.bones[0].turn, about(180)), "the second on top of the first");
        const auto holds = [&](ScriptObject& n, const BoneAtom& atom) { // as if it had been asked before in this tick
            fill(n, u"CachedBoneAtoms", std::vector<BoneAtom>(4, atom)), kind(n, u"CachedNumDesiredBones") = 4, count(n, u"NodeCachedAtomsTag") = count(mesh, u"CachedAtomsTag"), count(n, u"bCachedHasRootMotion") = 0;
        };
        next_tick(), holds(running, { { 0, 0, 1, 1 }, { 1, 0, 0 }, 3.0f });
        const Pose grown = pose(over);
        size(over, u"Child2Weight") = 0.5f, next_tick(), holds(running, { { 0, 0, 1, 1 }, { 1, 0, 0 }, 3.0f });
        const Pose half_grown = pose(over);
        Expect(turned(grown.bones[0].turn, about_z) && grown.bones[0].scale == 3.0f && half_grown.bones[0].scale == 2.0f, "a turn that is none is left out, and sizes are multiplied");
        kind(running, u"CachedNumDesiredBones") = 0, size(over, u"Child2Weight") = 1.0f;
        yes(over, u"bPassThroughWhenNotRendered") = true, next_tick();
        const bool nobody_looks = near(pose(over).bones[0].place, { 5, 0, 0 });
        yes(mesh, u"bRecentlyRendered") = true, next_tick();
        const bool somebody_looks = near(pose(over).bones[0].place, { 15, 0, 0 });
        in(running, u"AnimSeq") = nullptr, next_tick();
        const bool plays_nothing = near(pose(over).bones[0].place, { 5, 0, 0 });
        in(running, u"AnimSeq") = &fast, child(over, 1).Get<float>(u"Weight") = 0.0f, next_tick();
        const bool no_weight = near(pose(over).bones[0].place, { 5, 0, 0 });
        child(over, 1).Get<float>(u"Weight") = 1.0f, child(over, 0).Get<ScriptObject*>(u"Anim") = nullptr, next_tick();
        Expect(nobody_looks && somebody_looks && plays_nothing && no_weight && near(pose(over).bones[0].place, { 10, 0, 1 }), "but not when nobody looks, or it plays nothing");
        child(over, 0).Get<ScriptObject*>(u"Anim") = &walking, child(over, 1).Get<bool>(u"bMirrorSkeleton") = true, next_tick();
        Expect(refused([&] { pose(over); }) == 1, "nor is one of these in a mirror written");

        ScriptObject& halves = parent(u"Engine.AnimNodeBlendPerBone", { { nullptr, 1.0f }, { &walking, 1.0f } });
        fill(halves, u"Child2PerBoneWeight", std::vector<float>{ 0.0f, 1.0f, 1.0f, 0.5f }), yes(halves, u"bForceLocalSpaceBlend") = true, next_tick();
        const Pose apart = pose(halves);
        Expect(near(apart.bones[0].place, { 0, 0, 1 }) && near(apart.bones[1].place, { 3, 3, 3 }) && turned(apart.bones[1].turn, { 0, 0, -kHalfTurn, -kHalfTurn }) && std::fabs(apart.bones[3].turn.z) - 0.38268f < 0.001f, "each bone with a weight of its own");
        yes(halves, u"bForceLocalSpaceBlend") = false, fill(halves, u"LocalToCompReqBones", Bones{ 0, 1 }), next_tick();
        const Pose as_seen = pose(halves); // the spine is turned by 90 and by 90 degrees there, seen from the mesh
        Expect(turned(as_seen.bones[0].turn, still) && turned(as_seen.bones[1].turn, { 0, 0, -1, 0 }) && near(as_seen.bones[1].place, { 3, 3, 3 }), "where the parts meet, a bone looks the way it did in its own animation");
        fill(halves, u"Child2PerBoneWeight", std::vector<float>{ 0.0f, 0.5f, 1.0f, 0.5f }), next_tick();
        const Pose between_both = pose(halves);
        Expect(std::fabs(std::fabs(between_both.bones[1].turn.z) - kHalfTurn) < 0.001f && near(between_both.bones[1].place, { 1.5f, 1.5f, 6.5f }), "or between the two");
        child(halves, 0).Get<ScriptObject*>(u"Anim") = &walking, child(halves, 1).Get<ScriptObject*>(u"Anim") = nullptr, next_tick();
        const Quaternion against = pose(halves).bones[1].turn; // it looks 180 degrees round in one, 0 in the other; its hip 90
        Expect(std::fabs(against.z * against.w) < 0.001f, "seen from the mesh, not from the hip");
        child(halves, 0).Get<ScriptObject*>(u"Anim") = nullptr, child(halves, 1).Get<ScriptObject*>(u"Anim") = &walking;
        child(halves, 1).Get<float>(u"Weight") = 0.0f, next_tick();
        const bool only_first = near(pose(halves).bones[1].place, { 0, 0, 10 });
        child(halves, 1).Get<float>(u"Weight") = 1.0f, fill(halves, u"LocalToCompReqBones", Bones{ 1 }), next_tick();
        const bool no_carrier = refused([&] { pose(halves); }) == 2;
        fill(halves, u"Child2PerBoneWeight", std::vector<float>{ 0.0f }), next_tick();
        Expect(only_first && no_carrier && refused([&] { pose(halves); }) == 2, "without a weight only the first counts; lists that are too short");
        const auto moving_halves = [&](ScriptObject* a, ScriptObject* b) {
            next_tick();
            for (ScriptObject* n : { &mover, &mover_too })
                remembers(*n, { n == &mover ? 4.0f : 8.0f, 0, 0 });
            ScriptObject& n = parent(u"Engine.AnimNodeBlendPerBone", { { a, 1.0f }, { b, 1.0f } });
            fill(n, u"Child2PerBoneWeight", std::vector<float>(4, 0.5f));
            const Pose p = pose(n);
            return p.moves_root ? p.root.place.x : -1.0f;
        };
        Expect(moving_halves(&mover, &mover_too) == 6.0f && moving_halves(&mover, &running) == 4.0f && moving_halves(&running, &mover_too) == 8.0f && moving_halves(&walking, &running) == -1.0f, "the way of the root comes from those that have one");

        // ---- The branches of a person's tree, on a stage ----
        const auto info_of = [&](ScriptObject& n, int32_t i) { return InList(machine, n, u"SubTreeInfos", Field<ScriptArray>(machine, n, u"SubTreeInfos"), i); };
        ScriptObject &person = parent(u"OurGameAnim.CustomAnimTree", {}), &stage = parent(u"OurGameAnim.AnimStageNode", {}), &moves = parent(u"OurGameAnim.AnimSubTreeNode", { { &walking, 1.0f }, { &running, 1.0f }, { nullptr, 1.0f }, { &mover, 1.0f } });
        for (int i = 0; i < 4; i++)
            more(moves, u"SubTreeInfos").Get<int32_t>(u"StartBoneIndex") = -1;
        const auto add_child = [&](ScriptObject& n, ScriptObject& to) { more(n, u"Children").Get<ScriptObject*>(u"Anim") = &to; };
        add_child(person, stage), add_child(stage, moves), fill(stage, u"ParentNodes", std::vector<ScriptObject*>{ &person });
        const auto play = [&](ScriptObject& on, int32_t link, float weight) {
            const Members a = more(on, u"ActiveChild");
            a.Get<int32_t>(u"LinkIndex") = link, a.Get<float>(u"BlendWeight") = weight;
            return a;
        };
        next_tick();
        const Pose empty = pose(person);
        Expect(near(empty.bones[1].place, { 0, 0, 10 }) && empty.root.scale == 1.0f && near(pose(moves).bones[1].place, { 0, 0, 10 }), "an empty stage rests, and so does a branch by itself");
        play(stage, 0, 0.25f), next_tick();
        const bool whole = near(pose(person).bones[0].place, { 5, 0, 0 }) && size(stage, u"m_Weight") == 1.0f;
        play(stage, 1, 0.5f), next_tick();
        const Pose over_it = pose(person);
        Expect(whole && near(over_it.bones[0].place, { 10, 0, 0 }) && near(over_it.bones[1].place, { 3, 3, 3 }), "the first counts whole, and the next goes over it");
        const Members top_branch = info_of(moves, 1);
        const auto again_person = [&] { return next_tick(), pose(person); };
        top_branch.Get<bool>(u"bBlendRootMotion") = true;
        const bool hip = near(again_person().bones[0].place, { 7.5f, 0, 0 });
        top_branch.Get<int32_t>(u"StartBoneIndex") = 1;
        const Pose upper = again_person();
        top_branch.Get<bool>(u"bIgnoreChildBones") = true;
        const Pose lower = again_person();
        top_branch.Get<bool>(u"bIgnoreChildBones") = false;
        size(running, u"CurrentTime") = 2.0f;
        const auto element = more(moves, u"SubTreeInfos"); // a list of its own
        (void)element;
        Expect(hip && near(upper.bones[0].place, { 5, 0, 0 }) && near(lower.bones[0].place, { 7.5f, 0, 0 }), "a branch from a bone on, or all but that");
        const Members last = info_of(moves, 1);
        ScriptArray& own_bones = last.Get<ScriptArray>(u"BonesToBlend");
        const ObjectVariable& pair = *last.Type().by_name.at(name(u"BonesToBlend"))->element;
        InsertInArray(pair, own_bones, 0, 1);
        *reinterpret_cast<int32_t*>(own_bones.data + pair.structure->by_name.at(name(u"BoneIndex"))->offset) = 0;
        const bool by_list = near(again_person().bones[0].place, { 12.5f, 0, 0 });
        *reinterpret_cast<int32_t*>(own_bones.data + pair.structure->by_name.at(name(u"BoneIndex"))->offset) = 3;
        Expect(by_list && near(again_person().bones[0].place, { 5, 0, 0 }), "or only those of a list");
        ResizeArray(pair, own_bones, 0);
        size(running, u"CurrentTime") = 1.0f, last.Get<int32_t>(u"StartBoneIndex") = -1;

        // On top of the others, as a whole and in part
        last.Get<bool>(u"bAdditiveBlend") = true;
        const Pose part_top = again_person();
        last.Get<bool>(u"bBlendRootMotion") = false;
        const Pose hip_top = again_person();
        InList(machine, stage, u"ActiveChild", Field<ScriptArray>(machine, stage, u"ActiveChild"), 1).Get<float>(u"BlendWeight") = 1.0f;
        const Pose whole_top = again_person();
        Expect(near(part_top.bones[0].place, { 10, 0, 0 }) && turned(part_top.bones[0].turn, about(135)) && near(hip_top.bones[0].place, { 15, 0, 0 }) && turned(hip_top.bones[0].turn, about(180)) && near(hip_top.bones[1].place, { 4.5f, 4.5f, 4.5f }),
               "a branch on top of the others, whose hip counts whole unless it is said otherwise");
        Expect(near(whole_top.bones[1].place, { 6, 6, 6 }) && whole_top.bones[1].scale == 1.0f, "or all of it");
        InList(machine, stage, u"ActiveChild", Field<ScriptArray>(machine, stage, u"ActiveChild"), 1).Get<int32_t>(u"LinkIndex") = 2;
        info_of(moves, 2).Get<bool>(u"bAdditiveBlend") = true;
        const bool nothing_on_top = near(again_person().bones[0].place, { 5, 0, 0 });
        info_of(moves, 2).Get<bool>(u"bAdditiveBlend") = false;
        Expect(nothing_on_top && near(again_person().bones[1].place, { 0, 0, 10 }), "a branch without an animation adds nothing, or rests");

        // The root's way through the branches
        const auto way_of = [&](const std::vector<std::pair<bool, float>>& branches, bool on_top_too, bool mixes) {
            next_tick(), remembers(mover, { 4, 0, 0 });
            ScriptArray& all_active = Field<ScriptArray>(machine, stage, u"ActiveChild");
            ResizeArray(ElementOf(machine, stage, u"ActiveChild"), all_active, 0);
            for (const auto& [moves_it, weight] : branches)
                play(stage, moves_it ? 3 : 0, weight);
            info_of(moves, 3).Get<bool>(u"bAdditiveBlend") = on_top_too, info_of(moves, 3).Get<bool>(u"bBlendRootMotion") = mixes;
            return pose(person);
        };
        const Pose one_way = way_of({ { true, 1 } }, false, false), two_ways = way_of({ { true, 1 }, { true, 0.5f } }, false, true), late_way = way_of({ { false, 1 }, { true, 0.5f } }, false, true);
        Expect(one_way.moves_root && near(one_way.root.place, { 4, 0, 0 }) && near(two_ways.root.place, { 4, 0, 0 }) && near(late_way.root.place, { 2, 0, 0 }) && turned(late_way.root.turn, about(45)), "the way of the root through the branches");
        const Pose top_first = way_of({ { false, 1 }, { true, 0.5f } }, true, true), top_second = way_of({ { true, 1 }, { true, 0.5f } }, true, true), top_all = way_of({ { true, 1 }, { true, 0.5f } }, true, false), top_alone = way_of({ { false, 1 }, { true, 0.5f } }, true, false);
        Expect(near(top_first.root.place, { 2, 0, 0 }) && turned(top_first.root.turn, about(45)) && near(top_second.root.place, { 6, 0, 0 }) && turned(top_second.root.turn, about(135)) && near(top_all.root.place, { 8, 0, 0 }) && near(top_alone.root.place, { 4, 0, 0 }),
               "also on top of another");
        const Pose still_way = way_of({ { false, 1 } }, false, false);
        Expect(!still_way.moves_root, "and there is none when none has one");

        // A second stage on the first, and a branch that asks its stage for what is below it
        ScriptObject &second_stage = parent(u"OurGameAnim.AnimStageNode", {}), &lookup = parent(u"Engine.AnimNodeBlendBase", { { &stage, 1.0f } });
        child(moves, 2).Get<ScriptObject*>(u"Anim") = &lookup;
        add_child(stage, second_stage), add_child(second_stage, moves), fill(second_stage, u"ParentNodes", std::vector<ScriptObject*>{ &stage });
        play(second_stage, 1, 0.5f).Get<uint8_t>(u"BlendType") = 3;
        const bool below_only = near(again_person().bones[0].place, { 5, 0, 0 });
        size(second_stage, u"m_Weight") = 0.5f, info_of(moves, 1).Get<bool>(u"bAdditiveBlend") = false, info_of(moves, 1).Get<bool>(u"bBlendRootMotion") = true;
        const bool quarter_over = near(again_person().bones[0].place, { 6.25f, 0, 0 });
        const Members late_branch = InList(machine, second_stage, u"ActiveChild", Field<ScriptArray>(machine, second_stage, u"ActiveChild"), 0);
        late_branch.Get<float>(u"BlendWeight") = 0.75f;
        Expect(near(again_person().bones[0].place, { 7.1875f, 0, 0 }), "with a weight that goes up slowly at first");
        late_branch.Get<float>(u"BlendWeight") = 0.5f;
        play(stage, 2, 0.5f);
        Expect(below_only && quarter_over && near(again_person().bones[0].place, { 6.25f, 0, 0 }), "a stage on a stage, and a branch that starts from what there is");
        play(stage, 9, 1.0f), play(stage, -1, 1.0f), play(stage, 0, 0.0f);
        play(stage, 0, 1.0f).Get<int32_t>(u"Index") = 7, play(stage, 0, 1.0f).Get<int32_t>(u"Index") = 1;
        Expect(near(again_person().bones[0].place, { 6.25f, 0, 0 }), "branches that are not there, or not of a tree");
        fill(second_stage, u"ParentNodes", std::vector<ScriptObject*>{});
        Expect(near(again_person().bones[0].place, { 5, 0, 0 }), "a stage that belongs to nothing");

        // Bones that a stage keeps, what its state does, and an old pose that fades
        const Members head = more(stage, u"BonesToStore");
        head.Get<ScriptName>(u"BoneName") = name(u"Spine"), more(stage, u"BonesToStore"), more(stage, u"BonesToStore").Get<ScriptName>(u"BoneName") = name(u"Tail");
        (void)again_person();
        const BoneAtom spine = InList(machine, stage, u"BonesToStore", Field<ScriptArray>(machine, stage, u"BonesToStore"), 0).Get<BoneAtom>(u"BoneAtom");
        Expect(near(spine.place, { 2, 3, 3 }) && std::fabs(std::fabs(spine.turn.z) - 1.0f) < 0.001f && spine.scale == 1.0f, "a stage keeps where a bone is in the mesh");
        in(stage, u"m_ActiveState") = &make(u"OurGameAnim.AnimState");
        const bool quiet = !refused([&] { again_person(); });
        in(stage, u"m_TransitionState") = &make(u"SHGame.AnimStateAttack");
        Expect(quiet && refused([&] { again_person(); }) == 1, "what some states do to the pose is not written yet");
        in(stage, u"m_TransitionState") = nullptr;
        fill(person, u"GlobalBlendAtoms", std::vector<BoneAtom>(4, { about_z, { 1, 0, 0 }, 1.0f })), size(person, u"GlobalBlendTime") = 1.0f, size(person, u"GlobalTime2Blend") = 0.75f, size(info, u"DeltaSeconds") = 0.25f;
        const bool fades = near(again_person().bones[0].place, { 3, 0, 0 }) && size(person, u"GlobalTime2Blend") == 0.5f;
        size(info, u"DeltaSeconds") = 0.5f;
        Expect(fades && near(again_person().bones[0].place, { 5, 0, 0 }) && Field<ScriptArray>(machine, person, u"GlobalBlendAtoms").count == 0, "the pose before a sudden change fades out");
        fill(person, u"GlobalBlendAtoms", std::vector<BoneAtom>(1)), size(person, u"GlobalTime2Blend") = 5.0f;
        Expect(refused([&] { again_person(); }) == 2, "but not one of another mesh");
        ScriptObject& bare = parent(u"OurGameAnim.CustomAnimTree", { { &walking, 1.0f } });
        Expect(near(pose(bare).bones[1].place, { 0, 0, 10 }), "a tree without a stage rests");

        // ---- Nodes that choose a direction or turn a person ----
        const auto quaternion = [&](ScriptObject& n, const char16_t* what) -> Quaternion& { return Field<Quaternion>(machine, n, what); };
        ScriptObject& sideways = parent(u"OurGameAnim.AnimNodeBlendByAngularVelocity", { { &walking, 0.0f }, { &running, 0.0f } });
        const auto at_speed = [&](float speed) { return next_tick(), size(sideways, u"BlendValue") = speed, pose(sideways).bones[0]; };
        Expect(near(at_speed(0.5f).place, { 5, 0, 0 }) && turned(at_speed(0.5f).turn, about(45)) && near(at_speed(-0.5f).place, { 2.5f, 0, 0 }) && near(at_speed(0.0f).place, {}) && at_speed(0.0f).scale == 1.0f, "one to each side, as much as the person turns");
        child(sideways, 1).Get<ScriptObject*>(u"Anim") = nullptr;
        Expect(near(at_speed(1.0f).place, {}), "or nothing");
        ScriptObject &ahead = parent(u"OurGameAnim.AnimNodeBlendByDirection", { { &running, 1.0f } }), &by_speed = parent(u"OurGameAnim.AnimNodeBlendByVelocity", { { &running, 1.0f } });
        const auto scaled = [&](float part) { return next_tick(), size(ahead, u"Scale") = part, pose(ahead).bones[0]; };
        const bool unscaled = near(scaled(0.5f).place, { 10, 0, 0 }) && near(pose(by_speed).bones[0].place, { 10, 0, 0 });
        yes(ahead, u"bUseScale") = true;
        const BoneAtom half_way = scaled(0.5f);
        Expect(unscaled && near(half_way.place, { 5, 0, 0 }) && turned(half_way.turn, about(45)) && half_way.scale == 1.0f && near(scaled(1.0f).place, { 10, 0, 0 }) && near(scaled(0.0f).place, {}) && turned(scaled(0.0f).turn, still), "mixed directions, and only a part of them");

        // Half of a turn counts: the hip makes up for the rest.
        const auto turner = [&](const char16_t* cls, const std::vector<std::pair<ScriptObject*, float>>& children) -> ScriptObject& {
            ScriptObject& n = parent(cls, children);
            quaternion(n, u"AccRootRotation") = quaternion(n, u"AccBlendedRootRotation") = still, count(n, u"NodeCachedAtomsTag") = -1;
            return n;
        };
        ScriptObject& spot = turner(u"OurGameAnim.AnimNodeBlendTurn", { { &mover, 1.0f } });
        next_tick(), remembers(mover, { 4, 0, 0 });
        const bool all_counts = turned(pose(spot).bones[0].turn, still) && turned(quaternion(spot, u"AccRootRotation"), still);
        size(spot, u"NodeTotalWeight") = 0.5f, next_tick(), remembers(mover, { 4, 0, 0 });
        const Quaternion makes_up = pose(spot).bones[0].turn, so_far = quaternion(spot, u"AccRootRotation"), counted = quaternion(spot, u"AccBlendedRootRotation");
        count(spot, u"NodeCachedAtomsTag") = count(mesh, u"CachedAtomsTag");
        (void)pose(spot);
        Expect(all_counts && turned(makes_up, about(-22.5f)) && turned(so_far, about_z) && turned(counted, about(45)) && turned(quaternion(spot, u"AccRootRotation"), about_z), "a turn that counts by half, once in each tick");
        yes(spot, u"bProcessTurnNodeExists") = true;
        ResizeArray(ElementOf(machine, spot, u"Children"), Field<ScriptArray>(machine, spot, u"Children"), 0);
        const auto stands_like = [&](const Quaternion& q) -> ScriptObject& { // an animation that stands there, turned
            Stream s;
            s.Begin(1), s.Number(0), s.Number(0), s.Number(0);
            s.Begin(1), s.Number(q.x), s.Number(q.y), s.Number(q.z), s.Number(q.w);
            s.Begin(1), s.Number(0), s.Number(0), s.Number(0);
            s.Begin(1), s.Number(0), s.Number(0), s.Number(0), s.Number(1);
            ScriptObject& a = animation(s, 0, false);
            in(a, u"Outer") = &set;
            return player(u"Engine.AnimNodeSequence", &a, 0.0f);
        };
        const auto turn_by = [&](float degrees) -> ScriptObject& { return stands_like(about(degrees)); };
        const auto sides_of = [&](const std::vector<std::pair<ScriptObject*, float>>& children) {
            ScriptObject& n = parent(u"OurGameAnim.AnimNodeBlendTurn", children);
            yes(n, u"bProcessTurnNodeExists") = true;
            return next_tick(), pose(n).bones[0].turn;
        };
        ScriptObject &right = turn_by(80), &far_right = turn_by(170), &far_left = turn_by(-170), &lost_too = player(u"Engine.AnimNodeSequence", nullptr, 0);
        Expect(turned(sides_of({ { &right, 0.5f }, { &walking, 0.0f }, { &right, 0.5f } }), about(80)) && turned(sides_of({ { &right, 0.25f }, { &right, 0.25f }, { &lost_too, 0.5f } }), about(80)), "how far the animations turn");
        const Quaternion other_way = sides_of({ { &right, 0.5f }, { &lost_too, 0.0f }, { &far_right, 0.5f } }), other_way_too = sides_of({ { &far_right, 0.5f }, { &lost_too, 0.0f }, { &lost_too, 0.0f }, { &lost_too, 0.0f }, { &far_left, 0.5f } });
        Expect(turned(other_way, about(-50)) && std::fabs(other_way_too.z) > 0.999f, "half a turn to the side that it is meant for");
        Expect(turned(sides_of({ { &nothing, 1.0f } }), still), "without any the hip stays");

        ScriptObject& process = turner(u"OurGameAnim.AnimNodeProcessTurn", { { &right, 1.0f } });
        Field<BoneAtom>(machine, process, u"PreviousRootAtom") = { about(30), {}, 1.0f };
        next_tick();
        const Pose taken = pose(process), same_tick = pose(process);
        Expect(taken.moves_root && turned(taken.root.turn, about(50)) && near(taken.root.place, {}) && turned(taken.bones[0].turn, still) && near(taken.bones[0].place, { 0, 0, 1 }) && turned(same_tick.root.turn, about(50)) && near(same_tick.bones[0].place, { 0, 0, 1 }),
               "what turns the hip turns the actor instead");
        next_tick();
        Expect(turned(pose(process).root.turn, still), "only while it turns");
        Field<BoneAtom>(machine, process, u"PreviousRootAtom") = { about(30), {}, 1.0f }, size(process, u"NodeTotalWeight") = 0.5f;
        next_tick();
        Expect(turned(pose(process).bones[0].turn, about(-12.5f)) && turned(quaternion(process, u"AccBlendedRootRotation"), about(25)), "also when it counts by half");

        // Four sides, each with an animation on top
        ScriptObject& strafe = parent(u"SHGame.AnimNodeStrafeByDirection", { { &mover, 1.0f }, { &mover_too, 0.0f }, { &running, 0.0f }, { &running, 0.0f }, { &walking, 0.0f }, { &walking, 0.0f }, { &walking, 0.0f }, { &walking, 0.0f } });
        const auto step_aside = [&](float first_side, float second_side) {
            next_tick(), remembers(mover, { 4, 0, 0 }), remembers(mover_too, { 8, 0, 0 });
            for (ScriptObject* n : { &mover, &mover_too })
                reinterpret_cast<BoneAtom*>(Field<ScriptArray>(machine, *n, u"CachedBoneAtoms").data)[0].scale = 1.0f;
            child(strafe, 0).Get<float>(u"Weight") = first_side, child(strafe, 1).Get<float>(u"Weight") = second_side;
            return pose(strafe);
        };
        child(strafe, 4).Get<BoneAtom>(u"RootMotion").turn = still, child(strafe, 5).Get<BoneAtom>(u"RootMotion").turn = still;
        yes(strafe, u"HasMove") = true, size(strafe, u"FeedbackScale") = 0.5f, Field<Vector>(machine, strafe, u"RawMoveDirection") = { 0, 3, 0 };
        const Pose one_side = step_aside(1, 0);
        Expect(one_side.moves_root && near(one_side.root.place, { 4, 0, 0 }) && near(one_side.bones[0].place, { 5, 0, 0 }) && turned(one_side.bones[0].turn, about_z) && turned(quaternion(strafe, u"MoveErrorFeedback"), about(45)), "one side, and how far off it is");
        yes(strafe, u"HasMove") = false, Field<Vector>(machine, strafe, u"RawMoveDirection") = { 3, 0, 0 };
        (void)step_aside(1, 0);
        const bool as_before = turned(quaternion(strafe, u"MoveErrorFeedback"), about(45));
        yes(strafe, u"HasMove") = true, size(strafe, u"FeedbackScale") = 100.0f, Field<Vector>(machine, strafe, u"RawMoveDirection") = { 0, -1, 0 };
        (void)step_aside(1, 0);
        const bool limited = turned(quaternion(strafe, u"MoveErrorFeedback"), about(-0x1.921cacp+0f * 57.29578f));
        const Pose two_sides = step_aside(0.5f, 0.5f);
        Expect(as_before && limited && near(two_sides.root.place, { 6, 0, 0 }) && near(two_sides.bones[0].place, { 5, 0, 0 }) && std::fabs(two_sides.bones[0].scale - 1.0f) < 0.001f && turned(quaternion(strafe, u"MoveErrorFeedback"), still), "two sides at once");
        child(strafe, 4).Get<ScriptObject*>(u"Anim") = &lookup, child(strafe, 4).Get<BoneAtom>(u"RootMotion").turn = still;
        ScriptObject& leads = parent(u"Engine.AnimNodeBlendBase", { { &walking, 1.0f } });
        child(strafe, 4).Get<ScriptObject*>(u"Anim") = &leads;
        const auto led = [&] {
            remembers(leads, { 1, 0, 0 });
            reinterpret_cast<BoneAtom*>(Field<ScriptArray>(machine, leads, u"CachedBoneAtoms").data)[0].scale = 1.5f;
            return pose(strafe);
        };
        (void)step_aside(1, 0), next_tick(), remembers(mover, { 4, 0, 0 });
        const Pose led_aside = led();
        Expect(near(led_aside.root.place, { 0, 4, 0 }) && led_aside.bones[0].scale == 1.5f, "led to where the person really goes");
        size(strafe, u"FeedbackScale") = 0.5f, Field<Vector>(machine, strafe, u"RawMoveDirection") = { 1, 1, 1 };
        next_tick(), remembers(mover, { 4, 0, 0 }), (void)led();
        Expect(turned(quaternion(strafe, u"MoveErrorFeedback"), { 0.16728f, 0, -0.16728f, 0.97161f }), "and turned about the right axis");

        // ---- Nodes that point somewhere ----
        state.playing = false;
        const auto stands = [&](float degrees) { return in(turn_by(degrees), u"AnimSeq"); };
        const auto vector = [&](ScriptObject& n, const char16_t* what) -> Vector& { return Field<Vector>(machine, n, what); };
        const auto is = [](float a, float b) { return std::fabs(a - b) < 0.0001f; };
        ScriptObject &person_there = make(u"SHGame.SHPawn"), &inventory = make(u"SHGame.SHInventoryController");
        in(mesh, u"Owner") = &person_there, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});

        // Nine animations: the hip turns by 30 degrees from the middle to a side, by 5 up and down, and by 10 in all of them
        ScriptObject& look = make(u"SHGame.AnimNodeLook");
        in(look, u"SkelComponent") = &mesh;
        const ObjectVariable& nine = *look.type->by_name.at(name(u"m_AnimSequences"));
        std::vector<BoneAtom> square;
        for (uint32_t i = 0; i < 9; i++)
        {
            const float u = float(i / 3) - 1, v = 1 - float(i % 3);
            *reinterpret_cast<ScriptObject**>(look.data + nine.offset + i * nine.element_size) = stands(30 * u + 5 * v + 10);
            for (int bone = 0; bone < 4; bone++)
                square.push_back({ still, { 10 * u + v, float(bone), 0 }, 2.0f });
        }
        size(look, u"m_MaxAnimSeqTime") = 2.0f, yes(look, u"m_Valid") = true;
        const auto looks_to = [&](float u, float v) { return size(look, u"TargetU") = u, size(look, u"TargetV") = v, pose(look); };
        const Pose looking = looks_to(0.5f, -0.5f), other_side = looks_to(-0.5f, 0.5f);
        Expect(turned(looking.bones[0].turn, about(22.5f)) && turned(other_side.bones[0].turn, about(-2.5f)) && turned(looks_to(0.5f, 0.5f).bones[0].turn, about(27.5f)) && turned(looks_to(-0.5f, -0.5f).bones[0].turn, about(-7.5f)) && !looking.moves_root && looking.root.scale == 1.0f, "a look between nine animations");
        Expect(turned(looking.bones[1].turn, { 0, 0, 0, -1 }) && near(looking.bones[2].place, { 5, 0, 0 }) && looking.bones[2].scale == 1.0f, "a bone that they do not have rests");
        Expect(turned(looks_to(3, 0).bones[0].turn, about(40)) && size(look, u"U") == 1.0f && turned(looks_to(-3, 2).bones[0].turn, about(-15)) && size(look, u"V") == 1.0f, "no further than to the side");
        yes(look, u"bAdditiveBlend") = true;
        const Pose on_top_of = looks_to(0.5f, -0.5f);
        Expect(turned(on_top_of.bones[0].turn, about(12.5f)) && near(on_top_of.bones[2].place, {}), "without what is in the middle");
        yes(look, u"bEnableCaching") = true;
        const bool made_once = !yes(look, u"bCached") && turned(looks_to(0.5f, -0.5f).bones[0].turn, about(12.5f)) && yes(look, u"bCached");
        yes(look, u"bAdditiveBlend") = false;
        const bool again_kept = turned(looks_to(0.5f, -0.5f).bones[0].turn, about(12.5f));
        Expect(made_once && again_kept && turned(looks_to(-0.5f, -0.5f).bones[0].turn, about(-7.5f)) && turned(looks_to(0.5f, 0.5f).bones[0].turn, about(27.5f)), "kept for as long as it points to the same place");
        yes(look, u"bEnableCaching") = false, yes(look, u"bPosesOnly") = true, fill(look, u"m_BoneAtoms", square);
        Expect(near(looks_to(0.5f, -0.5f).bones[3].place, { 4.5f, 3, 0 }) && looks_to(0.5f, -0.5f).bones[3].scale == 2.0f, "a look between nine poses");
        square.pop_back(), fill(look, u"m_BoneAtoms", square);
        Expect(refused([&] { (void)looks_to(0.5f, 0); }) == 2, "one of which is missing");
        yes(look, u"bPosesOnly") = false, yes(look, u"m_Valid") = false;
        Expect(turned(looks_to(0.5f, 0).bones[0].turn, still) && near(looks_to(0.5f, 0).bones[2].place, {}), "without animations");
        yes(look, u"m_Valid") = true;
        size(look, u"NodeTotalWeight") = 1.0f, size(look, u"InterpolationSpeed") = 0.4f, size(look, u"DeltaTime") = 0.05f, size(look, u"U") = 0, size(look, u"V") = 0;
        (void)looks_to(0.8f, -0.4f);
        Expect(is(size(look, u"U"), 0.2f) && is(size(look, u"V"), -0.1f), "it takes its time");

        // Where the person looks
        state.playing = true, size(look, u"InterpolationSpeed") = 0, size(look, u"LeftRightLookAngle") = 90, size(look, u"UpDownLookAngle") = -90;
        const auto sees = [&](const Vector& way) { return vector(person_there, u"LookDirection") = way, (void)pose(look), std::pair{ size(look, u"U"), size(look, u"V") }; };
        const auto at = [&](const std::pair<float, float>& a, float u, float v) { return is(a.first, u) && is(a.second, v); };
        vector(person_there, u"AimDirection") = { 1, -1, 0 };
        const bool looks_there = at(sees({ 1, 1, 0 }), 0.5f, 0) && at(sees({ 1, 0, -1 }), 0, -0.5f) && at(sees({}), 0, 0) && at(sees({ -1, 1, 0 }), 1, 0) && at(sees({ -1, -1, 0 }), -1, 0) && size(look, u"TargetU") == -1.0f && at(sees({ 0, 3, 4 }), 1, 0.59033448f);
        kind(look, u"LookType") = 1;
        const bool aims_there = at(sees({}), -0.5f, 0);
        kind(look, u"LookType") = 0;
        Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 8192, 0 }, { 100, 200, 300 });
        const Quaternion actor_turns = about(90);
        size(look, u"NodeTotalWeight") = 0, vector(person_there, u"LookDirection") = { 1, 1, 0 }, FollowLook(machine, state, look, 0, &actor_turns);
        const bool not_yet_counted = is(size(look, u"U"), 0);
        size(look, u"NodeTotalWeight") = 1, FollowLook(machine, state, look, 1, &actor_turns);
        Expect(not_yet_counted && is(size(look, u"U"), -1), "while the stage turns the actor");
        const bool from_mesh = at(sees({ 0, 1, 0 }), 0.5f, 0);
        reinterpret_cast<BoneAtom*>(Field<ScriptArray>(machine, mesh, u"SpaceBases").data)[1].turn = about(-90);
        Field<ScriptName>(machine, look, u"ReferenceBoneName") = state.skeletons[&skin].bones[1];
        const bool from_bone = at(sees({ 0, 1, 0 }), 1, 0) && at(sees({ 1, 0, 0 }), 0.5f, 0);
        Field<ScriptName>(machine, look, u"ReferenceBoneName") = {}, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
        Expect(looks_there && aims_there && from_mesh && from_bone, "where the person looks and aims, as the mesh and a bone see it");
        yes(look, u"bSetToZeroIfLimitExceeded") = true;
        Expect(at(sees({ -1, 1, 0 }), 0, 0) && at(sees({ -1, -1, 0 }), 0, 0) && at(sees({ 1, 1, 0 }), 0.5f, 0), "straight ahead if that is too far");
        size(look, u"UpDownLookAngle") = 30;
        const bool too_high = at(sees({ 1, 0, 1 }), 0, 0) && at(sees({ 1, 0, -1 }), 0, 0);
        size(look, u"UpDownLookAngle") = 90, yes(look, u"bSetToZeroIfLimitExceeded") = false;
        (void)sees({ 1, 0, 0 }), size(look, u"MaxAllowedHorizontalAngleChange") = -60, size(look, u"MaxAllowedVerticalAngleChange") = 20;
        Expect(too_high && at(sees({ 0, 1, 0 }), 0, 0) && at(sees({ 1, 1, 0 }), 0.5f, 0) && at(sees({ 1, 1, 1 }), 0.5f, 0) && at(sees({ 0, 1, 0.1f }), 1, 0.0634511f), "a jump is not followed");
        size(look, u"MaxAllowedHorizontalAngleChange") = 0, size(look, u"MaxAllowedVerticalAngleChange") = 0, size(look, u"InterpolationSpeed") = 100;
        (void)sees({ 1, 0, 0 }), size(look, u"U") = -0.9f, size(look, u"V") = 0;
        (void)sees({ 1, 1, 0 });
        const bool turns_over = yes(look, u"bAimFlipInProgress");
        (void)sees({ 1, 1, 0 });
        const bool still_on_the_way = yes(look, u"bAimFlipInProgress");
        size(look, u"U") = 0.45f;
        (void)sees({ 1, 1, 0 });
        const bool there = !yes(look, u"bAimFlipInProgress");
        size(look, u"U") = 0.5f, size(look, u"V") = -0.9f;
        (void)sees({ 1, 1, 0.3f });
        Expect(turns_over && still_on_the_way && there && yes(look, u"bAimFlipInProgress"), "to the other side by the long way");
        in(person_there, u"m_InventoryController") = &inventory;
        fill(inventory, u"m_AttachPoints", std::vector<ScriptObject*>(5, nullptr));
        size(look, u"V") = 0.1f, size(look, u"U") = 0.5f;
        const bool nothing_held = refused([&] { (void)sees({ 1, 1, 0 }); }) == 0;
        fill(inventory, u"m_AttachPoints", std::vector<ScriptObject*>(5, &look));
        size(look, u"U") = -0.9f;
        Expect(nothing_held && !yes(look, u"bAimFlipInProgress") && refused([&] { (void)sees({ 1, 1, 0 }); }) == 1, "with a weapon in the hand");
        in(person_there, u"m_InventoryController") = nullptr;

        // Any number of animations side by side, with others for up and down
        ScriptObject& aim = make(u"OurGameAnim.AnimNodeUVMulti");
        const auto beside = [&](ScriptObject& n, float yaw) {
            const Members e = more(n, u"Animations");
            e.Get<float>(u"Yaw") = yaw, e.Get<float>(u"PitchUp") = 40, e.Get<float>(u"PitchDown") = -20;
            e.Get<ScriptObject*>(u"AnimSeqCenter") = stands(yaw), e.Get<ScriptObject*>(u"AnimSeqUp") = stands(yaw + 20), e.Get<ScriptObject*>(u"AnimSeqDown") = stands(yaw - 10);
        };
        const auto prepare = [&](ScriptObject& n) {
            in(n, u"SkelComponent") = &mesh, yes(n, u"bValid") = true;
            for (const float yaw : { 60.0f, -60.0f, 0.0f })
                beside(n, yaw);
            fill(n, u"SortedAnimations", std::vector<int32_t>{ 1, 2, 0 });
            size(n, u"YawMin") = -90, size(n, u"YawMax") = 90, size(n, u"PitchMin") = -40, size(n, u"PitchMax") = 40, size(n, u"MaxAnimSeqLength") = 2;
        };
        prepare(aim);
        const auto aims = [&](float yaw, float pitch) { return size(aim, u"ValueU") = yaw / 90, size(aim, u"ValueV") = pitch / 40, pose(aim); };
        Expect(turned(aims(30, 0).bones[0].turn, about(30)) && turned(aims(-30, 0).bones[0].turn, about(-30)) && turned(aims(-90, 0).bones[0].turn, about(-60)) && turned(aims(90, 0).bones[0].turn, about(60)) && turned(aims(0, 0).bones[0].turn, still), "an aim between animations");
        Expect(turned(aims(0, 20).bones[0].turn, about(10)) && turned(aims(0, 40).bones[0].turn, about(20)) && turned(aims(0, -10).bones[0].turn, about(-5)) && turned(aims(0, -40).bones[0].turn, about(-10)) && turned(aims(30, 40).bones[0].turn, about(50)), "up and down");
        const Pose aimed = aims(30, 20);
        Expect(turned(aimed.bones[1].turn, { 0, 0, 0, -1 }) && near(aimed.bones[2].place, { 5, 0, 0 }) && !aimed.moves_root, "the other bones");
        yes(aim, u"bAdditive") = true, in(aim, u"ReferenceAnimSeq") = stands(12);
        const Pose less = aims(30, 0);
        count(aim, u"ReferenceAnimLinkupIndex") = -1;
        count(aim, u"ReferenceAnimLinkupIndex") = 0, in(aim, u"ReferenceAnimSeq") = in(stands_like({ kHalfTurn, 0, 0, kHalfTurn }), u"AnimSeq");
        const Pose without_a_roll = aims(60, 0);
        count(aim, u"ReferenceAnimLinkupIndex") = -1;
        Expect(turned(without_a_roll.bones[0].turn, { -0.6123724f, -0.3535534f, 0.3535534f, 0.6123724f }), "in the right order");
        Expect(turned(less.bones[0].turn, about(18)) && near(less.bones[2].place, {}) && turned(aims(30, 0).bones[0].turn, about(30)), "without another animation");
        yes(aim, u"bEnableCaching") = true, (void)aims(30, 0);
        Expect(yes(aim, u"bCached") && turned(aims(-60, 0).bones[0].turn, about(30)), "kept until someone says that it is not");
        yes(aim, u"bValid") = false;
        const bool no_place = near(pose(aim).bones[2].place, {});
        yes(aim, u"bAdditive") = false;
        Expect(no_place && near(pose(aim).bones[2].place, { 5, 0, 0 }), "without animations");
        yes(aim, u"bValid") = true, yes(aim, u"bCached") = false, fill(aim, u"SortedAnimations", std::vector<int32_t>{});
        Expect(refused([&] { (void)pose(aim); }) == 2, "with none of them in order");

        ScriptObject& follow = make(u"SHGame.AnimNodeLookMulti");
        prepare(follow);
        const auto follows = [&](const Vector& way) { return vector(person_there, u"LookDirection") = way, pose(follow).bones[0].turn; };
        const auto angles = [&](float yaw, float pitch) { return std::fabs(size(follow, u"ActualYaw") - yaw) < 0.01f && std::fabs(size(follow, u"ActualPitch") - pitch) < 0.01f; };
        Expect(turned(follows({ 1, 0.57735f, 0 }), about(30)) && angles(30, 0) && turned(follows({ 1, 0, 0.36397f }), about(-10)) && angles(0, -20) && turned(follows({ 0, 1, 5 }), about(50)) && angles(90, -40) && turned(follows({ -1, -1, 0 }), about(-60)) && angles(-90, 0), "an aim that follows the person");
        yes(follow, u"bSetToZeroIfLimitExceeded") = true;
        const bool ahead_again = (void(follows({ -1, 1, 0 })), angles(0, 0)) && (void(follows({ -1, -1, 0 })), angles(0, 0)) && (void(follows({ 1, 0, 1 })), angles(0, 0)) && (void(follows({ 1, 0, -1 })), angles(0, 0)) && (void(follows({ 1, 1, 0 })), angles(45, 0));
        yes(follow, u"bSetToZeroIfLimitExceeded") = false, size(follow, u"MaxAllowedYawChange") = 30, size(follow, u"MaxAllowedPitchChange") = 10;
        const bool holds_back = (void(follows({ 1, 0, 0 })), angles(45, 0)) && (void(follows({ 1, 0.7f, 0 })), angles(34.992f, 0)) && (void(follows({ 1, 0.7f, 0.5f })), angles(34.992f, 0));
        size(follow, u"MaxAllowedYawChange") = 0, size(follow, u"MaxAllowedPitchChange") = 0;
        Expect(ahead_again && holds_back, "its limits");
        size(follow, u"InterpolationTime") = 0.4f, size(follow, u"DeltaTime") = 0.1f, size(follow, u"ActualYaw") = 5, size(follow, u"ActualPitch") = 8;
        yes(follow, u"bEnableCaching") = true, yes(follow, u"bCached") = true;
        const Vector there_too{ 1, 0.57735f, 0 };
        (void)follows(there_too);
        const bool on_its_way = angles(11.25f, 6);
        size(follow, u"DeltaTime") = 1, (void)follows(there_too);
        const Quaternion kept_turn = follows(there_too), kept_no_more = follows({ 1, 0, 0 });
        Expect(on_its_way && turned(kept_turn, about(30)) && turned(kept_no_more, still), "it takes its time, and is kept when it arrives");
        size(follow, u"DeltaTime") = 0;
        const auto far = [&](float yaw, float pitch, const Vector& way) { return size(follow, u"ActualYaw") = yaw, size(follow, u"ActualPitch") = pitch, (void)follows(way), yes(follow, u"bAimFlipInProgress"); };
        size(follow, u"YawMax") = 170, size(follow, u"PitchMax") = 90;
        const bool the_long_way = !far(-60, 0, { 0, 1, 0 }) && far(-60, 0, { -1, 0.1f, 0 }) && far(100, 0, { -1, 0.7f, 0 }) && !far(120, 0, { -1, 0.7f, 0 }) && !far(0, 30, { 1, 0, 1 }) && far(0, 60, { 1, 0, 1 }) && far(0, -20, { 1, 0, 1 }) && !far(0, -30, { 1, 0, 1 });
        state.playing = false, size(follow, u"DeltaTime") = 1, size(follow, u"ValueU") = -1, size(follow, u"YawMin") = -90;
        Expect(the_long_way && turned(follows({ 1, 0, 0 }), about(-47.5f)) && angles(-90, 25), "the long way around, and without a running game");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

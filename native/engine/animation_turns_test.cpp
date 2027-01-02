// What passes in an animation tree in a frame, on small trees made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "animation_turns.h"
#include "test_words.h"

#include <algorithm>
#include <array>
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

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const int32_t note = build.Add(root, "Note", 0, kDefined | kNative, { { "What", "NameProperty", kParameter } }, nullptr).object;
        const int32_t late = build.Add(root, "NoteEnd", 0, kDefined | kNative, { { "Rest", "FloatProperty", kParameter }, { "Late", "FloatProperty", kParameter } }, nullptr).object;
        std::vector<Member> own = words("one: Outer ObjectArchetype name: Name");
        m.PutName(m.Data(build.AddClass("Object", 0, own, { { "Note", note }, { "NoteEnd", late } }, 0, "None", root).defaults), "None");
        const auto hears = [&](const char* name, const std::string& given) {
            return Task{ name, given, "", false, [=](Code& c, const std::vector<Member>& v) {
                            const bool ends = v.size() == 3;
                            c.Variable(Op::FinalFunction, ends ? late : note);
                            if (ends)
                                c.Variable(Op::LocalVariable, v[1].object).Variable(Op::LocalVariable, v[2].object);
                            else
                                c.Name(name);
                            c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
                        }, false };
        };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return With(m, build, words, name, parent, members, {}); };
        words.Structure("Quat", "real: X Y Z W");
        words.Structure("BoneAtom", "Quat: Rotation Vector: Translation real: Scale");
        words.Structure("Range", "real: X Y");
        words.Structure("Child", "name: Name one: Anim real: Weight flag: bIsAdditive");
        words.Structure("Notice", "one: Notify");
        words.Structure("Chance", "real: Chance BlendInTime LastPosition byte: LoopCountMin LoopCountMax LoopCount Range: PlayRateRange flag: bStillFrame");
        words.Structure("Group", "things: SeqNodes one: SynchMaster NotifyMaster name: GroupName real: RateScale SynchPctPosition");
        const int32_t actor = With(m, build, words, "Actor", root, "Vector: Location Velocity Acceleration DrawScale3D PrePivot Rotator: Rotation real: DrawScale", { hears("OnAnimEnd", "one: SeqNode real: PlayedTime ExcessTime"), hears("OnAnimPlay", "one: SeqNode") });
        cls("Pawn", actor, "whole: Health HealthMax flag: bIsCrouched one: Controller");
        cls("PlayerController", actor, "one: PlayerCamera"), cls("Camera", actor, "things: ActiveAnims FreeAnims one: AnimCameraActor"), cls("CameraAnim", root, "one: CameraInterpGroup real: AnimLength");
        cls("InterpGroupInst", root, "one: Group");
        cls("CameraAnimInst", root, "one: CamAnim InterpGroupInst SourceAnimNode MoveTrack MoveInst byte: PlaySpace real: CurTime PlayRate BlendOutTime CurBlendOutTime TransientScaleModifier flag: bFinished bBlendingOut bAutoReleaseWhenFinished");
        cls("SkeletalMeshComponent", root, "one: Owner Animations SkeletalMesh things: AnimTickArray AnimAlwaysTickArray SkelControlTickArray AnimSets reals: AnimTickWeightsArray wholes: AnimTickRelevancyArray whole: TickTag InitTag bForceRefpose real: GlobalAnimRateScale "
                                            "flag: bPauseAnims bUseRawData bRecentlyRendered bNeedsInstanceWeightUpdate bAlwaysUseInstanceWeights");
        cls("AnimSequence", root, "name: SequenceName real: SequenceLength RateScale whole: NumFrames things: MetaData list-Notice: Notifies");
        const int32_t node = With(m, build, words, "AnimNode", root, "one: SkelComponent things: ParentNodes name: NodeName list-BoneAtom: CachedBoneAtoms byte: CachedNumDesiredBones real: NodeTotalWeight whole: NodeTickTag NodeInitTag TickArrayIndex SearchTag "
                                                                    "flag: bRelevant bJustBecameRelevant bTickDuringPausedAnims bCallScriptEventOnBecomeRelevant bCallScriptEventOnCeaseRelevant",
                                  { hears("OnBecomeRelevant", ""), hears("OnCeaseRelevant", "") });
        cls("AnimNodeSequence", node, "one: AnimSeq CameraAnim ActiveCameraAnimInstance name: AnimSeqName SynchGroupName whole: AnimLinkupIndex real: CurrentTime PreviousTime Rate NotifyWeightThreshold SynchPosOffset "
                                      "flag: bPlaying bLooping bNoNotifies bIsIssuingNotifies bSynchronize bForceAlwaysSlave bReverseSync bForceRefposeWhenNotPlaying bCauseActorAnimEnd bCauseActorAnimPlay bLoopCameraAnim bRandomizeCameraAnimLoopStartTime real: CameraAnimScale CameraAnimPlayRate CameraAnimBlendInTime CameraAnimBlendOutTime");
        const int32_t blend = cls("AnimNodeBlendBase", node, "list-Child: Children byte: BlendType"), two = cls("AnimNodeBlend", blend, "real: Child2Weight Child2WeightTarget BlendTimeToGo");
        cls("AnimNodeAdditiveBlending", two, ""), cls("AnimNodeCrossfader", two, "");
        const int32_t list = cls("AnimNodeBlendList", blend, "reals: TargetWeight real: BlendTimeToGo whole: ActiveChildIndex flag: bPlayActiveChild bForceChildFullWeightWhenBecomingRelevant bSkipBlendWhenNotRendered");
        cls("AnimNodeBlendBySpeed", list, "reals: Constraints real: Speed BlendUpTime BlendDownTime BlendDownPerc BlendUpDelay BlendDownDelay BlendDelayRemaining whole: LastChannel flag: bUseAcceleration");
        cls("AnimNodeRandom", list, "list-Chance: RandomInfo one: PlayingSeqNode whole: PendingChildIndex flag: bPickedPendingChildIndex");
        cls("AnimTree", blend, "list-Group: AnimGroups flag: bUseSavedPose bParentNodeArrayBuilt");
        const int32_t control = With(m, build, words, "SkelControlBase", root, "one: SkelComponent real: ControlStrength StrengthTarget BlendTimeToGo AnimMetadataWeight whole: AnimMetaDataUpdateTag things: CachedNodeList names: StrengthAnimNodeNameList "
                                                                              "flag: bShouldTickInScript bSetStrengthFromAnimNode bInitializedCachedNodeList",
                                     { hears("TickSkelControl", "real: DeltaTime one: SkelComp") });
        cls("SkelControlLookAt", control, "real: LookAtAlpha LookAtAlphaTarget LookAtAlphaBlendTimeToGo"), cls("SkelControlTrail", control, "");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), node = m.Import("Engine", "AnimNode"), blend = m.Import("Engine", "AnimNodeBlendBase");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Rotator"] = m.Import("Engine", "Rotator"), words.structures["Vector"] = m.Import("Engine", "Vector");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return With(m, build, words, name, parent, members, {}); };
        words.Structure("Item", "real: BlendTime BlendTime2Go CurrentTime PreviousTime flag: bPlaying");
        cls("AnimNodeCustomSequence", m.Import("Engine", "AnimNodeSequence"),
            "real: AnimEndPct AnimStartOffset AnimEndDeltaTime BlendingQueueTime SwitchAnimBlendTime SwitchAnimBlendTime2Go Speed CurrentDeltaTime CurrentMoveDelta PrevTickNodeTotalWeight one: OldAnimSeq whole: OldAnimLinkupIndex list-Item: CustomSequenceQueue "
            "name: OtherAnimStageNodeName OtherAnimSubTreeNodeName OtherAnimSubTreeLinkName flag: bDoNotTick bKeepPreviousTime bUseBlendingQueue bForceAnimEndNotify bBlendingIn bPlayOtherAnim bFadeOutOtherAnim bFadeOutOtherAnimOnCeaseRelevant "
            "bRemoveSeqOnCeaseRelevant bStopTickingOnStop bTickWhenZeroWeight bExtractSpeedFromRootMotion bKeepOldAnimSequence");
        cls("AnimMetaData_SetBlendOut", anything, "real: BlendOutTime");
        words.Structure("Info", "real: BlendTime");
        cls("AnimSubTreeNode", blend, "list-Info: SubTreeInfos whole: ActiveChildIndex");
        const int32_t by = cls("AnimNodeBlendBy", blend, "reals: BlendTimes real: TimeToBlend SliderPosition ForcedBlendTime whole: ActiveChild flag: bUseForcedBlendTime bTickWhenZeroWeight");
        cls("AnimNodeBlendByAngularVelocity", by, "Rotator: PreviousPawnRotation real: BlendValue DstBlendValue VelocityLeft VelocityRight InterpolationTime byte: InterpolationType");
        cls("AnimNodeBlendByBalance", by, "real: Balance"), cls("AnimNodeBlendByPose", by, "");
        cls("AnimNodeBlendByDirection", by, "Vector: InputDirection flag: bForceDirectControl bUseScale real: Scale");
        cls("AnimNodeBlendTurn", blend, "flag: bProcessTurnNodeExists bSyncTurnAnims whole: SynchroTag"), cls("AnimNodeProcessTurn", blend, "flag: bSyncTurnAnims");
        cls("AnimNodeIK", node, "");
        cls("AnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), "");
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), by = m.Import("OurGameAnim", "AnimNodeBlendBy");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector"), words.structures["Quat"] = m.Import("Engine", "Quat");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return With(m, build, words, name, parent, members, {}); };
        cls("SHPawn", m.Import("Engine", "Pawn"), "Vector: MoveVelocity flag: bNormalizedMoveVelocity real: ScareLevel m_Stamina m_MaximalStamina m_CombatStamina m_MaximalCombatStamina");
        cls("SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"), "one: LocomotionStyle"), cls("LocomotionStyle", anything, "name: StyleName");
        cls("AnimNodeBlendByDirectionSH", m.Import("OurGameAnim", "AnimNodeBlendByDirection"), "");
        cls("AnimNodeBlendByHealth", by, "real: MinLevel MaxLevel"), cls("AnimNodeBlendByStamina", by, "real: MinLevel MaxLevel byte: StaminaType"), cls("AnimNodeBlendByScare", by, "");
        cls("AnimNodeBlendByLocomotion", by, "reals: Velocities real: ActiveState TargetState BlendTimeUp BlendTimeDown flag: bBlendStandAndWalk"), cls("AnimNodeBlendByLocomotionStyle", by, "one: LocomotionStyle");
        cls("AnimNodeStrafeByDirection", by, "real: MaximumStrafeAngle AddRate InputSmoothingRate FeedbackSmoothingRate DesiredAddPosition whole: CurrentStrafeZone four: DesiredWeights Vector: MoveSmooth RawMoveDirection MoveDirection flag: HasMove "
                                             "Quat: MoveErrorFeedback MoveErrorFeedbackSmoothed");
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.0001f) { return std::fabs(a - b) < by; }
    using Floats = std::vector<float>;
    bool Near(const Floats& a, const Floats& b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](float x, float y) { return Near(x, y); }); }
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
        std::vector<std::u16string> heard;
        std::array<float, 2> ended{}; // how much of the frame passed before the end, and after it
        machine.Register(u"Engine.Object.Note", [&](NativeCall& call) { heard.push_back(std::u16string(world.Names().Text(call.Get<ScriptName>(0)))); });
        machine.Register(u"Engine.Object.NoteEnd", [&](NativeCall& call) { heard.push_back(u"ends"), ended = { call.Get<float>(0), call.Get<float>(1) }; });
        using Texts = std::vector<std::u16string>;
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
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
        const auto at = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, Field<ScriptArray>(machine, o, n), i); };
        const auto more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return at(o, n, a.count - 1);
        };
        using Objects = std::vector<ScriptObject*>;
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

        ScriptObject &person = make(u"SHGame.SHPawn"), &mesh = make(u"SHGame.SHAnimSkelMeshComponent");
        real(person, u"DrawScale") = 1, vector(person, u"DrawScale3D") = { 1, 1, 1 };
        in(mesh, u"Owner") = &person, real(mesh, u"GlobalAnimRateScale") = 1;

        // A node with others below it, and how much each counts
        const auto node = [&](const char16_t* cls, const std::vector<std::pair<ScriptObject*, float>>& below = {}) -> ScriptObject& {
            ScriptObject& one = make(cls);
            for (const auto& [child, weight] : below)
            {
                const Members entry = more(one, u"Children");
                entry.Get<ScriptObject*>(u"Anim") = child, entry.Get<float>(u"Weight") = weight;
                if (child)
                {
                    ScriptArray& parents = Field<ScriptArray>(machine, *child, u"ParentNodes");
                    InsertInArray(ElementOf(machine, *child, u"ParentNodes"), parents, parents.count, 1);
                    reinterpret_cast<ScriptObject**>(parents.data)[parents.count - 1] = &one;
                }
            }
            return one;
        };
        const auto leaf = [&]() -> ScriptObject* { return &make(u"OurGameAnim.AnimNodeIK"); }; // does nothing by itself
        const auto weights = [&](ScriptObject& one) {
            Floats all;
            for (int32_t i = 0; i < Field<ScriptArray>(machine, one, u"Children").count; i++)
                all.push_back(at(one, u"Children", i).Get<float>(u"Weight"));
            return all;
        };
        const auto weigh = [&](ScriptObject& one, const Floats& all) {
            for (size_t i = 0; i < all.size(); i++)
                at(one, u"Children", int32_t(i)).Get<float>(u"Weight") = all[i];
        };
        // The mesh moves by a tree: the root, then the others in the order of their turns.
        const auto grow = [&](ScriptObject& root, Objects others) {
            in(mesh, u"Animations") = &root;
            others.insert(others.begin(), &root);
            fill(mesh, u"AnimTickArray", others), fill(mesh, u"AnimAlwaysTickArray", Objects{}), fill(mesh, u"AnimTickWeightsArray", Floats(others.size())), fill(mesh, u"AnimTickRelevancyArray", std::vector<int32_t>(others.size()));
            for (size_t i = 0; i < others.size(); i++)
                count(*others[i], u"TickArrayIndex") = int32_t(i), in(*others[i], u"SkelComponent") = &mesh, real(*others[i], u"NodeTotalWeight") = 0;
            heard.clear();
        };
        const auto tick = [&](float seconds) { TickTree(machine, state, mesh, seconds); };
        const auto total = [&](ScriptObject& one) { return real(one, u"NodeTotalWeight"); };
        const auto passes = [&](ScriptObject& one) { // each child counts now as much as the node says
            Floats all;
            for (int32_t i = 0; i < Field<ScriptArray>(machine, one, u"Children").count; i++)
                all.push_back(total(*at(one, u"Children", i).Get<ScriptObject*>(u"Anim")));
            return Near(all, weights(one));
        };

        // ---- Which nodes count ----
        {
            ScriptObject &a = *leaf(), &b = *leaf(), &c = *leaf(), &both = *leaf();
            ScriptObject& root = node(u"Engine.AnimTree", { { &a, 0.25f }, { &b, 0.75f }, { &c, 0.0f }, { nullptr, 1.0f }, { &both, 0.75f }, { &both, 0.75f } });
            for (ScriptObject* one : { &a, &c })
                yes(*one, u"bCallScriptEventOnBecomeRelevant") = yes(*one, u"bCallScriptEventOnCeaseRelevant") = true;
            grow(root, { &a, &b, &c, &both });
            tick(0.1f);
            Expect(total(root) == 1 && total(a) == 0.25f && total(b) == 0.75f && total(both) == 1 && yes(a, u"bRelevant") && yes(a, u"bJustBecameRelevant") && !yes(c, u"bRelevant") && heard == Texts{ u"OnBecomeRelevant" }, "each node counts for its part of those above, and never for more than all");
            Expect(count(mesh, u"TickTag") == 1 && count(a, u"NodeTickTag") == 1 && count(c, u"NodeTickTag") == 0, "and those that count have a turn");
            weigh(root, { 0, 0.5f }), heard.clear();
            tick(0.1f);
            Expect(!yes(a, u"bRelevant") && total(a) == 0 && count(a, u"NodeTickTag") == 2 && !yes(b, u"bJustBecameRelevant") && yes(b, u"bRelevant") && total(b) == 0.5f && heard == Texts{ u"OnCeaseRelevant" }, "one that no longer counts hears it");
            count(b, u"TickArrayIndex") = 9;
            Expect(refused([&] { tick(0.1f); }) == 2, "one that is not on the list");
            count(b, u"TickArrayIndex") = 2, yes(root, u"bUseSavedPose") = true, weigh(root, { 1 });
            tick(0.1f);
            Expect(total(a) == 0, "with a kept pose nothing passes");
            fill(mesh, u"AnimTickArray", Objects{}), yes(root, u"bUseSavedPose") = false;
            Expect(refused([&] { tick(0.1f); }) == 2, "not before the tree has been started");
            ScriptObject& unknown = node(u"Engine.AnimNodeCrossfader");
            grow(unknown, {});
            Expect(refused([&] { tick(0.1f); }) == 1, "a kind that is not written");
        }

        // ---- Mixing two, or one of several ----
        for (const bool added : { false, true })
        {
            ScriptObject& two = node(added ? u"Engine.AnimNodeAdditiveBlending" : u"Engine.AnimNodeBlend", { { leaf(), 1.0f }, { leaf(), 0.0f } });
            real(two, u"Child2WeightTarget") = 1, real(two, u"BlendTimeToGo") = 0.5f;
            grow(two, { at(two, u"Children", 0).Get<ScriptObject*>(u"Anim"), at(two, u"Children", 1).Get<ScriptObject*>(u"Anim") });
            tick(0.125f);
            const bool begins = weights(two) == Floats{ added ? 1.0f : 0.75f, 0.25f } && real(two, u"BlendTimeToGo") == 0.375f;
            tick(1);
            Expect(begins && weights(two) == Floats{ added ? 1.0f : 0.0f, 1 } && real(two, u"BlendTimeToGo") == 0, added ? "a node that adds the second to the first" : "a node goes from one to the other in its time");
        }
        const auto several = [&](const char16_t* cls, const Floats& all) -> ScriptObject& {
            std::vector<std::pair<ScriptObject*, float>> below;
            Objects others;
            for (const float weight : all)
                others.push_back(leaf()), below.push_back({ others.back(), weight });
            ScriptObject& one = node(cls, below);
            grow(one, others);
            return one;
        };
        {
            ScriptObject& list = several(u"Engine.AnimNodeBlendList", { 1, 0 });
            fill(list, u"TargetWeight", Floats{ 0, 1 }), real(list, u"BlendTimeToGo") = 0.25f, count(list, u"ActiveChildIndex") = 1;
            tick(0.125f);
            const bool half = weights(list) == Floats{ 0.5f, 0.5f } && real(list, u"BlendTimeToGo") == 0.125f;
            tick(0.125f);
            Expect(half && weights(list) == Floats{ 0, 1 } && real(list, u"BlendTimeToGo") == 0, "a list goes to its target");
            weigh(list, { 0.5f, 0.5f }), fill(mesh, u"AnimTickRelevancyArray", std::vector<int32_t>(3)), yes(list, u"bForceChildFullWeightWhenBecomingRelevant") = true;
            tick(0.125f);
            Expect(weights(list) == Floats{ 0, 1 }, "and is there at once when it begins to count, if it wants that");
            fill(list, u"TargetWeight", Floats{ 1 }), real(list, u"BlendTimeToGo") = 1;
            Expect(refused([&] { tick(0.125f); }) == 2, "without all its targets");
        }
        {
            ScriptObject& by = several(u"Engine.AnimNodeBlendBySpeed", { 1, 0, 0 });
            fill(by, u"Constraints", Floats{ 10, 100, 200 }), fill(by, u"TargetWeight", Floats(3)), real(by, u"BlendDownPerc") = 0.2f, real(by, u"BlendUpTime") = 0.5f, real(by, u"BlendDownDelay") = 0.1875f;
            vector(person, u"Velocity") = { 30, 40, 0 };
            count(by, u"LastChannel") = 7;
            tick(0.0f);
            Expect(real(by, u"Speed") == 50 && count(by, u"LastChannel") == 1 && real(by, u"BlendDelayRemaining") == 0 && weights(by) == Floats{ 1, 0, 0 }, "by speed: at once to the second, if only going down has to wait");
            real(by, u"BlendUpDelay") = 0.125f;
            tick(0.125f);
            Expect(count(by, u"LastChannel") == 1 && count(by, u"ActiveChildIndex") == 1 && real(by, u"BlendTimeToGo") == 0.375f && Near(weights(by), { 0.75f, 0.25f, 0 }), "and it takes its time");
            vector(person, u"Velocity") = { 0, 0, 20 };
            tick(0.125f);
            const bool waits = count(by, u"LastChannel") == 1 && real(by, u"BlendDelayRemaining") == 0.0625f;
            tick(0.125f);
            Expect(waits && count(by, u"LastChannel") == 0 && real(by, u"BlendDelayRemaining") == 0 && weights(by) == Floats{ 1, 0, 0 }, "slower than a fifth of the way: back to the first, after a while");
            yes(by, u"bUseAcceleration") = true, vector(person, u"Acceleration") = { 500, 0, 0 };
            tick(0.125f);
            Expect(real(by, u"Speed") == 500 && count(by, u"LastChannel") == 2, "or by how it speeds up: the last");
        }

        // ---- By what the person does ----
        {
            ScriptObject& by = several(u"OurGameAnim.AnimNodeBlendByAngularVelocity", { 0, 0 });
            real(by, u"VelocityLeft") = 90, real(by, u"VelocityRight") = 180;
            Field<Rotator>(machine, person, u"Rotation") = { 0, 16384, 0 };
            tick(1);
            const bool right = Near(weights(by), { 0, 0.5f }) && Near(real(by, u"BlendValue"), 0.5f) && Field<Rotator>(machine, by, u"PreviousPawnRotation").yaw == 16384;
            real(by, u"InterpolationTime") = 2;
            tick(0.25f);
            Expect(right && passes(by) && Near(real(by, u"DstBlendValue"), 0) && Near(weights(by), { 0, 0.375f }), "by how fast it turns to the right");
            Field<Rotator>(machine, person, u"Rotation") = { 0, 0, 0 }, real(by, u"InterpolationTime") = 0;
            tick(0.5f);
            Expect(Near(weights(by), { 1, 0 }) && real(by, u"DstBlendValue") == -1, "and to the left, at most wholly");
            Field<Rotator>(machine, person, u"Rotation") = { 0, -8192, 0 };
            tick(1);
            const bool half = Near(weights(by), { 0.5f, 0 });
            Field<Rotator>(machine, person, u"Rotation") = { 0, 8192, 0 };
            tick(0.25f);
            Expect(half && Near(weights(by), { 0, 1 }) && real(by, u"DstBlendValue") == 1, "half to the left, wholly to the right");
            Field<Rotator>(machine, person, u"Rotation") = { 0, 0, 0 };
            tick(0);
            Expect(weights(by) == Floats{ 0, 0 }, "in no time it does not turn");
        }
        {
            ScriptObject& by = several(u"OurGameAnim.AnimNodeBlendByBalance", { 0, 0, 0 });
            real(by, u"Balance") = -0.25f, tick(1);
            const bool left = weights(by) == Floats{ 0.25f, 0.75f, 0 };
            real(by, u"Balance") = 0.25f, tick(1);
            Expect(left && passes(by) && weights(by) == Floats{ 0, 0.75f, 0.25f }, "by balance");
        }
        {
            ScriptObject& by = several(u"OurGameAnim.AnimNodeBlendByDirection", { 0, 0, 0, 0 });
            yes(by, u"bForceDirectControl") = yes(by, u"bUseScale") = true, vector(by, u"InputDirection") = { 0.5f, 0.5f, 0 }, fill(by, u"BlendTimes", Floats{ 0, 0, 1, 0 });
            tick(0.25f);
            const bool first = Near(weights(by), { 0.5f, 0.5f, 0, 0 }) && Near(real(by, u"Scale"), 0.7071f);
            vector(by, u"InputDirection") = { -2, 0, 0 };
            tick(0.25f);
            Expect(first && passes(by) && Near(weights(by), { 0.375f, 0.375f, 0.25f, 0 }) && Near(real(by, u"TimeToBlend"), 0.75f) && Near(real(by, u"Scale"), 0.7803f), "by direction, as it is told");
            yes(by, u"bForceDirectControl") = false, vector(person, u"Velocity") = { 0, -3, 0 };
            tick(0.25f);
            Expect(Near(weights(by), { 0, 0, 0, 1 }), "as it moves: to the left");
            vector(person, u"Velocity") = {};
            tick(0.25f);
            Expect(Near(weights(by), { 0, 0, 0, 1 }), "it stands: as before");
            Field<Rotator>(machine, person, u"Rotation") = { 8192, 0, 0 }, vector(person, u"Velocity") = { 3, 1, 3 };
            tick(9);
            Expect(Near(weights(by), { 0.80926f, 0.19074f, 0, 0 }), "uphill, when it looks up");
            Field<Rotator>(machine, person, u"Rotation") = {};
            ScriptObject& own = several(u"SHGame.AnimNodeBlendByDirectionSH", { 0, 0, 0, 0 });
            fill(own, u"BlendTimes", Floats(4)), vector(person, u"MoveVelocity") = { 0, 5, 0 }, Field<Rotator>(machine, person, u"Rotation") = { 0, 16384, 0 };
            tick(0.25f);
            Expect(Near(weights(own), { 1, 0, 0, 0 }), "the title's own: as it wants to move, and where it faces");
            Field<Rotator>(machine, person, u"Rotation") = {};
            several(u"OurGameAnim.AnimNodeBlendByDirection", { 0, 0 });
            Expect(refused([&] { tick(0.25f); }) == 2, "not with two animations");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeBlendByHealth", { 1, 0 });
            count(person, u"HealthMax") = 200, count(person, u"Health") = 100, real(by, u"MinLevel") = 0.25f, real(by, u"MaxLevel") = 0.75f, fill(by, u"BlendTimes", Floats{ 2 });
            tick(0.5f);
            const bool some = Near(weights(by), { 0.75f, 0.25f });
            fill(by, u"BlendTimes", Floats{}), count(person, u"Health") = 190;
            tick(0.25f);
            const bool all = Near(weights(by), { 0, 1 });
            count(person, u"Health") = 20, tick(0.125f);
            Expect(some && all && passes(by) && Near(weights(by), { 0.5f, 0.5f }), "by health");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeBlendByScare", { 1, 0 });
            real(person, u"ScareLevel") = 0.5f, fill(by, u"BlendTimes", Floats{ 1, 3 });
            tick(0.25f);
            Expect(passes(by) && Near(weights(by), { 0.875f, 0.125f }), "by how scared it is");
            ScriptObject& pose = several(u"OurGameAnim.AnimNodeBlendByPose", { 1, 0 });
            fill(pose, u"BlendTimes", Floats{ 1, 2 }), tick(0.5f);
            const bool stands = Near(weights(pose), { 1, 0 });
            Field<bool>(machine, person, u"bIsCrouched") = true, tick(0.5f);
            const bool between = Near(weights(pose), { 0.75f, 0.25f });
            tick(2);
            const bool crouches = Near(weights(pose), { 0, 1 });
            Field<bool>(machine, person, u"bIsCrouched") = false, tick(0.25f);
            Expect(stands && between && crouches && Near(weights(pose), { 0.25f, 0.75f }), "by whether it stands or crouches");
            several(u"SHGame.AnimNodeBlendByScare", { 1, 0 });
            fill(by, u"BlendTimes", Floats{ 1 });
            Expect(refused([&] { tick(0.25f); }) == 2, "not without both times");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeBlendByStamina", { 1, 0 });
            real(by, u"MaxLevel") = 1, real(person, u"m_Stamina") = 50, real(person, u"m_MaximalStamina") = 100, real(person, u"m_CombatStamina") = 30, real(person, u"m_MaximalCombatStamina") = 120;
            Floats all;
            for (const uint8_t type : { 0, 1, 2, 3, 4 })
                Field<uint8_t>(machine, by, u"StaminaType") = type, tick(0.1f), all.push_back(weights(by)[1]);
            Expect(Near(all, { 0.5f, 0.25f, 0.375f, 0.25f, 1 }) && weights(by)[0] == 0 && passes(by), "by stamina: for running, for fighting, their mean, the lesser, none");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeBlendByLocomotion", { 1, 0, 0 });
            fill(by, u"Velocities", Floats{ 0, 100, 300 }), vector(person, u"MoveVelocity") = { 0, 200, 0 }, real(by, u"BlendTimeUp") = 2, real(by, u"BlendTimeDown") = 1;
            tick(0.75f);
            const bool half = Near(real(by, u"TargetState"), 1.5f) && Near(real(by, u"TimeToBlend"), 0.75f) && Near(weights(by), { 0.25f, 0.75f, 0 });
            tick(0.75f);
            Expect(half && passes(by) && Near(weights(by), { 0, 0.5f, 0.5f }), "by gait: between walking and running");
            vector(person, u"MoveVelocity") = { 900, 0, 0 };
            tick(9);
            const bool runs = weights(by) == Floats{ 0, 0, 1 };
            vector(person, u"MoveVelocity") = { 40, 0, 0 };
            tick(0.5f);
            Expect(runs && real(by, u"TargetState") == 0 && Near(weights(by), { 0, 1, 0 }), "from running to standing; there is nothing between standing and walking");
            yes(by, u"bBlendStandAndWalk") = true, tick(9);
            const bool between = Near(weights(by), { 0.6f, 0.4f, 0 });
            yes(person, u"bNormalizedMoveVelocity") = true, vector(person, u"MoveVelocity") = { 1.25f, 0, 0 };
            tick(9);
            Expect(between && Near(weights(by), { 0, 0.75f, 0.25f }), "unless it wants that, or the person says itself how it goes");
            yes(person, u"bNormalizedMoveVelocity") = false, vector(person, u"MoveVelocity") = { 50, 0, 0 };

            // How fast its animations are it finds out itself.
            Objects gaits;
            for (const float speed : { 0.0f, 80.0f, 200.0f })
                gaits.push_back(&make(u"OurGameAnim.AnimNodeCustomSequence")), real(*gaits.back(), u"Speed") = speed;
            ScriptObject &runs_twice = node(u"Engine.AnimNodeBlend", { { gaits[2], 1.0f }, { gaits[1], 0.0f } }), &finds = node(u"SHGame.AnimNodeBlendByLocomotion", { { gaits[0], 1.0f }, { gaits[1], 0.0f }, { &runs_twice, 0.0f } });
            grow(finds, { &runs_twice, gaits[0], gaits[1], gaits[2] });
            vector(person, u"MoveVelocity") = { 140, 0, 0 };
            tick(9);
            const ScriptArray& known = Field<ScriptArray>(machine, finds, u"Velocities");
            Expect(known.count == 3 && Floats(reinterpret_cast<float*>(known.data), reinterpret_cast<float*>(known.data) + 3) == Floats{ 0, 80, 200 } && Near(weights(finds), { 0, 0.5f, 0.5f }), "how fast each of its animations goes, also below others");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeBlendByLocomotionStyle", { 1, 0 });
            const DefinitionId kind = program.Find(u"SHGame.LocomotionStyle");
            ScriptObject& style = *world.Refer(kind.package, kind.object); // the class
            Field<ScriptName>(machine, *machine.DefaultObject(&style), u"StyleName") = name(u"hurt"), at(by, u"Children", 1).Get<ScriptName>(u"Name") = name(u"hurt"), fill(by, u"BlendTimes", Floats{ 1, 0.5f }), in(mesh, u"LocomotionStyle") = &style;
            tick(0.125f);
            const bool as_before = total(*at(by, u"Children", 0).Get<ScriptObject*>(u"Anim")) == 1;
            Expect(as_before && in(by, u"LocomotionStyle") == &style && count(by, u"ActiveChild") == 1 && Near(weights(by), { 0.75f, 0.25f }) && Near(real(by, u"TimeToBlend"), 0.375f), "by the style that it moves in");
            tick(1);
            Expect(weights(by) == Floats{ 0, 1 } && real(by, u"TimeToBlend") == 0, "until only that one counts");
        }

        // ---- Animations ----
        const auto animation = [&](float length, float rate) -> ScriptObject& {
            ScriptObject& one = make(u"Engine.AnimSequence");
            real(one, u"SequenceLength") = length, real(one, u"RateScale") = rate;
            return one;
        };
        const auto playing = [&](const char16_t* cls, ScriptObject& what, float now) -> ScriptObject& {
            ScriptObject& one = make(cls);
            in(one, u"AnimSeq") = &what, real(one, u"CurrentTime") = now, real(one, u"Rate") = 1, yes(one, u"bPlaying") = yes(one, u"bCauseActorAnimEnd") = true;
            return one;
        };
        ScriptObject &two = animation(2, 2), &slow = animation(2, 1), &brief = animation(1, 1);
        {
            ScriptObject& one = playing(u"Engine.AnimNodeSequence", two, 0.25f);
            grow(one, {});
            count(two, u"NumFrames") = 2, Field<uint8_t>(machine, one, u"CachedNumDesiredBones") = 5;
            tick(0.25f);
            Expect(real(one, u"CurrentTime") == 0.75f && real(one, u"PreviousTime") == 0.25f && yes(one, u"bPlaying") && heard.empty() && Field<uint8_t>(machine, one, u"CachedNumDesiredBones") == 0, "an animation goes on, as fast as it should, and its pose is a new one");
            real(one, u"CurrentTime") = 1.75f, tick(0.5f);
            Expect(real(one, u"CurrentTime") == 2 && !yes(one, u"bPlaying") && heard == Texts{ u"ends" } && Near(ended[0], 0.125f) && Near(ended[1], 0.375f), "at its end it stops, and its person hears how much of the frame is left");
            tick(0.5f);
            Expect(real(one, u"CurrentTime") == 2 && real(one, u"PreviousTime") == 2 && heard.size() == 1, "and then it stays there");
            real(one, u"Rate") = -1, real(one, u"CurrentTime") = 0.5f, yes(one, u"bPlaying") = true, tick(0.5f);
            Expect(real(one, u"CurrentTime") == 0 && !yes(one, u"bPlaying") && Near(ended[0], 0.25f) && Near(ended[1], -0.25f), "backwards to its beginning");
            real(one, u"CurrentTime") = 0.5f, yes(one, u"bPlaying") = yes(one, u"bLooping") = true, tick(0.5f);
            const bool back = real(one, u"CurrentTime") == 1.5f;
            real(one, u"Rate") = 1, tick(0.5f);
            Expect(back && real(one, u"CurrentTime") == 0.5f && yes(one, u"bPlaying"), "round and round, both ways");
            yes(one, u"bLooping") = false, real(one, u"CurrentTime") = 1.5f, yes(one, u"bCauseActorAnimEnd") = false, heard.clear(), tick(0.5f);
            Expect(heard.empty(), "nobody hears of the end of one that does not tell");

            // With a film for the player's camera
            ScriptObject &player = make(u"Engine.PlayerController"), &camera = make(u"Engine.Camera");
            Objects films;
            for (int i = 0; i < 3; i++)
                films.push_back(&make(u"Engine.CameraAnimInst")), in(*films.back(), u"InterpGroupInst") = &make(u"Engine.InterpGroupInst");
            fill(camera, u"FreeAnims", films);
            const auto film = [&](ScriptObject& of) { return in(of, u"ActiveCameraAnimInstance"); };
            in(one, u"CameraAnim") = &make(u"Engine.CameraAnim"), yes(one, u"bPlaying") = yes(one, u"bLooping") = yes(one, u"bLoopCameraAnim") = true, tick(0.1f);
            const bool nobody = !film(one);
            in(person, u"Controller") = &player, in(player, u"PlayerCamera") = &camera, tick(0.1f);
            Expect(nobody && film(one) == films[2] && in(*films[2], u"SourceAnimNode") == &one && !yes(*films[2], u"bAutoReleaseWhenFinished") && Field<ScriptArray>(machine, camera, u"ActiveAnims").count == 1, "an animation of the player begins a film for the camera");
            real(*films[2], u"TransientScaleModifier") = 2, tick(0.1f);
            Expect(film(one) == films[2] && real(*films[2], u"TransientScaleModifier") == 2, "which counts as much as the animation");
            yes(one, u"bPlaying") = false, tick(0.1f);
            Expect(!film(one) && yes(*films[2], u"bFinished") && yes(*films[2], u"bAutoReleaseWhenFinished") && !in(*films[2], u"SourceAnimNode"), "and ends with it");

            ScriptObject& root = node(u"Engine.AnimTree", { { &one, 1.0f } });
            grow(root, { &one });
            yes(one, u"bPlaying") = true, tick(0.1f);
            const bool begun = film(one) == films[1];
            weigh(root, { 0 }), tick(0.1f);
            const bool waits = film(one) == films[1] && real(*films[1], u"PlayRate") == 0;
            real(one, u"CurrentTime") = 1.25f, real(one, u"Rate") = 0.5f, weigh(root, { 1 }), tick(0);
            Expect(begun && waits && real(*films[1], u"CurTime") == 1.25f && real(*films[1], u"PlayRate") == 0.5f, "it stands still while nobody sees the animation");
            ScriptObject& own = playing(u"OurGameAnim.AnimNodeCustomSequence", two, 0.25f);
            ScriptObject& other = node(u"Engine.AnimTree", { { &own, 1.0f } });
            grow(other, { &own });
            in(own, u"CameraAnim") = in(one, u"CameraAnim"), yes(own, u"bLooping") = yes(own, u"bLoopCameraAnim") = true, tick(0.1f);
            const bool plays = film(own) == films[0];
            real(*films[0], u"BlendOutTime") = 1, weigh(other, { 0 }), tick(0.1f);
            Expect(plays && !film(own) && yes(*films[0], u"bBlendingOut") && !yes(*films[0], u"bFinished") && real(*films[0], u"PlayRate") == 1, "or fades");
            in(person, u"Controller") = nullptr;
        }
        {
            ScriptObject& own = playing(u"OurGameAnim.AnimNodeCustomSequence", two, 0.75f);
            real(own, u"AnimEndPct") = 0.5f, yes(own, u"bKeepPreviousTime") = true;
            grow(own, {});
            Field<uint8_t>(machine, own, u"CachedNumDesiredBones") = 5;
            tick(0.25f);
            Expect(Field<uint8_t>(machine, own, u"CachedNumDesiredBones") == 0 && real(own, u"CurrentTime") == 1.25f && real(own, u"PreviousTime") == 0.75f && yes(own, u"bPlaying") && Near(ended[0], 0.125f) && Near(ended[1], 0.125f) && real(own, u"CurrentDeltaTime") == 0.25f && real(own, u"CurrentMoveDelta") == 0.5f && yes(own, u"bBlendingIn"),
                   "the title's own kind can be over before its end, and goes on");
            heard.clear(), tick(1);
            Expect(real(own, u"CurrentTime") == 2 && !yes(own, u"bPlaying") && heard.empty() && !yes(own, u"bBlendingIn"), "until it stops there, and says nothing more");
            real(own, u"PreviousTime") = 1, tick(1);
            const bool kept = real(own, u"PreviousTime") == 1;
            yes(own, u"bKeepPreviousTime") = false, tick(1);
            Expect(kept && real(own, u"PreviousTime") == 2, "one that has stopped keeps where it was before, if it should");

            ScriptObject& out = make(u"OurGameAnim.AnimMetaData_SetBlendOut");
            real(out, u"BlendOutTime") = 0.5f, fill(two, u"MetaData", Objects{ &out }), real(own, u"CurrentTime") = 1.25f, yes(own, u"bPlaying") = true, tick(0.25f);
            Expect(heard == Texts{ u"ends" } && real(own, u"CurrentTime") == 1.75f && Near(ended[1], 0.125f), "or as long before its end as the animation says");
            fill(two, u"MetaData", Objects{}), heard.clear();
            real(own, u"Rate") = -1, real(own, u"CurrentTime") = 0.25f, tick(0.25f);
            Expect(real(own, u"CurrentTime") == 0 && !yes(own, u"bPlaying") && heard == Texts{ u"ends" }, "backwards it is over at its beginning");
            yes(own, u"bLooping") = yes(own, u"bPlaying") = true, tick(0.25f);
            const bool back = real(own, u"CurrentTime") == 1.5f;
            real(own, u"Rate") = 1, tick(0.75f);
            Expect(back && real(own, u"CurrentTime") == 1, "round and round");
            yes(own, u"bDoNotTick") = true, tick(1);
            Expect(real(own, u"CurrentTime") == 1, "or not at all");
            in(own, u"OldAnimSeq") = &slow, real(own, u"SwitchAnimBlendTime2Go") = 0.5f, tick(0.25f);
            const bool still = in(own, u"OldAnimSeq") == &slow && real(own, u"SwitchAnimBlendTime2Go") == 0.25f;
            tick(0.5f);
            Expect(still && !in(own, u"OldAnimSeq") && count(own, u"OldAnimLinkupIndex") == -1, "the animation before it is gone after a while");
        }
        {
            ScriptObject& own = playing(u"OurGameAnim.AnimNodeCustomSequence", slow, 0);
            real(own, u"AnimEndPct") = 1, yes(own, u"bUseBlendingQueue") = true;
            for (const float now : { 0.5f, 0.0f })
            {
                const Members one = more(own, u"CustomSequenceQueue");
                one.Get<float>(u"CurrentTime") = now, one.Get<bool>(u"bPlaying") = true;
            }
            at(own, u"CustomSequenceQueue", 1).Get<float>(u"BlendTime2Go") = 0.375f;
            grow(own, {});
            tick(0.125f);
            Expect(at(own, u"CustomSequenceQueue", 0).Get<float>(u"CurrentTime") == 0.625f && at(own, u"CustomSequenceQueue", 1).Get<float>(u"CurrentTime") == 0.125f && at(own, u"CustomSequenceQueue", 1).Get<float>(u"BlendTime2Go") == 0.25f && real(own, u"CurrentTime") == 0.125f,
                   "one after the other: all go on, and the last is where the node is");
            tick(0.25f);
            const bool both = Field<ScriptArray>(machine, own, u"CustomSequenceQueue").count == 2;
            tick(0.25f);
            Expect(both && Field<ScriptArray>(machine, own, u"CustomSequenceQueue").count == 0 && real(own, u"CurrentTime") == 0.625f, "until the last counts alone");
        }
        {
            ScriptObject& own = playing(u"OurGameAnim.AnimNodeCustomSequence", slow, 0);
            ScriptObject& root = node(u"Engine.AnimTree", { { &own, 1.0f } });
            grow(root, { &own });
            tick(0.25f), weigh(root, { 0 }), yes(own, u"bRemoveSeqOnCeaseRelevant") = true, tick(0.25f);
            Expect(!in(own, u"AnimSeq") && count(own, u"AnimLinkupIndex") == -1 && real(own, u"PrevTickNodeTotalWeight") == 0, "one that no longer counts forgets its animation, if it should");
            in(own, u"AnimSeq") = &slow, fill(mesh, u"AnimAlwaysTickArray", Objects{ &own }), tick(0.25f);
            Expect(real(own, u"CurrentTime") == 0.5f, "one that always goes on does so although nobody sees it");
            weigh(root, { 1 }), tick(0.25f);
            Expect(real(own, u"CurrentTime") == 0.75f, "but not twice in a frame");
            yes(mesh, u"bPauseAnims") = true, fill(mesh, u"AnimAlwaysTickArray", Objects{}), tick(0.25f);
            const bool stays = real(own, u"CurrentTime") == 0.75f;
            yes(root, u"bTickDuringPausedAnims") = yes(own, u"bTickDuringPausedAnims") = true, tick(0.25f);
            Expect(stays && real(own, u"CurrentTime") == 1, "in a pause only those that want to go on");
            yes(mesh, u"bPauseAnims") = false;
        }
        {
            ScriptObject &first = playing(u"Engine.AnimNodeSequence", slow, 1.5f), &second = playing(u"Engine.AnimNodeSequence", brief, 0.9f), &alone = playing(u"Engine.AnimNodeSequence", slow, 0.5f);
            for (ScriptObject* one : { &first, &second, &alone })
                Field<ScriptName>(machine, *one, u"SynchGroupName") = name(u"walk"), yes(*one, u"bLooping") = true, yes(*one, u"bSynchronize") = one != &alone;
            ScriptObject& root = node(u"Engine.AnimTree", { { &second, 0.25f }, { &first, 0.75f }, { &alone, 0.5f } });
            const Members group = more(root, u"AnimGroups");
            group.Get<ScriptName>(u"GroupName") = name(u"walk"), group.Get<float>(u"RateScale") = 2, group.Get<float>(u"SynchPctPosition") = 0.25f; // where one that joins begins
            grow(root, { &second, &first, &alone });
            tick(0.25f);
            Expect(group.Get<ScriptObject*>(u"SynchMaster") == &first && group.Get<ScriptObject*>(u"NotifyMaster") == &first && group.Get<ScriptArray>(u"SeqNodes").count == 3 && real(first, u"CurrentTime") == 1 && group.Get<float>(u"SynchPctPosition") == 0.5f, "in a group the one that counts most leads");
            Expect(Near(real(second, u"CurrentTime"), 0.5f) && real(alone, u"CurrentTime") == 1, "the others are as far as it is, and one that keeps no step goes by itself");
            real(first, u"CurrentTime") = 1.75f, tick(0.25f);
            Expect(Near(real(first, u"CurrentTime"), 0.25f) && Near(real(second, u"CurrentTime"), 0.125f) && group.Get<ScriptArray>(u"SeqNodes").count == 3, "also when it begins again");
            yes(first, u"bSynchronize") = yes(second, u"bSynchronize") = false, group.Get<ScriptObject*>(u"SynchMaster") = nullptr, real(second, u"CurrentTime") = 0, tick(0.25f);
            const bool apart = !group.Get<ScriptObject*>(u"SynchMaster") && Near(real(second, u"CurrentTime"), 0.5f) && Near(real(first, u"CurrentTime"), 0.75f);
            yes(first, u"bSynchronize") = yes(second, u"bSynchronize") = true, real(first, u"Rate") = -1, real(first, u"CurrentTime") = 0.25f, tick(0.25f);
            Expect(apart && Near(real(first, u"CurrentTime"), 1.75f) && Near(real(second, u"CurrentTime"), 0.875f), "without one that leads each goes by itself; and one can lead backwards");
        }
        {
            // One after another by chance
            ScriptObject &first = playing(u"Engine.AnimNodeSequence", slow, 1.625f), &second = playing(u"Engine.AnimNodeSequence", brief, 0.5f);
            ScriptObject& random = node(u"Engine.AnimNodeRandom", { { &first, 1.0f }, { &second, 0.0f } });
            for (const float time : { 0.5f, 0.0f })
            {
                const Members info = more(random, u"RandomInfo");
                info.Get<float>(u"Chance") = 1, info.Get<float>(u"BlendInTime") = time, info.Get<std::array<float, 2>>(u"PlayRateRange") = { 1, 1 };
            }
            fill(random, u"TargetWeight", Floats{ 1, 0 }), in(random, u"PlayingSeqNode") = &first, count(random, u"PendingChildIndex") = 1, yes(random, u"bPickedPendingChildIndex") = true;
            grow(random, { &first, &second });
            for (ScriptObject* one : { &first, &second })
                yes(*one, u"bCauseActorAnimEnd") = false;
            yes(second, u"bPlaying") = false;
            tick(0.125f);
            Expect(count(random, u"ActiveChildIndex") == 1 && in(random, u"PlayingSeqNode") == &second && real(random, u"BlendTimeToGo") == 0.25f && Near(weights(random), { 0.6667f, 0.3333f }) && real(second, u"CurrentTime") == 0.125f && yes(second, u"bPlaying"), "by chance: the next begins when the time that is left is for the change");
            count(random, u"PendingChildIndex") = 0, yes(random, u"bPickedPendingChildIndex") = true, tick(0.25f);
            const bool stays = count(random, u"ActiveChildIndex") == 1;
            tick(0.75f);
            Expect(stays && count(random, u"ActiveChildIndex") == 0 && real(first, u"CurrentTime") == 0.125f && weights(random) == Floats{ 1, 0 }, "without such a time when the last is over, and what is left of the frame is for it");
            count(random, u"ActiveChildIndex") = 5, in(random, u"PlayingSeqNode") = nullptr, count(random, u"PendingChildIndex") = 1, yes(random, u"bPickedPendingChildIndex") = true, tick(0.125f);
            Expect(count(random, u"ActiveChildIndex") == 1 && in(random, u"PlayingSeqNode") == &second, "with none at all one begins at once");
        }

        // ---- Turns and steps to the side ----
        {
            ScriptObject &stands = playing(u"Engine.AnimNodeSequence", slow, 0), &left = playing(u"Engine.AnimNodeSequence", slow, 0), &right = playing(u"Engine.AnimNodeSequence", brief, 0);
            ScriptObject& turn = node(u"OurGameAnim.AnimNodeBlendTurn", { { &stands, 0.25f }, { &left, 0.5f }, { &right, 0.25f } });
            ScriptObject& branch = node(u"OurGameAnim.AnimSubTreeNode", { { &turn, 1.0f } });
            yes(turn, u"bSyncTurnAnims") = true;
            grow(branch, { &turn, &stands, &left, &right });
            tick(0.25f);
            Expect(Near(real(left, u"Rate"), 1.2f) && Near(real(right, u"Rate"), 0.6f) && real(stands, u"Rate") == 1 && count(turn, u"SynchroTag") == count(mesh, u"TickTag"), "animations that turn a person take the same time, the mean of their own");
            Expect(Near(real(left, u"CurrentTime"), 0.3f), "and go on with it at once");
        }
        {
            ScriptObject& by = several(u"SHGame.AnimNodeStrafeByDirection", Floats(8));
            count(by, u"CurrentStrafeZone") = -1, real(by, u"MaximumStrafeAngle") = 80, real(by, u"InputSmoothingRate") = real(by, u"FeedbackSmoothingRate") = 1, real(by, u"AddRate") = 10, fill(by, u"BlendTimes", Floats(4, 0.1f));
            Field<Quaternion>(machine, by, u"MoveErrorFeedback") = Field<Quaternion>(machine, by, u"MoveErrorFeedbackSmoothed") = { 0, 0, 0, 1 };
            vector(person, u"MoveVelocity") = { 100, 0, 0 };
            tick(0.05f);
            const Vector& way = vector(by, u"MoveDirection");
            Expect(yes(by, u"HasMove") && count(by, u"CurrentStrafeZone") == 0 && Near(way.x, 1) && Near(weights(by), { 1, 0, 0, 0, 1, 0, 0, 0 }), "steps forwards");
            vector(person, u"MoveVelocity") = { 0, 100, 0 };
            tick(0.05f);
            Expect(count(by, u"CurrentStrafeZone") == 1 && Near(way.y, 1) && Near(real(by, u"TimeToBlend"), 0.05f) && Near(weights(by), { 0.5f, 0.5f, 0, 0, 0.5f, 0.5f, 0, 0 }), "then to the right");
            ScriptObject& leans = playing(u"OurGameAnim.AnimNodeCustomSequence", slow, 0);
            yes(leans, u"bPlaying") = false, at(by, u"Children", 5).Get<ScriptObject*>(u"Anim") = &leans;
            Objects all;
            for (int32_t i = 0; i < 8; i++)
                all.push_back(at(by, u"Children", i).Get<ScriptObject*>(u"Anim"));
            grow(by, all);
            vector(person, u"MoveVelocity") = { 86.60254f, 50, 0 };
            tick(0.05f);
            Expect(count(by, u"CurrentStrafeZone") == 1 && Near(real(by, u"DesiredAddPosition"), 1.75f) && Near(real(leans, u"CurrentTime"), 0.875f) && Near(weights(by), { 0, 1, 0, 0, 0, 1, 0, 0 }), "partly forwards: still to the right, but it leans");
            vector(person, u"MoveVelocity") = { -10, 100, 0 }, tick(0.05f);
            Expect(real(by, u"DesiredAddPosition") < 1 && way.x < 0, "and to the other side when it goes back");
            vector(person, u"MoveVelocity") = {};
            const float before = vector(by, u"MoveSmooth").y;
            tick(0.05f);
            Expect(!yes(by, u"HasMove") && Near(vector(by, u"MoveSmooth").y, before * 0.95f), "it stands: slowly forgotten");
            Expect(passes(by), "and the animations count as before");
            const auto steps = [&](const Vector& smooth, const Vector& to) {
                vector(by, u"MoveSmooth") = smooth, vector(person, u"MoveVelocity") = to, tick(0.05f);
                const Vector r = vector(by, u"MoveSmooth");
                return Floats{ r.x, r.y, r.z };
            };
            Expect(Near(steps({ 1, 0, 0 }, { 0.995f, 0.0998f, 0 }), { 1, 0.005f, 0 }) && Near(steps({ 2, 0, 0 }, { 80, 60, 0 }), { 0.99875f, 0.04994f, 0 }) && Near(steps({ 1, 0, 0 }, { 80, -60, 0 }), { 0.99875f, -0.04994f, 0 }) && Near(steps({ 1, 0, 0 }, { 60, 80, 0 }), { 0.6f, 0.8f, 0 }),
                   "a little to another side slowly, far to another side at once");
            Expect(Near(steps({ 0.1f, 0, 0 }, { 80, 60, 0 }), { 0.8f, 0.6f, 0 }) && Near(steps({ 0, 0, 1 }, { 0, 0, 50 }), { 0, 0, 1 }), "at once if it hardly moved; and up");
            in(mesh, u"Owner") = nullptr;
            Expect(refused([&] { tick(0.05f); }) == 2, "nobody goes nowhere");
            in(mesh, u"Owner") = &person;
        }

        // ---- Controls ----
        {
            ScriptObject &control = make(u"Engine.SkelControlLookAt"), &strong = *leaf(), &other = *leaf();
            Field<ScriptName>(machine, strong, u"NodeName") = name(u"strong");
            ScriptObject& root = node(u"Engine.AnimTree", { { &strong, 0.75f }, { &other, 0.25f } });
            grow(root, { &strong, &other });
            tick(0.1f);
            fill(mesh, u"SkelControlTickArray", Objects{ &control });
            real(control, u"StrengthTarget") = 1, real(control, u"BlendTimeToGo") = 0.5f, real(control, u"LookAtAlphaTarget") = 1, real(control, u"LookAtAlphaBlendTimeToGo") = 0.25f, yes(control, u"bShouldTickInScript") = true, real(control, u"AnimMetadataWeight") = 3;
            TickControls(machine, mesh, 0.125f);
            Expect(real(control, u"ControlStrength") == 0.25f && real(control, u"BlendTimeToGo") == 0.375f && real(control, u"LookAtAlpha") == 0.5f && real(control, u"LookAtAlphaBlendTimeToGo") == 0.125f && in(control, u"SkelComponent") == &mesh && real(control, u"AnimMetadataWeight") == 0
                       && heard == Texts{ u"TickSkelControl" },
                   "a control takes hold, and looks, in its time");
            TickControls(machine, mesh, 1);
            Expect(real(control, u"ControlStrength") == 1 && real(control, u"BlendTimeToGo") == 0 && real(control, u"LookAtAlpha") == 1 && real(control, u"LookAtAlphaBlendTimeToGo") == 0, "until it holds");
            yes(control, u"bSetStrengthFromAnimNode") = true, fill(control, u"StrengthAnimNodeNameList", std::vector<ScriptName>{ name(u"weak"), name(u"strong") });
            TickControls(machine, mesh, 1);
            Expect(real(control, u"ControlStrength") == 0.75f && real(control, u"StrengthTarget") == 0.75f && Field<ScriptArray>(machine, control, u"CachedNodeList").count == 1, "or as much as nodes of the tree count");
            fill(mesh, u"SkelControlTickArray", Objects{ &make(u"Engine.SkelControlTrail") });
            Expect(refused([&] { TickControls(machine, mesh, 1); }) == 1, "a control that is not written");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}

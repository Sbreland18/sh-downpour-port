// What moves a bone besides the animations (bone_controls.h): hands that reach, heads that look and arms that point. With a made-up body and no game
// data. The comparison with the original is RunControls in native/parity/script_test.cpp.

#include "bone_controls.h"
#include "mind_world.h"
#include "poses.h"

#include <cmath>
#include <cstring>

namespace
{
    using namespace MindTest;

    // An arm of two parts of 10 along X at the height 50, with a thumb, and a head at the height 60
    struct Test : MindWorld
    {
        enum Bone { kHip, kArm, kElbow, kHand, kThumb, kHead, kBones };
        ScriptObject *tree = nullptr, *stage = nullptr;

        bool Near(const Vector& a, const Vector& b, float most = 0.01f) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < most; }
        float Apart(const Vector& a, const Vector& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
        template <typename T> void Fill(ScriptObject& o, const char16_t* list, const std::vector<T>& all)
        {
            ResizeArray(ElementOf(machine, o, list), List(o, list), int32_t(all.size()));
            if (!all.empty())
                std::memcpy(List(o, list).data, all.data(), all.size() * sizeof(T));
        }
        const BoneAtom& Space(int bone) { return reinterpret_cast<BoneAtom*>(List(*mesh, u"SpaceBases").data)[bone]; }
        const BoneAtom& Local(int bone) { return reinterpret_cast<BoneAtom*>(List(*mesh, u"LocalAtoms").data)[bone]; }
        Vector Along(int bone, const Vector& v = { 1, 0, 0 }) { return Turned(Space(bone).turn, v); } // where a direction of its own points

        Test()
        {
            ScriptObject& skin = Make(u"Engine.SkeletalMesh");
            Skeleton& bones = state.skeletons[&skin];
            for (const char16_t* name : { u"Hip", u"Arm", u"Elbow", u"Hand", u"Thumb", u"Head" })
                bones.bones.push_back(Name(name));
            bones.parents = { 0, 0, 1, 2, 3, 0 };
            for (const Vector& at : { Vector{}, Vector{ 0, 0, 50 }, Vector{ 10, 0, 0 }, Vector{ 10, 0, 0 }, Vector{ 2, 0, 0 }, Vector{ 0, 0, 60 } })
                bones.rest.push_back({ { 0, 0, 0, 1 }, at, 1.0f });
            bones.details = { { { 0, 1, 2, 3, 4, 5 } } };
            tree = &Make(u"OurGameAnim.CustomAnimTree"), stage = &Make(u"OurGameAnim.AnimStageNode");
            In(*mesh, u"SkeletalMesh") = &skin, In(*mesh, u"Animations") = tree, In(*tree, u"SkelComponent") = mesh;
            More(*tree, u"Children").Get<ScriptObject*>(u"Anim") = stage, Of<ScriptName>(*stage, u"NodeName") = Name(u"Whole");
            Of<Matrix>(*mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
            Of<BoneAtom>(*mesh, u"LocalToWorldBoneAtom") = {};
            Way(*murphy, u"DrawScale3D") = Way(*mesh, u"Scale3D") = { 1, 1, 1 }, Real(*murphy, u"DrawScale") = Real(*mesh, u"Scale") = 1;
            const std::vector<uint8_t> all{ 0, 1, 2, 3, 4, 5 };
            Fill(*mesh, u"RequiredBones", all), Fill(*mesh, u"ComposeOrderedRequiredBones", all), Fill(*mesh, u"BoneVisibility", std::vector<uint8_t>(kBones, 1));
            Fill(*mesh, u"SpaceBases", std::vector<BoneAtom>(kBones));
            state.playing = true, Real(*mesh, u"LastRenderTime") = 10;
        }
        // The only control, on this bone
        ScriptObject& Control(const char16_t* kind, int bone)
        {
            ScriptObject& c = Make(kind);
            Real(c, u"ControlStrength") = Real(c, u"BoneScale") = 1, Whole(c, u"IgnoreAtOrAboveLOD") = 1000;
            ResizeArray(ElementOf(machine, *tree, u"SkelControlLists"), List(*tree, u"SkelControlLists"), 0);
            More(*tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &c;
            std::vector<uint8_t> which(kBones, 255);
            which[size_t(bone)] = 0;
            Fill(*mesh, u"SkelControlIndex", which);
            return c;
        }
        void Pose()
        {
            Fill(*mesh, u"LocalAtoms", state.skeletons.at(In(*mesh, u"SkeletalMesh")).rest);
            ComposePose(machine, state, *mesh);
        }
        void Keep(const char16_t* bone, const BoneAtom& at) // what the stage has kept of an animation
        {
            const Members one = More(*stage, u"BonesToStore");
            one.Get<ScriptName>(u"BoneName") = Name(bone), one.Get<BoneAtom>(u"BoneAtom") = at;
        }

        ScriptObject& Arm()
        {
            ScriptObject& c = Control(u"OurGameAnim.SkelControlTwoBoneIK", kHand);
            Of<ScriptName>(c, u"GrandParentBoneName") = Name(u"Arm"), Of<ScriptName>(c, u"ParentBoneName") = Name(u"Elbow"), Of<ScriptName>(c, u"TargetBoneName") = Name(u"Head");
            return c;
        }
        bool ArmIsWhole() { return std::abs(Apart(Space(kArm).place, Space(kElbow).place) - 10) < 0.01f && std::abs(Apart(Space(kElbow).place, Space(kHand).place) - 10) < 0.01f; }

        void Reaching()
        {
            ScriptObject& c = Arm();
            Pose();
            const bool bent = Near(Space(kHand).place, { 0, 0, 60 }) && ArmIsWhole() && Near(Space(kArm).place, { 0, 0, 50 });
            Expect(bent && Near(Space(kThumb).place, Turned(Space(kHand).turn, Vector{ 2, 0, 0 }) + Space(kHand).place), "a hand at a bone, and what it carries goes along");
            Way(c, u"TargetOffset") = { 40, 0, -10 }, Pose();
            Expect(Near(Space(kHand).place, { 20, 0, 50 }) && Near(Space(kElbow).place, { 10, 0, 50 }), "as far as it goes if that is too far");
            Way(c, u"TargetOffset") = { 0, 16, -10 }, Way(c, u"BoneOffset") = { 1, 0, 0 }, Yes(c, u"bUseTargetRotation") = true, Pose();
            Expect(Near(Along(kHand), { 1, 0, 0 }), "turned as the bone");
            Way(c, u"BoneOffset") = {}, Way(c, u"TargetOffset") = { 20, 0, -10 }, Pose();
            const bool there = Near(Space(kHand).place, { 20, 0, 50 }) && Near(Along(kHand), { 1, 0, 0 });
            Yes(c, u"bUseTargetRotation") = false, Pose();
            Expect(there && Near(Space(kHand).place, { 20, 0, 50 }), "it is there already");
            // Only partly
            Way(c, u"TargetOffset") = { 0, 0, 2 }, Real(c, u"ControlStrength") = 0.5f, Pose();
            const bool halfway = Space(kHand).place.z > 52 && Space(kHand).place.z < 58;
            Real(c, u"ControlStrength") = 0, Pose();
            Expect(halfway && Near(Space(kHand).place, { 20, 0, 50 }), "halfway, or not at all");
            Real(c, u"ControlStrength") = 1, Of<ScriptName>(c, u"TargetBoneName") = Name(u"Tail"), Pose();
            const bool nowhere = Near(Space(kHand).place, { 20, 0, 50 });
            Of<ScriptName>(c, u"TargetBoneName") = Name(u"Hip"), Pose();
            Expect(nowhere && Near(Space(kHand).place, { 20, 0, 50 }), "a bone that is not there, or the first of all");
        }

        void ReachingForWhatWasKept()
        {
            ScriptObject& c = Arm();
            Yes(c, u"bUseStageStoredBone") = true, Of<ScriptName>(c, u"StoredBoneStageName") = Name(u"Whole");
            Pose();
            const bool not_kept = Near(Space(kHand).place, { 20, 0, 50 });
            const Quaternion about_z{ 0, 0, std::sqrt(0.5f), std::sqrt(0.5f) };
            Keep(u"Hand", { { 0, 0, 0, 1 }, { 0, 5, 50 }, 1 }), Keep(u"Head", { about_z, { 0, 12, 50 }, 1 }), Yes(c, u"bUseTargetRotation") = true, Pose();
            Expect(not_kept && Near(Space(kHand).place, { 0, 12, 50 }) && ArmIsWhole() && Near(Along(kHand), { 0, 1, 0 }), "a place that a stage of the animations has kept");
            // In the way of the hand
            Yes(c, u"bUseTargetRotation") = false, Real(*info, u"DeltaSeconds") = 0.1f, Yes(c, u"bCheckCollision") = true, Real(c, u"CollisionRadius") = 1, Real(c, u"CollisionTime") = 1;
            Pose();
            const bool free = Near(Space(kHand).place, { 0, 12, 50 }) && Real(c, u"CollisionTime") == 1;
            Wall({ 0, 18, 50 }), Yes(*murphy, u"bCollideWorld") = true, Pose();
            const float stopped = Real(c, u"CollisionTime");
            Expect(free && stopped > 0 && stopped < 1 && Near(Space(kHand).place, { 0, 12 * stopped, 50 }, 0.1f), "it stays before a wall");
            Real(c, u"CollisionTime") = 0, Real(c, u"CollisionInterpTime") = 0.2f, Pose();
            Expect(std::abs(Real(c, u"CollisionTime") - stopped / 2) < 0.001f, "and comes forward again little by little");
            Real(c, u"CollisionRadius") = 1, In(*mesh, u"Owner") = info, Pose();
            Expect(Near(Space(kHand).place, { 0, 12, 50 }), "only a person's");
        }

        void ReachingStraight()
        {
            // An elbow that stands nowhere off the line of the arm
            ScriptObject& c = Arm();
            Way(c, u"TargetOffset") = { 0, 12, -10 }, Pose();
            const bool bends = Near(Space(kHand).place, { 0, 12, 50 }) && ArmIsWhole() && std::abs(Space(kElbow).place.x) > 7;
            Way(c, u"TargetOffset") = { 12, 0, -10 }, Pose();
            Expect(bends && std::isnan(Space(kElbow).place.x), "a straight arm bends, but as in the original not if the hand only comes back along it");
            // Places without a distance between them
            auto& rest = state.skeletons.at(In(*mesh, u"SkeletalMesh")).rest;
            Way(c, u"TargetOffset") = { 0, 0, 0 }, rest[kElbow].place = {}, Pose();
            const bool upper = Near(Space(kHand).place, { 10, 0, 50 });
            rest[kElbow].place = { 10, 0, 0 }, rest[kHand].place = {}, Pose();
            const bool lower = Near(Space(kHand).place, { 10, 0, 50 });
            rest[kHand].place = { 10, 0, 0 }, Way(c, u"TargetOffset") = { 0, 0, -10 }, Pose();
            Expect(upper && lower && Near(Space(kHand).place, { 20, 0, 50 }), "bones of no length, or a hand at its own shoulder");
        }

        ScriptObject& Head()
        {
            ScriptObject& c = Control(u"SHGame.SHSkelControlLookAt", kHead);
            Real(c, u"LookAtAlpha") = Real(c, u"ControlWeight") = 1, Byte(c, u"LookAtAxis") = 1, Byte(c, u"UpAxis") = 3;
            Yes(c, u"bAllowRotationX") = Yes(c, u"bAllowRotationY") = Yes(c, u"bAllowRotationZ") = true;
            Way(c, u"TargetLocation") = { 0, 100, 60 };
            return c;
        }

        void Looking()
        {
            ScriptObject& c = Head();
            Pose();
            const Rotator change = Of<Rotator>(c, u"DeltaRotation");
            Expect(Near(Along(kHead), { 0, 1, 0 }) && Near(Way(c, u"ActualLookDir"), { 0, 1, 0 }) && Near(Way(c, u"BaseLookDir"), { 1, 0, 0 }) && std::abs(change.yaw - 16384) < 3, "a head that looks to the side");
            Yes(c, u"bInvertLookAtAxis") = true, Pose();
            const bool behind = Near(Along(kHead), { 0, -1, 0 });
            Yes(c, u"bInvertLookAtAxis") = false, Byte(c, u"LookAtAxis") = 2, Way(c, u"TargetLocation") = { 0, 0, 100 }, Pose();
            const bool other = Near(Along(kHead, { 0, 1, 0 }), { 0, 0, 1 });
            Byte(c, u"LookAtAxis") = 3, Way(c, u"TargetLocation") = { 100, 0, 60 }, Pose();
            Expect(behind && other && Near(Along(kHead, { 0, 0, 1 }), { 1, 0, 0 }), "with any of its axes");
            // Which of its axes is up
            Yes(c, u"bDefineUpAxis") = true, Way(c, u"TargetLocation") = { 0, 100, 60 };
            const auto looks = [&](uint8_t axis, uint8_t up, bool other_way) {
                Byte(c, u"LookAtAxis") = axis, Byte(c, u"UpAxis") = up, Yes(c, u"bInvertUpAxis") = other_way, Pose();
                const auto of = [](uint8_t a) { return Vector{ a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f, a == 3 ? 1.0f : 0.0f }; };
                return Near(Along(kHead, of(axis)), { 0, 1, 0 }) && Near(Along(kHead, of(up)), { 0, 0, other_way ? -1.0f : 1.0f });
            };
            Expect(looks(1, 3, false) && looks(1, 2, false) && looks(2, 1, false) && looks(2, 3, true) && looks(3, 1, true) && looks(3, 2, false), "and with another one up");
            Yes(c, u"bInvertLookAtAxis") = true, Yes(c, u"bInvertUpAxis") = false, Byte(c, u"LookAtAxis") = 1, Byte(c, u"UpAxis") = 3, Pose();
            const bool back = Near(Along(kHead), { 0, -1, 0 });
            Yes(c, u"bInvertLookAtAxis") = false, Way(c, u"TargetLocation") = { 0, 0, 200 }, Pose();
            Expect(back && Near(Along(kHead), { 0, 0, 1 }), "backwards, or straight up");
            Real(c, u"LookAtAlpha") = 0, Pose();
            const bool still = Near(Along(kHead), { 1, 0, 0 }) && Of<Rotator>(c, u"DeltaRotation").yaw == 0;
            Real(c, u"LookAtAlpha") = 1, Real(c, u"AnimMetadataWeight") = 0.5f, Yes(c, u"bControlledByAnimMetada") = true, Way(c, u"TargetLocation") = { 0, 100, 60 }, Pose();
            Expect(still && Near(Along(kHead), { std::sqrt(0.5f), std::sqrt(0.5f), 0 }), "not at all, or halfway as an animation says");
        }

        void LookingInFrames()
        {
            ScriptObject& c = Head();
            Of<Matrix>(*mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1000, 0, 0 }), Of<BoneAtom>(*mesh, u"LocalToWorldBoneAtom").place = { 1000, 0, 0 };
            Way(*murphy, u"Location") = { 1000, 0, -40 }, Of<ScriptName>(c, u"TargetSpaceBoneName") = Name(u"Elbow");
            const auto to = [&](uint8_t frame, const Vector& at) { return Byte(c, u"TargetLocationSpace") = frame, Way(c, u"TargetLocation") = at, Pose(), Near(Along(kHead), { 0, 1, 0 }); };
            Expect(to(0, { 1000, 9, 60 }) && to(1, { 0, 9, 100 }) && to(2, { 0, 9, 60 }) && to(3, { 0, 9, 60 }) && to(4, { 0, 9, 0 }) && to(5, { -10, 9, 10 }) && to(6, { 0, 9, 60 }), "at places given in any frame");
            Of<ScriptName>(c, u"TargetSpaceBoneName") = Name(u"Tail");
            const bool unknown = to(5, { 0, 9, 60 });
            In(*mesh, u"Owner") = nullptr;
            Expect(unknown && to(1, { 1000, 9, 60 }), "also where that is not known");
            In(*mesh, u"Owner") = murphy;
            // Only to the side, or only up
            Way(c, u"TargetLocation") = { 10, 10, 70 }, Byte(c, u"TargetLocationSpace") = 2, Byte(c, u"AllowRotationSpace") = 2;
            Yes(c, u"bAllowRotationY") = Yes(c, u"bAllowRotationX") = false, Pose();
            const bool side = std::abs(Along(kHead).z) < 0.01f && Along(kHead).y > 0.5f;
            Yes(c, u"bAllowRotationZ") = false, Yes(c, u"bAllowRotationY") = true, Pose();
            const bool up = std::abs(Along(kHead).y) < 0.01f && Along(kHead).z > 0.3f;
            Yes(c, u"bAllowRotationY") = false, Pose();
            Expect(side && up && Near(Along(kHead), { 1, 0, 0 }), "turned only as it may be");
        }

        void LookingNoFarther()
        {
            ScriptObject& c = Head();
            const float half = std::sqrt(0.5f);
            Yes(c, u"bEnableLimit") = true, Real(c, u"MaxLeftRightAngle") = 45, Real(c, u"MaxUpDownAngle") = 30, Real(c, u"MaxOuterLeftRightAngle") = 100, Real(c, u"MaxOuterUpDownAngle") = 60;
            Real(c, u"InvadedAngleWeight") = Real(c, u"InvadedAngleTargetWeight") = 1, Real(c, u"DeltaTime") = 0.1f, Pose();
            const bool side = Near(Along(kHead), { half, half, 0 }) && std::abs(Real(c, u"ActualYaw") - 90) < 0.1f;
            Way(c, u"TargetLocation") = { 100, 0, 160 }, Pose();
            Expect(side && std::abs(Along(kHead).z - 0.5f) < 0.01f && !Yes(c, u"bOuterPitchInvaded"), "no farther to the side or up than it goes");
            Way(c, u"TargetLocation") = { 100, 1, 160 }, Yes(c, u"bLimitBasedOnRefPose") = true, Pose();
            Expect(std::abs(Along(kHead).z - 0.5f) < 0.01f, "from where it rests");
            // What is too far away is left alone after a while
            Real(c, u"InvadedAngleInterpolationTime") = 0.2f, Way(c, u"TargetLocation") = { -100, 10, 60 }, Pose();
            const float first = Real(c, u"InvadedAngleWeight");
            Pose(), Pose();
            const bool gone = Yes(c, u"bOuterYawInvaded") && first > 0 && first < 1 && Real(c, u"InvadedAngleWeight") == 0 && Near(Along(kHead), { 1, 0, 0 });
            Way(c, u"TargetLocation") = { 0, 100, 60 }, Pose(), Pose(), Pose();
            const bool between = Yes(c, u"bOuterYawInvaded");
            Way(c, u"TargetLocation") = { 100, 50, 60 }, Pose(), Pose(), Pose();
            Expect(gone && between && !Yes(c, u"bOuterYawInvaded") && Real(c, u"InvadedAngleWeight") == 1 && Along(kHead).y > 0.4f, "less and less at what is behind, until that is back in front");
            Way(c, u"TargetLocation") = { 100, 0, 1000 }, Pose(), Pose(), Pose();
            const bool above = Yes(c, u"bOuterPitchInvaded") && Near(Along(kHead), { 1, 0, 0 });
            Yes(*mesh, u"bDisableLookAtLimits") = true, Pose();
            Expect(above && Along(kHead).z > 0.4f, "unless it never gives up");
            Real(c, u"AngleInterpolationSpeed") = 0.2f, Real(c, u"ActualYaw") = Real(c, u"ActualPitch") = 0, Way(c, u"TargetLocation") = { 100, 100, 60 }, Pose();
            Expect(std::abs(Real(c, u"ActualYaw") - 22.5f) < 0.1f, "and it takes a while to turn");
        }

        ScriptObject& Chain()
        {
            ScriptObject& c = Control(u"SHGame.SHSkelControlCCDChain", kHand);
            Real(c, u"BoneWeight") = 1, Whole(c, u"NumberOfIterations") = 10, Way(c, u"TargetLocation") = { 0, 100, 50 };
            return c;
        }
        void Link(ScriptObject& c, const char16_t* bone, float weight)
        {
            const Members one = More(c, u"Bones");
            one.Get<ScriptName>(u"BoneName") = Name(bone), one.Get<float>(u"BoneWeight") = weight;
        }

        void Pointing()
        {
            ScriptObject& c = Chain();
            Pose();
            const Vector way{ -0.196f, 0.98f, 0 }; // from the hand at 20, 0, 50
            Expect(Near(Along(kHand), way, 0.03f) && Near(Space(kHand).place, { 20, 0, 50 }) && Near(Space(kThumb).place, { 19.6f, 1.96f, 50 }, 0.1f), "a hand that points there, and its thumb with it");
            Link(c, u"Arm", 1), Link(c, u"Tail", 1), Yes(c, u"bInitialized") = false, Pose();
            const Members first = InList(machine, c, u"Bones", List(c, u"Bones"), 0), second = InList(machine, c, u"Bones", List(c, u"Bones"), 1);
            Expect(Yes(c, u"bInitialized") && first.Get<int32_t>(u"BoneIdx") == kArm && second.Get<int32_t>(u"BoneIdx") == -1 && Near(Along(kArm), { 0, 1, 0 }, 0.3f) && ArmIsWhole(), "a whole arm that does");
            // With its end at a place
            Byte(c, u"Mode") = 1, Way(c, u"BoneRelativeTranslation") = { 2, 0, 0 }, Whole(c, u"NumberOfIterations") = 40, Way(c, u"TargetLocation") = { 0, 22, 50 }, Pose();
            Expect(Near(Space(kThumb).place, { 0, 22, 50 }, 0.5f), "or that touches something");
            Keep(u"Head", { { 0, 0, 0, 1 }, { 0, -22, 50 }, 1 }), Yes(c, u"bUseStageStoredBone") = true, In(c, u"SkelComponent") = mesh, Of<ScriptName>(c, u"StoredBoneName") = Name(u"Head"), Of<ScriptName>(c, u"StoredBoneStageName") = Name(u"Whole"), Pose();
            const bool kept = Near(Space(kThumb).place, { 0, -22, 50 }, 0.5f);
            Of<ScriptName>(c, u"StoredBoneName") = Name(u"Hip"), Pose();
            const bool not_kept = Near(Space(kThumb).place, { 0, 22, 50 }, 0.5f);
            Of<ScriptName>(c, u"StoredBoneName") = Name(u"Head"), Of<ScriptName>(c, u"StoredBoneStageName") = Name(u"Half"), Pose();
            Expect(kept && not_kept && Near(Space(kThumb).place, { 0, 22, 50 }, 0.5f), "at a place that a stage has kept, if it has");
            Real(c, u"BoneWeight") = 0, first.Get<float>(u"BoneWeight") = 0, Pose();
            Expect(Near(Space(kThumb).place, { 22, 0, 50 }), "or not at all");
        }

        void PointingWithin()
        {
            ScriptObject& c = Chain();
            Yes(c, u"bUseAimDirection") = true, Way(*murphy, u"AimDirection") = { 0, 0, 1 }, Pose();
            const bool aims = Near(Along(kHand), { 0, 0, 1 }, 0.03f) && Near(Way(c, u"TargetLocation"), { 20, 0, 1050 });
            Way(*murphy, u"AimDirection") = {}, Pose();
            Expect(aims && Near(Along(kHand), { 1, 0, 0 }), "where its person aims");
            Yes(c, u"bEnableLimits") = true, Real(c, u"MaxHorizontalAngle") = 90, Real(c, u"MaxVerticalAngle") = 30, Way(*murphy, u"AimDirection") = { 0, 0, 1 }, Pose();
            Expect(std::abs(Along(kHand).z - 0.5f) < 0.02f && std::abs(Along(kHand).x - 0.866f) < 0.02f, "but no farther up than that");
            Yes(c, u"bEnableLimits") = false, Real(c, u"InterpolationTime") = 0.2f, Real(c, u"DeltaTime") = 0.1f, Way(c, u"PrevToDir") = { 1, 0, 0 }, Whole(c, u"NumberOfIterations") = 1, Pose();
            const bool half = std::abs(Along(kHand).z - Along(kHand).x) < 0.02f;
            Way(c, u"PrevToDir") = {}, Pose();
            Expect(half && Near(Along(kHand), { 0, 0, 1 }, 0.03f) && Near(Way(c, u"PrevToDir"), { 0, 0, 1 }), "little by little");
            state.playing = false, Real(c, u"InterpolationTime") = 0, Way(c, u"TargetLocation") = { 20, 0, 50 }, Pose();
            Expect(Near(Along(kHand), { 1, 0, 0 }), "ahead if it is there already");
        }

        void Others()
        {
            ScriptObject& c = Head();
            std::vector<uint8_t> seen(kBones, 1);
            Real(c, u"BoneScale") = 3, Pose();
            const bool grows = Space(kHead).scale == 3;
            Real(c, u"LookAtAlpha") = 0.5f, Pose();
            const bool less = Space(kHead).scale == 2;
            seen[kHead] = 0, Fill(*mesh, u"BoneVisibility", seen), Pose();
            Expect(grows && less && Space(kHead).scale == 0 && Local(kHead).scale == 0, "a bone that grows, or is hidden");
            Real(c, u"BoneScale") = Real(c, u"LookAtAlpha") = 1, Fill(*mesh, u"BoneVisibility", std::vector<uint8_t>(kBones, 1));
            const auto looks = [&] { return Pose(), Along(kHead).y > 0.9f; };
            Whole(*mesh, u"PredictedLODLevel") = 2, Whole(c, u"IgnoreAtOrAboveLOD") = 2;
            const bool far_away = looks();
            Whole(c, u"IgnoreAtOrAboveLOD") = 3, Yes(c, u"bIgnoreWhenNotRendered") = true;
            const bool near_by = looks();
            Real(*mesh, u"LastRenderTime") = 0;
            Expect(!far_away && near_by && !looks(), "not far away or where nobody sees it");
            Yes(c, u"bIgnoreWhenNotRendered") = false, Yes(c, u"bPostPhysicsController") = true;
            const bool without_bodies = looks();
            In(*mesh, u"PhysicsAssetInstance") = info;
            const bool with_bodies = looks();
            In(*mesh, u"PhysicsAssetInstance") = nullptr;
            Fill(*mesh, u"PostPhysSkelControlIndex", std::vector<uint8_t>{ 255, 255, 255, 255, 255, 0 }), MoveBoneByControls(machine, state, *mesh, *tree, kHead, true, true);
            Expect(without_bodies && !with_bodies && Along(kHead).y > 0.9f, "one that waits for the solid bodies");
            // Without any of its axes to turn about there is nothing to do
            Yes(c, u"bAllowRotationX") = Yes(c, u"bAllowRotationY") = Yes(c, u"bAllowRotationZ") = false;
            const bool stiff = !looks();
            Head(), Fill(*mesh, u"SkelControlIndex", std::vector<uint8_t>{});
            Expect(stiff && !looks(), "no control");
            Fill(*mesh, u"SkelControlIndex", std::vector<uint8_t>{ 255 });
            const bool too_short = Refused([&] { Pose(); }, "without a place in the list");
            Fill(*mesh, u"SkelControlIndex", std::vector<uint8_t>(kBones, 7));
            const bool no_list = Refused([&] { Pose(); }, "its tree does not have");
            Control(u"Engine.SkelControlWheel", kHead);
            const bool other = Refused([&] { Pose(); }, "of another kind");
            Head(), Fill(*mesh, u"BoneVisibility", std::vector<uint8_t>{});
            const bool blind = Refused([&] { Pose(); });
            Fill(*mesh, u"BoneVisibility", std::vector<uint8_t>(kBones, 1)), Fill(*mesh, u"SpaceBases", std::vector<BoneAtom>(2));
            const bool few = Refused([&] { MoveBoneByControls(machine, state, *mesh, *tree, kHead, true); }, "without places");
            Expect(too_short && no_list && other && blind && few, "what the original would not survive, or what is not written");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Reaching, &Test::ReachingForWhatWasKept, &Test::ReachingStraight, &Test::Looking, &Test::LookingInFrames, &Test::LookingNoFarther, &Test::Pointing, &Test::PointingWithin, &Test::Others })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}

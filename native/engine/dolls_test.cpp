// Characters who fall down like a doll and characters who die, with people made here (no game data): ragdolls.h and SHGame.AnimStateDeath.

#include "solid_people.h"

#include "bone_meshes.h"
#include "player_camera.h"
#include "solid_joints.h"
#include "statistics.h"

namespace
{
    struct Dolls : Solids
    {
        using Solids::Solids;

        static constexpr uint8_t kWalking = 1, kFalling = 2, kSolid = 10;
        static constexpr float kFeet = 42.19f;

        auto springs(Person& p) { return yes(*reinterpret_cast<ScriptObject**>(list(bones(p), u"Constraints").data)[0], u"bSwingPositionDrive") && yes(*reinterpret_cast<ScriptObject**>(list(bones(p), u"Constraints").data)[0], u"bTwistPositionDrive"); }
        auto meets(Person& p)
        {
            const Members all = Inside(machine, *p.mesh, u"RBCollideWithChannels");
            std::u16string r;
            for (const char16_t* one : { u"Default", u"Nothing", u"Pawn", u"Vehicle", u"BlockingVolume", u"DeadPawn" })
                if (all.Get<bool>(one))
                    r += one, r += u' ';
            return r;
        }
        auto lies_free(Person& p) { return byte(*p.person, u"Physics") == kSolid && in(*p.person, u"CollisionComponent") == p.mesh && real(*p.mesh, u"PhysicsWeight") == 1 && free(p); }
        auto pass(Person& p, float seconds)
        {
            for (int i = 0; i < int(seconds * 60); i++)
                solid(p).Step(1.0f / 60, 1.0f / 60, 4);
        }

        void Falling()
        {
            {
                auto kept = born();
                Person& p = *kept;
                ScriptObject &mesh = with_bones(p), &man = *p.person, &cylinder = *in(man, u"CylinderComponent");
                Expect(held_fast(p), "the game leads the bones of somebody who stands");
                const auto can = [&] { return bool(machine.AskWith(man, u"InitRagdoll")); };
                yes(man, u"bDeleteMe") = true;
                const bool gone = can();
                yes(man, u"bDeleteMe") = false, in(man, u"Mesh") = nullptr;
                const bool without = can();
                in(man, u"Mesh") = &mesh, in(mesh, u"Owner") = p.info;
                const bool of_another = can();
                in(mesh, u"Owner") = &man;
                ScriptObject* const asset = in(mesh, u"PhysicsAsset");
                in(mesh, u"PhysicsAsset") = nullptr;
                const bool soft = can();
                in(mesh, u"PhysicsAsset") = asset;
                Expect(!gone && !without && !of_another && !soft && byte(man, u"Physics") == kWalking && held_fast(p), "not everybody can fall");

                ScriptObject& floor = make(u"Engine.Actor");
                in(man, u"Base") = &floor, vector(floor, u"Velocity") = { 10, 0, 0 }, vector(floor, u"AngularVelocity") = { 0, 0, 2 }, vector(floor, u"Location") = { -30, -20, 5 };
                solid(p).SetGravity({}), byte(mesh, u"RootMotionMode") = 0;
                yes(mesh, u"bUpdateJointsFromAnimation") = yes(mesh, u"bUpdateKinematicBonesFromAnimation") = true;
                const uint32_t stood = solid(p).KindOf(body(p, 0)).first;
                Expect(can() && lies_free(p) && in(man, u"PreRagdollCollisionComponent") == &cylinder, "somebody falls");
                Expect(byte(mesh, u"RBChannel") == 16 && meets(p) == u"Default BlockingVolume DeadPawn " && !yes(mesh, u"bSyncActorLocationToRootRigidBody") && !yes(mesh, u"bPhysicsAssetFixed"), "and runs into other things than before");
                Expect(stood != 1u << 15 && solid(p).KindOf(body(p, 0)).first == 1u << 15 && !yes(mesh, u"bUpdateJointsFromAnimation") && !yes(mesh, u"bUpdateKinematicBonesFromAnimation"), "as the solid bodies know, which no animation steers now");
                Expect(Near(solid(p).VelocityOf(body(p, 0)), { 10 - 2 * 20, 2 * 30, 0 }, 0.05f) && Near(solid(p).VelocityOf(body(p, 1)), { -30, 60, 0 }, 0.05f) && solid(p).IsAwake(body(p, 0)), "with the speed of what they stood on");
                byte(mesh, u"RBChannel") = 3;
                Expect(can() && byte(mesh, u"RBChannel") == 16 && in(man, u"PreRagdollCollisionComponent") == &cylinder, "who lies already goes on lying");

                const auto ends_well = [&] { return bool(machine.AskWith(man, u"TermRagdoll")); };
                yes(man, u"bDeleteMe") = true;
                const bool gone_too = ends_well();
                yes(man, u"bDeleteMe") = false, in(man, u"CollisionComponent") = &cylinder;
                const bool never = ends_well();
                in(man, u"CollisionComponent") = &mesh;
                for (const char16_t* flag : { u"bCollideActors", u"bCollideWorld", u"bBlockActors" })
                    yes(man, flag) = false;
                yes(cylinder, u"bAttached") = true, in(cylinder, u"Owner") = &man, in(man, u"Base") = nullptr;
                Expect(!gone_too && !never && ends_well() && byte(man, u"Physics") == kFalling && in(man, u"CollisionComponent") == &cylinder && !in(man, u"PreRagdollCollisionComponent") && real(mesh, u"PhysicsWeight") == 0 && held_fast(p), "they get up again");
                Expect(byte(mesh, u"RBChannel") == 2 && meets(p) == u"Pawn " && yes(mesh, u"bPhysicsAssetFixed") && yes(man, u"bCollideActors") && yes(man, u"bCollideWorld") && yes(man, u"bBlockActors"), "and are in the way as before");

                // What they bumped into others with before is not theirs any more
                ScriptObject& other = make(u"Engine.CylinderComponent");
                in(man, u"CollisionComponent") = &other, byte(man, u"Physics") = kFalling, yes(part(p, 1), u"bForceUnfixed") = true;
                const bool again = can();
                byte(man, u"Physics") = kWalking;
                Expect(again && ends_well() && in(man, u"CollisionComponent") == &cylinder && byte(man, u"Physics") == kWalking && !solid(p).IsFree(body(p, 0)) && solid(p).IsFree(body(p, 1)), "a body that is always free stays that, and who does not fall goes on");
            }
            {
                auto kept = born();
                Person& p = *kept;
                ScriptObject &mesh = with_bones(p), &plain = *(p.person = in(mesh, u"Owner") = &thing(p, u"Engine.Pawn", { 0, 0, kFeet }, 20, 40));
                in(plain, u"Mesh") = &mesh;
                const bool falls = FallAsDoll(machine, p.state, *p.person) && lies_free(p) && byte(mesh, u"RBChannel") == 2;
                Expect(falls && EndDoll(machine, p.state, *p.person) && !in(mesh, u"PhysicsAssetInstance") && !yes(mesh, u"bHasPhysicsAssetInstance") && byte(*p.person, u"Physics") == kFalling, "others have solid bones only while they lie");
            }
            {
                auto kept = born();
                Person& p = *kept;
                ScriptObject &mesh = with_bones(p), &man = *p.person, &cylinder = *in(man, u"CylinderComponent");
                byte(man, u"Physics") = kSolid;
                Expect(FallAsDoll(machine, p.state, man) && lies_free(p) && in(man, u"PreRagdollCollisionComponent") == &cylinder && solid(p).IsAwake(body(p, 0)), "who was a solid body as something else falls as a doll now");
                (void)mesh;
            }
            {
                auto kept = born();
                Person& p = *kept;
                ScriptObject &mesh = with_bones(p), &man = *p.person;
                const auto starts = [&](bool animated, bool root) { return bool(machine.AskWith(mesh, u"StartRagdoll", animated, root)); };
                in(mesh, u"Owner") = nullptr;
                const bool nobodys = starts(false, false);
                in(mesh, u"Owner") = p.info;
                const bool things = starts(false, false);
                in(mesh, u"Owner") = &man, solid(p).SetGravity({});
                Expect(!nobodys && !things && starts(true, false) && lies_free(p) && springs(p) && yes(mesh, u"bUpdateJointsFromAnimation") && yes(mesh, u"bUpdateKinematicBonesFromAnimation") && !yes(part(p, 0), u"bEnableBoneSpringLinear"), "an animation steers the joints of a doll");
                real(mesh, u"PhysicsWeight") = 0.5f, solid(p).Put(body(p, 0), place({ 500, 0, 0 }));
                Expect(starts(false, false) && real(mesh, u"PhysicsWeight") == 1 && Near(solid(p).PlaceOf(body(p, 0)).m[3][0], 0, 0.1f) && !springs(p) && !yes(mesh, u"bUpdateJointsFromAnimation") && !yes(mesh, u"bUpdateKinematicBonesFromAnimation"), "or no longer; a body that counted for a part begins where its bone is");

                // With a spring that pulls the hips
                Expect(starts(true, true) && yes(part(p, 0), u"bEnableBoneSpringLinear") && yes(part(p, 0), u"bEnableBoneSpringAngular") && yes(part(p, 0), u"bUseKinActorForBoneSpring") && real(part(p, 0), u"BoneLinearSpring") == 100 && real(part(p, 0), u"BoneLinearDamping") == 10 &&
                           real(part(p, 0), u"BoneAngularSpring") == 100 && real(part(p, 0), u"BoneAngularDamping") == 10 && Near(matrix(mesh, u"PreviousAnimBoneTransformation").m[3][2], kFeet + kHipsUp) && Near(matrix(mesh, u"PreviousBoneSpringTarget").m[3][2], kFeet + kHipsUp),
                       "and pulls the hips");
                matrix(mesh, u"LocalToWorld") = place({ 900, 0, 0 }), matrix(mesh, u"PreviousBoneSpringTarget").m[3][0] = 30; // the mesh follows the body, which does not count
                local(mesh, 1).Get<Vector>(u"Translation") = { 20, 5, kHipsUp };
                FollowAnimation(machine, p.state, mesh);
                Expect(Near(matrix(mesh, u"PreviousBoneSpringTarget").m[3][0], 50) && Near(matrix(mesh, u"PreviousBoneSpringTarget").m[3][1], 5) && Near(matrix(mesh, u"PreviousAnimBoneTransformation").m[3][0], 20), "as far as the animation moves them");
                pass(p, 6);
                Expect(Near(solid(p).PlaceOf(body(p, 0)).m[3][0], 50, 3), "and there they go");
                yes(mesh, u"bUpdateJointsFromAnimation") = false, local(mesh, 1).Get<Vector>(u"Translation") = {}, FollowAnimation(machine, p.state, mesh);
                Expect(Near(matrix(mesh, u"PreviousAnimBoneTransformation").m[3][0], 20), "but only while it steers them");
                LoosenDoll(machine, p.state, mesh);
                Expect(!yes(part(p, 0), u"bEnableBoneSpringLinear") && !springs(p) && p.state.solid->springs.empty(), "until they are let go");

                const ScriptObject* const none = BodyOfBone(machine, mesh, name(u"root"));
                ScriptObject* const all = in(mesh, u"PhysicsAssetInstance");
                in(mesh, u"PhysicsAssetInstance") = nullptr;
                LoosenDoll(machine, p.state, mesh);
                const bool nothing = !BodyOfBone(machine, mesh, name(u"Hips"));
                SteerDoll(machine, p.state, mesh, true);
                Expect(!none && nothing && yes(mesh, u"bUpdateJointsFromAnimation"), "not every bone has a body");
                in(mesh, u"PhysicsAssetInstance") = all;
            }
        }

        // ---- Dying ----

        static constexpr const char16_t* kDeaths[] = { u"Hit Front From Left", u"Hit Front From Right", u"Hit Back From Left", u"Hit Back From Right", u"Ragdoll", u"Fell", u"Finished Front", u"Finished Back" };
        enum Death : int32_t { kFrontLeft, kFrontRight, kBackLeft, kBackRight, kThrown, kFell, kOnBack, kOnFace };

        struct Dying
        {
            Actor a;
            Branch deaths, harm; // the second with the children Death and Custom
            ScriptObject *state = nullptr, *action = nullptr;
            Person& p() const { return *a.p; }
        };
        auto about(ScriptObject& action) { return Inside(machine, action, u"m_PawnDamageInfo"); }
        auto dying(bool monster = false)
        {
            of_kind = monster ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn";
            Dying d{ able(u"SHGame.AnimStateDeath", u"SHGame.PawnActionLand", false), {}, {} };
            of_kind = u"SHGame.SHPlayerPawn";
            Person& p = d.p();
            with_bones(p), solid(p).SetGravity({});
            d.deaths = grow(p, *p.body, u"Death", {}), d.harm = grow(p, *p.body, u"Damage", { u"Death", u"Custom", u"Other" });
            for (const char16_t* one : kDeaths)
                d.deaths.plays.push_back(&animation(p, 2)), below(*d.deaths.node, *d.deaths.plays.back(), one), real(*d.deaths.plays.back(), u"AnimEndPct") = 1, more(*d.deaths.node, u"SubTreeInfos");
            d.state = in(*p.mesh, u"TerminalState") = d.a.body, d.action = &make(u"SHGame.PawnActionDamage");
            real(*d.state, u"DeathAnimDuration") = 0.25f, real(*d.state, u"ImpulseMagnitude") = 1000, real(*d.state, u"AngularDriveWeight") = 1;
            about(*d.action).Get<Vector>(u"m_Location") = { 100, 10, kFeet };
            yes(*p.mesh, u"bIsLooking") = true, in(*p.person, u"Controller") = nullptr;
            return d;
        }
        auto dies(Dying& d, bool with_action = true)
        {
            Person& p = d.p();
            AskToEnd(machine, *p.mesh, with_action ? d.action : nullptr, true, false), EndStates(machine, p.state, *p.mesh);
        }
        auto shows(Dying& d, int32_t which) { return plays(*d.p().body, d.deaths, which, 0.2f); }
        auto tells(ScriptObject& plays_it, uint8_t info)
        {
            const Members one = more(*in(plays_it, u"AnimSeq"), u"Notifies");
            byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.AnimNotifySHInfo")), u"Info") = info, one.Get<float>(u"Time") = 0.5f;
        }
        auto damage(const char16_t* flag, bool on, int32_t reaction = 0) -> ScriptObject*
        {
            ScriptObject& kind_of = *machine.DefaultObject(kind(u"SHGame.SHDamageType"));
            for (const char16_t* one : { u"UseRagdoll", u"DisableCamera", u"DisableRagdoll" })
                yes(kind_of, one) = false;
            if (flag)
                yes(kind_of, flag) = on;
            count(kind_of, u"HitReaction") = reaction;
            return kind(u"SHGame.SHDamageType");
        }

        void InAnimations()
        {
            for (const auto& [from, type, child] : { std::tuple{ Vector{ 100, 10, kFeet }, 0, kFrontLeft }, std::tuple{ Vector{ 100, 10, kFeet }, 3, kFrontRight }, std::tuple{ Vector{ -100, 10, kFeet }, 1, kBackLeft }, std::tuple{ Vector{ -100, 10, kFeet }, 3, kBackRight },
                                                       std::tuple{ Vector{ 10, 100, kFeet }, 0, kBackRight }, std::tuple{ Vector{ 10, 100, kFeet }, 3, kFrontRight }, std::tuple{ Vector{ 10, -100, kFeet }, 0, kFrontLeft }, std::tuple{ Vector{ 10, -100, kFeet }, 3, kBackLeft } })
            {
                Dying d = dying();
                Person& p = d.p();
                about(*d.action).Get<Vector>(u"m_Location") = from, about(*d.action).Get<uint8_t>(u"m_AttackType") = uint8_t(type);
                yes(*p.person, u"bCollideActors") = yes(*p.person, u"bCollideWorld") = false, byte(*p.person, u"Physics") = kFalling;
                dies(d);
                Expect(shows(d, child) && byte(*p.person, u"Physics") == kWalking && yes(*p.person, u"bCollideActors") && yes(*p.person, u"bCollideWorld") && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking") && held_fast(p),
                       "a death has its animation, by where the blow comes from");
                Expect(status(*d.action) == ActionStatus::Done && Near(real(*d.state, u"CameraBlendTime"), 0.6f) && !yes(*d.state, u"bRotatePawn") && !yes(*d.state, u"bPlayRagdoll"), "nothing else is done then");
                ends(p, *p.body, d.deaths, child);
                Expect(lies_free(p), "after it the body falls down");
            }
            for (const auto& [info, to] : { std::pair{ 14, 16384 }, std::pair{ 15, -16384 }, std::pair{ 13, 0 } })
            {
                Dying d = dying();
                Person& p = d.p();
                ScriptObject& other = make(u"Engine.Actor");
                vector(other, u"Location") = { 0, 100, 500 }, about(*d.action).Get<ScriptObject*>(u"m_Instigator") = &other;
                for (ScriptObject* one : d.deaths.plays)
                    tells(*one, uint8_t(info));
                dies(d);
                const bool turns = yes(*d.state, u"bRotatePawn"), seen = shows(d, kBackRight);
                tick(p, 0.05f); // 90 degrees take 0.15 seconds
                const int32_t third = yaw(p);
                tick(p, 0.2f);
                Expect(seen && turns == (to != 0) && std::abs(third - to / 3) < 30 && std::abs(yaw(p) - to) < 3 && !yes(*d.state, u"bRotatePawn"), "they turn to who killed them, or away");
            }
            for (const bool front : { true, false })
            {
                Dying d = dying();
                Person& p = d.p();
                SetPawnState(machine, *p.person, 11, true, nullptr);
                at(*p.mesh, u"SpaceBases", 1).Get<Quaternion>(u"Rotation") = { front ? -0.70710677f : 0.70710677f, 0, 0, 0.70710677f };
                dies(d);
                Expect(shows(d, front ? kOnBack : kOnFace) || shows(d, front ? kOnFace : kOnBack), "who lies already");
                Expect(shows(d, BoneInWorld(machine, *p.mesh, 1).m[1][2] < 0 ? kOnBack : kOnFace) && byte(*p.person, u"Physics") == kWalking && !yes(*d.state, u"bPlayRagdoll"), "stays there, on the back or on the face");
            }
            {
                Dying d = dying();
                about(*d.action).Get<ScriptObject*>(u"m_DamageType") = kind(u"Engine.DmgType_Fell"), byte(*d.p().person, u"Physics") = kFalling, dies(d);
                Expect(shows(d, kFell) && held_fast(d.p()) && byte(*d.p().person, u"Physics") == kFalling, "a fall has its own");
            }
            {
                // Several for one direction, below lists of others
                Dying d = dying();
                Person& p = d.p();
                ScriptObject &choice = node(p, u"Engine.AnimNodeBlendList"), &first = animation(p, 1), &empty = animation(p, 1), &last = animation(p, 1);
                for (ScriptObject* one : { &first, &empty, &last })
                    below(choice, *one);
                ResizeArray(ElementOf(machine, choice, u"TargetWeight"), list(choice, u"TargetWeight"), 3);
                at(*d.deaths.node, u"Children", kFrontLeft).Get<ScriptObject*>(u"Anim") = &choice, put(choice, u"ParentNodes", d.deaths.node);
                in(empty, u"AnimSeq") = nullptr;
                std::set<int32_t> seen;
                bool plays_one = true;
                for (int i = 0; i < 40; i++)
                {
                    yes(*p.mesh, u"bTerminated") = false, byte(*p.person, u"Physics") = kWalking;
                    for (ScriptObject* one : { &first, &last })
                        yes(*one, u"bPlaying") = false;
                    dies(d), seen.insert(count(choice, u"ActiveChildIndex"));
                    plays_one &= yes(*(count(choice, u"ActiveChildIndex") ? &last : &first), u"bPlaying") && !yes(*(count(choice, u"ActiveChildIndex") ? &first : &last), u"bPlaying");
                }
                Expect(seen == std::set<int32_t>{ 0, 2 } && plays_one, "of several, one at random that is there");
                ScriptObject& mix = node(p, u"Engine.AnimNodeBlendBySpeed"); // no plain list
                at(*d.deaths.node, u"Children", kFrontLeft).Get<ScriptObject*>(u"Anim") = &mix, below(mix, animation(p, 1)), put(mix, u"ParentNodes", d.deaths.node);
                yes(*p.mesh, u"bTerminated") = false, dies(d);
                Expect(lies_free(p) && yes(*d.state, u"bPlayRagdoll"), "without one they fall down at once");
            }
            {
                Dying d = dying(), none = dying(), other = dying();
                ScriptObject &custom = *d.harm.plays[1], &set = set_of({ u"own" });
                about(*d.action).Get<ScriptName>(u"m_Animation") = name(u"own"), about(*d.action).Get<ScriptObject*>(u"m_AnimSet") = &set;
                about(*d.action).Get<bool>(u"m_DoNotStartRagdoll") = about(*d.action).Get<bool>(u"m_DoNotUseDefaultDeathCamera") = true, yes(custom, u"bPlaying") = true;
                dies(d);
                Expect(plays(*d.p().body, d.harm, 1, 0.2f) && in(custom, u"AnimSeq") && named(*in(custom, u"AnimSeq"), u"SequenceName") == name(u"own") && !yes(*d.state, u"bPlayRagdoll") && yes(*d.state, u"bDoNotPlayRagdoll") && !yes(*d.state, u"bEnableDeathCamera"), "a blow may bring its own animation");
                ends(d.p(), *d.p().body, d.harm, 1);
                Expect(held_fast(d.p()), "and forbid the rest");
                yes(*d.state, u"bDoNotPlayRagdoll") = false, yes(*d.p().mesh, u"bDoNotStartRagdoll") = true, ends(d.p(), *d.p().body, d.harm, 1);
                const bool mesh_forbids = held_fast(d.p());
                yes(*d.p().mesh, u"bDoNotStartRagdoll") = false, yes(*d.state, u"bStateDisablesRagdoll") = true, ends(d.p(), *d.p().body, d.harm, 1);
                const bool state_forbids = held_fast(d.p());
                yes(*d.state, u"bStateDisablesRagdoll") = false, ends(d.p(), *d.p().body, d.harm, 2);
                const bool another = held_fast(d.p());
                StatesHearOfEnd(machine, d.p().state, *d.p().mesh, *d.p().arms, *d.harm.node, *d.harm.plays[1]);
                StatesHearOfEnd(machine, d.p().state, *d.p().mesh, *d.p().body, *d.p().stands, *d.p().still);
                const bool elsewhere = held_fast(d.p());
                ends(d.p(), *d.p().body, d.harm, 0);
                Expect(mesh_forbids && state_forbids && another && elsewhere && lies_free(d.p()), "only the end of a death lets them fall");
                about(*none.action).Get<ScriptName>(u"m_Animation") = name(u"unknown"), yes(*none.state, u"bDoNotPlayRagdoll") = false, dies(none);
                Expect(lies_free(none.p()) && !none.deaths.plays.empty() && !shows(none, kFrontLeft), "one that is not there is none");
                about(*other.action).Get<ScriptName>(u"m_Animation") = name(u"own"), about(*other.action).Get<ScriptObject*>(u"m_AnimSet") = &set, dies(other);
                Expect(yes(*other.state, u"bEnableDeathCamera") && !yes(*other.state, u"bDoNotPlayRagdoll"), "without forbidding anything");
            }
        }

        void Thrown()
        {
            {
                Dying d = dying();
                Person& p = d.p();
                about(*d.action).Get<ScriptObject*>(u"m_DamageType") = damage(u"UseRagdoll", true);
                about(*d.action).Get<Vector>(u"m_Momentum") = { 0, 300, 400 }, about(*d.action).Get<Vector>(u"m_Location") = solid(p).CentreOf(body(p, 0));
                real(*d.state, u"AngularDriveWeight") = 0.5f, dies(d);
                const float mass = solid(p).MassOf(body(p, 0));
                Expect(shows(d, kThrown) && lies_free(p) && springs(p) && yes(*p.mesh, u"bUpdateJointsFromAnimation") && real(bones(p), u"AngularSpringScale") == 0.5f && real(bones(p), u"AngularDampingScale") == 1 && !yes(*d.state, u"bPlayRagdoll"), "some blows throw them");
                Expect(Near(solid(p).VelocityOf(body(p, 0)).y / 600, solid(p).VelocityOf(body(p, 0)).z / 800, 0.001f) && solid(p).VelocityOf(body(p, 0)).y * mass > 100 && Near(solid(p).VelocityOf(body(p, 0)).x, 0), "in their direction");
                const bool lasts = yes(*d.state, u"bDeathAnim") && real(*d.state, u"DeathAnimTimer") == 0.25f;
                solid(p).Put(body(p, 0), place({ 70, 20, 300 }));
                tick(p, 0.1f);
                const Vector there = vector(*p.person, u"Location");
                const bool still = springs(p) && !yes(*d.state, u"bAllStagesCleared");
                tick(p, 0.15f);
                Expect(lasts && still && Near(there, { 70, 20, 340 }, 0.05f) && !springs(p) && !yes(*d.state, u"bDeathAnim") && yes(*d.state, u"bAllStagesCleared"), "an animation goes on for a while, and they are where their body is");
                in(*p.person, u"CylinderComponent") = nullptr, solid(p).Put(body(p, 0), place({ 71, 20, 300 }));
                Expect(top(*p.body).Get<float>(u"BlendTime") == 0, "at once");
                tick(p, 0.1f);
                Expect(Near(vector(*p.person, u"Location"), { 71, 20, 300 }, 0.05f), "even without a cylinder");
                Expect(top(*p.body).Get<float>(u"TargetWeight") == 0 && byte(*p.person, u"Physics") == kSolid, "then nothing is played any more");
            }
            {
                Dying d = dying();
                about(*d.action).Get<ScriptObject*>(u"m_DamageType") = damage(u"UseRagdoll", true), dies(d);
                Expect(real(bones(d.p()), u"AngularSpringScale") == 1 && Near(solid(d.p()).VelocityOf(body(d.p(), 0)), {}), "a blow without a direction pushes nobody");
                StatesHearOfEnd(machine, d.p().state, *d.p().mesh, *d.p().body, *d.deaths.node, (real(*d.deaths.plays[kThrown], u"NodeTotalWeight") = 1, *d.deaths.plays[kThrown]));
                Expect(!springs(d.p()) && lies_free(d.p()), "the end of the animation lets go of them");
            }
            for (const auto& [flag, reaction, what] : { std::tuple{ u"DisableRagdoll", 0, 0 }, std::tuple{ u"DisableCamera", 0, 1 }, std::tuple{ u"DisableCamera", -1, 2 }, std::tuple{ u"DisableCamera", -2, 1 } })
            {
                Dying d = dying();
                about(*d.action).Get<ScriptObject*>(u"m_DamageType") = damage(flag, true, reaction), dies(d);
                Expect(yes(*d.state, u"bDoNotPlayRagdoll") == (what == 0) && yes(*d.state, u"bEnableDeathCamera") == (what == 0) && yes(*d.state, u"bEnableAnimation") == (what != 2) && lies_free(d.p()) == (what == 2) && shows(d, kFrontLeft) == (what != 2), "a kind of damage says what may be seen of it");
            }
            damage(nullptr, false);
            {
                Dying d = dying(), lies = dying(), out = dying();
                dies(d, false);
                Expect(lies_free(d.p()) && !springs(d.p()) && Near(real(*d.state, u"CameraBlendTime"), 0.5f) && status(*d.action) == ActionStatus::New, "without a blow they just fall down");
                FallAsDoll(machine, lies.p().state, *lies.p().person), DriveJoints(machine, lies.p().state, *lies.p().mesh, true), dies(lies);
                Expect(lies_free(lies.p()) && !springs(lies.p()) && !shows(lies, kFrontLeft), "who lies as a doll goes on");
                yes(*out.state, u"bTerminateMachine") = true, in(*out.p().body, u"m_ActiveState") = out.state;
                EnterState(machine, out.p().state, *out.state);
                Expect(yes(*out.p().mesh, u"bTerminationRequested") && !yes(*out.p().mesh, u"bActivateTerminalState") && yes(*out.p().mesh, u"bStopAnimateWhenTerminated") && held_fast(out.p()), "a death may first end all states");
                ScriptObject& more_of = make(u"SHGame.PawnActionMove");
                Expect(Persons::DeathTakes(machine, out.p().state, *out.state, &more_of) && status(more_of) == ActionStatus::Failed && fails([&] { Persons::DeathTakes(machine, out.p().state, *out.state, nullptr); }, "asked to do nothing") && AllForbid(machine, *out.p().mesh) == 0, "the dead do nothing");
            }
            for (const auto& [cls, forbids] : { std::pair{ u"SHGame.AnimStateDamage", 16 }, std::pair{ u"SHGame.AnimStateStand", 0 } })
            {
                Dying d = dying();
                ScriptObject& before = make(cls);
                in(*d.p().body, u"m_TransitionState") = &before, in(before, u"m_AnimStageNode") = d.p().body;
                if (forbids)
                    yes(before, u"bPawnKilled") = yes(before, u"bKnockdownSequence") = true;
                dies(d);
                Expect(yes(*d.state, u"bStateDisablesAnim") == (forbids != 0) && !yes(*d.state, u"bStateDisablesRagdoll") && !yes(*d.state, u"bStateDisablesDeathCamera") && lies_free(d.p()) == (forbids != 0), "what they did before may forbid an animation");
            }
            {
                // The animations come from the weapon that killed them.
                ScriptObject &table = *machine.DefaultObject(kind(u"SHGame.WeaponSets")), &axe = set_of({ u"by an axe" }), &tool = set_of({ u"by a tool" }), &bare = set_of({ u"by hand" }), &usual = set_of({ u"by something" });
                const auto sets_of = [&](const char16_t* weapon, ScriptObject& set) { more(table, u"AnimSetTable").Get<ScriptName>(u"Weapon") = name(weapon), at(table, u"AnimSetTable", list(table, u"AnimSetTable").count - 1).Get<ScriptObject*>(u"AnimSet") = &set; };
                sets_of(u"Axe", axe), sets_of(u"Tool", tool), sets_of(u"NoWeapon", bare), sets_of(u"DefaultWeapon", usual);
                const auto by = [&](const char16_t* weapon, bool person, const char16_t* flag = nullptr) {
                    Dying d = dying();
                    Person& p = d.p();
                    ScriptObject &killer = make(u"SHGame.SHPlayerPawn"), &held = *(in(killer, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"));
                    named(held, u"ActualWeaponName") = name(weapon), about(*d.action).Get<ScriptObject*>(u"m_Instigator") = person ? &killer : p.info;
                    about(*d.action).Get<ScriptObject*>(u"m_DamageType") = damage(flag, true), in(*p.mesh, u"WeaponAnimSetsDeathClass") = kind(u"SHGame.WeaponSets");
                    ResizeArray(ElementOf(machine, *p.mesh, u"AnimSets"), list(*p.mesh, u"AnimSets"), 0), put(*p.mesh, u"AnimSets", &own_set), dies(d);
                    return sets(*p.mesh);
                };
                Expect(by(u"Axe", true) == Sets{ &own_set, &tool, &axe } && by(u"Pipe", true) == Sets{ &own_set, &usual } && by(u"", true) == Sets{ &own_set, &bare } && by(u"Axe", false) == Sets{ &own_set, &bare }, "a death has animations for the weapon");
                Expect(by(u"Axe", true, u"UseRagdoll") == Sets{ &own_set, &tool, &axe } && by(u"Axe", false, u"UseRagdoll") == Sets{ &own_set }, "also with a doll, if somebody holds it");
                damage(nullptr, false), ResizeArray(ElementOf(machine, table, u"AnimSetTable"), list(table, u"AnimSetTable"), 5);
            }
        }

        void Watched()
        {
            const auto watched = [&](bool by_player, bool has_mode, bool may) {
                Dying d = dying();
                Person& p = d.p();
                ScriptObject &mind = make(u"SHGame.SHPlayerController"), &camera = make(u"SHGame.SHPlayerCamera"), &usual = make(u"SHGame.CameraModeMove"), &death = make(u"SHGame.CameraModeDeath");
                if (by_player)
                    in(*p.person, u"Controller") = &mind;
                in(mind, u"PlayerCamera") = &camera, in(mind, u"Pawn") = p.person, in(camera, u"PCOwner") = &mind, in(usual, u"Class") = kind(u"SHGame.CameraModeMove"), in(death, u"Class") = kind(u"SHGame.CameraModeDeath");
                put(camera, u"CameraModes", &usual);
                if (has_mode)
                    put(camera, u"CameraModes", &death);
                for (ScriptObject* one : { &usual, &death })
                    in(*one, u"Camera") = &camera;
                in(camera, u"ActiveCameraMode") = &usual, real(death, u"BlendTime") = 0.75f, matrix(camera, u"PawnMatrix") = matrix(death, u"CameraMatrix") = place({}), named(death, u"BoneName") = name(u"Head");
                about(*d.action).Get<ScriptObject*>(u"m_DamageType") = damage(may ? nullptr : u"DisableCamera", true), dies(d);
                const float seconds = list(camera, u"CameraBlendList").count ? at(camera, u"CameraBlendList", list(camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go") : -1;
                return std::tuple{ in(camera, u"ActiveCameraMode") == &death, seconds, vector(death, u"BoneLocation") };
            };
            const auto [seen, seconds, bone] = watched(true, true, true);
            Expect(seen && Near(seconds, 0.75f) && Near(bone, { 0, 0, kFeet + kHipsUp + 50 }, 0.05f), "the player's camera looks at the head of the one who dies");
            Expect(!std::get<0>(watched(false, true, true)) && !std::get<0>(watched(true, false, true)) && !std::get<0>(watched(true, true, false)), "if there is one that may");
        }

        void Counted()
        {
            {
                // Monsters fade away.
                Dying d = dying(true), plain = dying(true);
                Person& p = d.p();
                ScriptObject &a = make(u"Engine.MaterialInstanceConstant"), &b = make(u"Engine.MaterialInstanceConstant"), &hand = make(u"Engine.SkeletalMeshComponent"), &skin = *(in(hand, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
                for (ScriptObject* one : { &a, static_cast<ScriptObject*>(nullptr) })
                    put(*p.mesh, u"Materials", one);
                for (int i = 0; i < 2; i++)
                    put(*in(*p.mesh, u"SkeletalMesh"), u"Materials", &make(u"Engine.MaterialInterface"));
                put(skin, u"Materials", &b), put(skin, u"Materials", &make(u"Engine.MaterialInterface"));
                more(*p.mesh, u"Attachments").Get<ScriptObject*>(u"Component") = &hand, more(*p.mesh, u"Attachments").Get<ScriptObject*>(u"Component") = &make(u"Engine.StaticMeshComponent"), more(*p.mesh, u"Attachments");
                yes(*p.person, u"bIsDissolvableBody") = yes(*p.person, u"bUseDissolveCloud") = true, real(*p.person, u"DissolveDuration") = 3, real(*p.person, u"TimeUntilDissolvingStarts") = 5, real(*p.info, u"TimeSeconds") = 100;
                dies(d), dies(plain);
                ScriptObject* const effect = in(*p.person, u"DissolveEffect");
                const bool all = effect && list(*effect, u"MatList").count == 2 && reinterpret_cast<ScriptObject**>(list(*effect, u"MatList").data)[0] == &a && reinterpret_cast<ScriptObject**>(list(*effect, u"MatList").data)[1] == &b;
                Expect(all && in(*effect, u"Outer") == p.person && real(*effect, u"Duration") == 3 && real(*effect, u"StartTime") == 105 && yes(*effect, u"bShouldSpawnCloud") && !in(*plain.p().person, u"DissolveEffect"), "monsters begin to fade away, with what they hold");
            }
            {
                Dying d = dying(true);
                Person& p = d.p();
                ScriptObject &game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo")), &stats = *(in(game, u"GameStats") = &make(u"SHGame.GameStats")), &by = make(u"SHGame.SHPlayerPawn"), &hurt = make(u"SHGame.AnimStateDamage");
                in(by, u"Controller") = &make(u"SHGame.SHPlayerController");
                const auto counted = [&](const char16_t* what) { return NumberOf(machine, stats, name(what)); };
                const auto lies_dead = [&](uint8_t weapon, ScriptObject* who) {
                    about(*d.action).Get<uint8_t>(u"m_WpnCharacter") = weapon, about(*d.action).Get<ScriptObject*>(u"m_Instigator") = who, about(*d.action).Get<int32_t>(u"m_Damage") = 9;
                    yes(*p.person, u"m_CountIntoStatistics") = true, yes(hurt, u"bPawnKilled") = false, ResizeArray(ElementOf(machine, *p.person, u"m_NewActions"), list(*p.person, u"m_NewActions"), 0);
                    Persons::DieLying(machine, p.state, hurt, *p.person, d.action);
                };
                lies_dead(2, &by);
                ScriptObject* const last = list(*p.person, u"m_NewActions").count == 1 ? reinterpret_cast<ScriptObject**>(list(*p.person, u"m_NewActions").data)[0] : nullptr;
                Expect(last && last != d.action && in(*last, u"Outer") == p.person && yes(*last, u"bKill") && !yes(*d.action, u"bKill") && about(*last).Get<int32_t>(u"m_Damage") == 9 && about(*last).Get<ScriptObject*>(u"m_Instigator") == &by && about(*last).Get<bool>(u"m_WithoutParticleEffect") &&
                           yes(hurt, u"bPawnKilled") && !yes(*p.person, u"m_CountIntoStatistics"),
                       "who cannot lie down there dies of the same blow");
                Persons::DieLying(machine, p.state, hurt, *p.person, d.action);
                Expect(list(*p.person, u"m_NewActions").count == 1 && counted(u"enemy.instantlykilled.firearm.SHPawn") == 1, "once");
                lies_dead(2, &by), lies_dead(1, &by), lies_dead(1, p.person), lies_dead(1, nullptr);
                Expect(counted(u"enemy.instantlykilled.firearm.SHPawn") == 1 && counted(u"enemy.instantlykilled.melee.SHPawn") == 1, "whom the player kills is counted once for each kind of weapon");
                yes(hurt, u"bPawnKilled") = false, Persons::DieLying(machine, p.state, hurt, *p.person, nullptr);
                Expect(yes(hurt, u"bPawnKilled") && list(*p.person, u"m_NewActions").count == 2, "also without a blow");
                CountPerson(machine, p.state, *p.person, u"a.*.b.*", 3, -1);
                const bool uncounted = counted(u"a.SHPawn.b.SHPawn") == 0;
                yes(*p.person, u"m_CountIntoStatistics") = true;
                for (int i = 0; i < 3; i++)
                    CountPerson(machine, p.state, *p.person, u"a.*.b.*", 3, -1), CountPerson(machine, p.state, *p.person, u"twice", 1, 2), CountPerson(machine, p.state, *p.person, u"always", 1, 0);
                Expect(uncounted && counted(u"a.SHPawn.b.SHPawn") == 9 && counted(u"twice") == 2 && counted(u"always") == 3, "how often is up to who counts");
            }
        }

        void Run()
        {
            Falling(), InAnimations(), Thrown(), Watched(), Counted();
        }
    };
}

int main() { return RunTest<Dolls>(); }

// Characters who use something in the level, with people made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "character_states_people.h"

#include <tuple>

#include "animation_poses.h"
#include "sequences.h"
#include "teleport.h"

namespace
{
    struct Points : People
    {
        using People::People;

        enum Child
        {
            kMain1, kMain2, kIdle1, kIdle2, kBlend1, kBlend2, kRate1, kRate2, kFail1, kFail2, kSuccess1, kSuccess2, kRight,
        };
        static constexpr const char16_t* kCalled[] = { u"MainAnim1", u"MainAnim2", u"IdleAnim1", u"IdleAnim2", u"ProgressBlend1", u"ProgressBlend2", u"ProgressRate1", u"ProgressRate2", u"ProgressIdleFail1", u"ProgressIdleFail2", u"ProgressIdleSuccess1", u"ProgressIdleSuccess2", u"RightHand" };

        // Those animations on a stage. Two of them are really two each, of which one or the other counts.
        auto points_on(Person& p, ScriptObject& stage)
        {
            Branch b = grow(p, stage, u"ActionPoint", {});
            for (const char16_t* one : kCalled)
            {
                ScriptObject* play = &animation(p, 1);
                if (std::u16string_view(one).starts_with(u"ProgressBlend"))
                {
                    ScriptObject& both = node(p, u"Engine.AnimNodeBlend");
                    below(both, *play), below(both, animation(p, 1)), play = &both;
                    real(both, u"Child2Weight") = real(both, u"Child2WeightTarget") = 0.5f, real(both, u"BlendTimeToGo") = 9;
                }
                b.plays.push_back(play), below(*b.node, *play, one), more(*b.node, u"SubTreeInfos").Get<bool>(u"bClearSeqWhenNotUsed") = true;
            }
            return b;
        }
        auto of_blend(const Branch& b, int32_t which, int32_t child) -> ScriptObject& { return *at(*b.plays[size_t(which)], u"Children", child).Get<ScriptObject*>(u"Anim"); }

        struct User
        {
            Actor a;
            Branch points, hands;
            ScriptObject *state = nullptr, *action = nullptr, *use = nullptr;
            Person& p() const { return *a.p; }
        };
        auto user()
        {
            User u{ able(u"SHGame.AnimStateActionPoint", u"SHGame.PawnActionActionPointUse"), {}, {} };
            Person& p = u.p();
            u.state = u.a.body, u.points = points_on(p, *p.body), u.hands = points_on(p, *p.arms);
            for (const auto& [field, called] : { std::pair{ u"MoveTreeName", u"Move" }, std::pair{ u"MoveLinkName", u"Move" }, std::pair{ u"StandTreeName", u"Stand" }, std::pair{ u"TurnLinkName", u"Turn" } })
                named(*u.state, field) = name(called);
            real(*u.state, u"MinDistToWalkWhenStanding") = 50, real(*u.state, u"MinDistToWalkWhenMoving") = 10, real(*u.state, u"MinAngleToTurnWhenStanding") = 85, real(*u.state, u"MinAngleToTurnWhenMoving") = 20;
            u.action = &make(u"SHGame.PawnActionActionPointUse"), u.use = in(*u.action, u"m_Desc") = &make(u"SHGame.SHInteraction"), in(*u.use, u"m_Instigator") = p.person;
            named(*u.action, u"AnimName") = name(u"exact"), named(*u.action, u"CustomIdle") = name(u"usual"), put(*u.action, u"m_AnimSets", &axe_set);
            vector(*u.action, u"m_StartPos") = { 100, 0, 2.19f }, vector(*u.action, u"m_StartDir") = { 1, 0, 0 };
            real(*u.action, u"AnimationBlendTime") = 0.3f, real(*u.action, u"AnimationIdleBlendTime") = 0.4f, real(*u.action, u"NewPawnCylinderRadius") = 10, real(*u.action, u"StartAnimRate") = 0.5f, real(*u.action, u"ApproachSpeed") = 100;
            vector(*p.mesh, u"Scale3D") = { 1, 1, 1 }, real(*p.mesh, u"Scale") = 1, yes(*p.mesh, u"bIsLooking") = yes(*p.mesh, u"bIsLeftHandIK") = true, byte(*p.mesh, u"RootMotionMode") = 9;
            return u;
        }
        auto at_once()
        {
            User u = user();
            yes(*u.action, u"InstantTeleportOnEntryPosition") = true;
            return u;
        }
        auto begins(User& u) { return ask(u.p(), *u.action); }
        auto begins(User&& u) { return ask(u.p(), *u.action); }
        auto over(User& u) -> bool& { return yes(*u.state, u"bTransitionFinished"); }
        auto place(User& u) -> Vector& { return vector(*u.p().person, u"Location"); }
        auto turn_of(User& u) { return Inside(machine, *u.state, u"APTurnInfo"); }
        auto turns(User& u) -> uint8_t& { return turn_of(u).Get<uint8_t>(u"TurnState"); }
        auto passes(User& u, float seconds) { Persons::TickActionPoint(machine, u.p().state, *u.state, seconds); }
        auto hears(User& u, ScriptObject& branch, ScriptObject& node) { Persons::ActionPointHearsOfEnd(machine, u.p().state, *u.state, *u.p().body, branch, node); }
        auto takes(User& u, ScriptObject& action)
        {
            count(action, u"m_Status") = 0;
            return Persons::ActionPointTakes(machine, u.p().state, *u.state, &action);
        }
        auto shows(User& u, int32_t which, float seconds) { return plays(*u.p().body, u.points, which, seconds); }
        auto unset(ScriptObject& node) { return named(node, u"AnimSeqName") == ScriptName{}; }
        auto called(ScriptObject& node, const char16_t* what) { return named(node, u"AnimSeqName") == name(what) && in(node, u"AnimSeq"); }
        auto radius(User& u) -> float& { return real(*in(*u.p().person, u"CylinderComponent"), u"CollisionRadius"); }
        auto solid(User& u) { return int(yes(*u.p().person, u"bBlockActors")) + 2 * int(yes(*u.p().person, u"bCollideActors")) + 4 * int(yes(*u.p().person, u"bCollideWorld")); }
        auto roots(User& u) { return byte(*u.p().mesh, u"RootMotionMode") * 100 + byte(*u.p().mesh, u"PreviousRMM") * 10 + byte(*u.p().mesh, u"RootMotionRotationMode"); }
        auto items(User& u) { return grow(u.p(), *u.p().arms, u"Items_ADD", { u"Items" }); }

        // ---- Using ----

        void Using()
        {
            {
                User u = at_once();
                Person& p = u.p();
                ScriptObject &hand = control(p, u"Engine.SkelControlBase", u"LeftHandIK", u"root"), &other = control(p, u"Engine.SkelControlBase", u"Else", u"root");
                real(hand, u"StrengthTarget") = real(other, u"StrengthTarget") = real(hand, u"ControlStrength") = real(other, u"ControlStrength") = 1;
                Inside(machine, *p.mesh, u"RootMotionDelta").Get<Vector>(u"Translation") = { 1, 2, 3 };
                vector(*u.action, u"m_StartDir") = { 0, 1, 0 }, real(*p.mesh, u"MeshZLocation") = real(*p.mesh, u"TargetMeshZLocation") = 999, yes(*p.mesh, u"bTranslateMesh") = true, vector(*u.a.body, u"MoveDelta") = { 4, 4, 4 }, real(*u.a.body, u"AnimRate") = 4;
                Expect(begins(u) == ActionStatus::Busy && on_way(*p.body) == u.state && !over(u) && Near(place(u), { 100, 0, 42.19f }) && yaw(p) == 16384, "who uses something may be there at once");
                Expect(count(*u.state, u"ActiveLinkId") == 1 && shows(u, kMain2, 0.3f) && called(*u.points.plays[kMain2], u"exact") && !yes(*u.points.plays[kMain2], u"bLooping") && called(*u.points.plays[kIdle2], u"usual") && yes(*u.points.plays[kIdle2], u"bLooping") && unset(*u.points.plays[kMain1]) &&
                           real(*u.points.plays[kMain2], u"Rate") == 1,
                       "an animation shows it, and the next one is ready");
                bool kept = true;
                for (int32_t i = 0; i < 13; i++)
                    kept &= !at(*u.points.node, u"SubTreeInfos", i).Get<bool>(u"bClearSeqWhenNotUsed");
                Expect(kept && list(*u.state, u"AnimSets").count == 1 && radius(u) == 10 && real(*u.state, u"PreviousCylinderRadius") == 20 && Inside(machine, *in(*p.person, u"CylinderComponent"), u"Bounds").Get<Vector>(u"BoxExtent") == Vector{ 10, 10, 40 }, "with animations that it brings, and narrower");
                Expect(solid(u) == 7 && byte(*p.person, u"Physics") == 1 && byte(*u.state, u"PawnPhysics") == 1 && roots(u) == 331 && Inside(machine, *p.mesh, u"RootMotionDelta").Get<Vector>(u"Translation") == Vector{}, "the animations move the person");
                Expect(!yes(*p.mesh, u"bIsLooking") && !yes(*p.mesh, u"bIsLeftHandIK") && real(hand, u"StrengthTarget") == 0 && real(other, u"StrengthTarget") == 1 && Near(vector(*u.state, u"SafeLocation"), { 0, 0, 42.19f }) && !yes(*u.state, u"bDisableRootMotion") && !yes(*u.state, u"bSlideToTarget"), "eyes and hands are free for it");
                Expect(Near(real(*p.mesh, u"MeshZLocation"), place(u).z - 40) && real(*p.mesh, u"TargetMeshZLocation") == real(*p.mesh, u"MeshZLocation") && vector(*u.state, u"MoveDelta") == Vector{} && real(*u.state, u"AnimRate") == 1, "and the mesh is where it belongs");
                ends(p, *p.body, u.points, kMain2);
                Expect(byte(*u.state, u"InternalState") == 1 && !over(u) && status(*u.action) == ActionStatus::Busy, "its end is noted");
                passes(u, 0.1f);
                Expect(byte(*u.state, u"InternalState") == 0 && !over(u) && status(*u.action) == ActionStatus::Done && shows(u, kIdle2, 0.4f), "then they wait");
                passes(u, 0.1f);
                Expect(!over(u) && shows(u, kIdle2, 0.4f), "until something else comes");
                ScriptObject& next = make(u"SHGame.PawnActionActionPointUse");
                in(next, u"m_Desc") = u.use, named(next, u"AnimName") = name(u"plain"), put(next, u"m_AnimSets", &plain_set), yes(next, u"InstantTeleportOnEntryPosition") = true, vector(next, u"m_StartPos") = { 100, 0, 2.19f }, vector(next, u"m_StartDir") = { 1, 0, 0 };
                Expect(ask(p, next) == ActionStatus::Busy && in(*p.body, u"m_ActiveAction") == &next && list(*u.state, u"AnimSets").count == 2 && count(*u.state, u"ActiveLinkId") == 0 && shows(u, kMain1, 0) && called(*u.points.plays[kMain1], u"plain") && unset(*u.points.plays[kIdle1]) && !over(u), "such as a second one, in the other place for it");
                ends(p, *p.body, u.points, kMain1), passes(u, 0.1f);
                Expect(over(u) && status(next) == ActionStatus::Done, "without a way to wait it is over");
                tick(p);
                Expect(now(p) == p.rest && radius(u) == 20 && roots(u) == 230 && solid(u) == 7 && !list(*u.state, u"AnimSets").count && !in(*u.points.plays[kMain1], u"AnimSeq") && !in(*u.points.plays[kMain2], u"AnimSeq") && !in(*u.points.plays[kIdle2], u"AnimSeq"), "and all is as before");
            }
            {
                // What the action says
                User u = at_once();
                const Branch add = items(u);
                PlayOnBranch(machine, u.p().state, *add.node, 0, 0.1f, true, true, false);
                yes(*u.action, u"DisableActorCollision") = yes(*u.action, u"DisableWorldCollision") = yes(*u.action, u"SnapToTerrain") = yes(*u.action, u"bActivateRightHandAnim") = yes(*u.action, u"bDoNotFinish") = true;
                real(*u.action, u"NewPawnCylinderRadius") = 0, real(*u.action, u"AnimationBlendTime") = 0, real(*u.action, u"AnimationIdleBlendTime") = 0, vector(*u.action, u"m_StartPos").z = 30;
                begins(u);
                Expect(solid(u) == 2 && byte(*u.p().person, u"Physics") == 0 && roots(u) == 1 && radius(u) == 1 && Near(place(u).z, 42.15f, 0.2f), "through everything, but on the ground");
                Expect(count(*u.hands.node, u"ActiveChildIndex") == kRight && yes(*u.hands.plays[kRight], u"bPlaying") && shows(u, kMain2, 0) && real(*u.p().arms, u"FadeOutTime") == 0, "the right hand does something of its own");
                Expect(Persons::ActionPointForbids(machine, *u.state) == 5697, "nothing else is done meanwhile");
                hears(u, *u.points.node, *u.points.plays[kMain2]), passes(u, 0.1f);
                Expect(shows(u, kIdle2, 0.1f), "a tenth of a second is usual");
                over(u) = true;
                Expect(Persons::ActionPointForbids(machine, *u.state) == 4161 && (byte(*u.p().person, u"Physics") = 1, Persons::ActionPointForbids(machine, *u.state)) == 4160, "less when it is over");
                byte(*u.p().person, u"Physics") = 0, tick(u.p());
                Expect(now(u.p()) == u.p().rest && solid(u) == 7 && byte(*u.p().person, u"Physics") == 1 && plays(*u.p().arms, add, 0, 0), "they stand on the ground again, with what they hold");
            }
            {
                User only = at_once(), none = at_once(), stays = at_once();
                named(*only.action, u"AnimName") = {}, begins(only);
                Expect(shows(only, kIdle2, 0.3f) && status(*only.action) == ActionStatus::Done && over(only) && !yes(*only.state, u"bDisableRootMotion") && roots(only) == 230 && yes(*only.p().mesh, u"bIsLooking"), "waiting alone is over at once");
                named(*none.action, u"AnimName") = named(*none.action, u"CustomIdle") = {}, begins(none);
                Expect(status(*none.action) == ActionStatus::Done && over(none) && yes(*none.state, u"bDisableRootMotion") && count(*none.state, u"ActiveLinkId") == 0 && Near(place(none), { 100, 0, 42.19f }), "so is only being there");
                named(*stays.action, u"AnimName") = {}, yes(*stays.action, u"bDoNotFinish") = true, begins(stays);
                Expect(status(*stays.action) == ActionStatus::Done && !over(stays), "if it is not said otherwise");
                User main = at_once();
                named(*main.action, u"CustomIdle") = {}, yes(*main.action, u"bDoNotFinish") = true, begins(main), hears(main, *main.points.node, *main.points.plays[kMain1]), passes(main, 0.1f);
                Expect(!over(main) && status(*main.action) == ActionStatus::Done, "and so is an animation without a way to wait");
                User lost = at_once();
                begins(lost), byte(*lost.state, u"InternalState") = 1, in(*lost.p().body, u"m_ActiveAction") = nullptr, passes(lost, 0.1f);
                Expect(over(lost) && byte(*lost.state, u"InternalState") == 0, "nothing goes on without an action");
                User bare = at_once();
                named(*bare.points.node, u"NodeName") = name(u"Way"), begins(bare);
                Expect(over(bare) && !shows(bare, kMain2, 0.3f), "or without the animations");
                User again = at_once();
                begins(again), yes(*again.state, u"bEnableInputCheck") = true, wish(again.p()) = { 0.005f, 0, 0 }, passes(again, 0.1f);
                const bool still = !over(again);
                wish(again.p()) = { 0, 0.02f, 0 }, passes(again, 0.1f);
                Expect(still && over(again), "a player may walk away, if that is allowed");
            }
        }

        // ---- The way there ----

        void Ways()
        {
            {
                User u = user();
                begins(u);
                Person& p = u.p();
                Expect(yes(*u.state, u"bWalkToTarget") && turns(u) == 0 && Near(real(*u.state, u"MoveTime2Go"), 1) && !over(u) && Near(vector(*u.state, u"EndPos"), { 100, 0, 42.19f }) && vector(*u.state, u"EndDir") == Vector{ 1, 0, 0 } && !shows(u, kMain2, 0.3f) && Near(place(u), { 0, 0, 42.19f }), "it is a second away");
                yaw(p) = 1000;
                passes(u, 0.2f);
                const float part = at(*p.moves, u"Children", 0).Get<float>(u"Weight");
                Expect(plays(*p.body, Branch{ p.moves, { p.step } }, 0, 0.2f) && Near(real(*u.state, u"MoveTime2Go"), 1 - 0.2f * part) && Near(vector(*u.state, u"MoveDelta"), { 20 * part, 0, 0 }) && !yes(*p.person, u"bNormalizedMoveVelocity") && (part == 0 || Near(wish(p), { 100, 0, 0 }, 0.01f)), "a step");
                at(*p.moves, u"Children", 0).Get<float>(u"Weight") = 0.5f, real(*u.state, u"MoveTime2Go") = 1, passes(u, 0.4f);
                Expect(Near(real(*u.state, u"MoveTime2Go"), 0.8f) && Near(vector(*u.state, u"MoveDelta"), { 20, 0, 0 }) && Near(wish(p), { 100, 0, 0 }, 0.01f) && yaw(p) < 1000 && yaw(p) > 0, "and one that is half begun, and they look there more and more");
                Pose pose;
                pose.root = { { 1, 0, 0, 0 }, { 9, 9, 9 }, 3 };
                Matrix& mesh = Field<Matrix>(machine, *p.mesh, u"LocalToWorld");
                mesh = {}, mesh.m[0][1] = -1, mesh.m[1][0] = 1, mesh.m[2][2] = 1, mesh.m[3][3] = 1;
                Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                Expect(pose.moves_root && pose.root.turn.w == 1 && pose.root.turn.x == 0 && Near(pose.root.place, { 0, 20, 0 }) && pose.root.scale == 3 && yes(*u.state, u"bWalkToTarget"), "the pose moves them that far, as the mesh sees it");
                vector(*u.state, u"MoveDelta") = { 1, 2, 3 }, mesh = {}, mesh.m[0][0] = 2, mesh.m[0][1] = 3, mesh.m[0][2] = 5, mesh.m[1][0] = 7, mesh.m[1][1] = 11, mesh.m[1][2] = 13, mesh.m[2][0] = 17, mesh.m[2][1] = 19, mesh.m[2][2] = 23;
                Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                Expect(Near(pose.root.place, { 23, 68, 124 }), "in all three directions");
                passes(u, 9);
                Expect(real(*u.state, u"MoveTime2Go") < 0 && Near(vector(*u.state, u"MoveDelta"), { 100, 0, 0 }) && yaw(p) == 0, "the last step takes them there");
                Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                Expect(!yes(*u.state, u"bWalkToTarget") && shows(u, kMain2, 0.3f) && !over(u), "and there it begins");
                pose.root.place = { 7, 7, 7 }, Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                const bool untouched = pose.root.place.x == 7;
                yes(*u.state, u"bDisableRootMotion") = true, pose.moves_root = false, Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                const bool none = pose.root.place.x == 7;
                pose.moves_root = true, Persons::PoseOfActionPoint(machine, p.state, *u.state, pose);
                Expect(untouched && none && pose.root.place == Vector{} && pose.root.scale == 1, "the animation moves them from now on, or nothing does");
            }
            {
                User u = user(); // behind them
                vector(*u.action, u"m_StartPos").x = -100;
                begins(u);
                const uint8_t first = turns(u);
                Expect((first == 2 || first == 4) && yes(*u.state, u"bWalkToTarget") && (Field<Rotator>(machine, *u.state, u"SlideDeltaRotation") == Rotator{}) && std::abs(turn_of(u).Get<Rotator>(u"TargetRotation").yaw) == 32768, "they turn there first");
                Pose pose;
                pose.root.place = { 5, 5, 5 }, Persons::PoseOfActionPoint(machine, u.p().state, *u.state, pose);
                Expect(pose.root.place.x == 5 && !pose.moves_root, "and do not go yet");
                const float before = real(*u.state, u"MoveTime2Go");
                hears(u, *u.p().stands, *u.p().turns[first]);
                Expect(turns(u) == 0 && yes(*u.state, u"bWalkToTarget") && before == real(*u.state, u"MoveTime2Go"), "then they walk");
                yaw(u.p()) = 32768, vector(*u.state, u"EndDir") = { 1, 0, 0 }, real(*u.state, u"MoveTime2Go") = 0;
                Persons::PoseOfActionPoint(machine, u.p().state, *u.state, pose);
                Expect(!yes(*u.state, u"bWalkToTarget") && turns(u) != 0 && !shows(u, kMain2, 0.3f), "and turn again at the end");
                hears(u, *u.p().stands, *u.p().turns[turns(u)]);
                Expect(turns(u) == 0 && shows(u, kMain2, 0.3f) && !over(u), "before it begins");
            }
            {
                User u = user(); // near by, but to the side
                vector(*u.action, u"m_StartPos") = { 20, 0, 2.19f }, vector(*u.action, u"m_StartDir") = { 0, 2, 1 };
                begins(u);
                Expect(!yes(*u.state, u"bWalkToTarget") && yes(*u.state, u"bSlideToTarget") && turns(u) != 0 && real(*u.state, u"MoveTime2Go") == turn_of(u).Get<float>(u"TurnTime2Go") && Near(vector(*u.state, u"EndDir"), { 0, 1, 0 }) && turn_of(u).Get<Rotator>(u"TargetRotation").yaw == 16384, "near by it is enough to turn");
                real(*u.state, u"MoveTime2Go") = 0.4f, turn_of(u).Get<float>(u"TurnTime2Go") = 5;
                passes(u, 0.1f);
                Expect(Near(place(u), { 5, 0, 42.19f }) && Near(real(*u.state, u"MoveTime2Go"), 0.3f) && yes(*u.state, u"bSlideToTarget"), "on the way they come closer");
                passes(u, 0.5f);
                Expect(Near(place(u), { 20, 0, 42.19f }) && !yes(*u.state, u"bSlideToTarget"), "until they are there");
                place(u).x = 7, passes(u, 0.1f);
                Expect(place(u).x == 7, "and no further");
                turns(u) = 5, yes(*u.state, u"bSlideToTarget") = true, turn_of(u).Get<float>(u"TurnTime2Go") = 5, passes(u, 0.1f);
                Expect(place(u).x == 7, "one who only slides around stays");
                turn_of(u).Get<float>(u"TurnTime2Go") = 0.05f, passes(u, 0.1f);
                Expect(turns(u) == 0 && shows(u, kMain2, 0.3f), "the end of that is the beginning too");
            }
            {
                User moving = user(), faces = user(), far_off = user(), blind = user(), slow = user();
                for (User* u : { &moving, &faces })
                    PlayOnBranch(machine, u->p().state, *u->p().moves, 0, 0, true, true, false);
                vector(*moving.action, u"m_StartPos").x = 20, begins(moving);
                vector(*faces.action, u"m_StartPos").x = 4, vector(*faces.action, u"m_StartDir") = { 0.6f, 0.8f, 0 }, begins(faces);
                Expect(yes(*moving.state, u"bWalkToTarget") && turns(faces) != 0, "who walks already goes on for less, and turns for less");
                vector(*far_off.action, u"m_StartPos").x = 20, vector(*far_off.action, u"m_StartDir") = { 0.6f, 0.8f, 0 }, begins(far_off);
                Expect(!yes(*far_off.state, u"bWalkToTarget") && turns(far_off) == 0 && yes(*far_off.state, u"bSlideToTarget") && shows(far_off, kMain2, 0.3f), "who stands does neither");
                named(*blind.state, u"StandTreeName") = name(u"none"), begins(blind);
                real(*slow.action, u"ApproachSpeed") = 0, begins(slow);
                Expect(!yes(*blind.state, u"bWalkToTarget") && shows(blind, kMain2, 0.3f) && !yes(*slow.state, u"bWalkToTarget") && shows(slow, kMain2, 0.3f), "nor one who cannot");
            }
        }

        // ---- Sliding ----

        void Sliding()
        {
            User u = user();
            Person& p = u.p();
            vector(*u.action, u"m_StartPos") = { 20, -8, 2.19f }, vector(*u.action, u"m_StartDir") = { 0.8f, 0.6f, 0 }, Field<Rotator>(machine, *p.person, u"Rotation").pitch = 100;
            begins(u);
            const Rotator all = Field<Rotator>(machine, *u.state, u"SlideDeltaRotation");
            Expect(yes(*u.state, u"bSlideToTarget") && Near(vector(*u.state, u"SlideDeltaLocation"), { 20, -8, 0 }) && all.pitch == -100 && all.yaw > 6600 && all.yaw < 6800 && real(*u.state, u"AnimRate") == 0.5f && Near(real(*u.state, u"MoveTime2Go"), 0.3f), "it begins while they slide there");
            real(*u.state, u"MoveTime2Go") = 0.4f, passes(u, 0.1f);
            Expect(Near(place(u), { 5, -2, 42.19f }) && yaw(p) == int32_t(float(all.yaw) * 0.25f) && Field<Rotator>(machine, *u.state, u"SlideDeltaRotation").yaw == all.yaw - yaw(p) && Near(real(*u.state, u"AnimRate"), 0.625f) && Near(real(*u.points.plays[kMain2], u"Rate"), 0.625f) && Near(real(*u.state, u"MoveTime2Go"), 0.3f) && Near(vector(*u.state, u"SlideDeltaLocation"), { 15, -6, 0 }), "a quarter");
            passes(u, 0.5f);
            Expect(Near(place(u), { 20, -8, 42.19f }) && yaw(p) == all.yaw && Field<Rotator>(machine, *p.person, u"Rotation").pitch == 0 && !yes(*u.state, u"bSlideToTarget") && real(*u.state, u"AnimRate") == 1 && real(*u.points.plays[kMain2], u"Rate") == 1 && !over(u), "and the rest, then as fast as usual");

            {
                User again = at_once();
                begins(again), real(*again.points.plays[kMain1], u"Rate") = 7;
                ScriptObject& next = make(u"SHGame.PawnActionActionPointUse");
                in(next, u"m_Desc") = again.use, named(next, u"AnimName") = name(u"exact"), put(next, u"m_AnimSets", &axe_set), yes(next, u"InstantTeleportOnEntryPosition") = true;
                ask(again.p(), next);
                Expect(shows(again, kMain1, 0) && real(*again.points.plays[kMain1], u"Rate") == 1, "each animation begins as fast as usual");
            }
            for (const bool stays : { false, true })
            {
                User only = user();
                vector(*only.action, u"m_StartPos") = { 20, 0, 2.19f }, named(*only.action, u"AnimName") = {}, yes(*only.action, u"bDoNotFinish") = stays;
                begins(only);
                const bool busy = status(*only.action) == ActionStatus::Busy && !over(only);
                passes(only, 9);
                Expect(busy && status(*only.action) == ActionStatus::Done && over(only) == !stays, stays ? "or not" : "without an animation that is all");
            }
            const auto slides = [&](Vector to, int32_t yaw_of) {
                User u = user();
                named(*u.state, u"StandTreeName") = name(u"none"), vector(*u.action, u"m_StartPos") = to, yaw(u.p()) = yaw_of, begins(u);
                return yes(*u.state, u"bSlideToTarget");
            };
            Expect(!slides({ 4.9f, 4.9f, 2.19f }, 909) && slides({ 5.1f, 0, 2.19f }, 0) && slides({ 0, -5.1f, 2.19f }, 0) && slides({ 0, 0, 2.19f }, 911) && !slides({ 0, 0, 60 }, 0), "small differences do not count");
            User fast = user();
            real(*fast.action, u"AnimationBlendTime") = 0.05f, vector(*fast.action, u"m_StartPos").x = 20, begins(fast);
            Expect(Near(real(*fast.state, u"MoveTime2Go"), 0.2f), "it takes a fifth of a second at least");
        }

        // ---- Something that goes on as long as the player wants ----

        auto progress(uint8_t type)
        {
            ScriptObject& a = make(u"SHGame.PawnActionStartProgress");
            byte(a, u"AnimProgressType") = type, named(a, u"ProgressAnim0") = name(u"exact"), named(a, u"ProgressAnim1") = name(u"usual"), named(a, u"ProgressIdle0") = name(u"usual"), named(a, u"ProgressIdle1") = name(u"exact");
            return &a;
        }
        auto now_at(float part) -> ScriptObject&
        {
            ScriptObject& a = make(u"SHGame.PawnActionSetProgress");
            real(a, u"m_Progress") = part;
            return a;
        }
        void Progress()
        {
            for (const uint8_t type : { 0, 1 })
            {
                User u = at_once();
                begins(u), yes(*u.state, u"bDisableRootMotion") = true;
                ScriptObject& start = *progress(type);
                ScriptObject& both = *u.points.plays[kBlend1];
                Expect(takes(u, start) && status(*u.action) == ActionStatus::Done && in(*u.p().body, u"m_ActiveAction") == &start && status(start) == (type ? ActionStatus::Busy : ActionStatus::Done) && !yes(*u.state, u"bDisableRootMotion") && count(*u.state, u"ActiveLinkId") == 0, "something that takes a while begins");
                Expect(called(of_blend(u.points, kBlend1, 0), u"exact") && called(of_blend(u.points, kBlend1, 1), u"usual") && yes(of_blend(u.points, kBlend1, 0), u"bLooping") == !type && yes(of_blend(u.points, kBlend1, 1), u"bLooping") == !type && real(both, u"BlendTimeToGo") == 0 && real(both, u"Child2Weight") == 0 &&
                           count(*u.points.node, u"ActiveChildIndex") == kBlend1 && Near(top(*u.p().body).Get<float>(u"BlendTime"), 0.1f),
                       "between two animations");
                ScriptObject& half = now_at(0.75f);
                Expect(takes(u, half) && status(half) == ActionStatus::Done && real(both, u"Child2WeightTarget") == 0.75f && Near(real(both, u"BlendTimeToGo"), 0.05f) && real(both, u"Child2Weight") == 0, "it is so far");
                real(both, u"BlendTimeToGo") = 9, takes(u, now_at(0.75f));
                const bool same = real(both, u"BlendTimeToGo") == 9;
                takes(u, now_at(7));
                const bool most = real(both, u"Child2WeightTarget") == 1;
                takes(u, now_at(-7));
                Expect(same && most && real(both, u"Child2WeightTarget") == 0 && Near(real(both, u"BlendTimeToGo"), 0.2f), "never further than all or less than nothing");
                yes(both, u"bSkipBlendWhenNotRendered") = true, takes(u, now_at(0.5f));
                Expect(real(both, u"BlendTimeToGo") == 0 && real(both, u"Child2Weight") == 0.5f && at(both, u"Children", 0).Get<float>(u"Weight") == 0.5f && at(both, u"Children", 1).Get<float>(u"Weight") == 0.5f, "nobody sees it: at once");
                yes(*u.p().mesh, u"bRecentlyRendered") = true, takes(u, now_at(0.25f));
                Expect(real(both, u"Child2Weight") == 0.5f && Near(real(both, u"BlendTimeToGo"), 0.05f), "somebody does");
                count(start, u"m_Status") = 2, real(of_blend(u.points, kBlend1, 1), u"NodeTotalWeight") = 0.4f;
                hears(u, *u.points.node, of_blend(u.points, kBlend1, 1));
                const bool busy = status(start) == ActionStatus::Busy;
                real(of_blend(u.points, kBlend1, 1), u"NodeTotalWeight") = 0.5f;
                hears(u, *u.points.node, of_blend(u.points, kBlend1, 1));
                Expect(busy && status(start) == (type ? ActionStatus::Done : ActionStatus::Busy), type ? "its end is the end" : "it has no end");
            }
            for (const bool told : { false, true })
            {
                User u = at_once();
                begins(u);
                ScriptObject& start = *progress(2);
                ScriptObject& sequence = *Steps::At(list(axe_set, u"Sequences"), 1);
                if (told)
                {
                    const Members notice = more(sequence, u"Notifies");
                    byte(*(notice.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.AnimNotifySHInfo")), u"Info") = 20, notice.Get<float>(u"Time") = 0.5f;
                }
                takes(u, start);
                Expect(yes(*u.state, u"bEnableRateChange") == !told && status(start) == ActionStatus::Busy && called(*u.points.plays[kRate1], u"exact") && !yes(*u.points.plays[kRate1], u"bLooping") && called(*u.points.plays[kFail1], u"usual") && called(*u.points.plays[kSuccess1], u"exact") && yes(*u.points.plays[kFail1], u"bLooping") &&
                           yes(*u.points.plays[kSuccess1], u"bLooping") && shows(u, kRate1, 0.1f),
                       "or one that is played slower and faster");
                ScriptObject& half = now_at(0.25f);
                if (told)
                {
                    Expect(takes(u, half) && status(half) != ActionStatus::Done && in(*u.state, u"ActionToFinish") == &half && real(*u.points.plays[kRate1], u"Rate") == 1, "from a moment on");
                    ResizeArray(ElementOf(machine, sequence, u"Notifies"), list(sequence, u"Notifies"), 0);
                    byte(*u.state, u"InternalState") = 3, passes(u, 0.1f);
                    Expect(status(half) == ActionStatus::Done && !in(*u.state, u"ActionToFinish") && status(start) == ActionStatus::Failed && shows(u, kFail1, 0.2f) && byte(*u.state, u"InternalState") == 0, "back at the beginning it failed");
                    continue;
                }
                PlayOnBranch(machine, u.p().state, *u.points.node, kIdle1, 0, true, true, false);
                Expect(takes(u, half) && status(half) == ActionStatus::Done && real(*u.points.plays[kRate1], u"Rate") == 0.25f && shows(u, kRate1, 0.2f), "as the player does it");
                top(*u.p().body).Get<float>(u"BlendTime") = 7, takes(u, now_at(-2));
                Expect(real(*u.points.plays[kRate1], u"Rate") == -2 && shows(u, kRate1, 7), "it goes on, back too");
                real(*u.points.plays[kRate1], u"CurrentTime") = 0.1f, hears(u, *u.points.node, *u.points.plays[kRate1]);
                const uint8_t begin = byte(*u.state, u"InternalState");
                real(*u.points.plays[kRate1], u"CurrentTime") = 0.9f, hears(u, *u.points.node, *u.points.plays[kRate1]);
                Expect(begin == 3 && byte(*u.state, u"InternalState") == 2, "it may end at both ends");
                ScriptObject& other = now_at(0);
                in(*u.state, u"ActionToFinish") = &other, passes(u, 0.1f);
                Expect(status(start) == ActionStatus::Done && status(other) == ActionStatus::Done && shows(u, kSuccess1, 0.2f), "at the end it is done");
                in(*u.points.plays[kRate1], u"AnimSeq") = nullptr, in(*u.p().body, u"m_ActiveAction") = progress(2), hears(u, *u.points.node, *u.points.plays[kRate1]);
                const bool without = byte(*u.state, u"InternalState") == 2;
                ScriptObject& rest = *in(*u.p().body, u"m_ActiveAction");
                named(rest, u"ProgressIdle1") = named(rest, u"ProgressIdle0") = {}, PlayOnBranch(machine, u.p().state, *u.points.node, kMain1, 0, true, true, false), passes(u, 0.1f);
                const bool success = status(rest) == ActionStatus::Done && shows(u, kMain1, 0);
                ScriptObject& else_ = *(in(*u.p().body, u"m_ActiveAction") = &make(u"SHGame.PawnActionStand"));
                byte(*u.state, u"InternalState") = 2, passes(u, 0.1f);
                Expect(without && success && status(else_) == ActionStatus::Done && shows(u, kMain1, 0), "with nothing to show there");
            }
            {
                User u = at_once();
                begins(u);
                ScriptObject& start = *progress(3);
                takes(u, start);
                Expect(status(start) == ActionStatus::Done && called(*u.points.plays[kRate1], u"exact") && yes(*u.points.plays[kRate1], u"bLooping") && unset(*u.points.plays[kFail1]) && !yes(*u.state, u"bEnableRateChange") && shows(u, kRate1, 0.1f), "or one again and again");
                ScriptObject& half = now_at(3);
                Expect(takes(u, half) && status(half) == ActionStatus::Done && real(*u.points.plays[kRate1], u"Rate") == 3, "at any speed");
                ScriptObject &strange = *progress(4), &lone = now_at(1);
                takes(u, strange);
                const bool nothing = status(strange) == ActionStatus::Busy && count(*u.state, u"ActiveLinkId") == 0;
                count(strange, u"m_Status") = 2, in(*u.p().body, u"m_ActiveAction") = u.action;
                Expect(nothing && takes(u, lone) && status(lone) == ActionStatus::Done && real(*u.points.plays[kRate1], u"Rate") == 3, "it needs something that goes on");
                named(start, u"ProgressAnim0") = {}, PlayOnBranch(machine, u.p().state, *u.points.node, kMain1, 0, true, true, false), takes(u, start);
                Expect(!shows(u, kRate2, 0.1f) && count(*u.state, u"ActiveLinkId") == 1, "and an animation");
                named(*u.points.node, u"NodeName") = name(u"none"), count(start, u"m_Status") = 0;
                ScriptObject& last = *progress(1);
                in(*u.state, u"ActionToFinish") = &lone, count(lone, u"m_Status") = 2;
                Expect(takes(u, last) && status(last) == ActionStatus::Done && status(lone) == ActionStatus::Done && !in(*u.state, u"ActionToFinish") && count(*u.state, u"ActiveLinkId") == 1, "without a place for them nothing takes long");
            }
            {
                // What else somebody may be asked
                User u = at_once();
                begins(u);
                ScriptObject &stop = make(u"SHGame.PawnActionStopActionPointUse"), &hit = make(u"SHGame.PawnActionDamage"), &style = make(u"SHGame.PawnActionSetLocomotionStyle");
                in(style, u"Style") = kind(u"SHGame.LocomotionStyleStrafe");
                Expect(takes(u, hit) && status(hit) == ActionStatus::Done && !over(u) && takes(u, style) && status(style) == ActionStatus::Done && in(*u.p().mesh, u"LocomotionStyle") == in(style, u"Style"), "blows do nothing now");
                Expect(!takes(u, make(u"SHGame.PawnActionStand")) && !Persons::ActionPointTakes(machine, u.p().state, *u.state, nullptr), "other things have to wait");
                Expect(takes(u, stop) && status(stop) == ActionStatus::Done && over(u), "it may be stopped");
                Person& p = u.p();
                over(u) = false;
                Persons::ActionPointHearsOfEnd(machine, p.state, *u.state, *p.arms, *u.points.node, *u.points.plays[kMain1]);
                hears(u, *p.moves, *p.step), hears(u, *u.points.node, *u.points.plays[kIdle1]), hears(u, *u.points.node, *u.points.plays[kRate1]);
                Expect(byte(*u.state, u"InternalState") == 0 && !over(u), "other animations are not meant");
            }
        }

        // ---- Things that move along ----

        struct Thing
        {
            ScriptObject *actor = nullptr, *mesh = nullptr, *stage = nullptr;
            Branch points;
        };
        auto thing_with_bones(User& u, const char16_t* cls = u"SHGame.SHSkeletalMeshActor", const char16_t* mesh = u"SHGame.SHAnimSkelMeshComponent")
        {
            Person& p = u.p();
            Thing t{ &thing(p, cls, { 300, 0, 50 }, 5, 5), &make(mesh), nullptr, {} };
            ScriptObject* const own = p.mesh;
            p.mesh = t.mesh;
            in(*t.mesh, u"Owner") = t.actor, in(*t.actor, u"SkeletalMeshComponent") = t.mesh, in(*t.mesh, u"SkeletalMesh") = &shape, put(*t.mesh, u"AnimSets", &axe_set), put(*t.mesh, u"AnimSets", &own_set), put(*t.mesh, u"AnimSets", &bare_set);
            vector(*t.mesh, u"Scale3D") = { 1, 1, 1 }, real(*t.mesh, u"Scale") = 1, InsertInArray(ElementOf(machine, *t.mesh, u"AnimTickWeightsArray"), list(*t.mesh, u"AnimTickWeightsArray"), 0, 1);
            ScriptObject& tree = *(in(*t.mesh, u"Animations") = &node(p, u"OurGameAnim.CustomAnimTree"));
            t.stage = &node(p, u"OurGameAnim.AnimStageNode"), below(tree, *t.stage), t.points = points_on(p, *t.stage);
            p.mesh = own;
            return t;
        }
        void Things()
        {
            {
                User u = at_once();
                Thing one = thing_with_bones(u), two = thing_with_bones(u);
                for (ScriptObject* mesh : { one.mesh, one.mesh, static_cast<ScriptObject*>(nullptr) })
                    put(*u.action, u"OtherMeshes", mesh);
                put(*u.p().mesh, u"MeshesToTick", two.mesh), begins(u);
                const ScriptArray &with = list(*u.p().mesh, u"MeshesToTick"), &others = list(*u.state, u"OtherMeshes");
                Expect(others.count == 1 && Steps::At(others, 0) == one.mesh && with.count == 2 && Steps::At(with, 1) == one.mesh && yes(*one.mesh, u"bStopAnimate") && yes(*one.mesh, u"bTickedFromOtherMeshComp") && !yes(*two.mesh, u"bStopAnimate"), "a thing moves together with the person");
                Expect(plays(*one.stage, one.points, kMain2, 0.3f) && called(*one.points.plays[kMain2], u"exact") && called(*one.points.plays[kIdle2], u"usual"), "with the same animations of its own");
                hears(u, *u.points.node, *u.points.plays[kMain2]), passes(u, 0.1f);
                Expect(plays(*one.stage, one.points, kIdle2, 0.4f), "and waits");
                ScriptObject& start = *progress(1);
                put(start, u"OtherMeshes", two.mesh), takes(u, start);
                Expect(others.count == 1 && Steps::At(others, 0) == two.mesh && with.count == 1 && Steps::At(with, 0) == two.mesh && !yes(*one.mesh, u"bStopAnimate") && !yes(*one.mesh, u"bTickedFromOtherMeshComp") && !yes(*two.mesh, u"bStopAnimate") && called(of_blend(two.points, kBlend1, 1), u"usual"), "another thing instead");
                takes(u, now_at(0.5f));
                Expect(real(*two.points.plays[kBlend1], u"Child2WeightTarget") == 0.5f, "goes as far");
                hears(u, *u.points.node, of_blend(u.points, kBlend1, 0));
                Expect(top(*two.stage).Get<float>(u"TargetWeight") == 1, "it does not fade");
                ScriptObject& deeper = node(u.p(), u"OurGameAnim.AnimStageNode");
                reinterpret_cast<ScriptObject**>(list(*two.stage, u"ParentNodes").data)[0] = &deeper, hears(u, *u.points.node, of_blend(u.points, kBlend1, 0));
                Expect(top(*two.stage).Get<float>(u"TargetWeight") == 0 && Near(top(*two.stage).Get<float>(u"BlendTime"), 0.2f), "unless it is above another stage");
                over(u) = true, tick(u.p());
                Expect(!others.count && !with.count && !yes(*two.mesh, u"bTickedFromOtherMeshComp"), "and goes its own way again");
            }
            {
                User u = at_once();
                vector(*u.action, u"m_StartPos").x = 20, yes(*u.action, u"InstantTeleportOnEntryPosition") = false;
                Thing one = thing_with_bones(u);
                put(*u.action, u"OtherMeshes", one.mesh), begins(u), real(*u.state, u"MoveTime2Go") = 0.4f, passes(u, 0.1f);
                Expect(Near(real(*one.points.plays[kMain2], u"Rate"), 0.625f), "a thing is as slow as the person");
                Persons::TeleportActionPoint(machine, u.p().state, *u.state, true);
                Expect(!yes(*u.points.plays[kMain2], u"bPlaying") && !yes(*one.points.plays[kMain2], u"bPlaying") && yes(*u.state, u"bTeleported") && real(*u.state, u"MoveTime2Go") == 0 && vector(*u.state, u"SlideDeltaLocation") == Vector{} && Field<Rotator>(machine, *u.state, u"SlideDeltaRotation") == Rotator{}, "somebody who is elsewhere at once is there");
                yes(*u.state, u"bWalkToTarget") = true, real(*u.state, u"MoveTime2Go") = 3, vector(*u.state, u"MoveDelta") = { 1, 1, 1 }, yes(*u.points.plays[kMain2], u"bPlaying") = true;
                Persons::TeleportActionPoint(machine, u.p().state, *u.state, false);
                Expect(yes(*u.points.plays[kMain2], u"bPlaying") && real(*u.state, u"MoveTime2Go") == 0 && vector(*u.state, u"MoveDelta") == Vector{} && vector(*u.state, u"EndPos") == place(u), "and does not walk back");
            }
            {
                // Which tree a thing gets
                User u = at_once();
                Thing one = thing_with_bones(u, u"SHGame.SHSkeletalMeshActor", u"OurGameAnim.AnimSkelMeshComponent");
                ScriptObject& pattern = *in(*one.mesh, u"Animations");
                ScriptObject& before = animation(u.p(), 1, u"Engine.AnimNodeSequence");
                in(*one.mesh, u"Animations") = &before, put(*u.action, u"OtherMeshes", one.mesh);
                begins(u);
                const bool kept = in(*one.actor, u"AnimSeqNode") == &before && in(*one.mesh, u"Animations") == &before;
                User v = at_once();
                put(*v.action, u"OtherMeshes", one.mesh), in(*one.mesh, u"AnimTreeTemplate") = &pattern, begins(v);
                Expect(kept && in(*one.mesh, u"Animations") != &before && in(*one.mesh, u"Animations") && in(*one.mesh, u"Animations") != &pattern && in(*one.actor, u"AnimSeqNode") == &before, "a thing gets the tree of its pattern");
                User w = at_once(), film = at_once(), bare = at_once();
                Thing other = thing_with_bones(w);
                in(*other.mesh, u"Animations") = nullptr, in(*other.actor, u"AnimTree") = &pattern, put(*w.action, u"OtherMeshes", other.mesh);
                Expect(fails([&] { begins(w); }, "gets its tree back"), "not one from before yet");
                Thing figure = thing_with_bones(film, u"SHGame.PlayerSkeletalMeshActor");
                ScriptObject* const own = in(*figure.mesh, u"Animations");
                put(*film.action, u"OtherMeshes", figure.mesh), begins(film);
                Expect(Steps::At(list(*film.state, u"OtherMeshes"), 0) == figure.mesh && yes(*figure.mesh, u"bStopAnimate") && in(*figure.mesh, u"Animations") == own, "figures of a film move along, but with their own tree");
                takes(film, *progress(0));
                Expect(list(*film.state, u"OtherMeshes").count == 0 && !yes(*figure.mesh, u"bStopAnimate"), "and are let go again");
                Thing lost = thing_with_bones(bare);
                in(*lost.actor, u"SkeletalMeshComponent") = nullptr, put(*bare.action, u"OtherMeshes", lost.mesh);
                Expect(fails([&] { begins(bare); }, "without a mesh"), "and there has to be one");
            }
            {
                // Hanging on each other
                User u = at_once();
                Thing one = thing_with_bones(u);
                begins(u);
                const auto stands = [&](ScriptObject& mesh, float x, float y) {
                    ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 1);
                    reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data)[0] = { { 0, 0, 0, 1 }, { x, y, 0 }, 1 };
                };
                stands(*u.p().mesh, 1, 2), stands(*one.mesh, 3, 5);
                put(*u.state, u"OtherMeshes", one.mesh), named(*u.state, u"AttachmentBone") = name(u"root");
                const Vector person = place(u), there = vector(*one.actor, u"Location");
                Persons::PlaceByActionPoint(machine, u.p().state, *u.state);
                const bool free = place(u) == person && vector(*one.actor, u"Location") == there;
                byte(*u.state, u"AttachmentType") = 1, yaw(u.p()) = 16384, Field<Rotator>(machine, *one.actor, u"Rotation") = { 5, 6, 7 };
                Persons::PlaceByActionPoint(machine, u.p().state, *u.state);
                const Vector hung = vector(*one.actor, u"Location");
                Expect(free && Near(hung.x, person.x - 5, 0.01f) && Near(hung.y, person.y - 4, 0.01f) && Field<Rotator>(machine, *one.actor, u"Rotation") == Rotator{ 0, 16384, 0 } && place(u) == person, "a thing hangs on a bone");
                byte(*u.state, u"AttachmentType") = 2, vector(*one.actor, u"Location") = { 400, 0, 50 }, Field<Rotator>(machine, *one.actor, u"Rotation") = {};
                Persons::PlaceByActionPoint(machine, u.p().state, *u.state);
                Expect(Near(place(u).x, 402) && Near(place(u).y, 3) && yaw(u.p()) == 0 && vector(*one.actor, u"Location").x == 400, "or the person on one of the thing");
                const Vector at_last = place(u);
                named(*u.state, u"AttachmentBone") = name(u"none"), vector(*one.actor, u"Location").x = 9, Persons::PlaceByActionPoint(machine, u.p().state, *u.state);
                ResizeArray(ElementOf(machine, *u.state, u"OtherMeshes"), list(*u.state, u"OtherMeshes"), 0), named(*u.state, u"AttachmentBone") = name(u"root"), Persons::PlaceByActionPoint(machine, u.p().state, *u.state);
                Expect(place(u) == at_last, "not without that bone, or the thing");
            }
        }

        // ---- What the place hears ----

        void Places()
        {
            ScriptObject& graph = make(u"Engine.Sequence");
            yes(graph, u"bEnabled") = true;
            const auto event = [&](ScriptObject& place, uint8_t what, int32_t which) -> ScriptObject& {
                ScriptObject& e = make(u"SHGame.SeqEvent_ActionPoint2");
                in(e, u"ParentSequence") = &graph, yes(e, u"bEnabled") = true, Inside(machine, e, u"m_Settings").Get<uint8_t>(u"m_Event") = what, Inside(machine, e, u"m_Settings").Get<int32_t>(u"m_CompIndex") = which, more(e, u"OutputLinks"), more(e, u"OutputLinks"), put(place, u"GeneratedEvents", &e);
                return e;
            };
            struct Case
            {
                const char16_t* part;
                uint8_t kind, what;
                bool at_the_end = false;
            };
            bool all = true;
            for (const Case& c : { Case{ u"Use", 0, 4 }, Case{ u"UseItem", 1, 4 }, Case{ u"UseItem", 2, 0 }, Case{ u"CustomAction", 21, 6 }, Case{ u"CustomAction", 1, 7 }, Case{ u"HideSpot", 2, 9 }, Case{ u"HideSpot", 3, 10 }, Case{ u"HideSpot", 4, 0 }, Case{ u"Trajectory", 5, 13 },
                                   Case{ u"Trajectory", 6, 14 }, Case{ u"Trajectory", 6, 15, true }, Case{ u"Trajectory", 7, 0 }, Case{ u"Examine", 1, 0 } })
            {
                User u = at_once();
                ScriptObject &place = thing(u.p(), u"SHGame.ActionPoint2", { 500, 0, 50 }, 5, 5), &part = make(u"SHGame.ActionPoint2Component_" + std::u16string(c.part)), &data = make(u"SHGame.SHInteractionData_TrajectoryLeave");
                in(place, u"m_CurrInteraction") = u.use, in(*u.use, u"m_Target") = &place, byte(*u.use, u"m_ID") = c.kind, in(*u.use, u"m_Data") = &data, yes(data, u"m_AtTheEnd") = c.at_the_end;
                put(place, u"m_CompList", &make(u"SHGame.ActionPoint2Component_Use")), put(place, u"m_CompList", &part), count(place, u"m_ActiveCompIndex") = 1, in(part, u"m_Owner") = &place, count(part, u"m_Index") = 3;
                std::vector<std::pair<ScriptObject*, uint8_t>> events;
                for (uint8_t i = 1; i < 20; i++)
                    events.push_back({ &event(place, i, 3), i });
                ScriptObject& elsewhere = event(place, c.what, 2);
                begins(u);
                bool right = count(elsewhere, u"TriggerCount") == 0;
                for (const auto& [e, i] : events)
                    right &= count(*e, u"TriggerCount") == (i == c.what) && (i != c.what || (in(*e, u"Instigator") == u.p().person && in(*e, u"Originator") == &place));
                yes(*u.state, u"bWalkToTarget") = false, Persons::ActionPointHearsOfEnd(machine, u.p().state, *u.state, *u.p().body, *u.p().stands, *u.p().still);
                all &= right;
                if (!right)
                    std::printf("      part %d, kind %d\n", int(c.what), int(c.kind));
                if (c.kind == 4) // a place to hide tells the level where somebody is
                    for (const auto& [text, what, exit] : { std::tuple{ u"NotifyHidespotEntering", 9, 0 }, { u"NotifyHidespotEntered", 9, 2 }, { u"NotifyHidespotLeaving", 10, 0 }, { u"NotifyHidespotLeft", 10, 2 }, { u"NotifyBeingTakenOut", 11, 0 }, { u"NotifyTakenOut", 11, 2 } })
                    {
                        ScriptObject& e = *events[size_t(what) - 1].first;
                        const int32_t before = count(e, u"TriggerCount");
                        yes(e, u"bActive") = false;
                        while (list(e, u"OutputLinks").count < 3)
                            more(e, u"OutputLinks");
                        for (int32_t i = 0; i < 3; i++)
                            at(e, u"OutputLinks", i).Get<bool>(u"bHasImpulse") = false;
                        Persons::HearsWhenUsed(machine, u.p().state, &place, name(text));
                        for (int32_t i = 0; i < 3; i++)
                            all &= at(e, u"OutputLinks", i).Get<bool>(u"bHasImpulse") == (i == exit);
                        all &= count(e, u"TriggerCount") == before + 1;
                    }
                if (c.what == 4 && c.kind == 0)
                {
                    named(*u.p().stands, u"NodeName") = name(u"Stand"), turns(u) = 1, turn_of(u).Get<ScriptName>(u"TurnTreeName") = name(u"Stand"), turn_of(u).Get<ScriptName>(u"TurnLinkName") = name(u"Turn");
                    hears(u, *u.p().stands, *u.p().turns[1]);
                    Expect(count(*u.state, u"ActiveLinkId") == 0 && count(*events[3].first, u"TriggerCount") == 1, "a place hears once that somebody begins");
                }
                if (c.what == 15)
                {
                    User v = at_once();
                    v.use = in(*v.action, u"m_Desc") = u.use, in(*u.use, u"m_Data") = nullptr;
                    Expect(fails([&] { begins(v); }, "without saying where"), "who leaves a way does so somewhere");
                    in(*u.use, u"m_Data") = &data, in(part, u"m_Owner") = nullptr;
                    Expect(fails([&] { begins(at_once_with(u.use)); }, "that is nowhere"), "and from somewhere");
                    count(place, u"m_ActiveCompIndex") = 2;
                    const bool past = fails([&] { begins(at_once_with(u.use)); }, "for an action that has none");
                    count(place, u"m_ActiveCompIndex") = -1;
                    Expect(past && fails([&] { begins(at_once_with(u.use)); }, "for an action that has none"), "in one of its ways");
                    in(place, u"m_CurrInteraction") = nullptr;
                    Expect(begins(at_once_with(u.use)) == ActionStatus::Busy, "nobody is told who does not wait for it");
                }
            }
            Expect(all, "a place hears what somebody begins to do");
            User old = at_once(), door = at_once(), empty = at_once();
            ScriptObject& place = thing(old.p(), u"SHGame.ActionPoint", { 500, 0, 50 }, 5, 5);
            in(place, u"m_CurrInteraction") = old.use, in(*old.use, u"m_Target") = &place;
            Expect(begins(old) == ActionStatus::Busy, "old places without offers do nothing");
            put(place, u"m_OfferInteractions", nullptr);
            Expect(begins(at_once_with(old.use)) == ActionStatus::Busy, "nor with an empty one");
            put(place, u"m_OfferInteractions", &make(u"SHGame.OfferInteractionHidespot"));
            bool heard = true;
            for (const auto& [text, what, exit] : { std::tuple{ u"NotifyHidespotEntering", 11, 0 }, { u"NotifyHidespotEntered", 11, 1 }, { u"NotifyHidespotLeaving", 12, 0 }, { u"NotifyHidespotLeft", 12, 1 }, { u"NotifyBeingTakenOut", 13, 0 }, { u"NotifyTakenOut", 13, 1 }, { u"NotifyNothing", 0, 0 } })
            {
                std::map<int, ScriptObject*> events;
                ResizeArray(ElementOf(machine, place, u"GeneratedEvents"), list(place, u"GeneratedEvents"), 0);
                for (int i = 11; i < 14; i++)
                {
                    ScriptObject& e = *(events[i] = &make(u"SHGame.SeqEvent_ActionPoint"));
                    in(e, u"ParentSequence") = &graph, yes(e, u"bEnabled") = true, byte(e, u"m_Event") = uint8_t(i), more(e, u"OutputLinks"), more(e, u"OutputLinks"), put(place, u"GeneratedEvents", &e);
                }
                Persons::HearsWhenUsed(machine, old.p().state, &place, name(text));
                for (const auto& [i, e] : events)
                    for (int32_t k = 0; k < 2; k++)
                        heard &= at(*e, u"OutputLinks", k).Get<bool>(u"bHasImpulse") == (i == what && k == exit);
            }
            Expect(heard, "one to hide in tells the level where somebody is");
            in(*door.use, u"m_Target") = &thing(door.p(), u"SHGame.Door", { 500, 0, 50 }, 5, 5), in(*empty.action, u"m_Desc") = nullptr;
            Expect(begins(door) == ActionStatus::Busy && fails([&] { begins(empty); }, "nobody knows what"), "doors do not mind it");
        }
        User at_once_with(ScriptObject* use)
        {
            User u = at_once();
            u.use = in(*u.action, u"m_Desc") = use;
            return u;
        }

        // ---- Without what it needs ----

        void Missing()
        {
            User u = at_once();
            in(*u.p().body, u"m_ActiveAction") = nullptr, Persons::EnterActionPoint(machine, u.p().state, *u.state);
            Expect(over(u) && radius(u) == 20, "without an action nothing begins");
            in(*u.p().mesh, u"Owner") = nullptr, over(u) = false;
            passes(u, 0.1f), Persons::LeaveActionPoint(machine, u.p().state, *u.state);
            Expect(byte(*u.p().mesh, u"RootMotionMode") == 9 && !over(u), "nor with nobody");
            Persons::EnterActionPoint(machine, u.p().state, *u.state);
            Pose pose;
            yes(*u.state, u"bWalkToTarget") = true;
            Expect(over(u) && fails([&] { Persons::PoseOfActionPoint(machine, u.p().state, *u.state, pose); }, "nobody walks") && fails([&] { Persons::TeleportActionPoint(machine, u.p().state, *u.state, false); }, "nobody is somewhere"), "who does not walk");
            in(*u.state, u"m_AnimStageNode") = nullptr;
            Expect(fails([&] { Persons::ActionPointForbids(machine, *u.state); }, "without a stage"), "or on no stage");

            User v = at_once();
            begins(v), ResizeArray(ElementOf(machine, *v.points.plays[kBlend1], u"Children"), list(*v.points.plays[kBlend1], u"Children"), 1), takes(v, *progress(1));
            yes(*v.points.plays[kBlend1], u"bSkipBlendWhenNotRendered") = true;
            Expect(fails([&] { takes(v, now_at(0.6f)); }, "of which one is missing"), "two animations are two");
            in(*v.points.plays[kBlend1], u"SkelComponent") = nullptr;
            Expect(fails([&] { takes(v, now_at(0.7f)); }, "go over to others without a mesh"), "of a mesh");
            User narrow = at_once();
            in(*narrow.p().person, u"CylinderComponent") = nullptr;
            Expect(fails([&] { begins(narrow); }, "a person without a shape"), "and a person has a shape");

            // Leaving somewhere that is no place to stay
            for (const bool teleported : { false, true })
            {
                User w = at_once();
                yes(*w.action, u"DisableActorCollision") = true, begins(w);
                yes(thing(w.p(), u"Engine.Actor", { 110, 0, 20 }, 20, 10), u"bWorldGeometry") = true;
                yes(*w.state, u"bTeleported") = teleported, in(*w.p().person, u"Controller") = nullptr, yes(*w.p().person, u"bNormalizedMoveVelocity") = false;
                Persons::LeaveActionPoint(machine, w.p().state, *w.state);
                Expect((Near(place(w).x, 100) && Near(place(w).z, 42.19f)) == teleported && !yes(*w.p().person, u"bNormalizedMoveVelocity"), teleported ? "unless they were put there" : "who cannot stay there goes elsewhere");
            }
            User open = at_once();
            ScriptObject &first = *open.action, &waits = make(u"SHGame.PawnActionSetProgress");
            begins(open), count(first, u"m_Status") = count(waits, u"m_Status") = 2, in(*open.p().body, u"m_ActiveAction") = &first, in(*open.state, u"ActionToFinish") = &waits, Persons::LeaveActionPoint(machine, open.p().state, *open.state);
            Expect(status(first) == ActionStatus::Done && status(waits) == ActionStatus::Done && !in(*open.state, u"ActionToFinish"), "nothing stays unfinished");
            User back = at_once();
            begins(back), yes(*back.p().person, u"bNormalizedMoveVelocity") = false, PlayOnBranch(machine, back.p().state, *back.hands.node, kRight, 0, true, true, false);
            Persons::LeaveActionPoint(machine, back.p().state, *back.state);
            Expect(yes(*back.p().person, u"bNormalizedMoveVelocity") && Near(top(*back.p().arms).Get<float>(u"BlendTime"), 0.2f) && top(*back.p().arms).Get<float>(u"TargetWeight") == 0, "a player's wishes count again, and the hands are free");
        }

        void Run()
        {
            Using();
            Ways();
            Sliding();
            Progress();
            Things();
            Places();
            Missing();
        }
    };
}

int main() { return RunTest<Points>(); }

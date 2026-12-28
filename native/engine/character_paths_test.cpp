// Characters who go along a path of points (beams, ledges), with people made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "character_states_people.h"

#include "animation_poses.h"
#include "sequences.h"

namespace
{
    struct Paths : People
    {
        using People::People;

        enum Child
        {
            kEnter, kForward, kBackward, kIdle, kFallLeft, kFallRight, kDeath, kLeave,
        };
        enum Phase : uint8_t
        {
            kOver, kComes, kThere, kLeaves, kGoes, kWaits, kFalls, kDies,
        };

        // Somebody at {0, 0} and a path from {50, 0} ahead by 100, and then to the right by 100.
        struct Walker
        {
            Actor a;
            Branch ways;
            ScriptObject *state = nullptr, *action = nullptr, *place = nullptr, *camera = nullptr, *view = nullptr, *heart = nullptr, *pictures = nullptr;
            std::vector<ScriptObject*> points = {};
            Person& p() const { return *a.p; }
        };
        auto walker()
        {
            of_kind = u"SHGame.SHPawnCharlesBase";
            Walker w{ able(u"SHGame.AnimStateTrajectory", u"SHGame.PawnActionTrajectoryEnter"), {} };
            Person& p = w.p();
            w.state = w.a.body, w.ways = grow(p, *p.body, u"Trajectory", {});
            for (const char16_t* one : { u"Enter", u"MoveForward", u"MoveBackward", u"Idle", u"FallLeft", u"FallRight", u"Death", u"Leave" })
            {
                ScriptObject* play = &animation(p, 1);
                in(*play, u"AnimSeq") = nullptr;
                if (const std::u16string_view name = one; name.starts_with(u"Move") || name == u"Idle")
                {
                    ScriptObject& three = *(play = &node(p, u"OurGameAnim.AnimNodeBlendByBalance"));
                    for (int i = 0; i < 3; i++)
                    {
                        ScriptObject& next = animation(p, 1);
                        in(next, u"AnimSeq") = nullptr, real(next, u"Speed") = float(10 * (i + 1)), below(three, next);
                    }
                }
                w.ways.plays.push_back(play), below(*w.ways.node, *play, one), more(*w.ways.node, u"SubTreeInfos").Get<bool>(u"bClearSeqWhenNotUsed") = true;
            }
            for (const Vector& at : { Vector{ 50, 0, 2.19f }, Vector{ 150, 0, 2.19f }, Vector{ 150, 100, 2.19f } })
            {
                ScriptObject& point = make(u"SHGame.SHPathSegment");
                vector(point, u"Location") = at, Field<Rotator>(machine, point, u"Rotation") = { 0, w.points.size() == 2 ? 16384 : 0, 0 }, yes(point, u"bBalancingSegmentPart") = true, w.points.push_back(&point);
            }
            w.action = &make(u"SHGame.PawnActionTrajectoryEnter"), w.place = &make(u"SHGame.ActionPoint2_Trajectory"), yes(*w.place, u"m_XCamUse") = true;
            for (int32_t i = 0; i < 3; i++)
            {
                const Members one = camera_of(*w.place, u"m_CamSettings", i);
                one.Get<Vector>(u"m_Translation") = { float(i), 1, 2 }, one.Get<Vector>(u"m_Target") = { 3, float(i), 4 }, one.Get<float>(u"m_FOV") = 50.0f + float(i), one.Get<float>(u"m_Roll") = 5.0f + float(i);
            }
            ScriptObject& use = *(in(*w.action, u"m_Desc") = &make(u"SHGame.SHInteraction"));
            in(use, u"m_Target") = w.place;
            for (ScriptObject* point : w.points)
                put(*w.action, u"m_Path", point);
            for (const char16_t* which : { u"m_Enter", u"m_Idle", u"m_IdleLeft", u"m_IdleRight", u"m_Forward", u"m_ForwardLeft", u"m_ForwardRight", u"m_Backward", u"m_BackwardLeft", u"m_BackwardRight", u"m_FallLeft", u"m_FallRight", u"m_Death" })
                named(*w.action, which) = name(u"usual");
            named(*w.action, u"m_ForwardLeft") = named(*w.action, u"m_BackwardLeft") = named(*w.action, u"m_IdleLeft") = name(u"exact"), named(*w.action, u"m_ForwardRight") = named(*w.action, u"m_BackwardRight") = named(*w.action, u"m_IdleRight") = name(u"plain");
            put(*w.action, u"m_AnimSets", &axe_set), put(*w.action, u"m_AnimSets", &plain_set);
            vector(*w.action, u"m_StartPos") = { 45, 0, 2.19f }, vector(*w.action, u"m_StartDir") = { 1, 0, 0 };
            yes(*w.action, u"m_ShouldBalance") = yes(*w.action, u"m_CollideWithWorld") = true;
            real(*w.action, u"m_NewPawnCylinderRadius") = 10, real(*w.action, u"m_NewPawnCylinderHeight") = 30;
            real(*w.action, u"m_BalanceChangeSpeed") = 0.5f, real(*w.action, u"m_BalanceChangeMinTime") = 1, real(*w.action, u"m_BalanceChangeMaxTime") = 3, real(*w.action, u"m_FallTimeout") = 0.5f;
            real(*w.state, u"BalanceChangeMinTime") = 2, real(*w.state, u"BalanceChangeMaxTime") = 4, real(*w.state, u"FallTimeout") = 0.7f, real(*w.state, u"ExpCoef") = 2, real(*w.state, u"BalanceDeltaSpeedMinScale") = 1, real(*w.state, u"BalanceDeltaSpeedMaxScale") = 3;
            real(*w.state, u"InputMoveThreshold") = 0.2f;

            w.camera = in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"), w.view = &make(u"SHGame.CameraModeTrajectory");
            in(*w.view, u"Class") = kind(u"SHGame.CameraModeTrajectory"), in(*w.view, u"Camera") = w.camera, put(*w.camera, u"CameraModes", w.view), Field<Matrix>(machine, *w.camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, {});
            w.heart = in(*p.person, u"HeartBeatEffect") = &make(u"SHGame.HeartBeat"), w.pictures = in(*p.person, u"PostProcesses") = &make(u"SHGame.SHPlayerPostProcess");
            real(*w.heart, u"MinBalanceInterval") = 1, real(*w.heart, u"MaxBalanceInterval") = 3, real(*w.heart, u"MinBalanceVolume") = 0.2f, real(*w.heart, u"MaxBalanceVolume") = 1, real(*w.heart, u"ShockFadeOutTime") = 6;
            for (int i = 0; i < 6; i++)
                more(*w.pictures, u"PlayerPostProcesses");
            vector(*p.mesh, u"Scale3D") = { 1, 1, 1 }, real(*p.mesh, u"Scale") = 1, vector(*p.mesh, u"Translation") = { 0, 0, -40 }, yes(*p.mesh, u"bIsLooking") = true, byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"PreviousRMM") = 9;
            ScriptObject& usual = *(in(*machine.DefaultObject(kind(of_kind)), u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"));
            vector(usual, u"Translation") = { 0, 0, -40 };
            return w;
        }
        auto variable(ScriptObject& o, const char16_t* what) -> const ObjectVariable& { return *o.type->by_name.at(name(what)); }
        auto camera_of(ScriptObject& o, const char16_t* what, int32_t i) -> Members
        {
            const ObjectVariable& v = variable(o, what);
            return Members(machine, *v.structure, o.data + v.offset + size_t(i) * v.element_size);
        }
        template <class T>
        auto nth(ScriptObject& o, const char16_t* what, int32_t i) -> T&
        {
            const ObjectVariable& v = variable(o, what);
            return *reinterpret_cast<T*>(o.data + v.offset + size_t(i) * v.element_size);
        }

        auto phase(Walker& w) -> uint8_t& { return byte(*w.state, u"InternalState"); }
        auto place(Walker& w) -> Vector& { return vector(*w.p().person, u"Location"); }
        auto point(Walker& w) -> Vector& { return vector(*w.state, u"PointOnTrajectory"); }
        auto goes_from(Walker& w, const Vector& at) { point(w) = at, in(*w.state, u"Base") = nullptr; }
        auto leans(Walker& w) -> float& { return real(*w.state, u"Balance"); }
        auto passes(Walker& w, float seconds) { Persons::TickTrajectory(machine, w.p().state, *w.state, seconds); }
        auto shows(Walker& w, int32_t which, float seconds) // one, or three that are blended
        {
            ScriptObject& body = *w.p().body;
            const bool one = Steps::Is(machine, *w.ways.plays[size_t(which)], u"Engine.AnimNodeSequence");
            return at(body, u"Children", top(body).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == w.ways.node && count(*w.ways.node, u"ActiveChildIndex") == which && top(body).Get<int32_t>(u"LinkIndex") == which && Near(top(body).Get<float>(u"BlendTime"), seconds) &&
                   (!one || yes(*w.ways.plays[size_t(which)], u"bPlaying"));
        }
        auto called(ScriptObject& node, const char16_t* what) { return named(node, u"AnimSeqName") == name(what) && in(node, u"AnimSeq"); }
        auto below_of(Walker& w, int32_t which, int32_t child) -> ScriptObject& { return *at(*w.ways.plays[size_t(which)], u"Children", child).Get<ScriptObject*>(u"Anim"); }
        auto solid(Walker& w) { return int(yes(*w.p().person, u"bBlockActors")) + 2 * int(yes(*w.p().person, u"bCollideActors")) + 4 * int(yes(*w.p().person, u"bCollideWorld")); }
        auto size(Walker& w) { return std::pair{ real(*in(*w.p().person, u"CylinderComponent"), u"CollisionRadius"), real(*in(*w.p().person, u"CylinderComponent"), u"CollisionHeight") }; }
        auto weight(Walker& w, int32_t which) -> float& { return at(*w.ways.node, u"Children", which).Get<float>(u"Weight"); }
        auto takes(Walker& w, ScriptObject& action)
        {
            count(action, u"m_Status") = 0;
            return Persons::TrajectoryTakes(machine, w.p().state, *w.state, &action);
        }
        auto wishes(Walker& w, const Vector& way) { vector(*w.p().person, u"InputMove") = way; }
        auto picture(Walker& w) { return at(*w.pictures, u"PlayerPostProcesses", 5).Get<float>(u"Value"); }

        // Somebody who stands on the path, at its beginning
        auto on_path()
        {
            Walker w = walker();
            ask(w.p(), *w.action), phase(w) = kThere, passes(w, 0);
            real(*w.state, u"ForwardSpeed") = 40, real(*w.state, u"BackwardSpeed") = 20, real(*w.state, u"BalanceChangeTimer") = 100;
            return w;
        }

        void Coming()
        {
            Walker w = walker();
            Person& p = w.p();
            Expect(ask(p, *w.action) == ActionStatus::Busy && on_way(*p.body) == w.state && phase(w) == kComes && shows(w, kEnter, 0.2f), "somebody comes to a path");
            Expect(Near(place(w), { 0, 0, 32.19f }) && size(w) == std::pair{ 10.0f, 30.0f } && real(*w.state, u"PreviousCylinderHeight") == 40 && real(*w.state, u"PreviousCylinderRadius") == 20 && vector(*p.mesh, u"Translation").z == -30, "smaller than usual, but on the same feet");
            Expect(Near(vector(*w.state, u"EnterPointLocationDelta"), { 45, 0, 0 }) && real(*w.state, u"EnterPointTime2Go") == 0.3f && solid(w) == 2 && byte(*p.person, u"Physics") == 0, "there is a way to go before");
            Expect(byte(*p.mesh, u"RootMotionMode") == 0 && byte(*p.mesh, u"PreviousRMM") == 0 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking"), "where the animation leads");
            Expect(real(*w.state, u"FallDownTimer") == 0.7f && real(*w.state, u"BalanceChangeTimer") >= 2 && real(*w.state, u"BalanceChangeTimer") <= 4 && leans(w) == 0 && list(*w.state, u"AnimSets").count == 2 && point(w) == Vector{ 50, 0, 2.19f }, "all of it is prepared");
            Expect(called(*w.ways.plays[kEnter], u"usual") && called(*w.ways.plays[kFallLeft], u"usual") && called(*w.ways.plays[kFallRight], u"usual") && called(*w.ways.plays[kDeath], u"usual"), "the animations are those of the path");
            bool three = true;
            for (const int32_t which : { kForward, kBackward, kIdle })
                three &= called(below_of(w, which, 0), u"exact") && called(below_of(w, which, 1), u"usual") && called(below_of(w, which, 2), u"plain");
            Expect(three && real(*w.state, u"ForwardSpeed") == 20 && real(*w.state, u"BackwardSpeed") == 20, "of three each");
            bool kept = true;
            for (int32_t i = 0; i < 8; i++)
                kept &= !at(*w.ways.node, u"SubTreeInfos", i).Get<bool>(u"bClearSeqWhenNotUsed");
            Expect(kept && Persons::TrajectoryForbids(machine, *w.state) == 4160 + 512 + 1024, "and they stay");
            Expect(in(*w.camera, u"ActiveCameraMode") == w.view && yes(*w.camera, u"bCameraStateFrozen") && nth<Vector>(*w.view, u"CameraTranslation", 2) == Vector{ 0, 1, 2 } && nth<Vector>(*w.view, u"CameraTranslation", 0) == Vector{ 1, 1, 2 } && nth<Vector>(*w.view, u"CameraTranslation", 1) == Vector{ 2, 1, 2 }, "the camera has places of its own");
            Expect(nth<Vector>(*w.view, u"CameraTargetLocation", 0) == Vector{ 3, 1, 4 } && nth<float>(*w.view, u"CameraFOV", 2) == 50 && nth<float>(*w.view, u"CameraFOV", 1) == 52 && nth<float>(*w.view, u"CameraRoll", 0) == 6 && nth<float>(*w.view, u"CameraRoll", 1) == 7, "for each way to lean");

            Field<Rotator>(machine, *w.state, u"EnterPointRotationDelta") = { 0, 3000, 0 };
            passes(w, 0.1f);
            Expect(Near(place(w), { 13.5f, 0, 32.19f }) && std::abs(yaw(p) - 1000) <= 1 && std::abs(Field<Rotator>(machine, *w.state, u"EnterPointRotationDelta").yaw - 2000) <= 1 && Near(real(*w.state, u"EnterPointTime2Go"), 0.2f), "a part of the way");
            passes(w, 0.4f);
            Expect(Near(place(w), { 19.8f, 0, 32.19f }, 0.01f) && std::abs(yaw(p) - 3000) <= 1 && real(*w.state, u"EnterPointTime2Go") < 0, "until the time is over");
            const Vector there = place(w);
            passes(w, 0.1f);
            Expect(place(w) == there && phase(w) == kComes, "then they wait for the animation");
            Persons::TrajectoryHearsOfEnd(machine, p.state, *w.state, *p.arms, *w.ways.node, *w.ways.plays[kEnter]), Persons::TrajectoryHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *w.ways.plays[kEnter]);
            ends(p, *p.body, w.ways, kLeave);
            Expect(phase(w) == kComes, "not for others");
            ends(p, *p.body, w.ways, kEnter);
            Expect(phase(w) == kThere, "to end");
            passes(w, 0.1f);
            Expect(phase(w) == kWaits && status(*w.action) == ActionStatus::Done && Near(point(w), { 50, 0, 2.19f }) && Near(place(w).x, 50) && yaw(p) == 0 && solid(w) == 6 && shows(w, kIdle, 0.3f), "and stand on the path");

            // Not everything is asked for
            Walker other = walker();
            yes(*other.action, u"m_TeleportOnEntryPosition") = yes(*other.action, u"m_CollideWithActors") = yes(*other.action, u"m_FixRightHand") = yes(*other.action, u"m_SnapToTerrain") = true, yes(*other.action, u"m_ShouldBalance") = yes(*other.action, u"m_CollideWithWorld") = false;
            vector(*other.action, u"m_StartPos").z = 20, vector(*other.action, u"m_StartDir") = { 0, 1, 0 }, named(*other.action, u"m_Enter") = {}, real(*other.action, u"m_NewPawnCylinderHeight") = 0, real(*other.action, u"m_NewPawnCylinderRadius") = 0, yes(*other.place, u"m_XCamUse") = false;
            real(*other.state, u"ForwardSpeed") = real(*other.state, u"BackwardSpeed") = 9, named(*other.action, u"m_Forward") = {}, named(*other.action, u"m_Backward") = {};
            const Branch hands = grow(other.p(), *other.p().arms, u"ActionPoint", { u"MainAnim1", u"RightHand" }), items = grow(other.p(), *other.p().arms, u"Items_ADD", { u"Items" });
            PlayOnBranch(machine, other.p().state, *items.node, 0, 0.1f, true, true, false);
            real(*other.state, u"EnterPointTime2Go") = 9, real(*other.view, u"Balance") = 9, yes(*other.p().person, u"bCollideActors") = false;
            ask(other.p(), *other.action);
            Expect(real(*other.state, u"EnterPointTime2Go") == 0, "nothing is left of before");
            Expect(phase(other) == kThere && Near(place(other).x, 45) && Near(place(other).z, 3.34f, 0.3f) && yaw(other.p()) == 16384 && solid(other) == 3 && size(other) == std::pair{ 1.0f, 1.0f } && !in(*other.camera, u"ActiveCameraMode"), "without an animation they are there at once");
            Expect(yes(*hands.plays[1], u"bPlaying") && count(*hands.node, u"ActiveChildIndex") == 1 && called(below_of(other, kIdle, 0), u"usual") && called(below_of(other, kIdle, 2), u"usual"), "the right hand holds on, and nobody leans");
            place(other).z = 42.19f, passes(other, 0.1f), Persons::LeaveTrajectory(machine, other.p().state, *other.state);
            Expect(top(*other.p().arms).Get<float>(u"BlendTime") == 0.0f && Near(leans(other), 0), "until it is over");
            const Branch busy = hands;
            Expect(real(*other.state, u"ForwardSpeed") == 0 && real(*other.state, u"BackwardSpeed") == 0 && top(*other.p().arms).Get<float>(u"TargetWeight") == 1 && at(*other.p().arms, u"ActiveChild", 0).Get<float>(u"TargetWeight") == 0 && count(*busy.node, u"ActiveChildIndex") == 1, "and lets go");


            Walker moved = walker();
            ScriptObject& cart = thing(moved.p(), u"Engine.Actor", { 10, 0, 0 }, 5, 5);
            ask(moved.p(), *moved.action), phase(moved) = kThere, in(*moved.p().person, u"Base") = &cart, passes(moved, 0);
            Expect(in(*moved.state, u"Base") == &cart && Near(vector(*moved.state, u"BasePointOnTrajectory"), { 40, 0, 2.19f }), "a path may be on something");
            vector(cart, u"Location") = { 0, 30, 0 }, Field<Rotator>(machine, cart, u"Rotation") = { 0, 16384, 0 }, passes(moved, 0);
            Expect(Near(point(moved), { 0, 70, 2.19f }, 0.02f) && Near(vector(*moved.state, u"BasePointOnTrajectory"), { 40, 0, 2.19f }, 0.02f), "that moves");
        }

        void Going()
        {
            Walker w = on_path();
            Person& p = w.p();
            wishes(w, { 1, 0, 0 }), passes(w, 0.5f);
            Expect(Near(point(w).x, 50) && shows(w, kForward, 0.3f) && yes(below_of(w, kForward, 1), u"bPlaying"), "an animation begins first");
            weight(w, kForward) = 1, passes(w, 0.5f);
            Expect(phase(w) == kGoes && Near(point(w), { 70, 0, 2.19f }) && Near(place(w).x, 70) && Near(vector(*p.person, u"Velocity").x, 40, 0.01f) && shows(w, kForward, 0.3f), "forwards");
            weight(w, kForward) = 0.5f, passes(w, 0.5f);
            Expect(Near(point(w).x, 80), "as fast as it can be seen");
            weight(w, kForward) = 1, passes(w, 2.0f);
            Expect(Near(point(w), { 150, 10, 2.19f }, 0.01f) && Near(place(w).y, 10, 0.01f) && yaw(p) > 0 && yaw(p) < 2000, "around a corner");
            wishes(w, { 0, 1, 0 }), passes(w, 1);
            Expect(Near(point(w).y, 50, 0.01f) && std::abs(yaw(p) - 8192) < 30, "turning slowly");
            passes(w, 9);
            Expect(Near(point(w), { 150, 100, 2.19f }) && yaw(p) > 16380, "but not beyond its end");
            wishes(w, { 0, -1, 0 }), weight(w, kBackward) = 1, passes(w, 1);
            Expect(Near(point(w).y, 80, 0.01f) && shows(w, kBackward, 0.3f) && phase(w) == kGoes, "and back");
            passes(w, 5);
            Expect(Near(point(w), { 130, 0, 2.19f }, 0.01f), "around the same corner");
            wishes(w, { -1, 0, 0 }), passes(w, 50);
            Expect(Near(point(w), { 50, 0, 2.19f }), "to where it begins");
            wishes(w, { 0.1f, 0, 0 }), passes(w, 0.1f);
            Expect(phase(w) == kWaits && shows(w, kIdle, 0.3f) && Near(vector(*p.person, u"Velocity").x, 0), "a small wish is none");
            Inside(machine, *w.camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation") = { 500, 16384, 0 };
            wishes(w, { 0, -1, 0 }), passes(w, 0.5f);
            Expect(Near(point(w).x, 70, 0.05f), "forwards is where the camera looks");
            in(*p.mind, u"PlayerCamera") = nullptr, wishes(w, { 1, 0, 0 }), passes(w, 0.5f);
            Expect(Near(point(w).x, 90, 0.05f), "or the person, without one");
            real(*w.state, u"ForwardSpeed") = 0, passes(w, 0.5f);
            Expect(phase(w) == kWaits, "without a speed nobody goes ahead");
            real(*w.state, u"BackwardSpeed") = 0, wishes(w, { -1, 0, 0 }), passes(w, 0.5f);
            Expect(phase(w) == kWaits && Near(point(w).x, 90, 0.05f), "nor back");
        }

        void Leaning()
        {
            Walker w = on_path();
            Person& p = w.p();
            const auto shown = [&] { return real(*w.ways.plays[kIdle], u"Balance"); };
            leans(w) = 0.5f, real(*w.state, u"BalanceDeltaSpeed") = 0.2f, real(*w.state, u"FallDownTimer") = 0.1f, passes(w, 0.5f);
            Expect(Near(leans(w), 0.6f) && Near(shown(), 0.36f) && real(*w.ways.plays[kForward], u"Balance") == shown() && real(*w.ways.plays[kBackward], u"Balance") == shown() && real(*w.view, u"Balance") == leans(w) && Near(picture(w), 0.6f) && real(*w.state, u"FallDownTimer") == 0.5f, "who balances leans");
            Expect(yes(*w.heart, u"bForceHeartBeat") && yes(*w.heart, u"bPlaySound") && !yes(*w.heart, u"bFadeOut") && Near(real(*w.heart, u"BeatInterval"), 1.8f) && Near(real(*w.heart, u"CurrentVolume"), 0.68f), "with a faster heart");
            wishes(w, { 0, 1, 0 }), passes(w, 0.5f);
            Expect(Near(leans(w), 0.8f), "the player makes it worse");
            wishes(w, { 0, -1, 0 }), passes(w, 0.5f);
            Expect(Near(leans(w), 0.9f - 0.1f * (1 + 2 * 0.9f)) && Near(real(*w.state, u"BalanceChangeTimer"), 98.5f, 1.1f), "or better, faster than that");
            leans(w) = -0.5f, real(*w.state, u"BalanceDeltaSpeed") = -0.2f, wishes(w, {}), passes(w, 0.5f);
            Expect(Near(leans(w), -0.6f) && Near(shown(), -0.36f) && Near(picture(w), 0.6f), "to the left as well");
            real(*w.state, u"BalanceChangeTimer") = 0.1f, passes(w, 0.2f);
            Expect(real(*w.state, u"BalanceDeltaSpeed") != -0.2f && std::fabs(real(*w.state, u"BalanceDeltaSpeed")) <= 0.5f && real(*w.state, u"BalanceChangeTimer") >= 1 && real(*w.state, u"BalanceChangeTimer") <= 3, "now and then it changes");
            leans(w) = 0.8f, real(*w.state, u"BalanceDeltaSpeed") = 0, real(*w.state, u"BalanceChangeTimer") = 0.1f, passes(w, 0.2f);
            Expect(real(*w.state, u"BalanceDeltaSpeed") == 0 && real(*w.state, u"BalanceChangeTimer") == 0.1f, "but not when they are about to fall");
            yes(*w.points[1], u"bBalancingSegmentPart") = false, leans(w) = 0.6f, passes(w, 0.1f);
            Expect(Near(leans(w), 0.4f), "where it is easy they are upright again");
            passes(w, 0.4f);
            Expect(Near(leans(w), 0), "soon");
            yes(*w.points[1], u"bBalancingSegmentPart") = true, leans(w) = 0.1f, real(*w.state, u"BalanceDeltaSpeed") = 0, real(*w.state, u"BalanceChangeTimer") = 0, machine.random = RandomNumbers(5);
            RandomNumbers same(5);
            const float first = float(same.Next()) * 0x1.0002p-15f, second = float(same.Next()) * 0x1.0002p-15f;
            passes(w, 0.1f);
            Expect(Near(real(*w.state, u"BalanceDeltaSpeed"), (first * 2 - 1) * 0.5f, 1e-6f) && Near(real(*w.state, u"BalanceChangeTimer"), 1 + 2 * second, 1e-5f), "by chance");
            yes(*w.points[1], u"bBalancingSegmentPart") = true, yes(*w.action, u"m_ShouldBalance") = false, leans(w) = 0.6f, passes(w, 0.1f);
            Expect(leans(w) == 0, "or at once, if it is easy everywhere");
            yes(*w.heart, u"bDisabled") = true, yes(*w.action, u"m_ShouldBalance") = true, real(*w.heart, u"BeatInterval") = 77, passes(w, 0.1f);
            Expect(real(*w.heart, u"BeatInterval") == 77, "some hearts are not heard");

            for (const bool right : { false, true })
            {
                Walker f = on_path();
                leans(f) = right ? 0.9f : -0.9f, real(*f.state, u"BalanceDeltaSpeed") = right ? 2.0f : -2.0f, real(*f.state, u"FallDownTimer") = 0.3f, wishes(f, { 1, 0, 0 }), passes(f, 0.2f);
                Expect(leans(f) == (right ? 1.0f : -1.0f) && phase(f) == kWaits && Near(real(*f.state, u"FallDownTimer"), 0.1f) && Near(point(f).x, 50), "who leans too much cannot go");
                passes(f, 0.2f);
                Expect(phase(f) == kFalls && shows(f, right ? kFallRight : kFallLeft, 0.2f) && yes(*f.view, u"bOnDeath") && real(*f.view, u"TraceTime") == 2 && Persons::TrajectoryForbids(machine, *f.state) == (4160 | 272 | 512 | 1024), "and falls after a while");
                passes(f, 0.2f);
                ScriptObject& input = told_of_harm(f.p());
                ends(f.p(), *f.p().body, f.ways, right ? kFallRight : kFallLeft);
                Expect(phase(f) == kFalls && list(input, u"m_OtherRequests").count == 1, "to death");
                const Members harm = harm_in(input, 0);
                Expect(harm.Get<int32_t>(u"m_Damage") == 1'000'000 && harm.Get<ScriptObject*>(u"m_Instigator") == f.p().person && harm.Get<Vector>(u"m_Location") == place(f) && !harm.Get<ScriptObject*>(u"m_DamageType") && harm.Get<bool>(u"m_WithoutInjurySound") &&
                           harm.Get<bool>(u"m_WithoutImpactSound") && harm.Get<bool>(u"m_WithoutParticleEffect") && !harm.Get<bool>(u"m_WithoutHUDEffect") && !harm.Get<bool>(u"m_Blocked"),
                       "without a sound");
                phase(f) = kDies, yes(*f.state, u"bDisableLeftHandIK") = yes(*f.state, u"bDisableItemAdditiveAnim") = false;
                Expect(Persons::TrajectoryForbids(machine, *f.state) == (4160 | 400), "which is not much to do");
            }
            {
                Walker f = on_path();
                ScriptObject &death = *f.ways.plays[kDeath], *const known = in(death, u"AnimSeq");
                const uint8_t before = phase(f);
                in(death, u"AnimSeq") = nullptr, named(death, u"AnimSeqName") = name(u"nothing");
                Persons::DieOnPath(machine, f.p().state, *f.state);
                Expect(phase(f) == before && !shows(f, kDeath, Persons::kPlainStep), "a path without an animation for it");
                in(death, u"AnimSeq") = known, phase(f) = kFalls, Persons::DieOnPath(machine, f.p().state, *f.state);
                Expect(phase(f) == kFalls && !shows(f, kDeath, Persons::kPlainStep), "who falls already goes on falling");
                phase(f) = before, Persons::DieOnPath(machine, f.p().state, *f.state);
                Expect(known && phase(f) == kDies && shows(f, kDeath, Persons::kPlainStep), "dying on a path");
                phase(f) = before;
                EndStates(machine, f.p().state, *f.p().mesh);
                Expect(phase(f) == kDies, "as it does when everything ends");
                in(*f.state, u"TrajectoryTreeNode") = nullptr;
                Expect(fails([&] { Persons::DieOnPath(machine, f.p().state, *f.state); }, "dies on a path without"), "nobody dies there without animations");
            }
            (void)p;
        }

        // Uphill, on something, and through the air
        void Climbing()
        {
            Walker w = walker();
            vector(*w.points[0], u"Location") = { 50, 0, 2 }, vector(*w.points[1], u"Location") = { 110, 0, 82 }, vector(*w.points[2], u"Location") = { 110, 60, 162 }, yes(*w.action, u"m_CollideWithWorld") = false;
            ask(w.p(), *w.action), phase(w) = kThere, Field<Matrix>(machine, *w.p().mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 72, 7, 40 }), passes(w, 0);
            Expect(Near(point(w), { 76.16f, 0, 36.88f }, 0.01f) && Near(place(w), { 76.16f, 0, 66.88f }, 0.01f), "the closest place of a path");
            real(*w.state, u"ForwardSpeed") = 40, weight(w, kForward) = 1, wishes(w, { 2, 0, 0 }), goes_from(w, { 50, 0, 2 }), place(w) = { 50, 0, 32 }, real(*w.state, u"BalanceChangeTimer") = 100, passes(w, 2.5f);
            Expect(Near(point(w), { 110, 0, 82 }, 0.01f) && Near(vector(*w.p().person, u"Velocity"), { 24, 0, 32 }, 0.01f), "uphill");
            wishes(w, { 0, 2, 0 }), passes(w, 0.625f);
            Expect(Near(point(w), { 110, 15, 102 }, 0.01f), "the next part goes elsewhere");
            wishes(w, { 2, 0, 0 }), goes_from(w, { 98, 0, 66 }), passes(w, 1);
            Expect(Near(point(w), { 110, 12, 98 }, 0.01f), "and on after a corner");
            passes(w, 0);
            Expect(vector(*w.p().person, u"Velocity") == Vector{}, "no time is no way");

            Walker high = walker();
            yes(thing(high.p(), u"Engine.Actor", { 90, 0, 22 }, 25, 10), u"bWorldGeometry") = true, yes(*high.action, u"m_CollideWithActors") = true;
            ask(high.p(), *high.action), phase(high) = kThere, passes(high, 0), real(*high.state, u"ForwardSpeed") = 40, weight(high, kForward) = 1, wishes(high, { 1, 0, 0 }), passes(high, 1);
            Expect(Near(place(high), { 90, 0, 62 }, 1) && Near(point(high).z, 2.19f), "they stand on what is there");
            place(high).z = 400;
            for (ScriptObject* one : high.points)
                vector(*one, u"Location").z = 300;
            goes_from(high, { 90, 0, 300 }), passes(high, 0.1f);
            Expect(place(high).z == 400, "or as high as they are");
        }

        void Leaving()
        {
            Walker w = on_path();
            Person& p = w.p();
            ScriptObject& leave = make(u"SHGame.PawnActionTrajectoryLeave");
            named(leave, u"m_AnimLeave") = name(u"exact");
            Expect(takes(w, leave) && phase(w) == kLeaves && shows(w, kLeave, 0.2f) && called(*w.ways.plays[kLeave], u"exact") && in(*p.body, u"m_ActiveAction") == &leave && status(leave) == ActionStatus::Busy && yes(*w.view, u"bFixRotation") && yes(*w.camera, u"bCameraStateFrozen") && status(*w.action) == ActionStatus::Done, "they leave it with an animation");
            const Vector there = place(w);
            wishes(w, { 1, 0, 0 }), passes(w, 0.5f);
            Expect(place(w) == there, "and go nowhere meanwhile");
            ends(p, *p.body, w.ways, kEnter);
            Expect(phase(w) == kLeaves, "until that one");
            const Branch items = grow(p, *p.arms, u"Items_ADD", { u"Items" });
            real(*w.heart, u"FadeOutTime") = 1;
            ends(p, *p.body, w.ways, kLeave);
            Expect(phase(w) == kOver, "ends");
            tick(p);
            Expect(now(p) == p.rest && status(leave) == ActionStatus::Done && size(w) == std::pair{ 20.0f, 40.0f } && vector(*p.mesh, u"Translation").z == -40 && Near(place(w).z, there.z + 10) && solid(w) == 7 && byte(*p.person, u"Physics") == 1, "then they are as before");
            Expect(byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !yes(*w.camera, u"bCameraStateFrozen") && picture(w) == 0 && yes(*w.heart, u"bFadeOut") && real(*w.heart, u"FadeOutTime") == 6 && !list(*w.state, u"AnimSets").count && !in(*w.ways.plays[kEnter], u"AnimSeq") &&
                       !yes(*w.state, u"bDisableLeftHandIK") && !yes(*w.state, u"bDisableItemAdditiveAnim") && yes(*items.plays[0], u"bPlaying"),
                   "and so is all else");

            Walker other = on_path();
            ScriptObject& hurt = make(u"SHGame.PawnActionDamage");
            Expect(takes(other, hurt) && status(hurt) == ActionStatus::Done && phase(other) == kWaits, "nothing hurts there");
            Expect(!takes(other, make(u"SHGame.PawnActionOpen")) && phase(other) == kWaits, "other things have to wait");
            Expect(!takes(other, make(u"SHGame.PawnActionActionPointUse")) && phase(other) == kOver, "but not what is used there");
        }

        // The end of the animation leads to the path
        void Posing()
        {
            Walker w = walker();
            Person& p = w.p();
            ask(p, *w.action);
            const auto poses = [&](float time) {
                Pose pose;
                pose.moves_root = true, pose.root.place = { 10, 0, 0 }, real(*w.ways.plays[kEnter], u"CurrentTime") = time;
                Persons::PoseOfTrajectory(machine, p.state, *w.state, pose);
                return pose.root.place.x;
            };
            const auto stands = [&] { place(w) = { 60, 20, 32.19f }, yaw(p) = 4000, Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 60, 20, 2.19f }); };
            stands();
            Expect(poses(0.4f) == 10 && place(w).y == 20, "in the first half it leads itself");
            Expect(poses(0.75f) == 0 && Near(place(w).x, 65) && Near(place(w).y, 10) && std::abs(yaw(p) - 2000) < 60 && Near(point(w), { 70, 0, 2.19f }), "then the path more and more");
            stands(), poses(1);
            Expect(Near(place(w).x, 70) && Near(place(w).y, 0), "until they are on it");
            {
                // Which of several animations it is
                const auto sees = [&](const char16_t* cls, int32_t which) {
                    ScriptObject& several = node(p, cls);
                    for (int32_t i = 0; i < 3; i++)
                    {
                        ScriptObject& one = animation(p, 1);
                        real(one, u"CurrentTime") = i == which ? 1.0f : 0.0f, below(several, one), at(several, u"Children", i).Get<float>(u"Weight") = i == 1 ? 0.5f : 0.2f;
                    }
                    if (Steps::Is(machine, several, u"Engine.AnimNodeBlendList"))
                        count(several, u"ActiveChildIndex") = 2;
                    ScriptObject*& play = at(*w.ways.node, u"Children", kEnter).Get<ScriptObject*>(u"Anim");
                    ScriptObject* const before = play;
                    play = &several, stands();
                    const bool led = poses(0) == 0;
                    play = before;
                    return led;
                };
                Expect(sees(u"Engine.AnimNodeAdditiveBlending", 0) && sees(u"Engine.AnimNodeBlendList", 2) && sees(u"OurGameAnim.AnimNodeBlendByBalance", 1) && !sees(u"OurGameAnim.AnimNodeBlendByBalance", 0), "the one that is seen most counts");
            }
            phase(w) = kWaits;
            Expect(poses(1) == 10, "who is there has come");
            phase(w) = kComes, in(*w.ways.plays[kEnter], u"AnimSeq") = nullptr;
            Expect(poses(1) == 10, "nothing comes from no animation");
        }

        // What the hands do meanwhile
        void Holding()
        {
            for (const bool right : { false, true })
            {
                Walker w = walker();
                Person& p = w.p();
                ScriptObject &hands = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), &rifle = make(u"SHGame.SHInventory_Weapon");
                more(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &rifle, Inside(machine, *(in(rifle, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 2;
                yes(*p.mesh, u"bIsLeftHandIK") = yes(*p.mesh, u"bTranslateMesh") = true, yes(*w.action, u"m_FixRightHand") = right;
                const Branch other = grow(p, *p.arms, right ? u"ActionPoint" : u"Items_ADD", { u"Items", u"RightHand" });
                PlayOnBranch(machine, p.state, *other.node, 0, 0.1f, true, true, false), top(*p.arms).Get<float>(u"TargetWeight") = 1;
                ask(p, *w.action);
                Expect(!yes(*p.mesh, u"bIsLeftHandIK") && Near(real(*p.mesh, u"MeshZLocation"), -7.81f, 0.01f), "the left hand lets go of a weapon");
                if (right)
                    Expect(count(*other.node, u"ActiveChildIndex") == 1, "the right hand holds on");
                else
                    Expect(top(*p.arms).Get<float>(u"TargetWeight") == 0 && top(*p.arms).Get<float>(u"BlendTime") == 0, "nothing is carried");
                Persons::LeaveTrajectory(machine, p.state, *w.state);
                Expect(yes(*p.mesh, u"bIsLeftHandIK") && status(*w.action) == ActionStatus::Done && real(*w.heart, u"CurrentVolume") == 0, "until they leave");
                if (right)
                    Expect(top(*p.arms).Get<float>(u"TargetWeight") == 0 && Near(top(*p.arms).Get<float>(u"BlendTime"), 0.2f), "then it lets go");
            }

            // Uphill they lean as on flat ground
            Walker w = walker();
            vector(*w.points[0], u"Location") = { 0, 0, 2 }, vector(*w.points[1], u"Location") = { 600, 0, 802 }, vector(*w.points[2], u"Location") = { 600, 60, 802 };
            ask(w.p(), *w.action), phase(w) = kThere, passes(w, 0), real(*w.state, u"BalanceChangeTimer") = 100, goes_from(w, { 6, 0, 10 });
            leans(w) = 0.5f, real(*w.state, u"BalanceDeltaSpeed") = 0.2f, wishes(w, { 0.5f, 1, 0.5f }), passes(w, 0.5f);
            Expect(Near(leans(w), 0.6f + 0.2f * 0.6f * 0.5f, 1e-5f), "uphill they lean as well");
        }

        void Missing()
        {
            Walker none = walker(), short_one = walker(), bare = walker(), old = walker();
            in(*none.p().body, u"m_ActiveAction") = nullptr, phase(none) = kGoes, Persons::EnterTrajectory(machine, none.p().state, *none.state);
            Expect(phase(none) == kOver && size(none).first == 20, "without an action there is no path");
            passes(none, 0.1f);
            in(*none.p().mesh, u"Owner") = nullptr, phase(none) = kGoes, Persons::EnterTrajectory(machine, none.p().state, *none.state), Persons::LeaveTrajectory(machine, none.p().state, *none.state), passes(none, 0.1f);
            Expect(phase(none) == kGoes, "nor without a person");
            ask(short_one.p(), *short_one.action), ResizeArray(ElementOf(machine, *short_one.action, u"m_Path"), list(*short_one.action, u"m_Path"), 1), phase(short_one) = kThere, passes(short_one, 0.1f);
            Expect(phase(short_one) == kWaits && Near(place(short_one).x, 0), "a point alone is no path");
            in(*bare.action, u"m_Desc") = nullptr;
            Expect(fails([&] { ask(bare.p(), *bare.action); }, "nobody offered"), "somebody has it");
            in(*in(*old.action, u"m_Desc"), u"m_Target") = &make(u"SHGame.ActionPointMoveOnTrajectory"), ask(old.p(), *old.action);
            Expect(in(*old.camera, u"ActiveCameraMode") == old.view && nth<float>(*old.view, u"CameraFOV", 0) == 0, "such as an old place");
            Walker lost = walker(), nobody = walker();
            in(*in(*lost.action, u"m_Desc"), u"m_Target") = nullptr, in(*in(*nobody.action, u"m_Desc"), u"m_Target") = nobody.p().person;
            Expect(fails([&] { ask(lost.p(), *lost.action); }, "belongs to nothing") && fails([&] { ask(nobody.p(), *nobody.action); }, "without its cameras"), "with cameras for it");
            Walker plain = on_path();
            in(*plain.p().person, u"PostProcesses") = nullptr, passes(plain, 0.1f);
            Expect(phase(plain) == kWaits, "pictures need not be there");
            in(*plain.p().person, u"HeartBeatEffect") = nullptr;
            Expect(fails([&] { passes(plain, 0.1f); }, "without a heart") && fails([&] { Persons::TrajectoryTakes(machine, plain.p().state, *plain.state, nullptr); }, "asked to do nothing"), "but a heart is");
            in(*plain.state, u"m_AnimStageNode") = nullptr;
            Expect(fails([&] { Persons::TrajectoryTakes(machine, plain.p().state, *plain.state, &make(u"SHGame.PawnActionTrajectoryLeave")); }, "without a stage"), "and a stage");
        }

        void Run()
        {
            Coming();
            Going();
            Leaning();
            Climbing();
            Leaving();
            Posing();
            Holding();
            Missing();
        }
    };
}

int main() { return RunTest<Paths>(); }

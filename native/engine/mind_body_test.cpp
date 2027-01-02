// What a character's mind wants of the body (mind_body.h), with a made-up person and no game data. The comparison with the original is
// native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "ai_orders.h"
#include "mind_body.h"
#include "mind_world.h"
#include "minds.h"
#include "player_turn.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    constexpr uint8_t kGoes = 1, kOver = 2, kFailedIt = 3;                 // of a request
    constexpr int32_t kDoes = 2, kSucceeded = 3, kDidNotSucceed = 4;       // of an action
    bool Near(const Vector& a, const Vector& b) { return std::abs(a.x - b.x) < 1e-3f && std::abs(a.y - b.y) < 1e-3f && std::abs(a.z - b.z) < 1e-3f; }

    struct Test : MindWorld
    {
        void Early() { TickResources(machine, state, *body, false); }
        void Late() { TickResources(machine, state, *body, true); }
        ScriptObject* Known(const char16_t* name) { return KeptInMind(machine, state, *memory, Name(name)); }
        void Know(const char16_t* name, ScriptObject* what) { KeepInMind(machine, state, *memory, Name(name), what); }
        ScriptObject& Command(const char16_t* kind = u"SHGameAI.SHAICommandAttack")
        {
            ScriptObject& command = Make(kind);
            Yes(command, u"m_ReferenceCountingEnabled") = true, Byte(command, u"m_Status") = 1;
            return command;
        }
        ScriptObject& Request(ScriptObject* command)
        {
            ScriptObject& request = Make(u"OurGameAI.AIRequestCommand");
            if (command)
                Hold(machine, CommandPlace(Inside(machine, request, u"m_Command")), command);
            Byte(request, u"m_Status") = kGoes;
            return request;
        }
        ScriptObject& Action(const char16_t* kind)
        {
            ScriptObject& action = Make(kind);
            Agent(&action, u"SHGameAI.AIAgent");
            return action;
        }
        int32_t& Does(ScriptObject& action) { return Whole(action, u"m_Status"); }
        void Speeds(float speed)
        {
            ResizeArray(ElementOf(machine, *body, u"m_Speeds"), List(*body, u"m_Speeds"), 1), *reinterpret_cast<float*>(List(*body, u"m_Speeds").data) = speed;
            for (const char16_t* curve : { u"m_InputSpeedToVelocityMappingWalk", u"m_InputSpeedToVelocityMappingRun" })
                Curve(curve, { { 0, 0, false }, { 1, curve[29] == u'W' ? 100.0f : 300.0f, false } });
        }
        struct Point
        {
            float x, y;
            bool counts;
        };
        void Curve(const char16_t* name, std::initializer_list<Point> points)
        {
            const Members curve = Inside(machine, *body, name);
            ScriptArray& all = curve.Get<ScriptArray>(u"m_Points");
            ResizeArray(*VariableOf(machine, curve.Type(), u"m_Points").element, all, int32_t(points.size()));
            int32_t i = 0;
            for (const Point& p : points)
            {
                const Members one = curve.InList(u"m_Points", i++);
                one.Get<float>(u"X") = p.x, one.Get<float>(u"Y") = p.y, one.Get<bool>(u"XIncluded") = p.counts;
            }
        }

        // What the person does for a request
        void Deeds()
        {
            ScriptObject &command = Command(), &request = Request(&command), &blow = Action(u"SHGame.PawnActionAttackStandard");
            Undertake(machine, state, *body, request, blow);
            Expect(At(*murphy, u"m_NewActions") == &blow && Count(*body, u"m_Proxies") == 1 && In(*body, u"m_LastAttackAction") == &blow, "a blow begins");
            Real(*body, u"m_MaximalAttackResponseTime") = 1;
            Early();
            Expect(Does(blow) == 0 && !In(*body, u"m_AttackInProgress"), "the person may take a while to begin");
            Does(blow) = kDoes, Byte(blow, u"m_Type") = 1, Yes(blow, u"m_SwingPhase") = true;
            Early();
            ScriptObject* const doing = In(*body, u"m_AttackInProgress");
            const bool quiet = !In(*body, u"m_LastAttackActionSpeechPlayed");
            Early();
            Expect(doing && In(*doing, u"m_WrappedObject") == &blow && quiet && In(*body, u"m_LastAttackActionSpeechPlayed") == &blow && Real(*At(*body, u"m_Proxies"), u"m_ActivationTime") == 10, "then it goes on");

            ScriptObject &second_command = Command(), &second = Request(&second_command), &next = Action(u"SHGame.PawnActionAttackStandard");
            Whole(*body, u"m_MaxChainedAttacks") = 3, Whole(blow, u"m_ChainCounter") = 2;
            Undertake(machine, state, *body, second, next);
            Expect(Does(blow) == kDidNotSucceed && Does(next) == 0 && In(*body, u"m_LastAttackAction") == &next, "another blow ends the one before");
            Early();
            Expect(Byte(request, u"m_Status") == kFailedIt && Byte(command, u"m_Status") == 4 && !In(*body, u"m_AttackInProgress") && Count(*body, u"m_Proxies") == 1, "which fails, with its command");
            Real(*info, u"TimeSeconds") = 20;
            Early();
            Expect(Does(next) == kDidNotSucceed && Byte(second, u"m_Status") == kGoes, "one that does not begin in time is given up");
            Early();
            Expect(Byte(second, u"m_Status") == kFailedIt && Count(*body, u"m_Proxies") == 0, "a turn later its request too");

            ScriptObject &third_command = Command(), &third = Request(&third_command), &last = Action(u"SHGame.PawnActionAttackStandard");
            In(*body, u"m_AttackInProgress") = &Agent(&last, u"SHGameAI.AIAgent"), Whole(last, u"m_ChainCounter") = 3;
            Undertake(machine, state, *body, third, last);
            Expect(Does(last) == kDidNotSucceed, "after enough blows there is none");
            Does(last) = kSucceeded;
            Early();
            Expect(Byte(third, u"m_Status") == kOver && Byte(third_command, u"m_Status") == 3 && !In(*body, u"m_AttackInProgress"), "a request is over with its action");

            // Others
            ScriptObject &hurt = Request(nullptr), &damage = Action(u"SHGame.PawnActionDamage"), &dodges = Request(nullptr), &dodge = Action(u"SHGame.PawnActionDodge");
            Undertake(machine, state, *body, hurt, damage), Undertake(machine, state, *body, dodges, dodge);
            Does(damage) = Does(dodge) = kDoes, Yes(dodge, u"bDodgeRequest") = true;
            Early();
            Expect(In(*body, u"m_DamageInProgress") && In(*In(*body, u"m_DamageInProgress"), u"m_WrappedObject") == &damage, "it is hurt");
            Byte(hurt, u"m_Status") = kOver, Yes(hurt, u"m_Interruptible") = true, Does(dodge) = kSucceeded;
            ResizeArray(ElementOf(machine, dodge, u"DodgeRequestOffsets"), List(dodge, u"DodgeRequestOffsets"), 2);
            reinterpret_cast<Vector*>(List(dodge, u"DodgeRequestOffsets").data)[1] = { 3, 4, 5 };
            Early();
            ScriptObject* const found = Known(u"AI_GeneralDodges");
            Expect(Does(damage) == kSucceeded && !In(*body, u"m_DamageInProgress"), "a request that is over ends its action");
            Expect(found && Count(*found, u"m_Array") == 2 && reinterpret_cast<Vector*>(List(*found, u"m_Array").data)[1].y == 4, "it knows where it could dodge to");
            ScriptObject& again = Action(u"SHGame.PawnActionDodge");
            Undertake(machine, state, *body, dodges, again);
            Yes(again, u"bDodgeRequest") = true, Does(again) = kDidNotSucceed;
            Early();
            Expect(!Known(u"AI_GeneralDodges"), "or not");

            // What needs no doing
            ScriptObject &fine = Command(), &fine_request = Request(&fine), &not_fine = Command(), &not_fine_request = Request(&not_fine);
            Put(*murphy, u"m_NewActions", {});
            Undertake(machine, state, *body, fine_request, *In(*body, u"m_ActionSuccess")), Undertake(machine, state, *body, not_fine_request, *In(*body, u"m_ActionFail"));
            Expect(Byte(fine_request, u"m_Status") == kOver && Byte(fine, u"m_Status") == 3 && Byte(not_fine_request, u"m_Status") == kFailedIt && Byte(not_fine, u"m_Status") == 4 && Count(*murphy, u"m_NewActions") == 0, "some commands are over at once");
        }

        // What is asked of the parts of the body
        void HandOver()
        {
            ScriptObject &before = Request(nullptr), &over = Command(), &now_asked = Request(&over), &plain = Make(u"OurGameAI.AIRequestAnim");
            const auto ask = [&](const char16_t* part, ScriptObject* act, ScriptObject* asked) { In(*In(*body, part), u"m_Act") = act, In(*In(*body, part), u"m_Req") = asked, In(*In(*body, part), u"m_KeyOwner") = asked; };
            Byte(over, u"m_Status") = 4;
            ask(u"m_AnimHands", &before, &now_asked), ask(u"m_AnimHead", &plain, &plain), ask(u"m_Speech", nullptr, &plain);
            Late();
            Expect(Byte(before, u"m_Status") == kFailedIt && Byte(now_asked, u"m_Status") == kFailedIt && Byte(plain, u"m_Status") == 0, "a new request takes the place of another, and fails if its command has");
            ScriptObject &release = Command(), &let_go = Request(&release), &nothing = Command(u"SHGameAI.SHAICommandEquip"), &empty = Request(&nothing);
            Byte(release, u"m_Type") = 5, Byte(let_go, u"m_Status") = Byte(empty, u"m_Status") = 0;
            Put(*body, u"m_SpecialRequests", { &let_go, &empty });
            Put(*murphy, u"m_NewActions", {});
            Late();
            Expect(Byte(let_go, u"m_Status") == kGoes && Count(*murphy, u"m_NewActions") == 1 && IsA(At(*murphy, u"m_NewActions"), u"SHGame.PawnActionAttackReleased"), "a button that is let go is something to do");
            Expect(Byte(empty, u"m_Status") == kGoes && Byte(nothing, u"m_Status") == 4 && Whole(*body, u"m_LastActiveActionNumber") == Count(*body, u"m_Proxies"), "taking what is not there is not");
        }

        // Before the brain
        void Looks()
        {
            Way(*murphy, u"Location") = { 10, 20, 30 }, Real(*murphy, u"EyeHeight") = 60, Of<Rotator>(*murphy, u"Rotation") = { 0, 16384, 0 };
            Matrix& place = Of<Matrix>(*mesh, u"LocalToWorld");
            place = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 10, 20, 30 });
            ScriptObject &tree = Make(u"OurGameAnim.CustomAnimTree"), &other = Make(u"Engine.SkelControlLookAt"), &looks = Make(u"SHGame.SHSkelControlLookAt");
            In(*mesh, u"Animations") = &tree, More(tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &other, In(other, u"NextControl") = &looks;
            Way(looks, u"ActualLookDir") = { 0, 1, 0 }, Real(looks, u"ControlStrength") = 1;
            const auto act = [&](const char16_t* part) { return Way(*In(*body, part), u"m_Act"); };
            ScriptObject &kept = Request(nullptr), &gone = Request(nullptr);
            Byte(gone, u"m_Status") = kOver;
            for (const auto& [part, one] : { std::pair{ u"m_Move", &kept }, std::pair{ u"m_Speech", &gone } })
                In(*In(*body, part), u"m_Act") = In(*In(*body, part), u"m_Req") = one, In(*In(*body, part), u"m_KeyOwner") = info;
            In(*In(*body, u"m_Running"), u"m_KeyOwner") = info;
            Early();
            Expect(Near(act(u"m_DirBody"), { 0, 1, 0 }) && Near(act(u"m_DirHead"), { -1, 0, 0 }) && Near(act(u"m_DirHands"), { 0, 1, 0 }), "where its parts look");
            Expect(Near(act(u"m_PosHead"), { 10, 20, 90 }) && Near(act(u"m_Position"), { 10, 20, 30 }) && Near(Way(*In(*body, u"m_PosHands"), u"m_Req"), { 10, 20, 30 }), "and where they are");
            Expect(In(*In(*body, u"m_Move"), u"m_KeyOwner") == info && !In(*In(*body, u"m_Speech"), u"m_KeyOwner") && !In(*In(*body, u"m_Running"), u"m_KeyOwner"), "what must not be stopped stays with whom it belongs to");

            // A player's
            ScriptObject &camera = Make(u"SHGame.SHPlayerCamera"), &mode = Make(u"SHGame.CameraModeReverse"), &attack = Request(&Command());
            In(*player, u"PlayerCamera") = &camera, In(camera, u"ActiveCameraMode") = &mode, In(mode, u"NormalMode") = info, Byte(*player, u"bRun") = 1;
            In(*In(*body, u"m_AnimHands"), u"m_Req") = &attack;
            Early();
            const auto is = [&](const char16_t* part) { return Yes(*In(*body, part), u"m_Act"); };
            Expect(is(u"m_CameraZooming") && is(u"m_CameraReverting") && !is(u"m_Running") && !In(*In(*body, u"m_AnimHands"), u"m_Req") && !In(*In(*body, u"m_AnimHands"), u"m_Act"), "what the player's camera does; blows begin only once");
            In(*bridge, u"m_Controller") = nullptr;
            SetPawnState(machine, *murphy, 1, true, nullptr);
            Early();
            Expect(is(u"m_InCombat") && !is(u"m_Blocking"), "without a player only its states count");
            In(*bridge, u"m_Controller") = player;

            // What the camera is held on
            ScriptObject &enemy = Person(u"SHGame.SHPawn"), &his = Agent(&enemy), &kind = Make(u"SHGameAI.AIActorTypeDirect");
            Know(u"Locked", &his);
            Early();
            const bool holds = Known(u"Locked") == &his;
            Put(kind, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") }), In(*body, u"m_AutoTargetedEntitiesFireAndThrow") = &kind;
            Put(*murphy, u"m_NewActions", {});
            Early();
            ScriptObject* const action = At(*murphy, u"m_NewActions");
            Expect(holds && !Known(u"Locked") && IsA(action, u"SHGame.PawnActionSetCameraTarget") && !In(*action, u"m_Target"), "is let go of when it is nothing to aim at");
        }

        // After it: where the person looks and goes
        void Moves()
        {
            Speeds(200);
            const auto ask = [&](const char16_t* part, const Vector& where, ScriptObject* who) { Way(*In(*body, part), u"m_Req") = where, In(*In(*body, part), u"m_KeyOwner") = who; };
            const auto at = [&](const char16_t* name) { return Way(*murphy, name); };
            Way(*In(*body, u"m_DirBody"), u"m_Act") = { 1, 0, 0 };
            Late();
            Expect(Near(at(u"LookDirection"), { 1, 0, 0 }) && Near(at(u"MoveVelocity"), {}) && Byte(*player, u"bRun") == 1 && Yes(*murphy, u"m_StaminaUnlimited"), "it looks ahead and stands");
            ask(u"m_Velocity", { 0, 200, 0 }, body);
            Late();
            Expect(Near(at(u"BodyDirection"), { 0, 1, 0 }) && Near(at(u"MoveVelocity"), { 0, 100, 0 }), "it turns to where it walks");
            Yes(*In(*body, u"m_Running"), u"m_Act") = Yes(*In(*body, u"m_Running"), u"m_Req") = true, Know(u"AI_StaminaUnlimitedDisabled", info);
            ask(u"m_DirBody", { 0, 0, 1 }, body), ask(u"m_DirHead", { -1, 0, 0 }, body);
            Late();
            Expect(Near(at(u"MoveVelocity"), { 0, 300, 0 }) && Near(at(u"BodyDirection"), { 0, 0, 1 }) && Near(at(u"LookDirection"), { -1, 0, 0 }) && Near(at(u"AimDirection"), { -1, 0, 0 }) && Byte(*player, u"bRun") == 0 && !Yes(*murphy, u"m_StaminaUnlimited"),
                "running is faster, and the head goes its own way");
            ask(u"m_DirHands", { 0, -1, 0 }, body);
            Late();
            Expect(Near(at(u"AimDirection"), { 0, -1, 0 }) && Near(at(u"LookDirection"), { -1, 0, 0 }), "the hands too");
            Yes(*now, u"m_KnockedDown") = true;
            Late();
            Expect(Near(at(u"AimDirection"), { 1, 0, 0 }) && Near(at(u"LookDirection"), { 1, 0, 0 }), "unless it lies on the ground");
            Yes(*now, u"m_KnockedDown") = false;

            // What slows it down
            ScriptObject &zone = Make(u"SHGameAI.SHAISphereOfInfluenceSpeedLimiter"), &gone = Agent(&Person(u"SHGame.SHPawn")), &slow = Make(u"SHGameAI.SHAIHolderFloat"), &water = Make(u"SHGame.SHWaterVolume");
            Whole(*In(gone, u"m_WrappedObject"), u"Health") = 0;
            Real(zone, u"m_SpeedLimit") = 0.5f, Put(*me, u"m_SpheresOfInfluence", { &gone, &Agent(&zone, u"SHGameAI.AIAgentZone") });
            Real(slow, u"m_Value") = 0.5f, Know(u"AI_MaximalRelativeSpeed", &slow);
            Real(water, u"PawnSpeedRate") = 0.5f, Real(*murphy, u"WaterVolumeSinkRatio") = 1, In(*murphy, u"WaterVolume") = &water;
            Late();
            Expect(Near(at(u"MoveVelocity"), { 0, 37.5f, 0 }), "a place, an order and water slow it down");
            In(*murphy, u"WaterVolume") = nullptr, Know(u"AI_MaximalRelativeSpeed", nullptr), Put(*me, u"m_SpheresOfInfluence", {});
            ask(u"m_Velocity", { 0, 120, 160 }, body), Yes(*body, u"m_ResetMovementZAxisRequired") = true;
            Late();
            Expect(Near(at(u"MoveVelocity"), { 0, 300, 0 }), "up and down does not count");
            ignores_moving = true;
            Late();
            Expect(Near(at(u"MoveVelocity"), {}), "the player may not move");
            ignores_moving = false;
            ScriptObject& busy = Make(u"OurGameAI.AIRequestAnim");
            Byte(busy, u"m_Status") = kGoes, In(*In(*body, u"m_AnimBody"), u"m_Act") = &busy, Yes(*player, u"bPressedJump") = true;
            In(*In(*body, u"m_DirHead"), u"m_KeyOwner") = In(*In(*body, u"m_DirHands"), u"m_KeyOwner") = nullptr;
            Late();
            Expect(Near(at(u"MoveVelocity"), {}) && Near(at(u"BodyDirection"), { 1, 0, 0 }) && !Yes(*player, u"bPressedJump"), "nor while the whole body does something");
            In(*In(*body, u"m_AnimBody"), u"m_Act") = nullptr;

            // Somebody who is played, but whose mind is not a player's. It knows nothing of running
            ScriptObject& others = Make(u"SHGameAI.SHAIServiceResources");
            for (const char16_t* part : { u"m_Velocity", u"m_DirBody", u"m_DirHead", u"m_DirHands", u"m_AnimBody", u"m_AnimHands" })
                In(others, part) = In(*body, part);
            In(others, u"m_BrainWrapper") = In(*body, u"m_BrainWrapper"), Way(*In(*body, u"m_DirBody"), u"m_Act") = { 0, 1, 0 };
            TickResources(machine, state, others, true);
            Expect(Near(at(u"MoveVelocity"), { 0, 120, 160 }), "is as fast as it is asked to be");

            // Somebody who is not a player
            ScriptObject& mind_of = Make(u"SHGame.SHAIController");
            In(*bridge, u"m_Controller") = &mind_of;
            Way(*In(*body, u"m_DirBody"), u"m_Act") = { 0, 1, 0 }, Yes(*body, u"m_ResetMovementZAxisRequired") = false;
            Late();
            Expect(Near(at(u"MoveVelocity"), { 0, 120, 160 }) && Near(at(u"InputMove"), { 0.6f, 0, 0 }), "goes as asked, and as a stick would say it");
        }

        void Curves()
        {
            const auto at = [&](float x) { return AlongCurve(Inside(machine, *body, u"m_SnapCurve"), x); };
            Expect(Refused([&] { at(1); }, "without points"), "a curve has points");
            Curve(u"m_SnapCurve", { { 1, 10, false }, { 2, 20, true }, { 2, 40, false }, { 4, 60, false } });
            Expect(at(0) == 10 && at(1.5f) == 15 && at(3) == 50 && at(9) == 60, "between its points, and beyond");
            const float first = at(2);
            Curve(u"m_SnapCurve", { { 1, 10, false }, { 2, 20, false }, { 2, 40, false } });
            Expect(first == 20 && at(2) == 40, "where two points are at the same place, one counts");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Deeds, &Test::HandOver, &Test::Looks, &Test::Moves, &Test::Curves })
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

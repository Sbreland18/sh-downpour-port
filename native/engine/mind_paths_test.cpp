// How a character walks along a path (path_following.h), and thoughts that keep something in mind, wish for something or pass a command on
// (thinking.h). With a made-up mind and no game data. The comparison with the original is native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "mind_world.h"
#include "minds.h"
#include "path_following.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        enum Status : uint8_t { kNew = 0, kGoes = 1 };
        ScriptObject *path = nullptr, *request = nullptr, *guide = nullptr;
        using Objects = std::vector<ScriptObject*>;

        bool Near(const Vector& a, const Vector& b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < 0.01f; }
        ScriptObject& Point(const Vector& at)
        {
            ScriptObject& agent = Make(u"SHGameAI.AIAgentPseudoActor");
            return Way(agent, u"m_PseudoPosition") = at, agent;
        }
        // A new path from the point 0, 0, 0
        void Path(const Objects& points, const Vector& end)
        {
            path = &Make(u"SHGameAI.AIPath"), request = &Make(u"SHGameAI.AIRequestFollowPath");
            In(*request, u"m_Path") = path, Byte(*request, u"m_Speed") = 1, Put(*path, u"m_Points", points), Way(*path, u"m_Destination") = end, Real(*path, u"m_StopInRadius") = 20;
            In(*In(*body, u"m_Move"), u"m_Act") = request, Here({});
        }
        void Here(const Vector& at) { Way(*In(*body, u"m_PosBody"), u"m_Act") = Way(*murphy, u"Location") = at; }
        uint8_t Go() { return FollowPath(machine, state, *steps), Byte(*request, u"m_Status"); }
        Vector Wish() { return Way(*In(*body, u"m_Velocity"), u"m_Req"); }
        void Ready()
        {
            guide = &Part(u"SHGameAI.SHAISteeringBehaviourPathFollowingPoint");
            Put(*steps, u"m_SteeringBehaviours", { guide }), Real(*guide, u"m_MaximalPointOnPathDistance") = 50, Real(*guide, u"m_PointSpeedModifier") = 2, Real(*guide, u"m_WalkMaximalSpeedModifier") = 0.5f;
            Real(*bridge, u"m_DeltaTime") = 0.1f, Numbers(*body, u"m_Speeds", { 100, 200 }), Real(*steps, u"m_EndpointCollisionTolerance") = 1, Whole(*steps, u"m_MaxFailedMoveTries") = 1;
        }

        void Following()
        {
            Ready(), Whole(*steps, u"m_MaxFailedMoveTries") = 9;
            FollowPath(machine, state, *steps);
            Expect(Way(*memory, u"m_FuturePosition") == Vector{} && Near(Way(*steps, u"m_LastDirection"), { 1, 0, 0 }), "nowhere to go");
            ScriptObject &first = Point({ 0, 0, 0 }), &second = Point({ 100, 0, 0 }), &third = Point({ 100, 100, 0 });
            Path({ &first, &second, &third }, { 100, 100, 0 }), Real(*murphy, u"MaxDesiredSpeed") = 7;
            const bool goes = Go() == kGoes && Count(*path, u"m_VisitedPoints") == 1 && Real(*path, u"m_GuideRelativePosition") == 0.5f && Near(Wish(), { 200, 0, 0 });
            Expect(goes && Way(*memory, u"m_FuturePosition") == Vector{ 100, 100, 0 } && Yes(*murphy, u"bJumpCapable") && Real(*murphy, u"DesiredSpeed") == 7 && In(*In(*body, u"m_Velocity"), u"m_KeyOwner") == steps, "towards a point ahead");
            Here({ 45, 0, 0 }), Go();
            const bool moves_on = Near({ Real(*path, u"m_GuideRelativePosition"), 0, 0 }, { 0.9f, 0, 0 });
            Here({ 95, 0, 0 }), Go();
            const bool round = Count(*path, u"m_Points") == 1 && Near({ Real(*path, u"m_GuideRelativePosition"), 0, 0 }, { 0.3f, 0, 0 }) && Wish().y > 190;
            Way(third, u"m_PseudoPosition").z = 60, Yes(*guide, u"m_ResetZAxisRequired") = true, Here({ 100, 20, 0 }), Go();
            const bool flat = Wish().z == 0;
            Way(third, u"m_PseudoPosition").z = 0;
            Byte(*request, u"m_Speed") = 0, Go();
            const bool walks = Yes(*murphy, u"bIsWalking") && Near(Wish(), { 0, 100, 0 });
            Byte(*request, u"m_Speed") = 1, Go();
            Expect(moves_on && round && flat && walks && Yes(*murphy, u"bJumpCapable"), "round a corner, and walking");
            In(*In(*body, u"m_Velocity"), u"m_KeyOwner") = info, Way(*In(*body, u"m_Velocity"), u"m_Req") = { 9, 9, 9 }, Go();
            const bool of_others = Wish() == Vector{ 9, 9, 9 };
            for (const float y : { 45.0f, 85.0f })
                Here({ 100, y, 0 }), Go();
            const bool last = Count(*path, u"m_Points") == 0 && Go() == kGoes;
            Here({ 100, 97, 0 });
            Expect(of_others && last && Go() == 2, "it arrives");
        }

        void Failing()
        {
            Ready();
            ScriptObject &gone = Make(u"SHGameAI.AIAgentActor"), &far_one = Point({ 1000, 0, 0 });
            Path({ &gone }, {});
            const bool no_point = Go() == 3;
            Path({ &far_one }, { 1000, 0, 0 }), In(*request, u"m_Path") = nullptr;
            const bool no_path = Go() == 3;
            Path({ &far_one }, { 1000, 0, 0 });
            ScriptObject &other = Make(u"OurGameAI.AIRequestAnim"), &holder = *In(*body, u"m_AnimBody");
            In(holder, u"m_Act") = &other, Byte(other, u"m_Status") = kGoes;
            const bool busy = Go() == 3;
            Path({ &far_one }, { 1000, 0, 0 }), Yes(*request, u"m_Suspended") = true;
            const bool waits = Go() == kGoes && Go() == kGoes;
            In(holder, u"m_Act") = nullptr, Yes(*request, u"m_Suspended") = false, Go();
            const uint8_t still = Go(), later = Go();
            Expect(no_point && no_path && busy && waits && still == kGoes && later == 3, "no way, something else to do, or no progress");
            // Somebody who is no player stands still then
            Way(*murphy, u"Velocity") = { 1, 2, 3 }, Go();
            const bool goes_on = Way(*murphy, u"Velocity") == Vector{ 1, 2, 3 };
            In(*bridge, u"m_Controller") = &Make(u"SHGame.SHAIController"), Go();
            Expect(goes_on && Way(*murphy, u"Velocity") == Vector{}, "others stand still");
            In(*bridge, u"m_Controller") = player, Path({ &far_one }, { 1000, 0, 0 }), Yes(*murphy, u"m_DebugDrawDirs") = true;
            const bool shown = Refused([&] { Go(); }, "showing the way");
            Yes(*murphy, u"m_DebugDrawDirs") = false, Put(*steps, u"m_SteeringBehaviours", { &Part(u"SHGameAI.SHAISteeringBehaviour") }), Path({ &far_one }, { 1000, 0, 0 });
            Expect(shown && Go() == kGoes && Wish() == Vector{}, "somebody who has no way to steer stays");
        }

        void Ground() // to walk on
        {
            Yes(*info, u"bBegunPlay") = true, In(*info, u"PhysicsVolume") = &Make(u"Engine.DefaultPhysicsVolume");
            Stand(*murphy, {}, 20, 40), In(*murphy, u"CylinderComponent") = In(*murphy, u"CollisionComponent"), In(*murphy, u"Class") = Class(u"SHGame.SHPlayerPawn");
            ScriptObject& cylinder = Make(u"Engine.CylinderComponent");
            In(Default(u"SHGame.SHPlayerPawn"), u"CylinderComponent") = &cylinder, Real(cylinder, u"CollisionRadius") = 20, Real(cylinder, u"CollisionHeight") = 40;
            In(*murphy, u"PhysicsVolume") = In(*info, u"PhysicsVolume"), Byte(*murphy, u"Physics") = 1, Real(*murphy, u"MaxStepHeight") = 25, Real(*murphy, u"WalkableFloorZ") = 0.7f;
            Stand(Wall({}), { 0, 0, -61 }, 5000, 20);
        }

        // The older service, of those who don't walk so exactly
        void Older()
        {
            Ready(), Ground();
            ScriptObject &old = Part(u"SHGameAI.SHAIServicePathFollowingSteering"), &ahead = Part(u"SHGameAI.SHAISteeringBehaviourPathFollowing");
            steps = &old, Whole(old, u"m_MaxFailedMoveTries") = 9, Put(old, u"m_SteeringBehaviours", { &ahead }), Real(old, u"m_LastMoveSpeed") = 5, Real(old, u"m_NextPathReductionTime") = 5;
            BeginToSteer(machine, state, old);
            Expect(Byte(old, u"m_Status") == 2 && Real(old, u"m_NextPathReductionTime") == 0, "it begins");
            const auto points = [&] { return Objects{ &Point({ 100, 0, 0 }), &Point({ 100, 100, 0 }), &Point({ 0, 200, 0 }) }; };
            const auto left = [&] { return Count(*path, u"m_Points") + 10 * Count(*path, u"m_VisitedPoints"); };
            Path(points(), { 0, 200, 0 });
            const bool goes = Go() == kGoes && left() == 3 && Near(Wish(), { 200, 0, 0 });
            Here({ 85, 0, 0 });
            const bool passes = Go() == kGoes && left() == 12 && Wish().y > 190;
            Expect(goes && passes, "from point to point, as near as the body is wide");
            Path(points(), { 0, 200, 0 }), Here({ 50, 0, 0 }), Real(ahead, u"m_SmoothDistance") = 80, Yes(ahead, u"m_SmoothPathRequired") = true, Go();
            const Vector round = Wish(); // 30 of the 80 are on the next piece
            Expect(std::abs(round.y / round.x - 0.6f) < 0.01f, "round a corner");
            Wall({ 90, 30, 0 }), Yes(ahead, u"m_CollisionCheckForSmoothingRequired") = true, Path(points(), { 0, 200, 0 }), Here({ 50, 0, 0 }), Go();
            const bool straight = Near(Wish(), { 200, 0, 0 });
            Way(*murphy, u"Velocity") = { 0, -9, 0 }, Path(points(), { 0, 200, 0 }), Here({ 50, 0, 0 }), Go();
            Expect(straight && Near(Wish(), { 0, -200, 0 }), "but not into a wall");
            Way(*murphy, u"Velocity") = {};

            // The end
            Path({ &Point({ 0, 0, 0 }) }, { 0, 0, 0 });
            const bool over = Go() == 2;
            Path({ &Point({ 100, 0, 0 }) }, { 100, 0, 0 }), Yes(*path, u"m_DynamicReductionEnabled") = true, Real(*path, u"m_StopInRadius") = 90;
            Expect(over && Go() == 2, "at the end, or near enough");

            // Later points that one can go to straight away
            Yes(old, u"m_DynamicPathReduction") = true, Real(old, u"m_DynamicPathReductionDelay") = 1;
            const auto shorter = [&](bool line) { return Yes(old, u"m_DynamicPathReductionUseOnlyLineCheck") = line, Path({ &Point({ -100, 0, 0 }), &Point({ -100, -100, 0 }), &Point({ 0, -200, 0 }) }, { 0, -200, 0 }), Yes(*path, u"m_DynamicReductionEnabled") = true, Go(), left(); };
            const int32_t by_line = shorter(true), by_foot = shorter(false);
            Expect(by_line == 12 && by_foot == 12 && Real(old, u"m_NextPathReductionTime") == 11, "one point less now and then");
        }

        void Avoiding()
        {
            Ready(), Ground();
            ScriptObject &old = Part(u"SHGameAI.SHAIServicePathFollowingSteering"), &ahead = Part(u"SHGameAI.SHAISteeringBehaviourPathFollowing");
            ScriptObject &foes = Part(u"SHGameAI.SHAISteeringBehaviourEnemyAvoidance"), &friends = Part(u"SHGameAI.SHAISteeringBehaviourFriendAvoidance");
            ScriptObject &foe = Agent(&Person(u"SHGame.SHPawn", { 50, 10, 0 })), &other = Agent(&Person(u"SHGame.SHPawn", { 50, -10, 0 })), &behind = Agent(&Person(u"SHGame.SHPawn", { -10, 0, 0 }));
            steps = &old, Whole(old, u"m_MaxFailedMoveTries") = 99;
            for (ScriptObject* const one : { &foes, &friends })
                Real(*one, u"m_MaximalDistance") = 100, Real(*one, u"m_AvoidingCoeficient") = 1;
            Real(friends, u"m_AvoidingCoeficientAttacker") = 2;
            Put(*memory, u"m_AllAgents", { &foe, &other, &behind }), Put(*memory, u"m_MyEnemies", { &foe });
            const auto way = [&](const Objects& how) { return Put(old, u"m_SteeringBehaviours", how), Path({ &Point({ 100, 0, 0 }) }, { 100, 0, 0 }), Go(), Wish(); };
            const Vector none = way({ &ahead }), left = way({ &ahead, &foes }), right = way({ &ahead, &friends });
            Expect(none.y == 0 && left.y < -5 && right.y > 5 && left.x < 200 && left.x > 50 && std::abs(left.x - right.x) < 0.01f, "round enemies on one side and friends on the other");
            const Vector still = way({ &foes });
            Yes(*now, u"m_Attacker") = true;
            const Vector attacks = way({ &ahead, &foes }), pushes = way({ &ahead, &friends });
            Expect(still == Vector{} && attacks.y == 0 && pushes.y > right.y, "who attacks goes to the enemy, and keeps further from friends");
        }

        void Shortening()
        {
            Ready();
            const auto points = [&] { return Objects{ &Point({ 100, 0, 0 }), &Point({ 0, 100, 0 }), &Point({ 0, 200, 0 }) }; };
            const auto left = [&](uint8_t how) { return Byte(*steps, u"m_DynamicPathReduction") = how, Path(points(), { 0, 200, 0 }), Real(*guide, u"m_MaximalPointOnPathDistance") = 0, Go(), Count(*path, u"m_Points") + Count(*path, u"m_VisitedPoints") * 10; };
            Real(*steps, u"m_InitialPathReduction") = 45;
            const int32_t never = left(0), always = left(1), free = left(2);
            ScriptObject& wall = Wall({ 0, 50, 0 });
            const int32_t walled = left(2);
            Expect(never == 3 && always == 12 && free == 12 && walled == 3 && Refused([&] { left(3); }, "has not begun"), "points that are as good as passed");
            Ground();
            const int32_t kept = left(3);
            Yes(*In(wall, u"CollisionComponent"), u"BlockNonZeroExtent") = Yes(*In(wall, u"CollisionComponent"), u"BlockZeroExtent") = false;
            Expect(kept == 3 && left(3) == 12, "or that one need not walk to");
            Yes(*In(wall, u"CollisionComponent"), u"BlockNonZeroExtent") = Yes(*In(wall, u"CollisionComponent"), u"BlockZeroExtent") = true;

            // The point ahead comes back when something is in the way
            Yes(*guide, u"m_CollisionCheckForSmoothingRequired") = true, Byte(*steps, u"m_DynamicPathReduction") = 0, Path({ &Point({}), &Point({ 0, 100, 0 }) }, { 0, 100, 0 }), Real(*guide, u"m_MaximalPointOnPathDistance") = 80, Go();
            const float part = Real(*path, u"m_GuideRelativePosition");
            Real(*path, u"m_GuideRelativePosition") = 0.9f, Go();
            Expect(part > 0.1f && part <= 0.4f && Wish() == Vector{}, "a point behind a wall");
            Way(wall, u"Location") = { 0, 5000, 0 };
            Path({ &Point({}) }, { 0, 100, 0 }), Real(*guide, u"m_MaximalPointOnPathDistance") = 80, Go();
            Expect(Count(*path, u"m_Points") == 0, "a path that ends at once");
            // Back over a point that was passed already
            Yes(*guide, u"m_CollisionCheckForSmoothingRequired") = true, Wall({ 100, 30, 0 }), Path({ &Point({}), &Point({ 100, 0, 0 }), &Point({ 100, 100, 0 }) }, { 100, 100, 0 }), Here({ 0, -50, 0 });
            Real(*guide, u"m_MaximalPointOnPathDistance") = 150, Go();
            Expect(Count(*path, u"m_Points") >= 1, "or before a corner");
        }

        void Remembering()
        {
            const auto kept = [&](ScriptObject& where) { return KeptInMind(machine, state, where, Name(u"Mark")); };
            ScriptObject &sets = Behaviour(u"SetMemoryData"), &all = AddTo(*for_all, u"Memory", Make(u"SHGameAI.SHAIServiceMemoryBase"));
            Of<ScriptName>(sets, u"m_MemoryTag") = Name(u"Mark"), Byte(sets, u"m_OperationProcess") = 1, In(sets, u"m_CustomObject") = info;
            const bool begins = Begin(sets) == kGoesOn && kept(*memory) == info;
            Yes(sets, u"m_RunOnlyOnceRequired") = true;
            const bool forgets = GoOn(sets) == kEnds && !kept(*memory);
            Yes(sets, u"m_UseMeAsCustomObjectRequired") = true, Byte(sets, u"m_MemoryType") = 1, Begin(sets);
            const bool of_all = kept(all) == me && !kept(*memory);
            Byte(sets, u"m_MemoryType") = 2, Begin(sets);
            Expect(begins && forgets && of_all && !In(sets, u"m_Memory"), "something to keep in mind");
            ScriptObject& stamps = Behaviour(u"TimeStamp");
            Of<ScriptName>(stamps, u"m_MemoryTag") = Name(u"Mark"), Begin(stamps);
            Expect(kept(*memory) != nullptr && GoOn(stamps) == kGoesOn, "a time to keep in mind");
        }

        void Wishing()
        {
            ScriptObject& holder = Part(u"OurGameAI.AIBehaviourDesireHolder");
            Objects wishes, deeds;
            for (const float strength : { 0.0f, 3.0f })
            {
                ScriptObject &wish = *wishes.emplace_back(&Part(u"OurGameAI.AIDesireSimple")), &deed = *deeds.emplace_back(&Part(u"OurGameAI.AIBehaviourEmpty"));
                Real(wish, u"m_BaseDesirability") = strength, In(wish, u"m_AssociatedBehaviour") = &deed, Byte(deed, u"m_Status") = kBegins;
            }
            Put(holder, u"m_SubDesires", wishes);
            const bool begins = Begin(holder) == kGoesOn && GoOn(holder) == kGoesOn && In(holder, u"m_Desire") == wishes[1] && Byte(*deeds[1], u"m_Status") == kGoesOn;
            Real(*wishes[0], u"m_BaseDesirability") = 1000, GoOn(holder);
            const bool stays = In(holder, u"m_Desire") == wishes[1];
            Real(*wishes[1], u"m_BaseDesirability") = 0, GoOn(holder);
            const bool other = In(holder, u"m_Desire") == wishes[0] && Byte(*deeds[1], u"m_Status") == kGone;
            Real(*wishes[0], u"m_BaseDesirability") = 0;
            const bool nothing = GoOn(holder) == kGoesOn && !In(holder, u"m_Desire");
            Yes(holder, u"m_TerminateWhenNoDesireCanBeSelectedRequired") = true;
            const bool over = GoOn(holder) == kEnds;
            ScriptObject &once = Behaviour(u"StopStaticCamera"); // it ends at once
            Byte(once, u"m_Status") = kBegins, In(*wishes[0], u"m_AssociatedBehaviour") = &once, Real(*wishes[0], u"m_BaseDesirability") = 5, Yes(holder, u"m_TerminateWhenBehaviourIsTerminatedRequired") = true;
            Begin(holder);
            Expect(begins && stays && other && nothing && over && GoOn(holder) == kEnds && !In(holder, u"m_Desire"), "what it wishes most, as long as it lasts");
        }

        void Passing()
        {
            ScriptObject &does = Behaviour(u"ExecuteCommand"), &like = Make(u"SHGameAI.SHAICommandWait"), &enemy = Person(u"SHGame.SHPawn"), &his = Agent(&enemy);
            const bool nothing = Begin(does) == kGoesOn && Given().empty();
            In(does, u"m_Template") = &like, Byte(like, u"m_Status") = 1, Begin(does);
            ScriptObject* const one = OneGiven();
            const bool own = one && one != &like && one->type == like.type && GoOn(does) == kGoesOn;
            Byte(*one, u"m_Status") = 3;
            const bool ends = GoOn(does) == kEnds;
            Of<ScriptName>(does, u"m_MemoryTag") = Name(u"Friend"), Whole(enemy, u"Health") = 1;
            Begin(does);
            ScriptObject& unheard = *Inside(machine, does, u"m_Command").Get<ScriptObject*>(u"m_AICommand");
            const bool nobody = Given().empty() && Byte(unheard, u"m_Status") != 1;
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestExternal"), u"m_ServiceID") = Name(u"ExternalCommunication"), KeepInMind(machine, state, *memory, Name(u"Friend"), &his), Begin(does);
            ScriptObject* const tells = At(*others, u"m_NewRequests");
            Expect(nothing && own && ends && nobody && Given().empty() && IsA(tells, u"SHGameAI.SHAIServiceRequestExternal") && In(*tells, u"m_Target") == &his && In(*tells, u"m_RequestToPass"), "a command, also for somebody else");
        }

        void Being()
        {
            const auto agent = [&](const char16_t* kind, ScriptObject* what) -> ScriptObject& {
                ScriptObject& one = Make(std::u16string(u"SHGameAI.AIAgent") + kind);
                return In(one, u"m_WrappedObject") = what, one;
            };
            const auto there = [&](ScriptObject& one) { return IsThere(machine, one); };
            ScriptObject &custom = agent(u"InteractCustomAction", info), &user = Agent(murphy), &point = Make(u"SHGame.InterestingPoint"), &bagged = agent(u"Inventory", bag);
            const bool no_user = !there(custom);
            In(custom, u"m_User") = &user;
            const bool other_way = !there(custom);
            Byte(custom, u"m_InteractionId") = 21;
            const bool plain = there(agent(u"", info)) && !there(agent(u"", nullptr)), off = !there(agent(u"InterestingPoint", &point));
            Yes(point, u"m_IsEnabled") = true;
            const bool on = there(agent(u"InterestingPoint", &point)), held = there(bagged) && !there(agent(u"Inventory", murphy));
            Yes(*murphy, u"bDeleteMe") = true;
            const bool gone = !there(bagged);
            Yes(*murphy, u"bDeleteMe") = false;
            ScriptObject &attacks = agent(u"Attacker", murphy), &blow = Make(u"SHGame.PawnActionAttackStandard");
            Byte(attacks, u"m_AgentPawnType") = 1;
            const bool calm = !there(attacks);
            In(attacks, u"m_AttackAction") = &blow, Whole(blow, u"m_Status") = 2, Yes(blow, u"m_IsBeingProcessed") = true;
            Expect(no_user && other_way && plain && off && on && held && gone && calm && there(attacks), "whether there still is what an agent stands for");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Following, &Test::Failing, &Test::Shortening, &Test::Older, &Test::Avoiding, &Test::Remembering, &Test::Wishing, &Test::Passing, &Test::Being })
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

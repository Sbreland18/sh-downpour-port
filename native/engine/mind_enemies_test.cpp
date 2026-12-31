// What enemies and others do once their mind has chosen (enemy_behaviours.cpp): each kind begins and goes on in the same made-up situation, and the
// commands that it gives are compared with those that are expected. No game data. The comparison with the original is native/parity/mind_parity.inl.

#include "mind_world.h"
#include "minds.h"

#include <cstdio>
#include <string>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        ScriptObject &foe = Person(u"SHGame.SHPawn", { 300, 0, 0 }), &enemy = Agent(&foe);

        Test()
        {
            In(*memory, u"m_PriorityEnemy") = &enemy;
            for (const char16_t* list : { u"m_Enemies", u"m_AllAgents" })
                Put(*memory, list, { &enemy });
            Way(*ways, u"m_RealPawnExtent") = { 30, 30, 80 };
            for (const char16_t* one : { u"Dodge", u"TurnAnimated", u"Gesture", u"CombatStart", u"StrafeStart", u"CloseCombatStart", u"AttackSpecial", u"ScreamerAttackScream" })
                Byte(Default((u"SHGameAI.SHAICommand" + std::u16string(one)).c_str()), u"m_Status") = 1; // new ones can be done
            for (const char16_t* one : { u"AIRequestPath", u"AIReqSpecificPosition", u"AIReqSpecificPositionAbove", u"AIReqSpecificPositionLineOfSightToTarget", u"AIReqRandomPosition", u"SHAIReqWeaponPosition" })
            {
                ScriptObject& request = Default((u"SHGameAI." + std::u16string(one)).c_str());
                Of<ScriptName>(request, u"m_ServiceID") = Name(u"Navigation"), In(request, u"m_Path") = &Make(u"SHGameAI.AIPath");
            }
            Byte(Default(u"SHGameAI.AICommandFollowPath"), u"m_Status") = Byte(Default(u"SHGameAI.AICommandFindPath"), u"m_Status") = 1;
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestExternal"), u"m_ServiceID") = Name(u"ExternalCommunication");
        }

        // A command in words: (one after the other), [at the same time]
        std::string Words(ScriptObject* command)
        {
            if (!command)
                return "none";
            const bool serial = IsA(command, u"OurGameAI.AICommandSerial");
            if (serial || IsA(command, u"OurGameAI.AICommandParallel"))
            {
                std::string all;
                for (ScriptObject* one : PartsOf(*command))
                    all += (all.empty() ? "" : " ") + Words(one);
                return (serial ? '(' : '[') + all + (serial ? ')' : ']');
            }
            std::string name;
            for (char16_t c : program.Name(machine.Use(command)->type->id))
                name += char(c);
            const size_t at = name.find("Command");
            return at == std::string::npos ? name : name.substr(at + 7);
        }
        std::string AllGiven()
        {
            std::string all;
            for (ScriptObject* one : Given())
                all += (all.empty() ? "" : ", ") + Words(one);
            return all;
        }

        // What services were asked in the meantime. All of it is done at once, so a way that was asked for is found
        std::string Answered()
        {
            std::string all;
            for (ScriptObject* service : { ways, others })
            {
                for (int32_t i = 0; i < Count(*service, u"m_NewRequests"); i++)
                {
                    ScriptObject& request = *At(*service, u"m_NewRequests", i);
                    Byte(request, u"m_Status") = 1;
                    ScriptObject& asked = IsA(&request, u"SHGameAI.SHAIServiceRequestExternal") ? *In(request, u"m_RequestToPass") : request; // passed on
                    Byte(asked, u"m_Status") = 1;
                    std::string name;
                    for (char16_t c : program.Name(machine.Use(&asked)->type->id))
                        name += char(c);
                    all += " ?" + name.substr(name.find("Req"));
                }
                Put(*service, u"m_NewRequests", {});
            }
            return all;
        }

        using Prepare = void (*)(Test&, ScriptObject&); // what is different this time, and what the behaviour is set to

        // One behaviour begins and has its turns; what a turn gave stands behind each bar
        void Does(const char* kind, Prepare prepare, int turns, const char* expected)
        {
            const std::string name = kind;
            ScriptObject& one = Part((u"SHGameAI." + std::u16string(name.begin(), name.end())).c_str());
            if (prepare)
                prepare(*this, one);
            Given();
            std::string did;
            try
            {
                const uint8_t life = Begin(one);
                did = AllGiven() + (life == kGoesOn ? "" : " ends");
                for (int i = 0; i < turns && Byte(one, u"m_Status") == kGoesOn; i++)
                {
                    GoOn(one);
                    did += (did.empty() ? "| " : " | ") + AllGiven() + Answered() + (Byte(one, u"m_Status") == kGoesOn ? "" : " ends");
                    Time(Real(*now, u"m_Time") + 1);
                }
            }
            catch (const std::exception& e)
            {
                did += " refused: " + std::string(e.what());
            }
            if (did != expected)
                std::printf("FAIL: %s did \"%s\", not \"%s\"\n", kind, did.c_str(), expected), failures++;
        }

        // ---- What is around ----

        ScriptObject& Points(const char16_t* tag, std::vector<ScriptObject*> all) // somebody remembers these
        {
            ScriptObject& list = Make(u"SHGameAI.UtilArrayOfAgents");
            Put(list, u"m_Array", all), KeepInMind(machine, state, *memory, Name(tag), &list);
            return list;
        }
        ScriptObject& Spot(const Vector& at, const char16_t* kind = u"SHGameAI.AIAgentActor") 
        {
            ScriptObject& place = Make(u"Engine.Actor");
            return Way(place, u"Location") = at, Agent(&place, kind);
        }
        void Knows(const char16_t* tag, ScriptObject* what) { KeepInMind(machine, state, *memory, Name(tag), what); }
        void Value(ScriptObject& o, const char16_t* name, float value) { Inside(machine, o, name).Get<float>(u"m_Value") = value; }
        void Number(ScriptObject& o, const char16_t* name, int32_t least, int32_t most) { Inside(machine, o, name).Get<int32_t>(u"m_MinValue") = least, Inside(machine, o, name).Get<int32_t>(u"m_MaxValue") = most; }
        void Near() { Way(foe, u"Location") = { 80, 0, 0 }; }
        void Attacked()
        {
            Knows(u"AI_ActualAttacker", &Agent(&foe, u"SHGameAI.AIAgentAttacker"));
            ScriptObject& ways = Make(u"SHGameAI.UtilArrayOfVectors");
            ResizeArray(ElementOf(machine, ways, u"m_Array"), List(ways, u"m_Array"), 2);
            reinterpret_cast<Vector*>(List(ways, u"m_Array").data)[0] = { 0, 0, 1 }, reinterpret_cast<Vector*>(List(ways, u"m_Array").data)[1] = { 0, 1, 0 };
            Knows(u"AI_GeneralDodges", &ways);
        }
    };

    using T = Test;
    using O = ScriptObject;
    constexpr auto kNobody = [](T& t, O&) { t.In(*t.memory, u"m_PriorityEnemy") = nullptr; };
    constexpr auto kNear = [](T& t, O&) { t.Near(); };

    const struct
    {
        const char* kind;
        T::Prepare prepare;
        int turns;
        const char* does;
    } kAll[] = {
        // They patrol, or use a place
        { "SHAIBehaviourPatrol", nullptr, 1, "| " },
        { "SHAIBehaviourPatrol", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_PatrolPointsMemTag") = t.Name(u"Points"), t.Points(u"Points", { &t.Spot({ 1000, 0, 0 }) }); }, 2, "| [Request (((FindPath FollowPath) Wait) Fail)] | " },
        { "SHAIBehaviourPatrol", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_PatrolPointsMemTag") = t.Name(u"Points"), t.Points(u"Points", { &t.Spot({ 1000, 0, 0 }, u"SHGameAI.AIAgentInteract") }); }, 1, "| [Request (((FindPath FollowPath) Request) Fail)]" },
        { "SHAIBehaviourPatrolAction", nullptr, 1, "|  ends" },
        { "SHAIBehaviourPatrolAction", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_MemTagForAction") = t.Name(u"It"), t.Knows(u"It", &t.Spot({ 9, 0, 0 }, u"SHGameAI.AIAgentInteractCustomAction")); }, 1, "[Request ((Interact Wait) Fail)] |  ends" },
        { "SHAIBehaviourUseAP", nullptr, 1, "|  ends" },
        { "SHAIBehaviourUseAP", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"It"), t.Knows(u"It", &t.Spot({ 9, 0, 0 }, u"SHGameAI.AIAgentInteract")); }, 1, "[Request ((Interact) Fail)] | " },
        { "SHAIBehaviourUseAP", [](T& t, O& o) { t.Yes(o, u"m_MoveThereFirstRequired") = true, t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"It"), t.Knows(u"It", &t.Spot({ 9, 0, 0 }, u"SHGameAI.AIAgentInteractCustomAction")); }, 1, "[Request ((FindPath FollowPath [Interact Request] Wait) Fail)] | " },
        { "SHAIBehaviourLeaveAP", nullptr, 1, "|  ends" },
        { "SHAIBehaviourLeaveAP", [](T& t, O&) { t.In(*t.now, u"m_ActionPoint") = &t.Spot({}); }, 1, "| SpecialAnim" },
        { "SHAIBehaviourSelectLeavePoint", nullptr, 1, "| " },
        // They go somewhere
        { "SHAIBehaviourMoveToSpecificNP", nullptr, 2, "|  ?RequestPath | FollowPath" },
        { "SHAIBehaviourFollow", nullptr, 1, "|  ends" },
        { "SHAIBehaviourFollowActor", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"Him"), t.Knows(u"Him", &t.enemy), t.Yes(o, u"m_GoDirectlyToTargetIfFailsRequired") = true; }, 1, "| (Not FollowPath)" },
        { "SHAIBehaviourFollowEnemy", nullptr, 1, "| (Not Wait)" },
        { "SHAIBehaviourFollowEnemy", kNobody, 1, "|  ends" },
        { "SHAIBehaviourFollowLeader", [](T& t, O&) { t.In(*t.memory, u"m_Leader") = &t.enemy; }, 1, "| (Not Wait)" },
        { "SHAIBehaviourFollowSphereOfInfluence", nullptr, 1, "|  ends" },
        { "SHAIBehaviourNapierMoveTo", nullptr, 1, "|  ends" },
        { "SHAIBehaviourNapierMoveTo", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_TargetMemTag") = t.Name(u"There"), t.Knows(u"There", &t.Spot({ 0, 900, 0 })); }, 1, "| (Not Wait)" },
        { "SHAIBehaviourNapierMoveTo", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_TargetMemTag") = t.Name(u"There"), t.Knows(u"There", &t.Spot({ 0, 900, 0 })), t.Real(o, u"m_DistanceToAvoidEnemy") = 500; }, 1, "| (Not Wait), TurnAt" },
        { "SHAIBehaviourStepAsideFriend", nullptr, 1, "| " },
        { "SHAIBehaviourStepAsideFriend", [](T& t, O& o) { t.Knows(u"AI_StepAsideTarget", &t.enemy), t.Real(o, u"m_MinDistance") = 100; }, 1, "| ((Not) Request)" },
        // They wait, or notice somebody
        { "SHAIBahaviourIdle", nullptr, 1, "| LookAt" },
        { "SHAIBehaviourGeneralNonCombatWait", nullptr, 1, "| " },
        { "SHAIBehaviourGeneralNonCombatWait", [](T& t, O& o) { t.Yes(o, u"m_LookRequired") = t.Yes(o, u"m_TurnRequired") = true; }, 1, "| LookAt, TurnAt" },
        { "SHAIBehaviourGeneralNonCombatWaitAndTurn", nullptr, 1, "| LookAt" },
        { "SHAIBehaviourGeneralNonCombatWaitAndTurn", [](T& t, O&) { t.Way(*t.In(*t.body, u"m_DirBody"), u"m_Act") = { -1, 0, 0 }; }, 1, "| TurnAnimated, LookAt" },
        { "SHAIBehaviourGeneralNonCombatEnemyMet", nullptr, 1, "([Gesture LookAt]) | " },
        { "SHAIBehaviourScreamerNonCombatEnemyMet", kNobody, 1, "(Wait) | " },
        { "SHAIBehaviourGeneralNonCombatScared", nullptr, 1, "| ([Gesture LookAt] Request Wait)" },
        { "SHAIBehaviourScreamerNonCombatScared", kNobody, 1, "| ([Gesture] Request Wait)" },
        { "SHAIBehaviourGeneralNonCombatEnemyClose", nullptr, 1, "| (Attack Wait)" },
        { "SHAIBehaviourGeneralNonCombatReposition", nullptr, 1, "| (Not (Request FollowPath) LookAt)" },
        { "SHAIBehaviourGeneralNonCombatReposition", [](T& t, O& o) { t.Real(o, u"m_RunDistance") = 9999, t.Value(o, u"m_WaitBeforeReposition", 2); }, 1, "| (Wait [(FindPath FollowPath) TurnAt] LookAt)" },
        // Those of a group
        { "SHAIBehaviourApplyForGroup", nullptr, 1, "|  ?RequestGroupBase" },
        { "SHAIBehaviourApplyForGroupPosition", nullptr, 1, "|  ?RequestScriptControlSetEnemy" },
        { "SHAIBehaviourGeneralCircleAroundEnemy", nullptr, 1, " refused: an arc of no parts" },
        { "SHAIBehaviourGeneralCircleAroundEnemy", [](T& t, O& o) { t.Whole(o, u"m_PathGranularity") = 4, t.Value(o, u"m_DesiredDistanceFromEnemy", 200); }, 2, "|  ?ReqSpecificPositionLineOfSightToTarget | [FollowPath LookAt TurnAt]" },
        { "SHAIBehaviourGeneralCircleAroundEnemy", kNobody, 1, "|  ends" },
        // They attack
        { "SHAIBehaviourExecuteAttackCommand", nullptr, 1, "Attack | " },
        { "SHAIBehaviourExecuteAttackCommand", [](T& t, O& o) { t.Byte(o, u"m_ActionType") = 3; }, 1, "AttackSpecial | " },
        { "SHAIBehaviourGeneralCombatFar", nullptr, 1, "|  ends" },
        { "SHAIBehaviourGeneralCombatFar", [](T& t, O& o) { t.Real(o, u"m_ChanceOfFarAttack") = 2; }, 1, "(Attack) | " },
        { "SHAIBehaviourFlirtCombatFar", [](T& t, O& o) { t.Real(o, u"m_ChanceOfFarAttack") = 2, t.Way(t.foe, u"Location") = { -300, 0, 0 }; }, 1, "(TurnAnimated Attack) | " },
        { "SHAIBehaviourGeneralCombatMedium", [](T& t, O& o) { Inside(t.machine, o, u"m_ChanceOfMediumAttack").Get<float>(u"m_ChanceOfTrue") = 2; }, 1, "(TurnAt [Attack] Wait) | " },
        { "SHAIBehaviourGeneralCombatClose", nullptr, 1, "|  ?ReqSpecificPosition" },
        { "SHAIBehaviourGeneralCombatClose", [](T& t, O& o) { t.Near(), t.Real(o, u"m_DistAttack") = 100, t.Number(o, u"m_AttackChainMaximum", 2, 2), t.Value(o, u"m_DelayAfterAttack", 1); }, 3, "| Attack |  | " },
        { "SHAIBehaviourGeneralCombatClose", [](T& t, O& o) { t.Near(), t.Real(o, u"m_DistAttack") = 100, t.Number(o, u"m_AttackChainMaximum", 1, 1), t.Real(o, u"m_RepositionAfterAttackChance") = 2; }, 1, "| (Attack [(FindPath FollowPath) LookAt TurnAt])" },
        { "SHAIBehaviourGeneralCombatClose", [](T& t, O& o) { t.Near(), t.Real(o, u"m_DistAttack") = 100, t.Number(o, u"m_AttackChainMaximum", 1, 1), t.Yes(o, u"m_TerminationAfterAttackChainRequired") = true; }, 1, "| (Attack)" },
        { "SHAIBehaviourGeneralCombatClose", [](T& t, O& o) { t.Number(o, u"m_AttackChainMaximum", 1, 1), t.Value(o, u"m_DelayAfterRunning", 3); }, 3, "|  ?ReqSpecificPosition | [LookAt Wait] | " },
        { "SHAIBehaviourGeneralDefend", nullptr, 1, "|  ends" },
        { "SHAIBehaviourGeneralDefend", [](T& t, O&) { t.Attacked(); }, 1, "Dodge | " },
        { "SHAIBehaviourGeneralCombatCloseContest", nullptr, 1, "|  ends" },
        { "SHAIBehaviourGeneralCombatCloseContestStart", nullptr, 1, "Request | " },
        { "SHAIBehaviourGeneralCombatCloseContestStop", nullptr, 1, "|  ends" },
        { "SHAIBehaviourGeneralCombatCloseContestStop", [](T& t, O& o) { t.In(*t.now, u"m_CloseCombatEnemy") = &t.enemy, t.In(o, u"m_MyAction") = &t.Make(u"SHGame.PawnActionTurn"), t.In(o, u"m_EnemyAction") = &t.Make(u"SHGame.PawnActionTurn"); }, 1, "Request | " },
        // The screamers
        { "SHAIBehaviourScreamer_Idle", nullptr, 1, "| " },
        { "SHAIBehaviourScreamerNonCombatWait", nullptr, 1, "| ([Gesture LookAt] Wait)" },
        { "SHAIBehaviourScreamerNonCombatEnemyClose", nullptr, 1, "| (Attack Wait)" },
        { "SHAIBehaviourScreamerNonCombatReposition", nullptr, 1, "| (Not (Request FollowPath) LookAt)" },
        { "SHAIBehaviourScreamerCombatClose", nullptr, 1, "| [Gesture LookAt Wait]" },
        { "SHAIBehaviourScreamerCombatClose", [](T& t, O& o) { t.Near(), t.Real(o, u"m_DistAttackClaw") = 100, t.Number(o, u"m_ConsecutiveAttackMaximum", 2, 2); }, 3, "| Attack |  | " },
        { "SHAIBehaviourScreamerCombatClose", [](T& t, O& o) { t.Near(), t.Real(o, u"m_DistAttackClaw") = 100, t.Number(o, u"m_ConsecutiveAttackMaximum", 1, 1), t.Real(o, u"m_RepositionAfterAttackClawsChance") = 2; }, 1, "| (Attack [(FindPath FollowPath) LookAt TurnAt])" },
        { "SHAIBehaviourScreamerCombatClose", [](T& t, O& o) { t.Real(o, u"m_RunningMustFinishAt") = 99; }, 1, "| ((FindPath FollowPath))" },
        { "SHAIBehaviourScreamerCombatMedium", [](T& t, O& o) { Inside(t.machine, o, u"m_ChanceOfJump").Get<float>(u"m_ChanceOfTrue") = 2; }, 1, "(TurnAt [Attack] Wait) | " },
        { "SHAIBehaviourScreamerCombatFar", nullptr, 1, "|  ends" },
        { "SHAIBehaviourScreamerCombatFar", [](T& t, O& o) { t.Real(o, u"m_ChanceOfScream") = 2; }, 1, "([ScreamerAttackScream LookAt]) | " },
        { "SHAIBehaviourScreamerDefend", nullptr, 1, "| " },
        { "SHAIBehaviourScreamerDefend", [](T& t, O&) { t.Attacked(); }, 1, "| ([Wait LookAt] Dodge)" },
        { "SHAIBehaviourScreamerJumpAndBite", nullptr, 2, "|  ?RequestCloseCombatStart | Attack" },
        // Others
        { "SHAIBehaviourAvoidEnemy", nullptr, 2, "|  ?ReqRandomPosition | FollowPath" },
        { "SHAIBehaviourBlind", nullptr, 3, "|  ?ReqRandomPosition | (FollowPath) | " },
        { "SHAIBehaviourFightMelee", nullptr, 1, "| FollowPath" },
        { "SHAIBehaviourFightMelee", kNear, 1, "| (CombatStart [TurnAt Attack] Wait)" },
        { "SHAIBehaviourFindWeapon", nullptr, 2, "|  ?ReqWeaponPosition | (FollowPath PickUp)" },
        { "SHAIBehaviourFlirtCombatFlee", nullptr, 1, "|  ends" },
        { "SHAIBehaviourSetState", nullptr, 1, "| CombatStart, StrafeStart" },
        { "SHAIBehaviourSetState", [](T& t, O& o) { t.Byte(o, u"m_ModeCombat") = 2, t.Byte(o, u"m_ModeStrafe") = 2, t.Yes(*t.now, u"m_InCombat") = t.Yes(*t.now, u"m_InStrafeMode") = true; }, 1, "| CombatStop, StrafeStop" },
        { "SHAIBehaviourTakeOut", nullptr, 1, "| " },
        { "SHAIBehaviourRoofMovement", [](T& t, O& o) { t.Real(o, u"m_RestartPathfindingDelayWhenIdling") = 5; }, 2, "|  ?ReqSpecificPositionAbove | FollowPath" },
        { "SHAIBehaviourSpawnBats", nullptr, 1, "PawnAction | " },
        { "SHAIBehaviourSpawnBats", kNobody, 1, "|  ends" },
        { "SHAIBehaviourSelectPriorityEnemy", nullptr, 1, "| " },
    };
}

int main()
{
    int failures = 0;
    for (const auto& [kind, prepare, turns, does] : kAll)
        try
        {
            Test t; // each has its own world
            t.Does(kind, prepare, turns, does);
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s: %s\n", kind, e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}

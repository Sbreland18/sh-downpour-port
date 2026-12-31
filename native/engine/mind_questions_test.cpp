// What a mind asks itself about enemies, others and places around it (conditions.cpp): each question once with the answer no, and once with yes.
// Everything is made up; no game data. The comparison with the original is native/parity/mind_parity.inl.

#include "conditions.h"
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
            In(*memory, u"m_PriorityEnemy") = &enemy, Way(foe, u"Location") = { 300, 0, 0 };
        }
        void Knows(const char16_t* tag, ScriptObject* what) { KeepInMind(machine, state, *memory, Name(tag), what); }
        ScriptObject& Many(const char16_t* tag, std::vector<ScriptObject*> all, const char16_t* kind = u"SHGameAI.UtilArrayOfAgents")
        {
            ScriptObject& list = Make(kind);
            return Put(list, u"m_Array", all), Knows(tag, &list), list;
        }
        ScriptObject& Sphere(const char16_t* kind) { return Agent(&Make(u"SHGameAI.SHAISphereOfInfluence" + std::u16string(kind)), u"SHGameAI.AIAgentActor"); }
        ScriptObject& Use(const char16_t* kind) // an action point that somebody is at
        {
            ScriptObject& point = Make(kind);
            return In(*now, u"m_ActionPoint") = &Agent(&point, u"SHGameAI.AIAgentInteract"), point;
        }
        ScriptObject& Attacked()
        {
            ScriptObject &attacker = Agent(&foe, u"SHGameAI.AIAgentAttacker"), &blow = Make(u"SHGame.PawnActionAttackStandard");
            In(attacker, u"m_AttackAction") = &blow, Whole(blow, u"m_Status") = 2, Yes(blow, u"m_IsBeingProcessed") = true;
            return Knows(u"AI_ActualAttacker", &attacker), blow;
        }
        void Moves(ScriptObject& who, const Vector& way) { Way(who, u"Velocity") = way; }

        using Prepare = void (*)(Test&, ScriptObject&);
        void Asks(const char* kind, Prepare prepare, bool expected)
        {
            const std::string name = kind;
            ScriptObject& question = Part((u"SHGameAI.SHAIState" + std::u16string(name.begin(), name.end())).c_str());
            if (prepare)
                prepare(*this, question);
            const bool answer = HoldsAsWanted(machine, state, question);
            Yes(question, u"m_Negated") = true;
            const bool other = HoldsAsWanted(machine, state, question); // which must be the opposite
            if (answer != expected || other == expected)
                std::printf("FAIL: %s: %d and %d, not %d and %d\n", kind, answer, other, expected, !expected), failures++;
        }
    };

    using T = Test;
    using O = ScriptObject;
    constexpr auto kNobody = [](T& t, O&) { t.In(*t.memory, u"m_PriorityEnemy") = nullptr; };

    const struct
    {
        const char* kind;
        T::Prepare prepare;
        bool answer;
    } kAll[] = {
        // Where the enemy is
        { "ActorClose", nullptr, false },
        { "ActorClose", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_ActorMemTag") = t.Name(u"Him"), t.Knows(u"Him", &t.enemy), t.Real(o, u"m_Distance") = 299; }, false },
        { "ActorClose", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_ActorMemTag") = t.Name(u"Him"), t.Knows(u"Him", &t.enemy), t.Real(o, u"m_Distance") = 300; }, true },
        { "EnemySpecificPosition", kNobody, false },
        { "EnemySpecificPosition", [](T& t, O& o) { t.Real(o, u"m_MaxDistance") = 400, t.Yes(o, u"m_ShouldBeCosOfMyDirToEnemyGreater") = true; }, true },
        { "EnemySpecificPosition", [](T& t, O& o) { t.Real(o, u"m_MaxDistance") = 300, t.Yes(o, u"m_ShouldBeCosOfMyDirToEnemyGreater") = true; }, false },
        { "EnemySpecificPosition", [](T& t, O& o) { t.Real(o, u"m_MaxDistance") = 400; }, false }, // the enemy is to be behind
        { "EnemySpecificPosition", [](T& t, O& o) { t.Real(o, u"m_MaxDistance") = 400, t.Yes(o, u"m_ShouldBeCosOfMyDirToEnemyGreater") = t.Yes(o, u"m_NoCollisionTowardTargetRequired") = t.Yes(o, u"m_UseCustomExtentRequired") = true, t.Wall({ 150, 0, 0 }); }, false },
        { "NoCollisionTowardEnemy", kNobody, false },
        { "NoCollisionTowardEnemy", [](T& t, O& o) { t.Yes(o, u"m_UseCustomExtentRequired") = true, t.Whole(o, u"m_PreprocessedFlags") = 9438; }, true },
        { "NoCollisionTowardEnemy", [](T& t, O& o) { t.Yes(o, u"m_UseCustomExtentRequired") = true, t.Whole(o, u"m_PreprocessedFlags") = 9438, t.Wall({ 150, 0, 0 }); }, false },
        { "EnemyBelow", kNobody, false },
        { "EnemyBelow", [](T& t, O& o) { t.Way(o, u"m_LastCheckResult") = { 300, 50, 0 }, t.Real(o, u"m_Distance") = 60; }, true }, // it has not moved since it looked
        { "EnemyBelow", [](T& t, O& o) { t.Way(o, u"m_LastCheckResult") = { 300, 50, 0 }, t.Real(o, u"m_Distance") = 40; }, false },
        { "CorrectGroupPosition", kNobody, true },
        { "CorrectGroupPosition", [](T& t, O& o) { t.Way(*t.now, u"m_DirectionFromEnemy") = { -1, 0, 0 }, t.Real(o, u"m_DistFromEnemy") = 100, t.Real(o, u"m_MaxDistanceFromCorrectPosition") = 50; }, false },
        { "CorrectGroupPosition", [](T& t, O& o) { t.Way(*t.now, u"m_DirectionFromEnemy") = { -1, 0, 0 }, t.Real(o, u"m_DistFromEnemy") = 300, t.Real(o, u"m_MaxDistanceFromCorrectPosition") = 350; }, true },
        // Spheres
        { "EnemyIsInSphereOfInfluence", nullptr, false },
        { "EnemyIsInSphereOfInfluence", [](T& t, O& o) { t.Put(t.enemy, u"m_SpheresOfInfluence", { &t.Sphere(u"FleeZone") }), t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone"); }, true },
        { "EnemyIsInSphereOfInfluence", [](T& t, O& o) { t.Put(t.enemy, u"m_SpheresOfInfluence", { &t.Sphere(u"FleeZone") }), t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceRepulsor"); }, false },
        { "IsInSphereOfInfluence", nullptr, false },
        { "IsInSphereOfInfluence", [](T& t, O& o) { t.Put(*t.me, u"m_SpheresOfInfluence", { &t.Sphere(u"FleeZone") }), t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone"); }, true },
        { "EnemyIsInMySphereOfInfluence", nullptr, false },
        { "EnemyIsInMySphereOfInfluence", [](T& t, O& o) {
             O& both = t.Sphere(u"FleeZone");
             t.Put(*t.me, u"m_PotencialSpheresOfInfluence", { &both }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &both }), t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone");
         }, true },
        { "EnemyIsInMySphereOfInfluence", [](T& t, O& o) {
             O& both = t.Sphere(u"FleeZone"); // but I am not there
             t.Put(*t.me, u"m_PotencialSpheresOfInfluence", { &both }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &both }), t.Yes(o, u"m_IAmThereToo") = true, t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone");
         }, false },
        { "EnemyIsInMyRepulsor", kNobody, false },
        { "EnemyIsInMyRepulsor", [](T& t, O& o) {
             O& both = t.Sphere(u"Repulsor");
             t.Put(*t.me, u"m_PotencialSpheresOfInfluence", { &both }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &both }), t.Byte(*t.In(both, u"m_WrappedObject"), u"m_BehaviourType") = t.Byte(o, u"m_BehaviourType") = 1;
         }, true },
        { "EnemyIsInMyRepulsor", [](T& t, O&) {
             O& both = t.Sphere(u"Repulsor");
             t.Put(*t.me, u"m_PotencialSpheresOfInfluence", { &both }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &both }), t.Byte(*t.In(both, u"m_WrappedObject"), u"m_BehaviourType") = 1;
         }, false },
        { "EnemyIsInBossWheelmanZone", nullptr, false },
        { "EnemyIsInBossWheelmanZone", [](T& t, O& o) {
             O& zone = t.Sphere(u"BossWheelman");
             t.Put(t.enemy, u"m_SpheresOfInfluence", { &zone }), t.Byte(*t.In(zone, u"m_WrappedObject"), u"m_ZoneType") = t.Byte(o, u"m_ZoneType") = 2;
         }, true },
        { "AreInTheSameSphereOfInfluence", kNobody, false },
        { "AreInTheSameSphereOfInfluence", [](T& t, O& o) {
             O& both = t.Sphere(u"FleeZone");
             t.Put(*t.me, u"m_SpheresOfInfluence", { &both }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &both }), t.In(o, u"m_SphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone");
         }, true },
        { "AreInAssociatedSpheresOfInfluence", nullptr, false },
        { "AreInAssociatedSpheresOfInfluence", [](T& t, O& o) {
             O &mine = t.Sphere(u"FleeZone"), &its = t.Sphere(u"Repulsor");
             t.Put(*t.me, u"m_SpheresOfInfluence", { &mine }), t.Put(t.enemy, u"m_AllSpheresThatCoverMe", { &its }), t.Put(*t.In(mine, u"m_WrappedObject"), u"m_AssociatedSpheres", { t.In(its, u"m_WrappedObject") });
             t.In(o, u"m_MySphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceFleeZone"), t.In(o, u"m_EnemySphereOfInfluence") = t.Class(u"SHGameAI.SHAISphereOfInfluenceRepulsor");
         }, true },
        // What the enemy does, and what is known of them
        { "UnderAttack", nullptr, false },
        { "UnderAttack", [](T& t, O& o) { t.Attacked(), Inside(t.machine, o, u"m_Chance").Get<float>(u"m_ChanceOfTrue") = 2; }, true },
        { "UnderAttack", [](T& t, O& o) { t.Attacked(), Inside(t.machine, o, u"m_Chance").Get<float>(u"m_ChanceOfTrue") = 2, t.Yes(o, u"m_CheckEffectiveRangeRequired") = true; }, false },
        { "UnderAttack", [](T& t, O& o) { t.Attacked(), Inside(t.machine, o, u"m_Chance").Get<float>(u"m_ChanceOfTrue") = 2, t.Yes(o, u"m_InSwingPhase") = true; }, false },
        { "UnderAttack", [](T& t, O& o) { t.Yes(t.Attacked(), u"m_SwingPhase") = t.Yes(o, u"m_InSwingPhase") = true, Inside(t.machine, o, u"m_Chance").Get<float>(u"m_ChanceOfTrue") = 2; }, true },
        { "EnemyFirstMet", kNobody, false },
        { "EnemyFirstMet", nullptr, true },
        { "EnemyFirstMet", [](T& t, O&) { t.Many(u"AI_KnownEnemies", { &t.enemy }, u"OurGameAI.UtilArrayOfObjects"); }, false },
        { "EnemyInCloseCombat", kNobody, false },
        { "EnemyInCloseCombat", nullptr, false },
        // Others
        { "StepAsideFriend", nullptr, false },
        { "StepAsideFriend", [](T& t, O& o) { t.Put(*t.memory, u"m_Friends", { &t.enemy }), t.Moves(t.foe, { -400, 0, 0 }), t.Real(o, u"m_MaxDistance") = 50; }, true },
        { "StepAsideFriend", [](T& t, O& o) { t.Put(*t.memory, u"m_Friends", { &t.enemy }), t.Moves(t.foe, { 400, 0, 0 }), t.Real(o, u"m_MaxDistance") = 50; }, false }, // they go away
        { "StepAsideFriend", [](T& t, O& o) { t.Put(*t.memory, u"m_Neutrals", { &t.enemy }), t.Moves(t.foe, { -400, 400, 0 }), t.Real(o, u"m_MaxDistance") = 50; }, false }, // or past
        { "NapierRunToAP", nullptr, false },
        { "NapierRunToAP", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_ActorMemTag") = t.Name(u"It"), t.Knows(u"It", &t.enemy), t.In(*t.memory, u"m_PriorityEnemy") = nullptr; }, true },
        // What is remembered
        { "MemObjectNumber", nullptr, false },
        { "MemObjectNumber", [](T& t, O& o) { t.In(o, u"m_Memory") = t.memory, t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"All"), t.Many(u"All", { &t.enemy, t.me }), t.Whole(o, u"m_Number") = 2, t.Byte(o, u"m_Operation") = 2; }, true },
        { "MemObjectNumber", [](T& t, O& o) { t.In(o, u"m_Memory") = t.memory, t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"All"), t.Many(u"All", { &t.enemy, t.me }), t.Whole(o, u"m_Number") = 2, t.Byte(o, u"m_Operation") = 4; }, false },
        { "MemObjectNumber", [](T& t, O& o) { t.In(o, u"m_Memory") = t.memory, t.Of<ScriptName>(o, u"m_MemoryTag") = t.Name(u"All"), t.Knows(u"All", &t.enemy), t.Whole(o, u"m_Number") = 2; }, true }, // one is less than two
        { "IsPatrollingPossible", nullptr, false },
        { "IsPatrollingPossible", [](T& t, O& o) { t.Of<ScriptName>(o, u"m_PatrolPointsMemTag") = t.Name(u"Points"), t.Many(u"Points", { &t.enemy }); }, true },
        // Where somebody is
        { "IsInVolume", nullptr, false },
        { "IsOnActionComponent", nullptr, false },
        { "IsInMovingOnTrajectory", nullptr, false },
        { "IsInMovingOnTrajectory", [](T& t, O&) { t.Use(u"SHGame.ActionPoint2_Trajectory"); }, true },
        { "CanSpawnPawn", nullptr, true },
        { "StaticCamera", nullptr, false },
        { "StaticCamera", [](T& t, O&) { t.Yes(*t.input, u"m_CameraStatic") = true; }, true },
        // What the player does
        { "PlayerIdle", nullptr, true },
        { "PlayerIdle", [](T& t, O& o) { t.Real(o, u"m_MinDelayTime") = 1; }, false },
        { "PlayerIdle", [](T& t, O&) { t.Put(*t.input, u"m_InputRequests", { &t.Make(u"SHGame.SHAIServiceRequestInput") }); }, false },
        { "ScriptedInput", nullptr, false },
        { "ScriptedInput", [](T& t, O&) { t.In(*t.now, u"m_ScriptedInput") = &t.Make(u"SHGameAI.SHAIServiceRequestScriptedInput"); }, true },
    };
}

int main()
{
    int failures = 0;
    for (const auto& [kind, prepare, answer] : kAll)
        try
        {
            Test t; // each has its own world
            t.Asks(kind, prepare, answer);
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

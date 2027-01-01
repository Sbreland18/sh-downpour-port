// What monsters with attacks of their own do for their minds (mind_deeds_monsters.cpp), the waves of the Bogeyman's hammer and of his call, and the scream
// that stuns (monsters.h), with made-up people and no game data.

#include "components.h"
#include "mind_body.h"
#include "mind_world.h"
#include "monsters.h"

#include <cmath>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;

    bool Near(const Vector& a, const Vector& b) { return std::abs(a.x - b.x) < 1e-2f && std::abs(a.y - b.y) < 1e-2f && std::abs(a.z - b.z) < 1e-2f; }

    struct Test : MindWorld
    {
        // Somebody in a cylinder that others run into
        void Solid(ScriptObject& who)
        {
            ScriptObject& c = Make(u"Engine.CylinderComponent");
            Yes(*info, u"bBegunPlay") = Yes(who, u"bMovable") = Yes(who, u"bCollideActors") = Yes(who, u"bBlockActors") = true, Real(who, u"DrawScale") = 1, Way(who, u"DrawScale3D") = { 1, 1, 1 };
            Way(c, u"Scale3D") = { 1, 1, 1 }, Real(c, u"Scale") = Real(c, u"BoundsScale") = 1, Put(who, u"Components", { &c }), In(who, u"CollisionComponent") = &c;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                Yes(c, flag) = true;
            Real(c, u"CollisionRadius") = 20, Real(c, u"CollisionHeight") = 60, AttachComponent(machine, state, c, &who, ActorToWorld(machine, who));
        }
        std::vector<ScriptObject*> AllMade(const char16_t* kind) // while the test ran
        {
            std::vector<ScriptObject*> all;
            for (const ScriptObject& one : world.Made())
                if (one.type && one.type->id == program.Find(kind))
                    all.push_back(const_cast<ScriptObject*>(&one));
            return all;
        }
        Members Harm(size_t i) { return Inside(machine, *AllMade(u"SHGameAI.SHAIDamageInfo").at(i), u"m_PawnDamageInfo"); }

        void Deeds()
        {
            ScriptObject& enemy = Person(u"SHGame.SHPawn", { 100, 0, 0 });
            ScriptObject &agent = Agent(&enemy), &me_too = Person(u"SHGame.SHPawn", { 0, 0, 0 });
            In(*bridge, u"m_Pawn") = &me_too;
            const auto service = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& one = Service(kind, kind);
                for (const char16_t* name : { u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_Position", u"m_PosHead", u"m_PosHands", u"m_PosBody", u"m_ActionSuccess", u"m_ActionFail" })
                    In(one, name) = In(*body, name);
                return one;
            };
            const auto does = [&](ScriptObject& who, const char16_t* command, const char16_t* field, const char16_t* name) {
                ScriptObject& one = Make(command);
                Of<ScriptName>(one, field) = Name(name);
                if (!IsA(&one, u"SHGameAI.SHAICommandBodyAnim"))
                    In(one, u"m_Target") = &agent;
                return DeedFor(machine, state, who, &one);
            };
            const auto attacks = [&](ScriptObject& who, const char16_t* name) { return does(who, u"SHGameAI.SHAICommandAttack", u"m_Weapon", name); };
            const auto gestures = [&](ScriptObject& who, const char16_t* name) { return does(who, u"SHGameAI.SHAICommandGesture", u"m_AnimName", name); };
            const auto poses = [&](ScriptObject& who, const char16_t* name) { return does(who, u"SHGameAI.SHAICommandBodyAnim", u"m_AnimID", name); };
            const auto is = [&](ScriptObject* action, const char16_t* kind, const char16_t* which, uint8_t type) { return IsA(action, kind) && Byte(*action, which) == type; };

            ScriptObject& bogeyman = service(u"SHGameAI.SHAIServiceResourcesBogeyman");
            Way(*In(*body, u"m_PosBody"), u"m_Act") = { 100, 50, 0 };
            ScriptObject* const swing = attacks(bogeyman, u"BogeymanAttackSwing");
            Expect(is(swing, u"SHGame.BogeymanActionAttack", u"m_AttackType", 1) && In(*swing, u"m_Target") == &enemy && Near(Way(*swing, u"m_TargetPosition"), { 100, 0, 0 }) && Near(Way(*swing, u"m_Direction"), { 0, -1, 0 }), "the Bogeyman swings his hammer at somebody");
            Expect(is(attacks(bogeyman, u"BogeymanAttackNormal"), u"SHGame.BogeymanActionAttack", u"m_AttackType", 0) && is(attacks(bogeyman, u"BogeymanAttackShockWave"), u"SHGame.BogeymanActionAttack", u"m_AttackType", 2) && is(attacks(bogeyman, u"BogeymanAttackHeal"), u"SHGame.BogeymanActionAttack", u"m_AttackType", 3) && !attacks(bogeyman, u"Dance"),
                   "his other blows, and none that he does not know");

            ScriptObject& flirt = service(u"SHGameAI.SHAIServiceResourcesFlirt");
            Expect(is(attacks(flirt, u"GeneralCloseAttack"), u"SHGame.FlirtActionAttack", u"AttackType", 4) && is(attacks(flirt, u"FlirtFarAttackRunAndKick"), u"SHGame.FlirtActionAttack", u"AttackType", 1) && is(attacks(flirt, u"FlirtFarAttackRunAndJumpOver"), u"SHGame.FlirtActionAttack", u"AttackType", 3), "kicks and jumps");

            ScriptObject& miner = service(u"SHGameAI.SHAIServiceResourcesMiner");
            Way(*In(*body, u"m_PosHead"), u"m_Act") = { 0, 0, 90 }, Way(*In(*body, u"m_DirHead"), u"m_Act") = { 0, 0, -1 };
            ScriptObject* const from_above = attacks(miner, u"MinerAttackFromTheRoof");
            Expect(is(attacks(miner, u"MinerCloseAttackSlow"), u"SHGame.MinerActionAttack", u"m_AttackType", 1) && is(from_above, u"SHGame.MinerActionAttack", u"m_AttackType", 0) && !In(*from_above, u"m_Target") && Near(Way(*from_above, u"m_TargetPosition"), { 0, 0, -110 }) && !attacks(miner, u"Dance"),
                   "a miner hits, also down from the roof at nobody in particular");
            Expect(IsA(poses(miner, u"Stand"), u"SHGame.PawnActionStand") && IsA(poses(miner, u"StandLow"), u"SHGame.PawnActionStandLow") && IsA(poses(miner, u"Crouch"), u"SHGame.PawnActionCrouch") && poses(miner, u"JumpUp") == In(miner, u"m_ActionFail"), "he stands, and cannot jump up where there is no ceiling");
            ScriptObject& ceiling = Make(u"Engine.Actor");
            Way(ceiling, u"Location") = { 0, 0, 560 }, Solid(ceiling);
            ScriptObject* const jumps = poses(miner, u"JumpUp");
            Expect(IsA(jumps, u"SHGame.MinerActionJumpUp") && std::abs(Way(*jumps, u"m_Destination").z - 495) < 1, "but to just below one that there is");
            Way(me_too, u"Location") = { 300, 0, 0 }; // nothing above
            In(me_too, u"Base") = &enemy;
            ScriptObject* const off = poses(miner, u"GetOffThePawnIAmStandingOn");
            Expect(is(off, u"SHGame.MinerActionAttack", u"m_AttackType", 3) && In(*off, u"m_Target") == &enemy, "and hits the one on whom he stands");

            ScriptObject &napier = service(u"SHGameAI.SHAIServiceResourcesNapier"), &prisoner = service(u"SHGameAI.SHAIServiceResourcesPrisoner"), &doll = service(u"SHGameAI.SHAIServiceResourcesShadowDoll");
            ScriptObject* const scared = gestures(napier, u"GenericScaredAnimation");
            Expect(is(scared, u"SHGame.NapierActionSpecial", u"m_ActionType", 0) && In(*scared, u"m_Target") == &enemy, "Napier is scared");
            Expect(IsA(poses(prisoner, u"CombatPose"), u"SHGame.PawnActionCombatStart") && IsA(poses(prisoner, u"ChargePose"), u"SHGame.PawnActionChargeStart") && IsA(gestures(prisoner, u"PrisonerGestureAfterAttack"), u"SHGame.PawnActionPlayGesture") && IsA(poses(prisoner, u"PrisonerGestureAfterAttack"), u"SHGame.PawnActionPlayGesture"), "how a prisoner stands");
            Expect(IsA(poses(doll, u"ChangePose"), u"SHGame.ShadowActionSpecial"), "a shadow of a doll moves");

            ScriptObject& screamer = service(u"SHGameAI.SHAIServiceResourcesScreamer");
            ScriptObject *const bites = attacks(screamer, u"ScreamerMediumAttackWithBite"), *const jumps_at = attacks(screamer, u"ScreamerJump");
            Expect(IsA(attacks(screamer, u"ScreamerScream"), u"SHGame.PawnActionAttackSpecial") && is(bites, u"SHGame.ScreamerActionAttack", u"m_AttackType", 1) && is(attacks(screamer, u"ScreamerMediumAttack"), u"SHGame.ScreamerActionAttack", u"m_AttackType", 0), "a screamer screams and hits");
            Expect(IsA(jumps_at, u"SHGame.PawnActionStartCloseCombat") && In(*jumps_at, u"m_Enemy") == &enemy && Yes(*jumps_at, u"m_AmIAnAttacker"), "jumps at somebody");
            Expect(is(gestures(screamer, u"GenericLookAtEnemyAnimation"), u"SHGame.ScreamerActionSpecial", u"m_ActionType", 2) && is(gestures(screamer, u"GenericScaredAnimation"), u"SHGame.ScreamerActionSpecial", u"m_ActionType", 5) && is(poses(screamer, u"GenericIdleAnimation"), u"SHGame.ScreamerActionSpecial", u"m_ActionType", 0) &&
                       is(poses(screamer, u"GenericLookAroundAnimation"), u"SHGame.ScreamerActionSpecial", u"m_ActionType", 1),
                   "looks at them, is afraid, waits and looks around");
            Way(me_too, u"Location") = { 0, 0, 0 }, In(enemy, u"Controller") = player;
            Expect(!attacks(screamer, u"ScreamerBite") && Near(Harm(0).Get<Vector>(u"m_Location"), { 0, 0, 140 }) && AllMade(u"SHGameAI.SHAIServiceRequestDamage").size() == 1, "and who is bitten is hurt at once");
        }

        void Waves()
        {
            ScriptObject &he = Person(u"SHGame.SHPawnBogeymanBase"), &blow = Make(u"SHGame.BogeymanActionAttack"), &holder = Make(u"SHGame.SocketDataInstanceComponent"), &slam = Make(u"SHGame.SocketData_ParticleSoundEffect"), &sparks = Make(u"Engine.ParticleSystemComponent");
            Way(*murphy, u"Location") = { 300, 0, 0 }, Solid(*murphy), Solid(he), In(*murphy, u"Mesh") = mesh;
            In(he, u"SocketDataInstances") = &holder, Of<ScriptName>(slam, u"DataName") = Name(u"AttackSlam");
            state.socket_effects[&holder] = std::vector<EngineState::SocketEffect>(1);
            EngineState::SocketEffect& effect = state.socket_effects[&holder][0];
            effect.what = &slam, effect.mesh = mesh, effect.ticks = true, effect.sparks = &sparks;
            int32_t& wave = Inside(machine, he, u"m_EffectInstance").Get<int32_t>(u"Dummy");
            Real(he, u"m_HammerSmashSpeed") = 1000, Real(he, u"m_HammerSmashDistance") = 600, Real(he, u"m_HammerSmashRadius") = 30, Whole(he, u"m_HammerSmashDamage") = 25, Real(he, u"m_CallShockWaveRadius") = -1;

            TellBogeyman(machine, state, he, holder, 0);
            Expect(wave == 0, "without a blow there is no wave");
            Put(he, u"m_ActiveActions", { &blow }), Whole(blow, u"m_Status") = 2, In(blow, u"m_Target") = murphy;
            TellBogeyman(machine, state, he, holder, 0);
            Expect(wave == 1 && !effect.ticks && Yes(sparks, u"AbsoluteTranslation") && Near(Way(he, u"m_SmashEffectVelocity"), { 1000, 0, 0 }) && In(he, u"m_TargetActor") == murphy, "the blow of the hammer sends one to whom it was for");
            TickBogeyman(machine, state, he, 0.1f);
            Expect(Near(Way(he, u"m_SmashEffectPosition"), { 100, 0, -1 }) && Near(Way(sparks, u"Translation"), { 100, 0, -1 }) && Count(he, u"m_IgnoreActors") == 0, "it goes on, and down where there is no ground");
            TickBogeyman(machine, state, he, 0.1f), TickBogeyman(machine, state, he, 0.1f);
            const Members harm = Harm(0);
            Expect(AllMade(u"SHGameAI.SHAIDamageInfo").size() == 1 && harm.Get<int32_t>(u"m_Damage") == 25 && harm.Get<int32_t>(u"m_Reaction") == 3 && harm.Get<ScriptObject*>(u"m_Instigator") == &he && harm.Get<ScriptObject*>(u"m_DamageType") == Class(u"SHGame.SHDamageType_BogeymanShockwave") && Near(harm.Get<Vector>(u"m_Normal"), { 1, 0, 0 }),
                   "knocks down whom it meets");
            TickBogeyman(machine, state, he, 0.1f);
            Expect(AllMade(u"SHGameAI.SHAIDamageInfo").size() == 1 && Count(he, u"m_IgnoreActors") == 1, "only once");
            for (int i = 0; i < 4; i++)
                TickBogeyman(machine, state, he, 0.1f);
            Expect(wave == 0, "and ends somewhere");
            In(blow, u"m_Target") = nullptr, TellBogeyman(machine, state, he, holder, 0);
            Expect(wave == 1 && Near(Way(he, u"m_SmashEffectVelocity"), { 1000, 0, 0 }), "a blow at nobody goes straight on"), wave = 7;
            Expect(Refused([&] { TickBogeyman(machine, state, he, 0.1f); }, "gone"), "a wave whose effect there is no more"), wave = 0;

            Of<ScriptName>(slam, u"DataName") = Name(u"CallShade"), In(blow, u"m_Target") = murphy, TellBogeyman(machine, state, he, holder, 0);
            Real(he, u"m_CallShockWaveSpeed") = 2000, Real(he, u"m_CallShockWaveMaxRadius") = 600, Whole(he, u"m_CallShockWaveDamage") = 40;
            Expect(Real(he, u"m_CallShockWaveRadius") == 0 && Count(he, u"m_IgnoreActors") == 0, "his call makes one all around him");
            TickBogeyman(machine, state, he, 0.1f);
            const bool grows = Real(he, u"m_CallShockWaveRadius") == 200;
            TickBogeyman(machine, state, he, 0.1f);
            Expect(grows && Real(he, u"m_CallShockWaveRadius") == -1 && Harm(1).Get<int32_t>(u"m_Damage") == 20 && Harm(1).Get<int32_t>(u"m_Reaction") == 3, "that grows, and hurts less far away");
            Of<ScriptName>(slam, u"DataName") = Name(u"Other"), TellBogeyman(machine, state, he, holder, 0);
            Expect(Real(he, u"m_CallShockWaveRadius") == -1 && wave == 0, "other effects are nothing to him");
            Real(he, u"m_CallShockWaveRadius") = 0, In(he, u"m_TargetActor") = nullptr;
            for (int i = 0; i < 6; i++)
                TickBogeyman(machine, state, he, 0.1f);
            Expect(Real(he, u"m_CallShockWaveRadius") == -1 && AllMade(u"SHGameAI.SHAIDamageInfo").size() == 2, "nobody is hurt if he calls for nobody");
        }

        void Scream()
        {
            ScriptObject &she = Person(u"SHGame.SHPawnScreamerBase"), &scream = Make(u"SHGame.PawnActionAttackSpecial");
            machine.Register(u"SHGame.SHPawnScreamerBase.ScreamUpdate", [](NativeCall& call) { call.Get<Vector>(0) = { 0, 0, 0 }, call.Get<Rotator>(1) = {}; });
            Solid(*murphy), Solid(she), In(*info, u"PawnList") = &she, In(she, u"NextPawn") = murphy;
            Real(she, u"ScreamConeLength") = 500, Real(she, u"ScreamConeRadius") = 100, Yes(she, u"m_Screaming") = true;
            const auto stunned = [&](const Vector& at) {
                const size_t before = AllMade(u"SHGameAI.SHAIServiceRequestMemoryInsert").size();
                Way(*murphy, u"Location") = at, MarkActor(machine, state, *murphy, Change::Place), UpdateActorComponents(machine, state, *murphy), TickScream(machine, state, she);
                return AllMade(u"SHGameAI.SHAIServiceRequestMemoryInsert").size() > before;
            };
            Expect(!stunned({ 300, 0, 0 }), "without a scream nobody is stunned");
            In(she, u"m_ScreamAction") = &scream, Whole(scream, u"m_Status") = 2;
            Expect(stunned({ 300, 0, 0 }), "who stands before her is");
            ScriptObject& asked = *AllMade(u"SHGameAI.SHAIServiceRequestMemoryInsert").back();
            Expect(Of<ScriptName>(asked, u"m_IndexToInsert") == Name(u"StunStart") && Real(*In(asked, u"m_ObjectToInsert"), u"m_Value") == 10.5f, "for half a second");
            Expect(!stunned({ -300, 0, 0 }) && !stunned({ 600, 0, 0 }) && !stunned({ 300, 150, 0 }), "but not behind her, too far away or beside");
            Yes(she, u"m_Screaming") = false;
            Expect(!stunned({ 300, 0, 0 }), "nor when she takes breath");
        }
    };
}

int main()
{
    more_tasks = { { "SHPawnScreamerBase", "ScreamUpdate", "Vector!: From Rotator!: Turn", false } };
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Deeds, &Test::Waves, &Test::Scream })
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

// How characters think, the part that all of them share, on small packages made here (no game data): behaviours that begin, go on and end,
// what an agent stands for, which areas concern somebody, who may attack next, and requests that are answered.
// The comparison with the original is native/parity/script_test.cpp.

#include "sequences.h"
#include "test_types.h"
#include "thinking.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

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
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), number = t.Structure("QWord", { Whole("A"), Whole("B") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", number) }, root);
        const int32_t actor = t.Class("Actor", root, { Of("Location", place), Flag("bPendingDelete"), Flag("bDeleteMe"), t.Things("Touching") });
        t.Class("WorldInfo", actor, { One("Game", root), Real("TimeSeconds"), One("ControllerList", root) });
        t.Class("GameEngine", root, { t.Things("GamePlayers") });
        t.Class("LocalPlayer", root, { One("Actor", root) });
        t.Class("Pawn", actor, { One("Controller", root), Whole("Health") });
        t.Class("PlayerController", t.Class("Controller", actor, { One("Pawn", root), One("NextController", root), Flag("bIsPlayer") }), { One("CheatManager", root) });
        return m.Finish();
    }

    std::vector<uint8_t> Shared() // OurGameAI
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        const int32_t held = t.Structure("Held", { One("m_AICommand", anything), Byte("m_Status"), Flag("m_ReferenceCountingEnabled") });
        const int32_t alive = t.Class("AIBaseLivingObject", anything, { t.Things("m_PropertyOverride"), Byte("m_Status") });
        const int32_t behaviour = t.Class("AIBehaviour", alive, {});
        t.Class("AIBehaviourEmpty", behaviour, {}), t.Class("OddBehaviour", behaviour, {});
        t.Class("AIBehaviourBehaviourHolder", behaviour, { t.Things("m_SubBehaviours"), Byte("m_Operation"), t.Things("m_SubBehavioursForTicking") });
        t.Class("AIBrain", alive, { One("m_StrategicLayer", anything), One("m_TacticalLayer", anything), One("m_ActionLayer", anything) }), t.Class("OddBrain", alive, {});
        t.Class("AITacticalLayerSimple", alive, { One("m_MainBehaviour", anything), t.List("m_TAICommandContainer", "StructProperty", held) }), t.Class("OddLayer", alive, {});
        t.Class("AIActionLayerSimpleMapping", t.Class("AIActionLayerSimple", alive, {}), { t.List("m_InputCommands", "StructProperty", held), t.Things("m_ActionsBeingProcessed") });
        t.Class("AIServiceLayerSimple", anything, { t.List("m_ServiceNameBackup", "NameProperty"), t.Things("m_ServiceBackup") }), t.Class("OddServices", anything, {});
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        std::vector<Member> settings;
        for (const char* n : { "m_ReceivedDamageMultiplierPlayer", "m_ReceivedDamageMultiplierAIMelee", "m_ReceivedDamageMultiplierAIThrown", "m_ReceivedDamageMultiplierAIGunshot", "m_WeaponDurabilityMultiplier" })
        {
            settings.push_back(Real(n));
            settings.back().count = 3;
        }
        t.Class("SHGameInfo", actor, settings);
        t.Class("SHPawn", m.Import("Engine", "Pawn"), {}), t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), {}), t.Class("SHCheatManager", anything, { Flag("m_AIDebugGroup") });
        t.Class("InterestingPoint", actor, { Flag("m_IsEnabled") });
        const int32_t controls = t.Class("SHCommonAIControllerInterface", anything, {});
        std::vector<Member> mind{ One("m_BrainWrapper", anything) };
        m.PutName(m.Data(build.AddClass("SHAIController", m.Import("Engine", "Controller"), mind, {}, 0, "None", 0, { controls }).defaults), "None");
        return m.Finish();
    }

    std::vector<uint8_t> Minds() // SHGameAI
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), behaviour = m.Import("OurGameAI", "AIBehaviour");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") });
        std::vector<Member> settings;
        for (const char* n : { "m_ReceivedDamageMultiplierPlayer", "m_ReceivedDamageMultiplierAIMelee", "m_ReceivedDamageMultiplierAIThrown", "m_ReceivedDamageMultiplierAIGunshot" })
        {
            settings.push_back(Real(n));
            settings.back().count = 3;
        }
        t.Class("SHAIBehaviourGlobalSetDamageMultipliers", behaviour, settings);
        std::vector<Member> durability{ Real("m_WeaponDurabilityMultiplier") };
        durability[0].count = 3;
        t.Class("SHAIBehaviourGlobalWeaponDurabilityMultipliers", behaviour, durability);
        t.Class("SHAIManager", anything, { One("m_Brain", anything), One("m_Services", anything), t.Things("m_ObjectAgents") });
        t.Class("Mind", anything, { One("m_Services", anything) }), t.Class("SHAIServiceMemory", anything, { Of("m_FuturePosition", place) }), t.Class("OddService", anything, {});

        // Agents
        const int32_t agent = t.Class("AIAgent", anything, { One("m_WrappedObject", anything) }), of_actor = t.Class("AIAgentActor", agent, {});
        t.Class("AIAgentAttacker", t.Class("AIAgentPawn", of_actor, { Of("m_FuturePosition", place), t.Things("m_SpheresOfInfluence"), t.Things("m_PotencialSpheresOfInfluence"), t.Things("m_AllSpheresThatCoverMe"), Real("m_SphereOfInfluenceRecalculationDelay"),
                                                                     Real("m_SphereOfInfluenceRecalculationTime"), Byte("m_AgentPawnType") }), { One("m_AttackAction", anything) });
        t.Class("AIAgentZone", of_actor, {}), t.Class("AIAgentPseudoActor", agent, {}), t.Class("AIAgentInterestingPoint", of_actor, {});
        t.Class("AIAgentInteractCustomAction", t.Class("AIAgentInteract", of_actor, { Byte("m_InteractionId") }), { One("m_User", anything) });

        // Areas
        t.Class("SHAISphereOfInfluence", actor, { Flag("m_IsEnabled"), t.Things("m_AffectedMonsters"), One("m_AreaCovering", anything) });
        t.Class("SHAIAreaCoveringVolume", anything, { One("m_CoveringVolume", anything) }), t.Class("SHAIAreaCoveringSphere", anything, { Real("m_Radius") }), t.Class("SHAIAreaCoveringCylinder", anything, { Real("m_Radius"), Real("m_Height") });
        t.Class("OddShape", anything, {});

        // Services and requests
        const int32_t request = t.Class("Request", anything, { Byte("m_Status") }), chance = t.Structure("SRandomFloatValue", { Real("m_Value"), Real("m_PM"), Flag("m_TossOnce"), Flag("m_Tossed"), Real("m_TossedValue") });
        const int32_t about = t.Class("GroupRequest", request, { One("m_Me", anything), One("m_Enemy", anything) });
        t.Class("SHAIServiceRequestGroupAttacker", about, { Real("m_WeightBase"), Real("m_WeightIncrementPerSecond"), Real("m_WeightMax"), Of("m_ExclusiveTimeWhenSelected", chance), Of("m_TimeAfterExclusive", chance), Flag("m_ForcedChange") });
        t.Class("SHAIServiceRequestGroupPosition", about, { Real("m_MaximalDistance") });
        t.Class("AIRequestPath", request, { Flag("m_Suspended") });
        const int32_t command = t.Structure("TAICommand", { One("m_AICommand", anything), Byte("m_Status"), Flag("m_ReferenceCountingEnabled") }), target = t.Structure("SCommandWithItsTarget", { One("m_Target", anything), Of("m_Command", command) });
        t.Class("SHAIServiceRequestSynchronizedCommands", request, { Of("m_Commands", t.Structure("Commands", { t.List("m_Commands", "StructProperty", target) })) });
        t.Class("SHAIGlobalServiceMemory", anything, { t.Things("m_NewRequests"), t.Things("m_Reservation"), t.Things("m_SynchroRequest"), t.Things("m_InfluenceAgents") });
        const int32_t rivals = t.Structure("GroupHolderAttacker", { t.Things("m_GroupAttackerRequests"), Real("m_LastTimeStamp"), Real("m_ExclusiveTime"), Real("m_NormalTime"), Flag("m_UpdateNeeded"), Flag("m_Forced") });
        t.Class("SHAIGlobalServiceAttackerSelection", anything, { t.List("m_AttackerRequests", "StructProperty", rivals), One("m_ActiveAttacker", anything), Real("m_StartingTime"), t.Things("m_NewRequests") });
        const int32_t around = t.Structure("GroupHolderPosition", { t.Things("m_GroupPositionRequests"), Of("m_DesiredDirection", place) });
        t.Class("SHAIGlobalServiceSpaceDivision", anything, { t.List("m_PositionRequests", "StructProperty", around), t.Things("m_Divisions"), t.Things("m_NewRequests"), Flag("m_ForcedUpdate") });
        t.Class("SHAIGroupSpaceDivisionGeneral", anything, {}), t.Class("SHAIGroupSpaceDivisionNonmovables", anything, { Real("m_NextRecalculationTime"), Real("m_SpeedOfConvergence"), Whole("m_MaximalNumberOfIterations"), Of("m_DistributionRecalculation", chance), Of("m_CollisionExtent", place) });
        t.Class("SHAIGlobalServiceNavigation", anything, { t.Things("m_Requests"), Whole("m_MaxPathFinds") });
        t.Class("SHAIGlobalServiceDynamicSpawning", anything, { t.Things("m_NewRequests"), t.Things("m_SpawnedGroups"), t.Things("m_WeatherLevelSetting") });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    Maker core;
    {
        Builder build{ core };
        Types t{ core, build, 0 };
        t.Class("Component", 0, {});
    }
    for (const auto& [name, bytes] : { std::pair{ u"Core", core.Finish() }, std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAI", Shared() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", Minds() } })
    {
        auto package = Package::Parse(bytes, error);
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
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto entry = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(list(o, n).data));
        };
        const auto same = [&](const ScriptArray& a, std::initializer_list<ScriptObject*> all) { return size_t(a.count) == all.size() && std::equal(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(a.data)); };
        const auto has = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) { return same(list(o, n), all); };
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto refused = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        const auto wrong = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        };

        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &engine = make(u"Engine.GameEngine"), &local = make(u"Engine.LocalPlayer"), &player = make(u"SHGame.SHPlayerController"), &murphy = make(u"SHGame.SHPawn");
        state.levels.emplace_back().actors = { &info }, state.engine = &engine;
        put(engine, u"GamePlayers", { &local }), in(local, u"Actor") = &player, in(player, u"Pawn") = &murphy, in(murphy, u"Controller") = &player, yes(player, u"bIsPlayer") = true;
        in(info, u"ControllerList") = &player, Field<int32_t>(machine, murphy, u"Health") = 100, real(info, u"TimeSeconds") = 10;

        // A brain with nothing to do
        ScriptObject &manager = make(u"SHGameAI.SHAIManager"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &brain = make(u"OurGameAI.AIBrain"), &strategy = make(u"OurGameAI.AITacticalLayerSimple"), &tactics = make(u"OurGameAI.AITacticalLayerSimple");
        ScriptObject &actions = make(u"OurGameAI.AIActionLayerSimpleMapping"), &holder = make(u"OurGameAI.AIBehaviourBehaviourHolder"), &nothing = make(u"OurGameAI.AIBehaviourEmpty");
        const auto think = [&] { Think(machine, state, manager); };
        Expect(wrong(think), "without a brain nobody thinks");
        in(manager, u"m_Brain") = &brain, in(manager, u"m_Services") = &services;
        in(brain, u"m_StrategicLayer") = &strategy, in(brain, u"m_TacticalLayer") = &tactics, in(brain, u"m_ActionLayer") = &actions;
        in(strategy, u"m_MainBehaviour") = &nothing, in(tactics, u"m_MainBehaviour") = &holder;
        ResizeArray(ElementOf(machine, actions, u"m_InputCommands"), list(actions, u"m_InputCommands"), 1);
        Expect(refused(think), "how this kind of layer makes actions of commands is not there yet");
        ResizeArray(ElementOf(machine, actions, u"m_InputCommands"), list(actions, u"m_InputCommands"), 0);
        for (const auto& [where, name, kind] : { std::tuple{ &manager, u"m_Brain", u"OurGameAI.OddBrain" }, std::tuple{ &brain, u"m_StrategicLayer", u"OurGameAI.OddLayer" }, std::tuple{ &brain, u"m_ActionLayer", u"OurGameAI.OddLayer" }, std::tuple{ &strategy, u"m_MainBehaviour", u"OurGameAI.OddBehaviour" },
                                                 std::tuple{ &manager, u"m_Services", u"OurGameAI.OddServices" } })
        {
            ScriptObject* const before = std::exchange(in(*where, name), &make(kind));
            Expect(refused(think), "other kinds of brains, layers, behaviours and services are not there yet");
            in(*where, name) = before;
        }

        // Behaviours in a holder
        ScriptObject &damage = make(u"SHGameAI.SHAIBehaviourGlobalSetDamageMultipliers"), &wear = make(u"SHGameAI.SHAIBehaviourGlobalWeaponDurabilityMultipliers"), &rest = make(u"OurGameAI.AIBehaviourEmpty");
        for (int i = 0; i < 3; i++)
            (&real(damage, u"m_ReceivedDamageMultiplierAIThrown"))[i] = 1.5f + i, (&real(wear, u"m_WeaponDurabilityMultiplier"))[i] = 3.0f - i;
        const auto turn = [&](uint8_t how, std::initializer_list<ScriptObject*> all, int times) {
            byte(holder, u"m_Operation") = how, byte(holder, u"m_Status") = 1, put(holder, u"m_SubBehaviours", all);
            for (ScriptObject* one : all)
                byte(*one, u"m_Status") = 1;
            for (int i = 0; i < times; i++)
                TakeTurn(machine, state, holder);
            return byte(holder, u"m_Status");
        };
        Expect(turn(5, { &damage, &wear, &rest }, 1) == 2 && byte(damage, u"m_Status") == 1 && has(holder, u"m_SubBehavioursForTicking", { &damage, &wear, &rest }), "without a game its settings wait");
        in(info, u"Game") = &game;
        TakeTurn(machine, state, holder);
        Expect(byte(damage, u"m_Status") == 4 && byte(wear, u"m_Status") == 4 && byte(rest, u"m_Status") == 2 && has(holder, u"m_SubBehavioursForTicking", { &rest }), "behaviours have their turn one after the other");
        Expect((&real(game, u"m_ReceivedDamageMultiplierAIThrown"))[2] == 3.5f && (&real(game, u"m_WeaponDurabilityMultiplier"))[1] == 2.0f, "the game has the settings, for every difficulty");
        Expect(turn(5, { &damage, &wear }, 1) == 4 && has(holder, u"m_SubBehavioursForTicking", {}), "it ends after the last one");
        Expect(wrong([&] { turn(5, {}, 1); }), "there has to be a first one");
        Expect(turn(0, { &damage, &wear }, 1) == 2 && has(holder, u"m_SubBehavioursForTicking", { &damage, &wear }), "at the same time, for ever");
        Expect(turn(1, { &damage, &rest, &wear }, 1) == 2 && has(holder, u"m_SubBehavioursForTicking", { &rest }), "at the same time, and those that end leave");
        Expect(turn(1, { &damage, &wear }, 1) == 4, "until none is left");
        Expect(turn(2, { &damage, &rest }, 1) == 2 && list(holder, u"m_SubBehavioursForTicking").count == 2 && turn(2, { &damage, &wear }, 1) == 4, "at the same time, until all have ended");
        Expect(turn(3, { &damage, &rest }, 1) == 4 && byte(rest, u"m_Status") == 4 && turn(3, { &rest, &damage }, 1) == 2, "as long as the first one");
        Expect(turn(4, { &rest, &damage }, 1) == 2 && has(holder, u"m_SubBehavioursForTicking", { &rest }) && turn(4, { &damage, &rest }, 1) == 4, "the same, and the others leave");
        Expect(turn(3, {}, 1) == 4 && turn(4, {}, 1) == 4, "without any it has ended");
        Expect(wrong([&] { byte(holder, u"m_Status") = 2, TakeTurn(machine, state, holder); }), "but not while it goes on");
        Expect(turn(7, { &rest }, 1) == 2 && byte(rest, u"m_Status") == 1, "of other kinds none has a turn");
        turn(6, { &rest, &damage }, 1), real(game, u"m_ReceivedDamageMultiplierAIThrown") = 0;
        Finish(machine, state, holder);
        Expect(byte(rest, u"m_Status") == 4 && byte(damage, u"m_Status") == 4 && real(game, u"m_ReceivedDamageMultiplierAIThrown") == 1.5f && has(holder, u"m_SubBehavioursForTicking", {}), "when the first one ends the others have one more turn");
        Finish(machine, state, holder);
        Expect(byte(holder, u"m_Status") == 4, "what has ended stays so");
        ScriptObject& odd = make(u"OurGameAI.OddBehaviour");
        for (uint8_t life : { 1, 2 })
            Expect(refused([&] { byte(odd, u"m_Status") = life, TakeTurn(machine, state, odd); }), "other behaviours are not there yet");
        byte(odd, u"m_Status") = 3, TakeTurn(machine, state, odd);
        Expect(byte(odd, u"m_Status") == 4, "but every one can end");

        // What agents stand for
        const auto agent = [&](const char16_t* kind, ScriptObject* of) -> ScriptObject& {
            ScriptObject& o = make(std::u16string(u"SHGameAI.") + kind);
            in(o, u"m_WrappedObject") = of;
            return o;
        };
        ScriptObject &monster = make(u"SHGame.SHPawn"), &another = make(u"SHGame.SHPawn"), &thing = make(u"Engine.Actor");
        Field<int32_t>(machine, monster, u"Health") = Field<int32_t>(machine, another, u"Health") = 50;
        ScriptObject &me = agent(u"AIAgentPawn", &murphy), &him = agent(u"AIAgentPawn", &monster), &too = agent(u"AIAgentPawn", &monster), &it = agent(u"AIAgentActor", &monster), &third = agent(u"AIAgentPawn", &another);
        const auto there = [&](ScriptObject& o) { return IsThere(machine, o); };
        const auto equal = [&](ScriptObject& a, ScriptObject& b) { return AreSame(machine, a, &b); };
        Expect(there(him) && there(it) && there(agent(u"AIAgentPseudoActor", nullptr)) && !there(agent(u"AIAgentZone", nullptr)), "an agent needs what it stands for, unless there never is any");
        Field<int32_t>(machine, monster, u"Health") = 0;
        Expect(!there(him) && there(it), "the dead do not think");
        Field<int32_t>(machine, monster, u"Health") = 50, yes(monster, u"bPendingDelete") = true;
        Expect(!there(him) && !there(it), "nor do those who leave");
        yes(monster, u"bPendingDelete") = false;
        Expect(equal(him, too) && !equal(him, third) && !equal(him, it) && !equal(it, him) && !AreSame(machine, him, nullptr), "agents of the same person are the same");
        Expect(!equal(agent(u"AIAgentZone", &monster), it) && !equal(it, agent(u"AIAgentZone", &monster)), "if they are of the same kind");
        byte(him, u"m_AgentPawnType") = byte(third, u"m_AgentPawnType") = 1;
        Expect(equal(him, third) && there(agent(u"AIAgentPawn", nullptr)) == false, "and all that stand for the player");
        byte(him, u"m_AgentPawnType") = byte(third, u"m_AgentPawnType") = 2;
        ScriptObject &attack = agent(u"AIAgentAttacker", &monster), &again = agent(u"AIAgentAttacker", &monster);
        in(attack, u"m_AttackAction") = &thing;
        Expect(!equal(attack, again) && wrong([&] { AreSame(machine, attack, &him); }) && !there(again) && !there(attack), "attacks are the same with the same action");
        in(again, u"m_AttackAction") = &thing;
        Expect(equal(attack, again), "of the same person");
        ScriptObject &use = agent(u"AIAgentInteract", &thing), &uses = agent(u"AIAgentInteract", &thing), &does = agent(u"AIAgentInteractCustomAction", &thing), &did = agent(u"AIAgentInteractCustomAction", &thing);
        byte(use, u"m_InteractionId") = 3;
        Expect(!equal(use, uses) && equal(uses, uses) && !equal(does, uses), "uses are the same if the same is done");
        in(does, u"m_User") = &him;
        Expect(!equal(does, did) && !equal(did, does), "by nobody");
        in(did, u"m_User") = &too;
        Expect(equal(does, did), "or by the same");
        Expect(!there(does), "an action of one's own has its number");
        byte(does, u"m_InteractionId") = 21;
        Expect(there(does) && there(use), "and somebody who does it");
        ScriptObject &point = make(u"SHGame.InterestingPoint"), &look = agent(u"AIAgentInterestingPoint", &point);
        Expect(!there(look), "a point that is not on interests nobody");
        yes(point, u"m_IsEnabled") = true;
        Expect(there(look) && there(agent(u"AIAgent", &thing)) && !there(agent(u"AIAgent", nullptr)), "now it does");

        // Everybody's turn
        put(manager, u"m_ObjectAgents", { &me, &agent(u"AIAgentZone", nullptr), &him, &it });
        turn(0, { &rest }, 1);
        real(him, u"m_SphereOfInfluenceRecalculationTime") = 100, real(me, u"m_SphereOfInfluenceRecalculationDelay") = 2, byte(him, u"m_AgentPawnType") = 0;
        think();
        Expect(has(manager, u"m_ObjectAgents", { &me, &him, &it }), "agents that stand for nothing go");
        Expect(byte(me, u"m_AgentPawnType") == 1 && byte(him, u"m_AgentPawnType") == 2, "who is the player and who is not");
        Expect(real(me, u"m_SphereOfInfluenceRecalculationTime") == 12 && real(him, u"m_SphereOfInfluenceRecalculationTime") == 100, "now and then they look around");
        in(murphy, u"Controller") = nullptr, in(player, u"Pawn") = &another, in(another, u"Controller") = &player;
        think();
        Expect(in(me, u"m_WrappedObject") == &another, "the player can become somebody else");
        in(player, u"Pawn") = &murphy, in(murphy, u"Controller") = &player, in(another, u"Controller") = nullptr, in(me, u"m_WrappedObject") = &murphy;
        put(manager, u"m_ObjectAgents", { &look });
        Expect(refused(think), "interesting points have no turn yet");

        // Where somebody will soon be
        ScriptObject &mind = make(u"SHGame.SHAIController"), &wrapper = make(u"SHGameAI.Mind"), &its = make(u"OurGameAI.AIServiceLayerSimple"), &knows = make(u"SHGameAI.SHAIServiceMemory");
        const auto serve = [&](ScriptObject& layer, std::initializer_list<std::pair<const char16_t*, ScriptObject*>> all) {
            ResizeArray(ElementOf(machine, layer, u"m_ServiceNameBackup"), list(layer, u"m_ServiceNameBackup"), int32_t(all.size()));
            ResizeArray(ElementOf(machine, layer, u"m_ServiceBackup"), list(layer, u"m_ServiceBackup"), int32_t(all.size()));
            int32_t i = 0;
            for (const auto& [name, one] : all)
                reinterpret_cast<ScriptName*>(list(layer, u"m_ServiceNameBackup").data)[i] = machine.NameFrom(name), reinterpret_cast<ScriptObject**>(list(layer, u"m_ServiceBackup").data)[i++] = one;
        };
        put(manager, u"m_ObjectAgents", { &him });
        in(monster, u"Controller") = &mind;
        think();
        Expect(Field<Vector>(machine, him, u"m_FuturePosition").x == 0, "without a brain nobody knows");
        in(mind, u"m_BrainWrapper") = &wrapper, in(wrapper, u"m_Services") = &its, serve(its, { { u"Input", &nothing }, { u"Memory", &knows } });
        Field<Vector>(machine, knows, u"m_FuturePosition") = { 1, 2, 3 };
        think();
        Expect(Field<Vector>(machine, him, u"m_FuturePosition").z == 3, "their memory tells it");

        // Areas
        ScriptObject &memory = make(u"SHGameAI.SHAIGlobalServiceMemory"), &area = make(u"SHGameAI.SHAISphereOfInfluence"), &zone = agent(u"AIAgentZone", &area), &round = make(u"SHGameAI.SHAIAreaCoveringSphere"), &tall = make(u"SHGameAI.SHAIAreaCoveringCylinder");
        ScriptObject &body = make(u"SHGameAI.SHAIAreaCoveringVolume"), &volume = make(u"Engine.Actor");
        serve(services, { { u"Memory", &memory } });
        const auto around = [&](bool concerns, bool covers) {
            real(him, u"m_SphereOfInfluenceRecalculationTime") = 0;
            think();
            const auto one = [&](const char16_t* n, bool yes) { return yes ? has(him, n, { &zone }) : has(him, n, {}); };
            return one(u"m_PotencialSpheresOfInfluence", concerns) && one(u"m_AllSpheresThatCoverMe", covers) && one(u"m_SpheresOfInfluence", concerns && covers);
        };
        put(memory, u"m_InfluenceAgents", { &agent(u"AIAgentZone", nullptr), &zone }), in(area, u"m_AreaCovering") = &round, real(round, u"m_Radius") = 10;
        Expect(around(false, false) && has(memory, u"m_InfluenceAgents", { &zone }), "an area that is off does nothing");
        yes(area, u"m_IsEnabled") = true;
        Expect(around(false, true), "one for nobody");
        put(area, u"m_AffectedMonsters", { world.Find(u"SHGame.InterestingPoint"), world.Find(u"Engine.Pawn") });
        Expect(around(true, true), "one for people, with somebody in it");
        Field<Vector>(machine, area, u"Location") = { 6, 6, 6 };
        Expect(around(true, false), "and out of it");
        put(area, u"m_AffectedMonsters", { nullptr }), in(area, u"m_AreaCovering") = &tall, real(tall, u"m_Radius") = 10, real(tall, u"m_Height") = 7;
        Expect(around(true, true), "a high one, for everybody");
        real(tall, u"m_Height") = 5;
        Expect(around(true, false), "not high enough");
        real(tall, u"m_Height") = 7, real(tall, u"m_Radius") = 8;
        Expect(around(true, false), "not wide enough");
        in(area, u"m_AreaCovering") = &body;
        Expect(around(true, false), "a shape without its volume");
        in(body, u"m_CoveringVolume") = &volume, put(volume, u"Touching", { &thing, &monster });
        Expect(around(true, true), "a volume that somebody touches");
        in(area, u"m_AreaCovering") = &make(u"SHGameAI.OddShape");
        Expect(refused([&] { around(true, true); }), "other shapes are not there yet");
        yes(area, u"m_IsEnabled") = false;

        // What all remember together
        const auto request = [&](const char16_t* kind, uint8_t status = 0) -> ScriptObject& {
            ScriptObject& o = make(std::u16string(u"SHGameAI.") + kind);
            byte(o, u"m_Status") = status;
            return o;
        };
        ScriptObject &open = request(u"Request"), &both = request(u"SHAIServiceRequestSynchronizedCommands"), &over = request(u"SHAIServiceRequestSynchronizedCommands");
        put(memory, u"m_Reservation", { &request(u"Request", 1), &open, &request(u"Request", 2) }), put(memory, u"m_SynchroRequest", { &over, &both });
        const Members commands = Inside(machine, both, u"m_Commands");
        ResizeArray(commands.ElementOf(u"m_Commands"), commands.Get<ScriptArray>(u"m_Commands"), 2);
        commands.InList(u"m_Commands", 1).Inside(u"m_Command").Get<uint8_t>(u"m_Status") = 2;
        think();
        Expect(has(memory, u"m_Reservation", { &open }) && has(memory, u"m_SynchroRequest", { &both }) && byte(over, u"m_Status") == 1, "requests that are answered go");
        for (int32_t i = 0; i < 2; i++)
            commands.InList(u"m_Commands", i).Inside(u"m_Command").Get<uint8_t>(u"m_Status") = uint8_t(3 + i);
        think();
        Expect(list(memory, u"m_SynchroRequest").count == 0 && byte(both, u"m_Status") == 1, "commands of several characters are over once the last one is");
        ScriptObject &last = request(u"SHAIServiceRequestSynchronizedCommands"), &nobody = make(u"SHGameAI.AIAgentActor");
        const Members orders = Inside(machine, last, u"m_Commands");
        ResizeArray(orders.ElementOf(u"m_Commands"), orders.Get<ScriptArray>(u"m_Commands"), 1);
        orders.InList(u"m_Commands", 0).Get<ScriptObject*>(u"m_Target") = &nobody;
        put(memory, u"m_NewRequests", { &last });
        think();
        Expect(list(memory, u"m_SynchroRequest").count == 0 && byte(last, u"m_Status") == 1, "a command for somebody who is gone is over at once");
        put(memory, u"m_SynchroRequest", {}), put(memory, u"m_NewRequests", { &open });
        think();
        Expect(byte(open, u"m_Status") == 2 && list(memory, u"m_NewRequests").count == 0, "what it does not understand it refuses");
        put(memory, u"m_NewRequests", {});

        // Ways
        ScriptObject &ways = make(u"SHGameAI.SHAIGlobalServiceNavigation"), &one = request(u"AIRequestPath"), &two = request(u"AIRequestPath"), &three = request(u"AIRequestPath");
        yes(one, u"m_Suspended") = yes(two, u"m_Suspended") = yes(three, u"m_Suspended") = true;
        serve(services, { { u"Navigation", &ways } }), put(ways, u"m_Requests", { &request(u"AIRequestPath", 2), &one, &two, &three }), Field<int32_t>(machine, ways, u"m_MaxPathFinds") = 2;
        think();
        Expect(list(ways, u"m_Requests").count == 3 && !yes(one, u"m_Suspended") && !yes(two, u"m_Suspended") && yes(three, u"m_Suspended"), "so many ways are looked for at a time");

        // Who may attack
        ScriptObject &fight = make(u"SHGameAI.SHAIGlobalServiceAttackerSelection"), &his = request(u"SHAIServiceRequestGroupAttacker"), &theirs = request(u"SHAIServiceRequestGroupAttacker"), &gone = request(u"SHAIServiceRequestGroupAttacker");
        serve(services, { { u"AttackerSelection", &fight } });
        in(his, u"m_Me") = &him, in(theirs, u"m_Me") = &third, in(gone, u"m_Me") = &agent(u"AIAgentPawn", nullptr);
        for (ScriptObject* r : { &his, &theirs })
            real(*r, u"m_WeightBase") = 1, real(*r, u"m_WeightIncrementPerSecond") = 1, real(*r, u"m_WeightMax") = 3, Inside(machine, *r, u"m_ExclusiveTimeWhenSelected").Get<float>(u"m_Value") = 4, Inside(machine, *r, u"m_TimeAfterExclusive").Get<float>(u"m_Value") = 2;
        put(fight, u"m_NewRequests", { &open, &his, &gone });
        byte(open, u"m_Status") = 0;
        think();
        const auto group = [&](int32_t i) { return entry(fight, u"m_AttackerRequests", i); };
        Expect(byte(open, u"m_Status") == 2 && byte(gone, u"m_Status") == 0 && list(fight, u"m_NewRequests").count == 0 && list(fight, u"m_AttackerRequests").count == 1, "a new request to attack");
        Expect(in(fight, u"m_ActiveAttacker") == &him && real(fight, u"m_StartingTime") == 10 && group(0).Get<float>(u"m_ExclusiveTime") == 4 && group(0).Get<float>(u"m_NormalTime") == 2 && group(0).Get<float>(u"m_LastTimeStamp") == 10, "the only one may");
        put(fight, u"m_NewRequests", { &theirs, &his }), real(info, u"TimeSeconds") = 12;
        think();
        Expect(list(fight, u"m_AttackerRequests").count == 2 && list(fight, u"m_NewRequests").count == 0 && same(group(0).Get<ScriptArray>(u"m_GroupAttackerRequests"), { &his, &his }) && in(fight, u"m_ActiveAttacker") == &him, "and goes on for its time");
        real(info, u"TimeSeconds") = 13;
        const auto draw = [&](int32_t least, int32_t most) { // two times are drawn for each group before who is next
            for (uint32_t seed = 1; seed < 10000; seed++)
            {
                RandomNumbers random(seed);
                for (int i = 0; i < 4; i++)
                    random.Next();
                if (const int32_t next = random.Next(); next >= least && next < most)
                {
                    machine.random.seed = seed;
                    return;
                }
            }
        };
        draw(0, 1000);
        think();
        Expect(group(0).Get<float>(u"m_LastTimeStamp") == 13 && real(fight, u"m_StartingTime") == 13 && in(fight, u"m_ActiveAttacker") == &him, "then one is drawn");
        real(info, u"TimeSeconds") = 16;
        draw(30000, 32768);
        think();
        Expect(in(fight, u"m_ActiveAttacker") == &third, "sometimes the other one");
        byte(theirs, u"m_Status") = 1;
        think();
        Expect(list(fight, u"m_AttackerRequests").count == 1 && in(fight, u"m_ActiveAttacker") == &him, "whoever is done is no longer there");
        Inside(machine, his, u"m_TimeAfterExclusive").Get<float>(u"m_Value") = 8, yes(his, u"m_ForcedChange") = true, Inside(machine, his, u"m_ExclusiveTimeWhenSelected").Get<float>(u"m_Value") = -7, real(info, u"TimeSeconds") = 17.5f;
        think();
        Expect(real(fight, u"m_StartingTime") == 17.5f, "a change that is asked for comes earlier");
        const Members chance = Inside(machine, his, u"m_TimeAfterExclusive");
        chance.Get<bool>(u"m_TossOnce") = chance.Get<bool>(u"m_Tossed") = true, chance.Get<float>(u"m_TossedValue") = 77;
        think();
        Expect(group(0).Get<float>(u"m_NormalTime") == 77, "some numbers are only drawn once");
        ScriptObject& cheats = make(u"SHGame.SHCheatManager");
        in(player, u"CheatManager") = &cheats, yes(cheats, u"m_AIDebugGroup") = true;
        Expect(refused(think), "marks for the makers are not there");
        yes(cheats, u"m_AIDebugGroup") = false, byte(his, u"m_Status") = 1;
        think();
        Expect(list(fight, u"m_AttackerRequests").count == 0 && !in(fight, u"m_ActiveAttacker"), "nobody is left");
        ResizeArray(ElementOf(machine, fight, u"m_AttackerRequests"), list(fight, u"m_AttackerRequests"), 1);
        Expect(wrong(think), "a group has requests");
        ResizeArray(ElementOf(machine, fight, u"m_AttackerRequests"), list(fight, u"m_AttackerRequests"), 0);

        // How the room is shared
        ScriptObject &room = make(u"SHGameAI.SHAIGlobalServiceSpaceDivision"), &near_him = request(u"SHAIServiceRequestGroupPosition"), &fixed = make(u"SHGameAI.SHAIGroupSpaceDivisionNonmovables");
        serve(services, { { u"SpaceDivision", &room }, { u"AttackerSelection", &fight } });
        in(near_him, u"m_Me") = &him, in(near_him, u"m_Enemy") = &me, real(fixed, u"m_NextRecalculationTime") = 1000;
        put(room, u"m_Divisions", { &fixed, &make(u"SHGameAI.SHAIGroupSpaceDivisionGeneral") }), put(room, u"m_NewRequests", { &near_him });
        real(near_him, u"m_MaximalDistance") = 100;
        const auto stands = [&](ScriptObject& who, float x, float y) { Field<Vector>(machine, who, u"Location") = { x, y, 0 }; };
        const auto goes = [&](int32_t i) { return entry(room, u"m_PositionRequests", i).Get<Vector>(u"m_DesiredDirection"); };
        const auto asks = [&](int32_t i) { return Steps::At(entry(room, u"m_PositionRequests", i).Get<ScriptArray>(u"m_GroupPositionRequests"), 0); };
        const auto about = [](const Vector& a, float x, float y) { return std::fabs(a.x - x) < 0.1f && std::fabs(a.y - y) < 0.1f && a.z == 0; };
        stands(murphy, 10, 20), stands(monster, 10, 220), stands(another, 210, 20);
        Inside(machine, fixed, u"m_DistributionRecalculation").Get<float>(u"m_Value") = 2;
        yes(room, u"m_ForcedUpdate") = true;
        think();
        Expect(list(room, u"m_PositionRequests").count == 1 && about(goes(0), 0, 100) && real(fixed, u"m_NextRecalculationTime") == real(info, u"TimeSeconds") + 2, "somebody alone goes straight ahead");

        // Two: the first one leads and stays, as nobody attacks, and the other makes room
        ScriptObject& first = request(u"SHAIServiceRequestGroupPosition");
        in(first, u"m_Me") = &third, in(first, u"m_Enemy") = &me, real(first, u"m_MaximalDistance") = 50;
        put(room, u"m_NewRequests", { &first }), yes(room, u"m_ForcedUpdate") = true;
        Field<int32_t>(machine, fixed, u"m_MaximalNumberOfIterations") = 1, real(fixed, u"m_SpeedOfConvergence") = 1;
        think();
        Expect(list(room, u"m_PositionRequests").count == 2, "two are around him");
        for (int32_t i = 0; i < 2; i++)
            Expect(asks(i) == &first ? about(goes(i), 0, -50) : asks(i) == &near_him && about(goes(i), 0, 100), "half a circle lies between them");
        yes(room, u"m_ForcedUpdate") = false, in(fight, u"m_ActiveAttacker") = &third;
        stands(monster, 10, -220);
        think();
        Expect(list(room, u"m_PositionRequests").count == 2 && real(fixed, u"m_NextRecalculationTime") == real(info, u"TimeSeconds") + 2, "then it waits for its time");
        byte(first, u"m_Status") = 1;
        think();
        in(near_him, u"m_Enemy") = nullptr, yes(room, u"m_ForcedUpdate") = true, in(fight, u"m_ActiveAttacker") = &third;
        think();
        Expect(!yes(room, u"m_ForcedUpdate"), "without an enemy the next kind has its turn");
        yes(cheats, u"m_AIDebugGroup") = true;
        in(fight, u"m_ActiveAttacker") = nullptr;
        Expect(refused(think), "lines for the makers are not there");
        yes(cheats, u"m_AIDebugGroup") = false, put(room, u"m_Divisions", { &thing });
        Expect(refused(think), "nor are other kinds");
        byte(near_him, u"m_Status") = 1;
        think();
        Expect(list(room, u"m_PositionRequests").count == 0, "a request that is answered goes");

        // Characters that appear on their own are in crowds_test.cpp
        serve(services, { { u"Odd", &make(u"SHGameAI.OddService") } });
        Expect(refused(think), "nor are there other services");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}

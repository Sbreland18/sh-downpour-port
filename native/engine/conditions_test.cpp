// What a character wants to do and the conditions of it, and the two steps of event graphs about them, on small packages made here (no
// game data). The comparison with the original is native/parity/script_test.cpp.

#include "ai_orders.h"
#include "conditions.h"
#include "mind_ends.h"
#include "minds.h"
#include "sequences.h"
#include "small_steps.h"
#include "test_words.h"
#include "thinking.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <functional>
#include <initializer_list>
#include <string>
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

    using AddClass = std::function<int32_t(const char*, int32_t, const std::string&)>;
    std::vector<uint8_t> Classes(const std::function<void(Maker&, Builder&, Words&, const AddClass&)>& make)
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        make(m, build, words, [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); });
        return m.Finish();
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bPendingDelete");
        cls("WorldInfo", actor, "one: PawnList"), cls("Pawn", actor, "one: Controller NextPawn whole: Health"), cls("PlayerController", cls("Controller", actor, "one: Pawn"), "");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc");
        words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler name: HandlerName whole: PlayerIndex");
        cls("SeqVar_Bool", cls("SequenceVariable", root, ""), "whole: bValue");
        return m.Finish();
    }

    std::vector<uint8_t> Minds()
    {
        return Classes([](Maker&, Builder&, Words& words, const AddClass& cls) {
            words.Structure("PropertyOverride", "name: m_PropertyOverridename m_MyPropertyName"), cls("AIGameSpecificBridge", 0, "one: m_PropertyOverride"), cls("Given", 0, "flag: m_Turned real: m_Wish m_Long");
            const int32_t base = cls("AIBase", 0, "whole: m_ReferencersNumber flag: m_ReferenceCountingEnabled list-PropertyOverride: m_PropertyOverride");
            const int32_t living = cls("AIBaseLivingObject", cls("AIBaseServiceOwner", base, "one: m_BrainWrapper"), "byte: m_Status");
            cls("AICommand", base, "real: m_MaxTime"), cls("AIBehaviourEmpty", living, "real: m_Time"), cls("AIBehaviourBehaviourHolder", living, "things: m_SubBehaviours"), cls("AIServiceLayerSimple", base, "names: m_ServiceNameBackup things: m_ServiceBackup");
            const int32_t wish = cls("AIDesire", living, "real: m_BaseDesirability");
            cls("AIDesireSimple", wish, "real: m_ActualDesirability one: m_AssociatedBehaviour"), cls("AIDesireEnvelopeIsInState", cls("AIDesireEnvelope", wish, "one: m_InnerDesire"), "real: m_ActualDesirability things: m_MyStates"), cls("AIDesireOther", wish, "");
            cls("AIStateAlwaysIn", cls("AIState", living, "flag: m_Negated"), "");
        });
    }

    std::vector<uint8_t> Common()
    {
        return Classes([](Maker& m, Builder&, Words&, const AddClass& cls) {
            const int32_t condition = m.Import("OurGameAI", "AIState");
            cls("AIStateAnd", condition, "things: m_MyStates"), cls("AIStateOr", condition, "things: m_MyStates"), cls("AIStatePlatform", condition, "");
        });
    }

    std::vector<uint8_t> Game()
    {
        return Classes([](Maker& m, Builder& build, Words& words, const AddClass& cls) {
            words.Structure("Bits", "whole: High Low");
            const int32_t orders = cls("SHCommonAIControllerInterface", 0, "");
            cls("SHPlayerPawn", cls("SHPawn", m.Import("Engine", "Pawn"), "Bits: m_PawnState"), "");
            std::vector<Member> of_player = words("one: m_BrainWrapper");
            m.PutName(m.Data(build.AddClass("SHPlayerController", m.Import("Engine", "PlayerController"), of_player, {}, 0, "None", 0, { orders }).defaults), "None");
            cls("ScreamerActionAttack", 0, "byte: m_AttackType flag: m_CloseCombatInitPhasePossible");
            cls("SeqEvent_PawnAIState", m.Import("Engine", "SequenceOp"), "one: m_DesireToCheck m_ActualPawn m_ActualDesire m_Target");
        });
    }

    // Conditions that ask for one yes or no
    constexpr std::pair<const char*, const char*> kFlags[] = { { "CinematicMode", "m_CinematicMode" }, { "GameReady", "m_GameReady" }, { "HasWeaponFire", "m_FireWeaponReady" }, { "IAmAttacker", "m_Attacker" }, { "IsBlocking", "m_Blocking" },
        { "IsInCombat", "m_InCombat" }, { "IsInStrafeMode", "m_InStrafeMode" }, { "IsInteracting", "m_Interacting" }, { "IsKnockedDown", "m_KnockedDown" }, { "IsLookAtEnabled", "m_LookAtEnabled" }, { "IsStunned", "m_Stunned" },
        { "LocomotionFrozen", "m_LocomotionStyleFrozen" }, { "Player", "m_PlayerDriven" }, { "ScriptDriven", "m_ScriptDriven" } };
    // What the player asks for, and the holder of what is done
    constexpr std::pair<const char*, const char*> kRequests[] = { { "Blocking", "m_Blocking" }, { "CameraReverted", "m_CameraReverting" }, { "CameraZoomed", "m_CameraZooming" }, { "Running", "m_Running" }, { "Strafing", "m_Strafing" } };

    std::vector<uint8_t> GameMinds()
    {
        return Classes([](Maker& m, Builder&, Words& words, const AddClass& cls) {
            const int32_t base = m.Import("OurGameAI", "AIBase"), condition = m.Import("OurGameAI", "AIState"), living = m.Import("OurGameAI", "AIBaseLivingObject");
            static std::deque<std::string> names;
            const auto kind = [&](const std::string& name, const std::string& members) { cls(names.emplace_back("SHAIState" + name).c_str(), condition, members); };
            cls("AIBrainWrapper", living, "one: m_Services m_Bridge"), cls("SHAIManager", base, "flag: m_MainAIObjectConstructor things: m_PooledObjects m_ObjectPool");
            const int32_t agent = cls("AIAgentActor", base, "one: m_WrappedObject"), person = cls("AIAgentPawn", agent, "byte: m_AgentPawnType");
            cls("AIAgentDoor", agent, ""), cls("AIAgentAttacker", person, "one: m_AttackAction"), cls("AIAgentInteract", agent, "");
            const int32_t type = cls("AIActorTypeBase", base, "flag: m_Negated");
            cls("AIActorTypeDirect", type, "things: m_ActorType byte: m_Operation"), cls("AIActorTypePawn", type, "one: m_State"), cls("AIActorTypeOther", type, "");
            std::string flags = "one: m_Me m_LocomotionStyle m_CloseCombatEnemy m_PushedObject m_DoorPeeked real: m_HealthPercentage byte: m_AdventureDifficulty m_GameDifficulty whole: m_FireWeaponAmmoActual m_FireWeaponAmmoAvailable flag: m_WeaponReady m_ThrowWeaponReady";
            for (const auto& [name, flag] : kFlags)
                flags += std::string(" ") + flag, kind(name, "");
            cls("SHAIServiceState", base, flags), cls("SHAIServiceMemory", base, "one: m_PriorityEnemy m_Leader things: m_MyEnemies");
            std::string asked = "Vector: m_InputMoveGlobal m_CameraRotation m_CameraInputVector m_LastMoveGlobal flag: m_CameraStatic m_CameraFrozen", done = "one:";
            for (const auto& [name, holder] : kRequests)
                asked += std::string(" ") + holder + "Desired", done += std::string(" ") + holder, kind(name, "flag: m_PlayerRequest");
            cls("SHAIServiceInput", base, asked);
            const int32_t resources = cls("SHAIServiceResources", base, "one: m_Position m_AttackInProgress m_DamageInProgress m_AnimBody m_AnimHands");
            cls("SHAIServiceResourcesPlayer", resources, done);
            cls("PlaceHolder", base, "Vector: m_Act"), cls("FlagHolder", base, "flag: m_Act"), cls("ActionHolder", base, "one: m_KeyOwner m_Req m_Act");
            for (const char* name : { "IsPushingObject", "IsPeeking", "IsBeingInjured", "PotentialCloseCombatInitiation", "PlayingBodyAnimation", "PlayingHandAnimation", "IsMoving", "CameraFrozen", "StaticCamera", "HasEnemy", "HasLeader" })
                kind(name, "");
            for (const char* name : { "My", "Enemy" })
                kind(name, "byte: m_PawnState");
            for (const char* name : { "AdventureDifficulty", "GameDifficulty" })
                kind(name, "byte: m_Difficulty m_DifficultyCompare");
            kind("Clause", "things: m_MyStates byte: m_Operation"), kind("HealthPercentage", "real: m_HealthPercentage flag: m_LowerOrEqual"), kind("EnemyClose", "real: m_Distance flag: m_UnknownEnemyCheckRequired one: m_EnemyType");
            kind("ReceivedDamage", "real: m_LastHealthState m_MinimalHealthPercentageLost flag: m_ReceivedNow"), kind("HasWeapon", "flag: m_Throw m_Melee m_Fire m_FireAmmoLoaded m_FireAmmoAvailable");
            kind("Locomotion", "one: m_LocomotionStyleType"), kind("IsInCloseCombat", "one: m_SpecificPawn"), kind("PlayerInput", "byte: m_Direction real: m_DeadZone");
            words.Structure("Held", "one: m_AICommand byte: m_Status flag: m_ReferenceCountingEnabled");
            cls("SHAICommandDamage", m.Import("OurGameAI", "AICommand"), "real: m_Damage");
            const int32_t request = cls("AIServiceRequestScriptControl", cls("AIServiceRequest", base, "name: m_ServiceID byte: m_Status"), "");
            cls("AIServiceRequestScriptControlCommand", request, "Held: m_ScriptCommand byte: m_CommandPriority"), cls("AIServiceScriptControl", base, "things: m_NewRequests");
            cls("SeqAct_AllMonstersCommand", m.Import("Engine", "SequenceOp"), "one: m_StateToCheck m_CommandToExecute byte: m_CommandPriority");
        });
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAI", Minds() }, std::pair{ u"OurGameAICommon", Common() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", GameMinds() } })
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
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const std::u16string& n) -> bool& { return Field<bool>(machine, o, n.c_str()); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto way = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto wide = [](const char* text) { const std::string s = text; return std::u16string(s.begin(), s.end()); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        };
        const auto refused = [](const auto& what) {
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

        // A person with a mind, whose services know things
        ScriptObject &info = make(u"Engine.WorldInfo"), &mind = make(u"SHGameAI.AIBrainWrapper"), &services = make(u"OurGameAI.AIServiceLayerSimple");
        state.levels.push_back({}), state.levels[0].actors.push_back(&info), state.transient = &make(u"Engine.Object");
        in(mind, u"m_Services") = &services, byte(mind, u"m_Status") = 2;
        const auto offer = [&](const char16_t* name, const char16_t* kind) -> ScriptObject& {
            ScriptObject& what = make(kind);
            ScriptArray& names = list(services, u"m_ServiceNameBackup");
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), names, names.count, 1);
            reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = machine.NameFrom(name);
            Steps::Append(machine, services, u"m_ServiceBackup", &what);
            return what;
        };
        ScriptObject &knows = offer(u"State", u"SHGameAI.SHAIServiceState"), &memory = offer(u"Memory", u"SHGameAI.SHAIServiceMemory"), &input = offer(u"Input", u"SHGameAI.SHAIServiceInput");
        ScriptObject &resources = offer(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer"), &control = offer(u"None", u"SHGameAI.AIServiceScriptControl");
        const auto person = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject &pawn = make(kind), &controller = make(u"SHGame.SHPlayerController");
            in(pawn, u"Controller") = &controller, in(controller, u"Pawn") = &pawn, whole(pawn, u"Health") = 100;
            return pawn;
        };
        ScriptObject &hero = person(u"SHGame.SHPlayerPawn"), &monster = person(u"SHGame.SHPawn");
        in(*in(hero, u"Controller"), u"m_BrainWrapper") = &mind;
        const auto agent = [&](ScriptObject* what, const char16_t* kind = u"SHGameAI.AIAgentPawn") -> ScriptObject& {
            ScriptObject& one = make(kind);
            in(one, u"m_WrappedObject") = what;
            return one;
        };
        ScriptObject &of_hero = agent(&hero), &of_monster = agent(&monster), &here = make(u"SHGameAI.PlaceHolder");
        in(knows, u"m_Me") = &of_hero, in(resources, u"m_Position") = &here;

        // What this person gives to the parts of the mind
        ScriptObject &bridge = make(u"OurGameAI.AIGameSpecificBridge"), &given = make(u"OurGameAI.Given");
        in(mind, u"m_Bridge") = &bridge, in(bridge, u"m_PropertyOverride") = &given;
        const auto replaces = [&](ScriptObject& part, const char16_t* own, const char16_t* theirs) {
            const Members one = one_more(part, u"m_PropertyOverride");
            one.Get<ScriptName>(u"m_MyPropertyName") = machine.NameFrom(own), one.Get<ScriptName>(u"m_PropertyOverridename") = machine.NameFrom(theirs);
        };

        // Whether a new condition holds, after it began and went on once
        const auto of_kind = [&](const char* name) -> ScriptObject& { return make(u"SHGameAI.SHAIState" + wide(name)); };
        const auto join = [&](ScriptObject& condition) -> ScriptObject& { return JoinMind(machine, condition, &mind), condition; };
        const auto holds = [&](ScriptObject& condition) { return HoldsAsWanted(machine, state, join(condition)); };

        {
            ScriptObject& always = make(u"OurGameAI.AIStateAlwaysIn");
            Expect(holds(always) && in(always, u"m_BrainWrapper") == &mind && byte(always, u"m_Status") == 1, "a condition belongs to a mind and waits");
            yes(always, u"m_Negated") = true;
            Expect(!holds(always), "one that is negated");
            BeginThought(machine, state, always);
            Expect(byte(always, u"m_Status") == 2, "it begins");
            GoOnThinking(machine, state, always);
            Expect(byte(always, u"m_Status") == 2, "and goes on");
            Finish(machine, state, always);
            Expect(byte(always, u"m_Status") == 4, "and ends");
            LeavePart(machine, always);
            Expect(!in(always, u"m_BrainWrapper"), "and belongs to nobody");
            Expect(refused([&] { holds(make(u"OurGameAICommon.AIStatePlatform")); }), "a condition of another kind");
            replaces(always, u"m_Negated", u"m_Turned"), yes(always, u"m_Negated") = false;
            Expect(holds(always) == !yes(always, u"m_Negated") && !yes(always, u"m_Negated"), "settings that are given");
            yes(given, u"m_Turned") = true;
            Expect(!holds(always) && yes(always, u"m_Negated"), "replace its own");
        }
        for (const auto& [name, flag] : kFlags)
        {
            ScriptObject& condition = of_kind(name);
            const bool before = holds(condition);
            yes(knows, wide(flag)) = true;
            const bool after = holds(condition);
            yes(knows, wide(flag)) = false;
            Expect(!before && after, name);
        }
        for (const auto& [name, holder] : kRequests)
        {
            ScriptObject &condition = of_kind(name), &done = make(u"SHGameAI.FlagHolder");
            in(resources, wide(holder).c_str()) = &done;
            const bool nothing = !holds(condition);
            yes(done, u"m_Act") = true;
            const bool is_done = holds(condition);
            yes(condition, u"m_PlayerRequest") = true;
            const bool not_asked = !holds(condition);
            yes(input, wide(holder) + u"Desired") = true, yes(done, u"m_Act") = false;
            Expect(nothing && is_done && not_asked && holds(condition), name);
        }

        // Several at once
        {
            const auto many = [&](const char16_t* kind, std::initializer_list<bool> parts) -> ScriptObject& {
                ScriptObject& condition = make(kind);
                for (const bool part : parts)
                {
                    ScriptObject& one = make(u"OurGameAI.AIStateAlwaysIn");
                    yes(one, u"m_Negated") = !part;
                    Steps::Append(machine, condition, u"m_MyStates", &one);
                }
                return condition;
            };
            constexpr const char16_t *kAll = u"OurGameAICommon.AIStateAnd", *kAny = u"OurGameAICommon.AIStateOr", *kClause = u"SHGameAI.SHAIStateClause";
            Expect(holds(many(kAll, {})) && holds(many(kAll, { true, true })) && !holds(many(kAll, { true, false })) && !holds(many(kAll, { false, true })), "all of them");
            Expect(!holds(many(kAny, {})) && holds(many(kAny, { false, true })) && !holds(many(kAny, { false, false })), "any of them");
            const auto clause = [&](uint8_t how, std::initializer_list<bool> parts) {
                ScriptObject& condition = many(kClause, parts);
                byte(condition, u"m_Operation") = how;
                return holds(condition);
            };
            Expect(clause(0, {}) && clause(0, { true, true }) && !clause(0, { true, false }) && !clause(0, { false, true }), "a clause of all");
            Expect(!clause(1, {}) && clause(1, { true, false }) && clause(1, { false, true }) && !clause(1, { false, false }), "a clause of any");
            Expect(!clause(2, {}) && clause(2, { false, true, false }) && !clause(2, { false }), "a clause of something else");
            for (const char16_t* kind : { kAll, kAny, kClause })
            {
                ScriptObject &condition = join(many(kind, { true, true })), &first = *Steps::At(list(condition, u"m_MyStates"), 0), &second = *Steps::At(list(condition, u"m_MyStates"), 1);
                const bool joined = in(first, u"m_BrainWrapper") == &mind && in(second, u"m_BrainWrapper") == &mind && byte(first, u"m_Status") == 1;
                BeginThought(machine, state, condition);
                const bool begun = byte(condition, u"m_Status") == 2 && byte(first, u"m_Status") == 2 && byte(second, u"m_Status") == 2;
                byte(first, u"m_Status") = 1;
                Finish(machine, state, condition);
                const bool ended = byte(condition, u"m_Status") == 4 && byte(first, u"m_Status") == 4 && byte(second, u"m_Status") == 4;
                LeavePart(machine, condition);
                Expect(joined && begun && ended && !in(condition, u"m_BrainWrapper") && !in(first, u"m_BrainWrapper") && !in(second, u"m_BrainWrapper"), "its parts do what it does");
            }
            ScriptObject &outer = many(kAll, {}), &damage = of_kind("ReceivedDamage");
            Steps::Append(machine, outer, u"m_MyStates", &damage), real(knows, u"m_HealthPercentage") = 1.0f, real(damage, u"m_MinimalHealthPercentageLost") = 0.25f, yes(damage, u"m_ReceivedNow") = true;
            join(outer), BeginThought(machine, state, outer);
            Expect(real(damage, u"m_LastHealthState") == 1.0f && !HoldsAsWanted(machine, state, outer), "nobody was hurt yet");
            real(knows, u"m_HealthPercentage") = 0.5f, GoOnThinking(machine, state, outer);
            Expect(HoldsAsWanted(machine, state, outer) && real(damage, u"m_LastHealthState") == 0.5f, "somebody was hurt");
            real(knows, u"m_HealthPercentage") = 0.25f, GoOnThinking(machine, state, outer);
            Expect(!HoldsAsWanted(machine, state, outer), "a little is not enough");
        }

        // What the services know
        {
            ScriptObject& health = of_kind("HealthPercentage");
            real(health, u"m_HealthPercentage") = 0.5f, yes(health, u"m_LowerOrEqual") = true;
            const auto at = [&](float now) { return real(knows, u"m_HealthPercentage") = now, holds(health); };
            Expect(at(0.25f) && at(0.5f) && !at(0.75f), "health of no more than that");
            yes(health, u"m_LowerOrEqual") = false;
            Expect(!at(0.25f) && !at(0.5f) && at(0.75f), "health of more than that");
        }
        {
            const auto bits = [&](ScriptObject& who, uint64_t all) { Field<std::array<uint32_t, 2>>(machine, who, u"m_PawnState") = { uint32_t(all >> 32), uint32_t(all) }; };
            ScriptObject &my = of_kind("My"), &enemy = of_kind("Enemy");
            byte(my, u"m_PawnState") = 34, byte(enemy, u"m_PawnState") = 3;
            Expect(!holds(my) && !holds(enemy), "in no state, and no enemy");
            bits(hero, uint64_t(1) << 34), bits(monster, 1 << 3), in(memory, u"m_PriorityEnemy") = &of_monster;
            Expect(holds(my) && holds(enemy), "in a state");
            byte(my, u"m_PawnState") = 64, bits(hero, ~uint64_t(0));
            Expect(!holds(my), "there are no more states");
            byte(my, u"m_PawnState") = 1, in(of_hero, u"m_WrappedObject") = &info;
            Expect(!holds(my), "somebody who is no person");
            in(of_hero, u"m_WrappedObject") = &hero;
            Expect(holds(of_kind("HasEnemy")) && !holds(of_kind("HasLeader")), "an enemy, but no leader");
            in(memory, u"m_PriorityEnemy") = nullptr, in(memory, u"m_Leader") = &of_monster;
            Expect(!holds(of_kind("HasEnemy")) && holds(of_kind("HasLeader")), "a leader, but no enemy");
        }
        {
            ScriptObject& close = of_kind("EnemyClose");
            real(close, u"m_Distance") = 100.0f, way(here, u"m_Act") = { 10, 20, 30 }, way(monster, u"Location") = { 10, 20, 125 };
            Expect(!holds(close), "no enemy is not close");
            in(memory, u"m_PriorityEnemy") = &of_monster;
            Expect(holds(close), "an enemy who is close");
            way(monster, u"Location") = { 80, 20, 105 };
            Expect(!holds(close), "one who is further away");
            way(monster, u"Location") = { 110, 20, 30 };
            Expect(!holds(close), "one who is just that far away");
            way(monster, u"Location") = { 10, 119, 30 }, whole(monster, u"Health") = 0;
            Expect(!holds(close), "one who is dead");
            whole(monster, u"Health") = 1, yes(close, u"m_UnknownEnemyCheckRequired") = true;
            Expect(!holds(close), "none that they know of");
            ScriptObject& gone = agent(nullptr);
            Steps::Append(machine, memory, u"m_MyEnemies", &gone);
            Expect(!holds(close), "one who is gone");
            Steps::Append(machine, memory, u"m_MyEnemies", &of_monster);
            Expect(holds(close), "any of those they know of");
            ScriptObject& of_player = agent(nullptr);
            byte(of_player, u"m_AgentPawnType") = 1, list(memory, u"m_MyEnemies").count = 1, reinterpret_cast<ScriptObject**>(list(memory, u"m_MyEnemies").data)[0] = &of_player;
            way(here, u"m_Act") = {};
            Expect(holds(close), "the player without a person is where nothing is");

            // Of a certain kind
            yes(close, u"m_UnknownEnemyCheckRequired") = false, way(monster, u"Location") = {};
            ScriptObject& direct = make(u"SHGameAI.AIActorTypeDirect");
            in(close, u"m_EnemyType") = &direct;
            const auto of = [&](const char16_t* kind) { const DefinitionId id = program.Find(kind); return world.Refer(id.package, id.object); };
            Expect(holds(close), "all of no kinds");
            byte(direct, u"m_Operation") = 1;
            Expect(!holds(close), "one of no kinds");
            Steps::Append(machine, direct, u"m_ActorType", of(u"SHGame.SHPlayerPawn"));
            Expect(!holds(close), "not of that kind");
            Steps::Append(machine, direct, u"m_ActorType", of(u"Engine.Pawn"));
            Expect(holds(close), "of one of two kinds");
            byte(direct, u"m_Operation") = 0;
            Expect(!holds(close), "but not of both");
            yes(direct, u"m_Negated") = true;
            Expect(holds(close), "which is what was asked for");
            byte(direct, u"m_Operation") = 2, yes(direct, u"m_Negated") = false, reinterpret_cast<ScriptObject**>(list(direct, u"m_ActorType").data)[0] = nullptr;
            Expect(!holds(close), "neither all nor any");
            byte(direct, u"m_Operation") = 0;
            Expect(holds(close), "nothing stands for every kind");
            in(memory, u"m_PriorityEnemy") = &of_player;
            Expect(!holds(close), "nobody is of no kind");
            in(memory, u"m_PriorityEnemy") = &of_monster;

            ScriptObject &by_mind = make(u"SHGameAI.AIActorTypePawn"), &asks = of_kind("IsStunned");
            in(close, u"m_EnemyType") = &by_mind, in(by_mind, u"m_State") = &asks, yes(knows, u"m_Stunned") = true;
            in(*in(monster, u"Controller"), u"m_BrainWrapper") = &mind;
            Expect(holds(close) && byte(asks, u"m_Status") == 4 && !in(asks, u"m_BrainWrapper"), "an enemy whose own mind says so");
            yes(knows, u"m_Stunned") = false;
            Expect(!holds(close), "or does not");
            ScriptObject& damage = of_kind("ReceivedDamage");
            in(by_mind, u"m_State") = &damage, real(knows, u"m_HealthPercentage") = 0.5f, real(damage, u"m_LastHealthState") = 5.0f, real(damage, u"m_MinimalHealthPercentageLost") = 1.0f;
            Expect(!holds(close), "their mind begins to look only now");
            real(damage, u"m_MinimalHealthPercentageLost") = -1.0f;
            Expect(holds(close), "and looks once");
            in(by_mind, u"m_State") = &asks;
            ScriptObject* const controller = std::exchange(in(monster, u"Controller"), nullptr);
            yes(knows, u"m_Stunned") = true;
            Expect(!holds(close), "nobody controls them");
            in(monster, u"Controller") = controller, in(*controller, u"m_BrainWrapper") = nullptr;
            in(close, u"m_EnemyType") = &make(u"SHGameAI.AIActorTypeOther");
            Expect(refused([&] { holds(close); }), "another way to tell kinds");
            ScriptObject& sits = agent(&monster, u"SHGameAI.AIAgentInteract");
            in(memory, u"m_PriorityEnemy") = &sits;
            Expect(refused([&] { holds(close); }), "where another kind of agent is");
            in(memory, u"m_PriorityEnemy") = nullptr, yes(knows, u"m_Stunned") = false;
        }
        {
            ScriptObject& weapon = of_kind("HasWeapon");
            const auto with = [&](const char16_t* has, const char16_t* wants) {
                yes(knows, has) = true, yes(weapon, wants) = true;
                const bool both = holds(weapon);
                yes(weapon, wants) = false;
                const bool unwanted = holds(weapon);
                yes(knows, has) = false, yes(weapon, wants) = true;
                const bool missing = holds(weapon);
                yes(weapon, wants) = false;
                return both && !unwanted && !missing;
            };
            Expect(with(u"m_ThrowWeaponReady", u"m_Throw") && with(u"m_WeaponReady", u"m_Melee") && with(u"m_FireWeaponReady", u"m_Fire"), "weapons of three kinds");
            yes(knows, u"m_FireWeaponReady") = yes(weapon, u"m_Fire") = yes(weapon, u"m_FireAmmoLoaded") = true;
            const bool empty = !holds(weapon);
            whole(knows, u"m_FireWeaponAmmoActual") = 1;
            const bool loaded = holds(weapon);
            yes(weapon, u"m_FireAmmoAvailable") = true;
            const bool no_more = !holds(weapon);
            whole(knows, u"m_FireWeaponAmmoAvailable") = 1;
            Expect(empty && loaded && no_more && holds(weapon), "what is in it, and what else there is");
            yes(knows, u"m_FireWeaponReady") = false;
        }
        for (const auto& [name, now] : { std::pair{ "AdventureDifficulty", u"m_AdventureDifficulty" }, std::pair{ "GameDifficulty", u"m_GameDifficulty" } })
        {
            ScriptObject& condition = of_kind(name);
            byte(condition, u"m_Difficulty") = 1;
            const auto compare = [&](uint8_t how) {
                byte(condition, u"m_DifficultyCompare") = how;
                int which = 0;
                for (uint8_t i = 0; i < 3; i++)
                    byte(knows, now) = i, which |= holds(condition) << i;
                return which;
            };
            Expect(compare(0) == 0b001 && compare(1) == 0 && compare(2) == 0b010 && compare(3) == 0 && compare(4) == 0b100, name);
        }
        {
            ScriptObject& style = of_kind("Locomotion");
            Expect(holds(style), "no way of moving");
            in(style, u"m_LocomotionStyleType") = &info;
            Expect(!holds(style), "another way of moving");
            in(knows, u"m_LocomotionStyle") = &info;
            Expect(holds(style), "the same way of moving");
        }
        {
            ScriptObject& fight = of_kind("IsInCloseCombat");
            const DefinitionId id = program.Find(u"SHGame.SHPlayerPawn");
            const bool nobody = !holds(fight);
            in(knows, u"m_CloseCombatEnemy") = &of_monster;
            const bool anybody = holds(fight);
            in(fight, u"m_SpecificPawn") = world.Refer(id.package, id.object);
            Expect(nobody && anybody && !holds(fight), "a fight at close quarters with somebody of a kind");
            in(knows, u"m_CloseCombatEnemy") = &of_hero;
            Expect(holds(fight), "with one of that kind");
        }
        {
            ScriptObject &pushes = of_kind("IsPushingObject"), &peeks = of_kind("IsPeeking"), &hurt = of_kind("IsBeingInjured"), &pushed = agent(nullptr, u"SHGameAI.AIAgentActor"), &door = agent(nullptr, u"SHGameAI.AIAgentDoor");
            Expect(!holds(pushes) && !holds(peeks) && !holds(hurt), "nothing goes on");
            in(knows, u"m_PushedObject") = &pushed, in(knows, u"m_DoorPeeked") = &door, in(resources, u"m_DamageInProgress") = &of_hero;
            Expect(!holds(pushes) && !holds(peeks) && holds(hurt), "with things that are gone");
            in(pushed, u"m_WrappedObject") = in(door, u"m_WrappedObject") = &info;
            Expect(holds(pushes) && holds(peeks), "something is pushed, a door is ajar");
        }
        {
            ScriptObject &may = of_kind("PotentialCloseCombatInitiation"), &attack = make(u"SHGame.ScreamerActionAttack"), &by = agent(nullptr);
            Expect(!holds(may), "no attack");
            in(resources, u"m_AttackInProgress") = &by;
            Expect(!holds(may), "an attack that is over");
            in(by, u"m_WrappedObject") = &attack, byte(attack, u"m_AttackType") = 1;
            const bool late = !holds(may);
            yes(attack, u"m_CloseCombatInitPhasePossible") = true;
            const bool now = holds(may);
            byte(attack, u"m_AttackType") = 2;
            Expect(late && now && !holds(may), "an attack that may become a fight at close quarters");
            in(by, u"m_WrappedObject") = &info;
            Expect(!holds(may), "another attack");
        }
        for (const auto& [name, holder] : { std::pair{ "PlayingBodyAnimation", u"m_AnimBody" }, std::pair{ "PlayingHandAnimation", u"m_AnimHands" } })
        {
            ScriptObject &condition = of_kind(name), &place = make(u"SHGameAI.ActionHolder"), &asked = make(u"OurGameAI.AIBehaviourEmpty"), &goes = make(u"OurGameAI.AIBehaviourEmpty");
            in(resources, holder) = &place;
            const bool nothing = !holds(condition);
            in(place, u"m_Act") = &goes, in(place, u"m_Req") = &asked, byte(goes, u"m_Status") = 1;
            const bool plays = holds(condition);
            in(place, u"m_KeyOwner") = &info;
            const bool other = !holds(condition);
            byte(asked, u"m_Status") = 1, byte(goes, u"m_Status") = 2;
            Expect(nothing && plays && other && holds(condition), name);
        }
        {
            ScriptObject &stick = of_kind("PlayerInput"), &moves = of_kind("IsMoving");
            real(stick, u"m_DeadZone") = 0.5f;
            Expect(!holds(stick) && !holds(moves), "nobody touches the sticks");
            way(input, u"m_InputMoveGlobal") = { 0.6f, 0, 0 }, way(input, u"m_CameraRotation") = { 0, 0.4f, 0.4f }, way(input, u"m_CameraInputVector") = { 0.3f, 0.3f, 0 }, way(input, u"m_LastMoveGlobal") = { 0, 0, 0.1f };
            int which = 0;
            for (uint8_t i = 0; i < 4; i++)
                byte(stick, u"m_Direction") = i, which |= holds(stick) << i;
            Expect(which == 0b0011 && holds(moves), "which stick, and how far");
            way(input, u"m_CameraRotation") = { 0, 0.4f, -0.4f }, byte(stick, u"m_Direction") = 1;
            Expect(holds(stick), "down is as far as up");
            for (const Vector one : { Vector{ -0.1f, 0, 0 }, Vector{ 0, -0.1f, 0 }, Vector{ 0, 0, -0.1f } })
                way(input, u"m_LastMoveGlobal") = one, Expect(holds(moves), "back is as far as forth");
            byte(stick, u"m_Direction") = 3;
            real(stick, u"m_DeadZone") = 0.0f;
            Expect(!holds(stick), "a stick that there is not");
            ScriptObject &frozen = of_kind("CameraFrozen"), &fixed = of_kind("StaticCamera");
            const bool neither = !holds(frozen) && !holds(fixed);
            yes(input, u"m_CameraFrozen") = true;
            const bool one = holds(frozen) && !holds(fixed);
            yes(input, u"m_CameraStatic") = true;
            Expect(neither && one && holds(fixed), "a camera that is frozen, or fixed");
            ScriptObject& running = of_kind("Running");
            yes(running, u"m_PlayerRequest") = true;
            ScriptObject*& service = reinterpret_cast<ScriptObject**>(list(services, u"m_ServiceBackup").data)[2];
            ScriptObject* const had = std::exchange(service, nullptr);
            Expect(!holds(running) && !holds(frozen) && !holds(stick), "a mind without sticks");
            service = had;
        }

        // Wishes
        const auto wish_of = [&](std::initializer_list<ScriptObject*> conditions) -> ScriptObject& {
            ScriptObject &wish = make(u"OurGameAI.AIDesireEnvelopeIsInState"), &inner = make(u"OurGameAI.AIDesireSimple"), &behaviour = make(u"OurGameAI.AIBehaviourEmpty");
            in(wish, u"m_InnerDesire") = &inner, in(inner, u"m_AssociatedBehaviour") = &behaviour, real(wish, u"m_BaseDesirability") = 3.0f, real(inner, u"m_BaseDesirability") = 1.0f;
            for (ScriptObject* one : conditions)
                Steps::Append(machine, wish, u"m_MyStates", one);
            return wish;
        };
        {
            ScriptObject &stunned = of_kind("IsStunned"), &blocked = of_kind("IsBlocking"), &wish = wish_of({ &stunned, &blocked });
            ScriptObject &inner = *in(wish, u"m_InnerDesire"), &behaviour = *in(inner, u"m_AssociatedBehaviour");
            join(wish);
            Expect(byte(wish, u"m_Status") == 1 && in(inner, u"m_BrainWrapper") == &mind && in(behaviour, u"m_BrainWrapper") == &mind && byte(behaviour, u"m_Status") == 1 && in(blocked, u"m_BrainWrapper") == &mind, "all of a wish belongs to a mind");
            BeginThought(machine, state, wish);
            Expect(byte(wish, u"m_Status") == 2 && byte(inner, u"m_Status") == 2 && byte(behaviour, u"m_Status") == 1 && byte(blocked, u"m_Status") == 2, "it begins, but its behaviour waits");
            const auto wanted = [&](bool one, bool other) { return yes(knows, u"m_Stunned") = one, yes(knows, u"m_Blocking") = other, GoOnThinking(machine, state, wish), IsWanted(machine, wish); };
            Expect(!wanted(false, false) && !wanted(true, false) && !wanted(false, true) && wanted(true, true) && real(wish, u"m_ActualDesirability") == 3.0f, "it is wanted if all of it holds");
            real(inner, u"m_BaseDesirability") = real(wish, u"m_BaseDesirability") = 0.5f;
            Expect(wanted(true, true) && !wanted(true, false) && real(wish, u"m_ActualDesirability") == 0.0f, "half a wish is one, too");
            real(inner, u"m_BaseDesirability") = 0.0f;
            Expect(!wanted(true, true) && real(wish, u"m_ActualDesirability") == 0.0f, "and if there is something to want");
            DoWanted(machine, state, wish);
            Expect(byte(behaviour, u"m_Status") == 2, "its behaviour begins with its turn");
            Finish(machine, state, wish);
            Expect(byte(wish, u"m_Status") == 4 && byte(inner, u"m_Status") == 4 && byte(behaviour, u"m_Status") == 4 && byte(stunned, u"m_Status") == 4, "all of it ends");
            byte(behaviour, u"m_Status") = 1, byte(inner, u"m_Status") = 2;
            Finish(machine, state, inner);
            Expect(byte(behaviour, u"m_Status") == 1, "a behaviour that never began does not end");
            replaces(inner, u"m_BaseDesirability", u"m_Wish"), replaces(behaviour, u"m_Time", u"m_Long"), real(given, u"m_Wish") = 7, real(given, u"m_Long") = 8;
            in(inner, u"m_BrainWrapper") = in(behaviour, u"m_BrainWrapper") = &mind, join(wish);
            Expect(real(inner, u"m_BaseDesirability") == 7 && real(behaviour, u"m_Time") == 8, "settings that replace those of a part");
            ScriptObject &damage = of_kind("ReceivedDamage"), &hurt = wish_of({ &damage });
            real(knows, u"m_HealthPercentage") = 1.0f, join(hurt), BeginThought(machine, state, hurt), real(knows, u"m_HealthPercentage") = 0.5f, GoOnThinking(machine, state, hurt);
            Expect(IsWanted(machine, hurt), "its conditions go on, too");
            ScriptObject &many = *(in(inner, u"m_AssociatedBehaviour") = &make(u"OurGameAI.AIBehaviourBehaviourHolder")), &one = make(u"OurGameAI.AIBehaviourEmpty");
            Steps::Append(machine, many, u"m_SubBehaviours", &one), join(wish);
            Expect(in(many, u"m_BrainWrapper") == &mind && in(one, u"m_BrainWrapper") == &mind, "and those of many behaviours");
            Expect(refused([&] { BeginThought(machine, state, join(make(u"OurGameAI.AIDesireOther"))); }), "other wishes");
        }

        // A step that watches a mind
        const auto step = [&](const char16_t* kind, std::initializer_list<const char16_t*> outputs) -> ScriptObject& {
            ScriptObject& op = make(kind);
            one_more(op, u"InputLinks"), one_more(op, u"InputLinks");
            for (const char16_t* one : outputs)
                one_more(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = one;
            return op;
        };
        {
            ScriptObject &op = step(u"SHGame.SeqEvent_PawnAIState", { u"Activated", u"Terminated" }), &value = make(u"Engine.SeqVar_Bool");
            const DefinitionId id = program.Find(u"Engine.SeqVar_Bool");
            const Members link = one_more(op, u"VariableLinks");
            link.Get<std::u16string>(u"LinkDesc") = u"Value", link.Get<ScriptObject*>(u"ExpectedType") = world.Refer(id.package, id.object);
            ScriptArray& linked = link.Get<ScriptArray>(u"LinkedVariables");
            InsertInArray(link.ElementOf(u"LinkedVariables"), linked, 0, 1), reinterpret_cast<ScriptObject**>(linked.data)[0] = &value;
            const auto run = [&] {
                for (int32_t i = 0; i < 2; i++)
                    Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse") = false;
                const auto over = UpdateSmallStep(machine, state, op, 0x82C02208, 0.1f);
                return Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse") + 2 * Steps::Output(machine, op, 1).Get<bool>(u"bHasImpulse") + 4 * (over && *over) + 8 * !over;
            };
            ScriptObject& stunned = of_kind("IsStunned");
            in(op, u"m_DesireToCheck") = &wish_of({ &stunned });
            yes(knows, u"m_Stunned") = false;
            Expect(run() == 0 && !in(op, u"m_ActualDesire"), "nobody to watch");
            in(op, u"m_Target") = &monster;
            Expect(run() == 0 && !in(op, u"m_ActualDesire"), "somebody without a mind");
            in(op, u"m_Target") = in(hero, u"Controller"), byte(mind, u"m_Status") = 1;
            Expect(run() == 0 && !in(op, u"m_ActualDesire"), "a mind that is not awake");
            byte(mind, u"m_Status") = 2, whole(value, u"bValue") = 1;
            Expect(run() == 2 && whole(value, u"bValue") == 0 && in(op, u"m_ActualPawn") == &hero, "at first it says how it is");
            ScriptObject* const wish = in(op, u"m_ActualDesire");
            Expect(wish && wish != in(op, u"m_DesireToCheck") && in(*wish, u"m_BrainWrapper") == &mind, "it has a wish of its own");
            Expect(run() == 0 && in(op, u"m_ActualDesire") == wish && byte(*in(*in(*wish, u"m_InnerDesire"), u"m_AssociatedBehaviour"), u"m_Status") == 1, "nothing changes");
            yes(knows, u"m_Stunned") = true;
            Expect(run() == 1 && whole(value, u"bValue") == 1 && byte(*in(*in(*wish, u"m_InnerDesire"), u"m_AssociatedBehaviour"), u"m_Status") == 2, "it becomes so");
            Expect(run() == 0, "and stays so");
            yes(knows, u"m_Stunned") = false;
            Expect(run() == 2 && whole(value, u"bValue") == 0, "until it is over");
            yes(knows, u"m_Stunned") = true, in(op, u"m_Target") = &monster;
            Expect(run() == 0 && !in(op, u"m_ActualDesire") && !in(op, u"m_ActualPawn") && byte(*wish, u"m_Status") == 4 && !in(*wish, u"m_BrainWrapper"), "somebody else, whom it cannot watch");
            in(op, u"m_Target") = &hero;
            Expect(run() == 1, "somebody of whom it is so at once");
            ScriptObject* const second = in(op, u"m_ActualDesire");
            byte(mind, u"m_Status") = 3;
            Expect(run() == 0 && !in(op, u"m_ActualDesire") && byte(*second, u"m_Status") == 4, "a mind that ends");
            byte(mind, u"m_Status") = 2, run();
            ScriptObject* const third = in(op, u"m_ActualDesire");
            in(hero, u"Controller") = nullptr;
            Expect(run() == 0 && !in(op, u"m_ActualDesire") && byte(*third, u"m_Status") == 2 && !in(*third, u"m_BrainWrapper"), "somebody who lost their mind does not end their wish");
            in(hero, u"Controller") = in(op, u"m_Target") == &hero ? &make(u"SHGame.SHPlayerController") : nullptr;
            in(*in(hero, u"Controller"), u"Pawn") = &hero, in(*in(hero, u"Controller"), u"m_BrainWrapper") = &mind, run();
            Steps::Input(machine, op, 1).Get<bool>(u"bHasImpulse") = true;
            Expect(in(op, u"m_ActualDesire") && run() == 4 && !in(op, u"m_ActualDesire"), "it is told to stop");
        }
        // A command for all of whom something is so
        {
            const DefinitionId simple = program.Find(u"OurGameAI.AIDesireSimple"), envelope = program.Find(u"OurGameAI.AIDesireEnvelopeIsInState"); // as in the game
            for (const DefinitionId id : { simple, envelope })
                real(*machine.DefaultObject(world.Refer(id.package, id.object)), u"m_BaseDesirability") = 1.0f;
            ScriptObject &op = step(u"SHGameAI.SeqAct_AllMonstersCommand", {}), &stunned = of_kind("IsStunned"), &command = make(u"SHGameAI.SHAICommandDamage");
            real(command, u"m_Damage") = 7.0f, byte(op, u"m_CommandPriority") = 3;
            in(info, u"PawnList") = &monster, in(monster, u"NextPawn") = &make(u"Engine.Pawn"), in(*in(monster, u"NextPawn"), u"NextPawn") = &hero;
            in(monster, u"Controller") = nullptr, yes(knows, u"m_Stunned") = true;
            const auto run = [&] {
                list(control, u"m_NewRequests").count = 0;
                const auto over = UpdateSmallStep(machine, state, op, 0x82CDF4C0, 0.1f);
                return over && *over ? list(control, u"m_NewRequests").count : -1;
            };
            in(op, u"m_StateToCheck") = &stunned;
            Expect(run() == 0, "no command");
            in(op, u"m_StateToCheck") = nullptr, in(op, u"m_CommandToExecute") = &command;
            Expect(run() == 0, "no condition");
            in(op, u"m_StateToCheck") = &stunned;
            Expect(run() == 1, "one person gets the command");
            ScriptObject& request = *Steps::At(list(control, u"m_NewRequests"), 0);
            ScriptObject* const copy = Inside(machine, request, u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand");
            Expect(byte(request, u"m_CommandPriority") == 3 && copy && copy != &command && real(*copy, u"m_Damage") == 7.0f, "a copy of it");
            Expect(!in(stunned, u"m_BrainWrapper"), "the condition of the step itself is not used");
            ScriptObject &manager = make(u"SHGameAI.SHAIManager"), &used = make(u"SHGameAI.SHAICommandDamage");
            const DefinitionId pooled = program.Find(u"OurGameAI.AICommand");
            state.thoughts = &manager, yes(manager, u"m_MainAIObjectConstructor") = true, real(used, u"m_Damage") = 1.0f;
            Steps::Append(machine, manager, u"m_PooledObjects", world.Refer(pooled.package, pooled.object)), Steps::Append(machine, manager, u"m_ObjectPool", &used);
            const bool gave = run() == 1;
            Expect(gave && Inside(machine, *Steps::At(list(control, u"m_NewRequests"), 0), u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand") == &used && real(used, u"m_Damage") == 7.0f && yes(used, u"m_ReferenceCountingEnabled")
                    && whole(used, u"m_ReferencersNumber") == 1 && list(manager, u"m_ObjectPool").count == 1, "a command that nobody uses any longer becomes the copy");
            state.thoughts = nullptr;
            yes(stunned, u"m_Negated") = true;
            Expect(run() == 0, "nobody of whom it is so");
            ScriptObject& damage = of_kind("ReceivedDamage");
            in(op, u"m_StateToCheck") = &damage, real(damage, u"m_LastHealthState") = 5.0f;
            Expect(run() == 0, "the condition begins with each of them");
            in(op, u"m_StateToCheck") = &stunned, yes(stunned, u"m_Negated") = false;
            replaces(*machine.DefaultObject(world.Refer(envelope.package, envelope.object)), u"m_BaseDesirability", u"m_Wish");
            const bool wanted = run() == 1;
            real(given, u"m_Wish") = 0;
            Expect(wanted && run() == 0, "settings that replace those of the wish");
        }
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf(g_failures ? "%d failed\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}

// How a mind ends, and the commands that its parts gave: on small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "mind_ends.h"

#include "ai_orders.h"
#include "engine.h"
#include "minds.h"
#include "sequences.h"
#include "test_words.h"
#include "thinking.h"

#include <cmath>
#include <cstdio>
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
    std::vector<uint8_t> Classes(bool engine, const std::function<void(Maker&, Builder&, Words&, const AddClass&)>& make)
    {
        Maker m;
        Builder build{ m };
        const int32_t root = engine ? m.Add("Class", "Object", 0) : 0;
        Types t{ m, build, engine ? root : m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        if (engine)
            words.Structure("QWord", "whole: A B"), t.Class("Object", 0, words("one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags"), root);
        make(m, build, words, [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); });
        return m.Finish();
    }

    std::vector<uint8_t> Engine()
    {
        return Classes(true, [](Maker&, Builder&, Words&, const AddClass& cls) {
            const int32_t actor = cls("Actor", 0, "flag: bPendingDelete");
            cls("WorldInfo", actor, "real: TimeSeconds"), cls("Pawn", actor, "one: Controller"), cls("Controller", actor, "one: Pawn");
        });
    }

    std::vector<uint8_t> Minds()
    {
        return Classes(false, [](Maker& m, Builder& build, Words& words, const AddClass& cls) {
            words.Structure("PropertyOverride", "name: m_PropertyOverridename m_MyPropertyName");
            words.Structure("Command", "one: m_AICommand byte: m_Status flag: m_ReferenceCountingEnabled"), words.Structure("Part", "Command: m_Command flag: m_Master");
            const int32_t base = cls("AIBase", 0, "whole: m_ReferencersNumber flag: m_ReferenceCountingEnabled list-PropertyOverride: m_PropertyOverride");
            const int32_t living = cls("AIBaseLivingObject", cls("AIBaseServiceOwner", base, "one: m_BrainWrapper"), "byte: m_Status");
            const int32_t mind = With(m, build, words, "AIBrainWrapper", base, "one: m_Brain m_Services m_Bridge byte: m_Status", { { "Terminate", "", "" }, { "Deinitialize", "", "" } });
            cls("AIManager", mind, "");
            cls("AIBrain", living, "one: m_StrategicLayer m_TacticalLayer m_ActionLayer"), cls("AITacticalLayerSimple", living, "one: m_MainBehaviour list-Command: m_TAICommandContainer"), cls("AITacticalLayerOther", living, "");
            cls("AIActionLayerSimple", living, "list-Command: m_InputCommands things: m_ActionsBeingProcessed"), cls("AIServiceLayerSimple", living, "things: m_ServiceBackup names: m_ServiceNameBackup");
            const int32_t action = cls("AIAction", living, "Command: m_MainCommand");
            cls("AIActionSimple", action, ""), cls("AIActionSerial", action, "things: m_ActionsBeingProcessed"), cls("AIActionNot", action, "one: m_SubAction"), cls("AIActionRequest", action, "one: m_MainRequest");
            cls("AIRequest", base, "byte: m_Status flag: m_Interruptible"), cls("UtilArrayOfObjects", base, "things: m_Array");
            const int32_t command = cls("AICommand", base, ""), several = cls("AICommandMulti", command, "byte: m_Status m_ParallelType list-Part: m_InputCommands m_BeingProcessedCommands m_CompletedCommands m_FailedCommands");
            cls("AICommandSimple", command, "byte: m_Status"), cls("AICommandSerial", several, ""), cls("AICommandParallel", several, ""), cls("AICommandNot", command, "Command: m_SubCommand"), cls("AICommandOther", command, "");
            cls("AIBehaviourEmpty", living, ""), cls("AIBehaviourDesireHolder", living, "things: m_SubDesires"), cls("AIDesireSimple", living, "one: m_AssociatedBehaviour");
            cls("AIDesireEnvelope", living, "one: m_InnerDesire"), cls("AIDesireEnvelopeIsInState", living, "one: m_InnerDesire things: m_MyStates"), cls("AIServiceRequest", base, "byte: m_Status name: m_ServiceID");
        });
    }

    std::vector<uint8_t> Common()
    {
        return Classes(false, [](Maker& m, Builder&, Words&, const AddClass& cls) { cls("AIStateAnd", m.Import("OurGameAI", "AIBaseLivingObject"), "things: m_MyStates"); });
    }

    std::vector<uint8_t> GameMinds()
    {
        return Classes(false, [](Maker& m, Builder&, Words& words, const AddClass& cls) {
            words.structures["Command"] = m.Import("OurGameAI", "Command");
            words.Structure("Chance", "real: m_Value m_PM m_TossedValue flag: m_TossOnce m_Tossed"), words.Structure("Special", "one: m_Action"), words.Structure("Setting", "one: m_State");
            const auto ours = [&](const char* name) { return m.Import("OurGameAI", name); };
            const int32_t base = ours("AIBase"), living = ours("AIBaseLivingObject"), simple = ours("AICommandSimple"), request = ours("AIServiceRequest");
            cls("SHAIManager", ours("AIManager"), "flag: m_MainAIObjectConstructor things: m_PooledObjects m_ObjectPool m_ObjectAgents");
            cls("AIAgentPawn", cls("AIAgentActor", base, "one: m_WrappedObject"), "byte: m_AgentPawnType"), cls("AIAgentInteract", base, "one: m_WrappedObject byte: m_InteractionId");
            const int32_t memory = cls("SHAIServiceMemoryBase", living, "things: m_NewRequests m_DataStoreBackUp");
            cls("SHAIServiceMemory", memory, "one: m_PriorityEnemy things: m_MyEnemies"), cls("SHAIServiceState", living, "things: m_NewRequests one: m_ScriptedInput m_Me real: m_Time flag: m_CanJump");
            cls("SHAIServiceInput", living, "things: m_InputRequests m_OtherRequests m_ActualPlayerCommands"), cls("SHAIServiceDebug", living, "things: m_NewRequests"), cls("SHAIServicePathFollowing", living, "one: m_ActualPathRequest");
            cls("SHAIServiceExternalCommunication", living, "things: m_NewRequests"), cls("SHAIHolderFloat", base, "real: m_Value");
            cls("SHAIServiceRequestMemoryInsert", request, "name: m_IndexToInsert one: m_ObjectToInsert"), cls("SHAIServiceRequestExternal", request, "one: m_RequestToPass m_Target");
            cls("Player", 0, "one: m_BrainWrapper"), cls("AIServiceRequestScriptControlSetEnemy", request, "one: m_Enemy m_AffectedPawn"), cls("SHAIServiceRequestSetInputRules", request, "byte: m_Operation flag: m_RequiredPS3TiltLeftRight m_RequiredPS3TiltForwardBackward");
            cls("SHAICommandCombatStop", simple, ""), cls("SHAICommandBodyAnim", simple, "name: m_AnimID"), cls("SHAICommandSpecialAnim", simple, "name: m_AnimID"), cls("SHAICommandScriptedInput", simple, "things: m_AnimSets"), cls("SHAICommandGesture", simple, "one: m_AnimSet");
            cls("SHAICommandDamage", simple, "one: m_DamageInfo"), cls("SHAICommandInteract", simple, "one: m_Interaction"), cls("SHAICommandRequest", simple, "one: m_ServiceRequest byte: m_TargetType");
            cls("SHAICommandInformAboutActionStatus", simple, "one: m_Target name: m_ActionName m_ActionStatus"), cls("SHAICommandShaderValue", simple, "name: m_ID real: m_FloatValue1 flag: m_BoolValue1");
            const auto behaviour = [&](const char* name, const char* members) { cls(name, living, members); };
            behaviour("SHAIActionRequest", "Command: m_MainCommand one: m_ServiceRequest"), behaviour("SHAIActionFollowPathComplex", "list-Special: m_SpecialActions one: m_MainRequest");
            behaviour("SHAIBehaviourFollow", "flag: m_EndMoveWhenTerminatedRequired Command: m_Command"), behaviour("SHAIBehaviourGeneralNonCombatEnemyMet", "Command: m_Command"), behaviour("SHAIBehaviourFightMelee", "Command: m_CommandAttack m_CommandSecondary");
            behaviour("SHAIBehaviourPatrolAction", "Command: m_Command name: m_MemTagForAction"), behaviour("SHAIBehaviourUseAP", "Command: m_Command"), behaviour("SHAIBehaviourSetState", "Command: m_CommandCombat m_CommandStrafe");
            behaviour("SHAIBehaviourSetMemoryData", "one: m_Memory m_CustomObject byte: m_OperationTerminate flag: m_UseMeAsCustomObjectRequired name: m_MemoryTag");
            behaviour("SHAIBehaviourTimeStamp", "one: m_Memory byte: m_OperationTerminate Chance: m_ActualTimeModifier name: m_MemoryTag");
            behaviour("SHAIBehaviourSetMemoryFloatData", "one: m_Memory flag: m_OperationOnTerminate showOperandLeft showOperandRight real: m_OperandLeft m_OperandRight m_OperandLeftRandomize m_OperandRightRandomize "
                                                         "name: m_OperandLeftMemoryTag m_OperandRightMemoryTag m_ResultMemoryTag byte: m_Arithmetic m_Operation");
            behaviour("SHAIBehaviourApplyForGroupPosition", "one: m_LastEnemy"), behaviour("SHAIBehaviourShadeClose", "things: m_FunctionAppliedOnDistance m_FunctionAppliedOnDistanceForGameSpeed m_FunctionAppliedOnHealthPercentage m_FunctionAppliedOnDistanceForDrainingPerSecond flag: m_Killed");
            behaviour("SHAIBehaviourFSM", ""), behaviour("SHAIBehaviourPlayerPeeking", ""), behaviour("SHAIBehaviourDoor", "one: m_StopPeekingState m_FastOpenState"), behaviour("SHAIBehaviourPlayerCustomizableWithInputMapping", "things: m_AllowedComplexReaction");
            cls("PlayerComplexReactionGetOverStun", 0, "real: m_LastStunEnd"), cls("PlayerComplexReactionLookAtInterestingPoint", 0, "one: m_LookAtRequest"), cls("PlayerComplexReactionTakeout", 0, "one: m_TakeOutRequest m_MemoryInsertRequest m_HelperRequest");
            behaviour("SHAIBehaviourScreamerCombatPlayer", "flag: m_CombatEnded Command: m_MainCommand"), behaviour("SHAIBehaviourPlayerCustomizable2", "list-Setting: m_Setting"), behaviour("SHAIBehaviourPlayerContestAnimate", "flag: m_Winner m_Canceled name: m_WinnerMemTag");
            behaviour("SHAIBehaviourPlayerContest", "one: m_Contest m_Animation m_Instigator things: m_ContestWinningCondition m_ContestLoosingCondition m_ContestCancelCondition");
            behaviour("SHAIStateEnemyState", "one: m_ActualPawn m_ActualDesire name: m_ActualPawnName"), behaviour("SHAIStateReserveEnemy", "one: m_ReservationRequest");
        });
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAI", Minds() }, std::pair{ u"OurGameAICommon", Common() }, std::pair{ u"SHGameAI", GameMinds() } })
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
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto life = [&](ScriptObject& o) -> uint8_t& { return Field<uint8_t>(machine, o, u"m_Status"); };
        const auto users = [&](ScriptObject& o) -> int32_t& { return Field<int32_t>(machine, o, u"m_ReferencersNumber"); };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), 0);
            for (ScriptObject* one : all)
                Steps::Append(machine, o, n, one);
        };
        const auto nth = [&](ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? Steps::At(list(o, n), i) : nullptr; };
        const auto is = [&](ScriptObject* o, const char16_t* cls) { return o && o->type->id == program.Find(cls); };
        const auto name = [&](const char16_t* text) { return machine.NameFrom(text); };
        const auto throws = [](const auto& what, bool not_written) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return not_written;
            }
            catch (const ScriptError&)
            {
                return !not_written;
            }
            return false;
        };
        RegisterMindEnds(machine, state);
        ScriptObject &info = make(u"Engine.WorldInfo"), &manager = make(u"SHGameAI.SHAIManager");
        state.levels.push_back({}), state.levels[0].actors.push_back(&info), state.transient = &make(u"Engine.Object"), state.thoughts = &manager;
        real(info, u"TimeSeconds") = 12.0f;

        // ---- Commands ----
        const auto counted = [&](const char16_t* cls, uint8_t status = 1) -> ScriptObject& {
            ScriptObject& one = make(cls);
            if (one.type->by_name.contains({ world.Names().Index(u"m_Status"), 0 }))
                life(one) = status;
            return yes(one, u"m_ReferenceCountingEnabled") = true, one;
        };
        const auto place = [&](ScriptObject& o, const char16_t* n) { return CommandPlace(Inside(machine, o, n)); };
        const auto part = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        {
            ScriptObject &holder = make(u"SHGameAI.SHAIBehaviourFollow"), &walk = counted(u"OurGameAI.AICommandSimple"), &free = make(u"OurGameAI.AICommandSimple");
            Hold(machine, place(holder, u"m_Command"), &walk);
            Expect(users(walk) == 1 && place(holder, u"m_Command").counts && place(holder, u"m_Command").status == CommandStatus::New, "a place counts among those that have a command");
            {
                HeldCommand again(machine, &walk, CommandStatus::GoesOn);
                Expect(users(walk) == 2 && again.Place().command == &walk, "also one for a while");
            }
            Expect(users(walk) == 1 && LookAfter(machine, place(holder, u"m_Command")) == CommandStatus::GoesOn && GoesOn(machine, walk), "until then");
            life(walk) = 3;
            Expect(LookAfter(machine, place(holder, u"m_Command")) == CommandStatus::Done && users(walk) == 0 && !place(holder, u"m_Command").command, "one that is over is let go");
            Expect(LookAfter(machine, place(holder, u"m_Command")) == CommandStatus::Done, "and its end stays known");
            Hold(machine, place(holder, u"m_Command"), &free), LetGo(machine, place(holder, u"m_Command"));
            Expect(place(holder, u"m_Command").command == &free && users(free) == 0, "one that nobody counts stays where it is");
            life(walk) = 1, Hold(machine, place(holder, u"m_Command"), &walk), GiveUp(machine, place(holder, u"m_Command"));
            Expect(life(walk) == 4 && users(walk) == 0 && place(holder, u"m_Command").status == CommandStatus::Failed, "one that is given up fails");
            GiveUp(machine, place(holder, u"m_Command"));
            Expect(place(holder, u"m_Command").status == CommandStatus::Failed, "once");

            ScriptObject &gesture = make(u"SHGameAI.SHAICommandGesture"), &stick = make(u"SHGameAI.SHAICommandScriptedInput"), &hurt = make(u"SHGameAI.SHAICommandDamage"), &other = make(u"OurGameAI.AICommandOther");
            in(gesture, u"m_AnimSet") = in(hurt, u"m_DamageInfo") = &info, put(stick, u"m_AnimSets", { &info });
            for (ScriptObject* one : { &gesture, &stick, &hurt, &other })
                EndCommand(machine, *one, true);
            Expect(!in(gesture, u"m_AnimSet") && !in(hurt, u"m_DamageInfo") && list(stick, u"m_AnimSets").count == 0 && life(gesture) == 3 && !GoesOn(machine, other), "at the end they need nothing more");
        }
        {
            ScriptObject &opposite = make(u"OurGameAI.AICommandNot"), &walk = counted(u"OurGameAI.AICommandSimple");
            Hold(machine, place(opposite, u"m_SubCommand"), &walk);
            Expect(GoesOn(machine, opposite), "the opposite of what goes on goes on");
            EndCommand(machine, opposite, true);
            Expect(life(walk) == 4 && users(walk) == 0 && place(opposite, u"m_SubCommand").status == CommandStatus::Failed && !GoesOn(machine, opposite), "and is done when the other fails");
            HeldCommand held(machine, &opposite);
            Expect(LookAfter(machine, held.Place()) == CommandStatus::Done, "as whoever has it learns");
        }
        {
            const auto together = [&](const char16_t* cls, uint8_t type, std::initializer_list<std::pair<ScriptObject*, bool>> parts) -> ScriptObject& { // all of them go on
                ScriptObject& all = make(cls);
                life(all) = 1, byte(all, u"m_ParallelType") = type;
                for (const auto& [one, master] : parts)
                    AddCommand(machine, all, *one, master);
                ScriptArray &from = list(all, u"m_InputCommands"), &to = list(all, u"m_BeingProcessedCommands");
                std::swap(from.data, to.data), std::swap(from.count, to.count), std::swap(from.capacity, to.capacity);
                for (int32_t i = 0; i < to.count; i++)
                    CommandPlace(part(all, u"m_BeingProcessedCommands", i).Inside(u"m_Command")).status = CommandStatus::GoesOn;
                return all;
            };
            const auto now = [&](ScriptObject& all) {
                HeldCommand held(machine, &all);
                return LookAfter(machine, held.Place());
            };
            ScriptObject &a = counted(u"OurGameAI.AICommandSimple"), &b = counted(u"OurGameAI.AICommandSimple");
            ScriptObject& serial = together(u"OurGameAI.AICommandSerial", 0, { { &a, false }, { &b, true } });
            Expect(users(a) == 1 && now(serial) == CommandStatus::GoesOn, "several go on as long as one does");
            life(a) = 4;
            Expect(now(serial) == CommandStatus::GoesOn && list(serial, u"m_FailedCommands").count == 1 && list(serial, u"m_BeingProcessedCommands").count == 1, "one that fails and does not matter");
            life(b) = 3;
            Expect(now(serial) == CommandStatus::Done && life(serial) == 3 && list(serial, u"m_CompletedCommands").count == 1 && list(serial, u"m_FailedCommands").count == 0 && users(b) == 0, "is no harm when the others are done");
            life(a) = life(b) = 1;
            ScriptObject& strict = together(u"OurGameAI.AICommandParallel", 0, { { &a, true }, { &b, false } });
            life(a) = 4;
            Expect(now(strict) == CommandStatus::Failed && life(b) == 4 && list(strict, u"m_BeingProcessedCommands").count == 0, "with one on which all depends the others end as well");
            life(a) = life(b) = 1;
            ScriptObject& easy = together(u"OurGameAI.AICommandParallel", 1, { { &a, true }, { &b, false } });
            life(a) = 4;
            const bool on = now(easy) == CommandStatus::GoesOn;
            life(b) = 3;
            Expect(on && now(easy) == CommandStatus::Done, "or all have their time");
            life(a) = 1;
            Expect(now(together(u"OurGameAI.AICommandParallel", 7, { { &a, true } })) == CommandStatus::Failed && life(a) == 4, "another kind of being together fails");
            ScriptObject& waits = make(u"OurGameAI.AICommandSerial");
            Expect(now(waits) == CommandStatus::GoesOn, "what did not begin yet waits");
            ScriptObject& vague = make(u"OurGameAI.AICommandMulti");
            Expect(now(vague) == CommandStatus::Failed, "several of no kind fail");
        }

        // ---- A whole mind ----
        ScriptObject &mind = make(u"OurGameAI.AIBrainWrapper"), &brain = make(u"OurGameAI.AIBrain"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &tactics = make(u"OurGameAI.AITacticalLayerSimple"), &strategy = make(u"OurGameAI.AITacticalLayerSimple"),
                     &body = make(u"OurGameAI.AIActionLayerSimple"), &empty = make(u"OurGameAI.AIBehaviourEmpty"), &memory = make(u"SHGameAI.SHAIServiceMemory"), &now = make(u"SHGameAI.SHAIServiceState"), &input = make(u"SHGameAI.SHAIServiceInput"),
                     &outside = make(u"SHGameAI.SHAIServiceExternalCommunication"), &me = make(u"SHGameAI.AIAgentPawn");
        in(mind, u"m_Brain") = &brain, in(mind, u"m_Services") = &services, in(brain, u"m_StrategicLayer") = &strategy, in(brain, u"m_TacticalLayer") = &tactics, in(brain, u"m_ActionLayer") = &body, in(now, u"m_Me") = &me;
        in(strategy, u"m_MainBehaviour") = &make(u"OurGameAI.AIBehaviourEmpty"), in(tactics, u"m_MainBehaviour") = &empty;
        for (const auto& [called, one] : { std::pair{ u"Memory", &memory }, std::pair{ u"State", &now }, std::pair{ u"Input", &input }, std::pair{ u"ExternalCommunication", &outside } })
        {
            Steps::Append(machine, services, u"m_ServiceBackup", one);
            ScriptArray& names = list(services, u"m_ServiceNameBackup");
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), names, names.count, 1);
            reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = name(called);
        }
        named(*machine.DefaultObject(world.Refer(program.Find(u"SHGameAI.SHAIServiceRequestExternal").package, program.Find(u"SHGameAI.SHAIServiceRequestExternal").object)), u"m_ServiceID") = name(u"ExternalCommunication");
        named(*machine.DefaultObject(world.Refer(program.Find(u"SHGameAI.SHAIServiceRequestSetInputRules").package, program.Find(u"SHGameAI.SHAIServiceRequestSetInputRules").object)), u"m_ServiceID") = name(u"Input");
        const std::initializer_list<ScriptObject*> whole = { &brain, &services, &tactics, &strategy, &body, &empty, &memory, &now, &input, &outside };
        const auto begin = [&] {
            for (ScriptObject* one : whole)
                in(*one, u"m_BrainWrapper") = &mind, life(*one) = 2;
        };
        begin();
        const auto part_of = [&](const std::u16string& cls) -> ScriptObject& { // one that goes on
            ScriptObject& one = make(cls);
            in(one, u"m_BrainWrapper") = &mind, life(one) = 2;
            return one;
        };
        const auto asked = [&](const char16_t* cls = u"OurGameAI.AIServiceRequest", uint8_t status = 0) -> ScriptObject& {
            ScriptObject& one = make(cls);
            life(one) = status;
            return one;
        };
        const auto given = [&]() -> ScriptObject* { // the command that the body got last
            const int32_t count = list(tactics, u"m_TAICommandContainer").count;
            return count ? CommandPlace(part(tactics, u"m_TAICommandContainer", count - 1)).command : nullptr;
        };
        const auto end = [&](ScriptObject& one) { EndPart(machine, state, one); };
        {
            ScriptObject &walk = counted(u"OurGameAI.AICommandSimple"), &fails = counted(u"OurGameAI.AICommandSimple"), &does = make(u"OurGameAI.AIActionSimple"), &did = make(u"OurGameAI.AIActionSimple");
            ScriptArray& waiting = list(body, u"m_InputCommands");
            ResizeArray(ElementOf(machine, body, u"m_InputCommands"), waiting, 2);
            Hold(machine, CommandPlace(part(body, u"m_InputCommands", 0)), &fails);
            Hold(machine, place(does, u"m_MainCommand"), &walk), life(does) = life(did) = 2, put(body, u"m_ActionsBeingProcessed", { &does, &did });
            place(did, u"m_MainCommand").status = CommandStatus::Done;
            ScriptObject &old = asked(), &answered = asked(u"OurGameAI.AIServiceRequest", 1), &stick = asked();
            put(memory, u"m_NewRequests", { &old, &answered }), in(now, u"m_ScriptedInput") = &stick;
            KeepInMind(machine, state, memory, name(u"Something"), &make(u"SHGameAI.SHAIHolderFloat"));
            ScriptObject& bound = counted(u"OurGameAI.AICommandSimple");
            GiveCommand(machine, empty, &bound);
            const bool had = users(bound) == 1 && given() == &bound;
            life(mind) = 1, machine.Tell(mind, u"Terminate");
            const bool early = life(mind) == 4 && life(does) == 2;
            life(mind) = 2, machine.Tell(mind, u"Terminate");
            bool gone = early && life(mind) == 4;
            for (ScriptObject* one : whole)
                gone = gone && life(*one) == 4;
            Expect(gone && life(does) == 4 && life(did) == 4, "all parts of a mind end");
            Expect(life(walk) == 4 && users(walk) == 0 && life(fails) == 4 && waiting.count == 0 && list(body, u"m_ActionsBeingProcessed").count == 0, "its body does nothing more");
            Expect(had && users(bound) == 0 && list(tactics, u"m_TAICommandContainer").count == 0 && life(bound) == 1, "commands on their way are lost");
            Expect(life(old) == 2 && life(answered) == 1 && life(stick) == 2 && list(memory, u"m_DataStoreBackUp").count == 0, "what it asked for is refused, and all is forgotten");
            machine.Tell(mind, u"Deinitialize");
            Expect(!in(mind, u"m_Brain") && !in(mind, u"m_Services") && life(mind) == 0 && !in(brain, u"m_BrainWrapper") && !in(tactics, u"m_BrainWrapper") && !in(services, u"m_BrainWrapper") && in(memory, u"m_BrainWrapper") == &mind, "then it has no parts any more");
            machine.Tell(mind, u"Terminate"), machine.Tell(mind, u"Deinitialize");
            const bool still = life(mind) == 0;
            life(mind) = 2;
            Expect(still && throws([&] { machine.Tell(mind, u"Terminate"); }, false) && throws([&] { machine.Tell(mind, u"Deinitialize"); }, false), "which can happen once");
            life(mind) = 0;
            in(mind, u"m_Brain") = &brain, in(mind, u"m_Services") = &services, begin();
        }
        {
            ScriptObject &player = make(u"SHGameAI.AIAgentPawn"), &other = make(u"SHGameAI.AIAgentPawn"), &thoughts = make(u"OurGameAI.AIBrain"), &its = make(u"OurGameAI.AIServiceLayerSimple");
            byte(player, u"m_AgentPawnType") = 1, put(manager, u"m_ObjectAgents", { &other, &player, &make(u"SHGameAI.AIAgentInteract") }), put(manager, u"m_ObjectPool", { &info });
            in(manager, u"m_Brain") = &thoughts, in(manager, u"m_Services") = &its;
            EndMind(machine, state, manager);
            Expect(!state.thoughts && list(manager, u"m_ObjectPool").count == 0 && list(manager, u"m_ObjectAgents").count == 1 && nth(manager, u"m_ObjectAgents", 0) == &player && life(thoughts) == 4, "the one that manages all minds keeps only the player");
            state.thoughts = &manager;
        }

        // ---- Parts ----
        {
            Expect(!EndPart(machine, state, empty) && throws([&] { end(part_of(u"SHGameAI.SHAIBehaviourFSM")); }, true), "some do nothing more, and one is not written");
            ScriptObject &wish = part_of(u"OurGameAI.AIDesireSimple"), &around = part_of(u"OurGameAI.AIDesireEnvelopeIsInState"), &both = part_of(u"OurGameAICommon.AIStateAnd"), &asks = part_of(u"SHGameAI.SHAIStateReserveEnemy"), &several = part_of(u"OurGameAI.AIBehaviourDesireHolder"),
                         &does = part_of(u"OurGameAI.AIBehaviourEmpty"), &wants = asked();
            in(wish, u"m_AssociatedBehaviour") = &does, in(around, u"m_InnerDesire") = &wish, put(around, u"m_MyStates", { &both }), put(both, u"m_MyStates", { &asks }), put(several, u"m_SubDesires", { &around }), in(asks, u"m_ReservationRequest") = &wants;
            end(several);
            Expect(life(around) == 4 && life(wish) == 4 && life(does) == 4 && life(both) == 4 && life(asks) == 4 && life(wants) == 2 && !in(asks, u"m_ReservationRequest"), "wishes end with their conditions and what they made somebody do");
            LeavePart(machine, both), LeavePart(machine, several);
            Expect(!in(both, u"m_BrainWrapper") && !in(asks, u"m_BrainWrapper") && !in(several, u"m_BrainWrapper") && in(around, u"m_BrainWrapper") == &mind, "only conditions tell their parts that they belong to nobody");
            ScriptObject &door = part_of(u"SHGameAI.SHAIBehaviourDoor"), &stop = part_of(u"OurGameAICommon.AIStateAnd"), &fast = part_of(u"OurGameAICommon.AIStateAnd");
            in(door, u"m_StopPeekingState") = &stop;
            Expect(throws([&] { LeavePart(machine, door); }, false), "a door asks for both of its conditions");
            in(stop, u"m_BrainWrapper") = &mind, in(door, u"m_FastOpenState") = &fast, end(door), LeavePart(machine, door);
            Expect(life(stop) == 4 && life(fast) == 4 && !in(stop, u"m_BrainWrapper") && !in(fast, u"m_BrainWrapper"), "if it has one");
            ScriptObject &enemy = part_of(u"SHGameAI.SHAIStateEnemyState"), &judged = part_of(u"OurGameAI.AIBehaviourEmpty");
            in(enemy, u"m_ActualDesire") = &judged, end(enemy);
            const bool still = life(judged) == 2;
            in(enemy, u"m_ActualPawn") = &me, named(enemy, u"m_ActualPawnName") = name(u"Somebody"), end(enemy);
            Expect(still && life(judged) == 4 && !in(enemy, u"m_ActualPawn") && !in(enemy, u"m_ActualDesire") && named(enemy, u"m_ActualPawnName") == ScriptName{}, "nobody is looked at any more");
        }
        {
            ScriptObject &no = part_of(u"OurGameAI.AIActionNot"), &does = part_of(u"OurGameAI.AIActionSimple"), &walk = counted(u"OurGameAI.AICommandSimple");
            in(no, u"m_SubAction") = &does, Hold(machine, place(does, u"m_MainCommand"), &walk), end(no);
            Expect(life(does) == 4 && life(walk) == 4 && users(walk) == 1, "an action that is not to succeed");
            life(walk) = 1, end(no);
            Expect(life(walk) == 1, "ends once");
            ScriptObject &asks = part_of(u"OurGameAI.AIActionRequest"), &way = asked(u"OurGameAI.AIRequest", 1), &complex = part_of(u"SHGameAI.SHAIActionFollowPathComplex"), &jump = part_of(u"OurGameAI.AIActionSimple");
            in(asks, u"m_MainRequest") = &way, end(asks);
            const bool stays = life(way) == 1;
            yes(way, u"m_Interruptible") = true, in(complex, u"m_MainRequest") = &way;
            ResizeArray(ElementOf(machine, complex, u"m_SpecialActions"), list(complex, u"m_SpecialActions"), 2), part(complex, u"m_SpecialActions", 1).Get<ScriptObject*>(u"m_Action") = &jump;
            end(complex);
            Expect(stays && life(way) == 3 && life(jump) == 4, "a way is only taken back if it can be left");
            ScriptObject &tells = part_of(u"SHGameAI.SHAIActionRequest"), &request = asked();
            in(tells, u"m_ServiceRequest") = &request, life(walk) = 1, users(walk) = 0, Hold(machine, place(tells, u"m_MainCommand"), &walk), end(tells);
            Expect(life(walk) == 4 && life(request) == 2, "what somebody else is to do");
            ScriptObject &follows = part_of(u"SHGameAI.SHAIServicePathFollowing"), &path = asked(u"OurGameAI.AIRequest", 1);
            in(follows, u"m_ActualPathRequest") = &path, end(follows);
            Expect(life(path) == 3 && !in(follows, u"m_ActualPathRequest"), "a way that is followed");
        }
        const auto kept = [&](const char16_t* what) { return KeptInMind(machine, state, memory, name(what)); };
        const auto number = [&](const char16_t* what) { ScriptObject* const one = kept(what); return one ? real(*one, u"m_Value") : -1.0f; };
        {
            ScriptObject &follows = part_of(u"SHGameAI.SHAIBehaviourFollow"), &walk = counted(u"OurGameAI.AICommandSimple");
            Hold(machine, place(follows, u"m_Command"), &walk), end(follows);
            const bool walks = life(walk) == 1;
            yes(follows, u"m_EndMoveWhenTerminatedRequired") = true, end(follows);
            Expect(walks && life(walk) == 4, "who follows somebody may go on walking");

            ScriptObject &meets = part_of(u"SHGameAI.SHAIBehaviourGeneralNonCombatEnemyMet"), &enemy = make(u"SHGameAI.AIAgentPawn"), &second = make(u"SHGameAI.AIAgentPawn");
            end(meets);
            const bool nobody = !kept(u"AI_KnownEnemies");
            const auto meet = [&](ScriptObject* whom) { life(walk) = 1, Hold(machine, place(meets, u"m_Command"), &walk), in(memory, u"m_PriorityEnemy") = whom, end(meets); };
            meet(nullptr), meet(&enemy), meet(&second);
            ScriptObject* const known = kept(u"AI_KnownEnemies");
            Expect(nobody && is(known, u"OurGameAI.UtilArrayOfObjects") && list(*known, u"m_Array").count == 2 && nth(*known, u"m_Array", 1) == &second, "an enemy that was met is known");

            end(part_of(u"SHGameAI.SHAIBehaviourFightMelee"));
            Expect(is(given(), u"SHGameAI.SHAICommandCombatStop"), "a fight stops");
            ScriptObject &sets = part_of(u"SHGameAI.SHAIBehaviourSetState"), &strafes = counted(u"OurGameAI.AICommandSimple");
            Hold(machine, place(sets, u"m_CommandStrafe"), &strafes), end(sets);
            Expect(life(strafes) == 4 && place(sets, u"m_CommandStrafe").command == &strafes, "a stance ends");

            ScriptObject &patrol = part_of(u"SHGameAI.SHAIBehaviourPatrolAction"), &there = make(u"SHGameAI.AIAgentInteract");
            named(patrol, u"m_MemTagForAction") = name(u"Bench"), byte(there, u"m_InteractionId") = 21, KeepInMind(machine, state, memory, name(u"Bench"), &there), end(patrol);
            Expect(is(given(), u"SHGameAI.SHAICommandSpecialAnim") && named(*given(), u"m_AnimID") == name(u"LeaveCurrentAP") && !kept(u"Bench"), "somebody gets up from a bench");
            ScriptObject &uses = part_of(u"SHGameAI.SHAIBehaviourUseAP"), &seat = make(u"Engine.Actor");
            const int32_t before = list(tactics, u"m_TAICommandContainer").count;
            end(uses);
            const bool nowhere = list(tactics, u"m_TAICommandContainer").count == before;
            in(there, u"m_WrappedObject") = &seat, KeepInMind(machine, state, memory, name((PathOf(machine, &uses) + u"_Entered").c_str()), &there), end(uses);
            ScriptObject& both = *given();
            const auto step = [&](int32_t i) { return CommandPlace(part(both, u"m_InputCommands", i).Inside(u"m_Command")).command; };
            Expect(nowhere && is(&both, u"OurGameAI.AICommandSerial") && list(both, u"m_InputCommands").count == 2 && is(step(0), u"SHGameAI.SHAICommandInteract") && in(*in(*step(0), u"m_Interaction"), u"m_WrappedObject") == &seat && byte(*in(*step(0), u"m_Interaction"), u"m_InteractionId") == 22,
                   "or leaves a place");
            Expect(is(step(1), u"SHGameAI.SHAICommandRequest") && is(in(*step(1), u"m_ServiceRequest"), u"SHGameAI.SHAIServiceRequestMemoryInsert") && !in(*in(*step(1), u"m_ServiceRequest"), u"m_ObjectToInsert"), "and forgets it");
        }
        {
            ScriptObject &sets = part_of(u"SHGameAI.SHAIBehaviourSetMemoryData"), &thing = make(u"Engine.Actor");
            named(sets, u"m_MemoryTag") = name(u"Note"), end(sets);
            const bool none = !kept(u"Note");
            in(sets, u"m_Memory") = &memory, end(sets);
            const bool itself = kept(u"Note") == &sets;
            in(sets, u"m_CustomObject") = &thing, end(sets);
            const bool other = kept(u"Note") == &thing;
            yes(sets, u"m_UseMeAsCustomObjectRequired") = true, end(sets);
            const bool person = kept(u"Note") == &me;
            byte(sets, u"m_OperationTerminate") = 2, end(sets);
            const bool stays = kept(u"Note") == &me;
            byte(sets, u"m_OperationTerminate") = 1, end(sets);
            Expect(none && itself && other && person && stays && !kept(u"Note"), "something is remembered or forgotten");

            ScriptObject& stamp = part_of(u"SHGameAI.SHAIBehaviourTimeStamp");
            named(stamp, u"m_MemoryTag") = name(u"Then"), Inside(machine, stamp, u"m_ActualTimeModifier").Get<float>(u"m_Value") = 3, end(stamp);
            in(stamp, u"m_Memory") = &memory, end(stamp);
            const bool then = number(u"Then") == 15;
            byte(stamp, u"m_OperationTerminate") = 1, end(stamp);
            Expect(then && !kept(u"Then"), "when it was");

            ScriptObject& sums = part_of(u"SHGameAI.SHAIBehaviourSetMemoryFloatData");
            named(sums, u"m_ResultMemoryTag") = name(u"Sum"), named(sums, u"m_OperandRightMemoryTag") = name(u"Right"), in(sums, u"m_Memory") = &memory, end(sums);
            const bool only = !kept(u"Sum");
            yes(sums, u"m_OperationOnTerminate") = yes(sums, u"showOperandLeft") = true;
            ScriptObject& right = make(u"SHGameAI.SHAIHolderFloat");
            KeepInMind(machine, state, memory, name(u"Right"), &right);
            const auto result = [&](uint8_t how, float a, float b, uint8_t round = 0) {
                byte(sums, u"m_Operation") = how, byte(sums, u"m_Arithmetic") = round, real(sums, u"m_OperandLeft") = a, real(right, u"m_Value") = b, end(sums);
                return number(u"Sum");
            };
            Expect(only && result(0, 5, 2) == 5 && result(1, 5, 2) == 7 && result(2, 5, 2) == 3 && result(3, 5, 2) == 10 && result(4, 5, 2) == 2.5f && result(4, 5, 0) == 0 && std::abs(result(5, 5, 2) - 25) < 0.001f && result(6, 9, 0) == 3 && result(6, -9, 0) == 0 && result(7, -9, 0) == 9 &&
                       result(8, 5, 2) == 0,
                   "numbers are worked out");
            Expect(result(4, 7, 4, 1) == 1 && result(1, 2.6f, 0.4f, 2) == 3 && result(1, 2.6f, 0.4f, 1) == 2, "in whole numbers, too");
            yes(sums, u"showOperandRight") = true, real(sums, u"m_OperandRight") = 100;
            const float exact = result(1, 5, 2);
            real(sums, u"m_OperandRightRandomize") = 10;
            const float about = result(1, 5, 2);
            Expect(exact == 105 && about != 105 && about >= 95 && about <= 115, "or about so");
        }
        {
            ScriptObject& group = part_of(u"SHGameAI.SHAIBehaviourApplyForGroupPosition");
            in(group, u"m_LastEnemy") = &me, end(group);
            ScriptObject* const news = nth(outside, u"m_NewRequests", list(outside, u"m_NewRequests").count - 1);
            Expect(!in(group, u"m_LastEnemy") && is(news, u"SHGameAI.SHAIServiceRequestExternal") && is(in(*news, u"m_RequestToPass"), u"SHGameAI.AIServiceRequestScriptControlSetEnemy") && in(*in(*news, u"m_RequestToPass"), u"m_AffectedPawn") == &me, "who leaves a group has no enemy");
            ScriptObject &shade = part_of(u"SHGameAI.SHAIBehaviourShadeClose"), &curve = part_of(u"OurGameAI.AIBehaviourEmpty");
            const int32_t before = list(tactics, u"m_TAICommandContainer").count;
            put(shade, u"m_FunctionAppliedOnHealthPercentage", { &curve }), yes(shade, u"m_Killed") = true, end(shade);
            const bool silent = list(tactics, u"m_TAICommandContainer").count == before;
            yes(shade, u"m_Killed") = false, end(shade);
            Expect(silent && life(curve) == 4 && is(given(), u"SHGameAI.SHAICommandShaderValue") && named(*given(), u"m_ID") == name(u"ShadeCloseToMe"), "a shade leaves the picture");
        }
        {
            real(now, u"m_Time") = 40, end(part_of(u"SHGameAI.SHAIBehaviourPlayerPeeking"));
            const bool jumps = yes(now, u"m_CanJump");
            ScriptObject &usual = part_of(u"SHGameAI.SHAIBehaviourPlayerCustomizableWithInputMapping"), &stun = make(u"SHGameAI.PlayerComplexReactionGetOverStun"), &look = make(u"SHGameAI.PlayerComplexReactionLookAtInterestingPoint"), &out = make(u"SHGameAI.PlayerComplexReactionTakeout");
            ScriptObject &point = asked(), &take = asked(), &insert = asked(), &help = asked();
            in(look, u"m_LookAtRequest") = &point, in(out, u"m_TakeOutRequest") = &take, in(out, u"m_MemoryInsertRequest") = &insert, in(out, u"m_HelperRequest") = &help;
            put(usual, u"m_AllowedComplexReaction", { &stun, &look, &out }), end(usual);
            Expect(jumps && real(stun, u"m_LastStunEnd") == 40 && life(point) == 2 && life(take) == 3 && life(insert) == 2 && life(help) == 2 && is(given(), u"SHGameAI.SHAICommandRequest") && in(*given(), u"m_ServiceRequest") == &help, "the player's reactions end");
            Expect(is(nth(input, u"m_OtherRequests", 0), u"SHGameAI.SHAIServiceRequestSetInputRules"), "and buttons do what they usually do");

            ScriptObject &fight = part_of(u"SHGameAI.SHAIBehaviourScreamerCombatPlayer");
            end(fight);
            ScriptObject* const loses = given();
            end(fight);
            Expect(is(loses, u"SHGameAI.SHAICommandBodyAnim") && yes(fight, u"m_CombatEnded") && given() == loses && place(fight, u"m_MainCommand").command == loses, "a fight is lost once");
            ScriptObject &settings = part_of(u"SHGameAI.SHAIBehaviourPlayerCustomizable2"), &if_ = part_of(u"OurGameAICommon.AIStateAnd");
            ResizeArray(ElementOf(machine, settings, u"m_Setting"), list(settings, u"m_Setting"), 2), part(settings, u"m_Setting", 0).Get<ScriptObject*>(u"m_State") = &if_, end(settings);
            Expect(life(if_) == 4, "with the conditions of settings");

            ScriptObject &duel = part_of(u"SHGameAI.SHAIBehaviourPlayerContest"), &contest = part_of(u"OurGameAI.AIBehaviourEmpty"), &film = part_of(u"SHGameAI.SHAIBehaviourPlayerContestAnimate"), &won = part_of(u"OurGameAICommon.AIStateAnd");
            in(duel, u"m_Contest") = &contest, in(duel, u"m_Animation") = &film, put(duel, u"m_ContestWinningCondition", { &won }), yes(film, u"m_Winner") = true, named(film, u"m_WinnerMemTag") = name(u"Winner"), end(duel);
            const bool ended = life(contest) == 4 && life(film) == 4 && life(won) == 4 && kept(u"Winner") == &me && given() != nullptr && !is(given(), u"SHGameAI.SHAICommandInformAboutActionStatus");
            in(duel, u"m_Instigator") = &me, end(duel);
            const bool success = named(*given(), u"m_ActionName") == name(u"End Success");
            yes(film, u"m_Winner") = false, yes(film, u"m_Canceled") = true, end(duel);
            const bool canceled = named(*given(), u"m_ActionName") == name(u"End Cancel");
            yes(film, u"m_Canceled") = false, end(duel);
            Expect(ended && success && canceled && named(*given(), u"m_ActionName") == name(u"End Fail") && in(*given(), u"m_Target") == &me, "whoever began a contest learns how it ended");
        }
        {
            // A new player learns from the manager who their enemies are
            ScriptObject &player = make(u"SHGameAI.Player"), &mind = make(u"OurGameAI.AIBrainWrapper"), &all = make(u"SHGameAI.SHAIManager"), &enemies = make(u"OurGameAI.UtilArrayOfObjects"), &one = make(u"SHGameAI.AIAgentPawn"), &two = make(u"SHGameAI.AIAgentPawn");
            const auto remembers = [&](ScriptObject& whose, const char16_t* kind) -> ScriptObject& {
                ScriptObject &services = make(u"OurGameAI.AIServiceLayerSimple"), &memory = make(kind);
                in(whose, u"m_Services") = &services, put(services, u"m_ServiceBackup", { &memory });
                InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), list(services, u"m_ServiceNameBackup"), 0, 1), *reinterpret_cast<ScriptName*>(list(services, u"m_ServiceNameBackup").data) = name(u"Memory");
                return memory;
            };
            ScriptObject &shared = remembers(all, u"SHGameAI.SHAIServiceMemoryBase"), &own = remembers(mind, u"SHGameAI.SHAIServiceMemory");
            state.memories[&shared] = {}, put(enemies, u"m_Array", { &one, &player, &two });
            ScriptObject* const usual = state.thoughts;
            state.thoughts = nullptr, MeetEnemies(machine, state, player), state.thoughts = &all, MeetEnemies(machine, state, player);
            in(player, u"m_BrainWrapper") = &mind, MeetEnemies(machine, state, player);
            const bool nobody = list(own, u"m_MyEnemies").count == 0;
            state.memories[&shared] = { { name(u"AI_PlayerEnemies"), &enemies } }, put(shared, u"m_DataStoreBackUp", { &enemies }), MeetEnemies(machine, state, player), state.thoughts = usual;
            Expect(nobody && list(own, u"m_MyEnemies").count == 2 && nth(own, u"m_MyEnemies", 0) == &one && nth(own, u"m_MyEnemies", 1) == &two, "a new player learns who their enemies are");
        }
        {
            in(brain, u"m_TacticalLayer") = &make(u"OurGameAI.AITacticalLayerOther");
            Expect(throws([&] { GiveCommand(machine, empty, nullptr); }, true), "other layers get no commands yet");
            in(brain, u"m_TacticalLayer") = nullptr;
            Expect(throws([&] { GiveCommand(machine, empty, nullptr); }, false), "and there has to be one");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}

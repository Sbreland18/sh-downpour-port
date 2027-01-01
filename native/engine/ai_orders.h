#pragma once
// How event graphs give orders to characters: a step makes a request (SHGameAI.AIServiceRequest...) for each of its targets and
// hands it to the character's controller; that gives it to a service of its artificial intelligence and says when it is done.

#include "ai_commands.h"

namespace Native
{
    // A new object of the artificial intelligence. The manager keeps commands and actions, counts who uses them, and gives out old
    // ones again. 82CD9F68
    ScriptObject& MakeThought(ScriptMachine& m, EngineState& state, const char16_t* cls);
    ScriptObject& MakeThoughtLike(ScriptMachine& m, EngineState& state, ScriptObject& pattern); // with the values of another one

    // 82B126A8: what the artificial intelligence calls one way to use something
    ScriptObject& AgentFor(ScriptMachine& m, EngineState& state, ScriptObject* what, uint8_t id, ScriptObject* user);
    // What the artificial intelligence knows an object by. 82B12628
    ScriptObject* AgentOf(ScriptMachine& m, EngineState& state, ScriptObject* of);

    // A request that carries out `command`, which it keeps in use. 82B12998
    ScriptObject& RequestFor(ScriptMachine& m, EngineState& state, ScriptObject& command, uint8_t priority, CommandStatus status = CommandStatus::New);

    // What the player's keys, or others in their place, ask a mind for, by its name. 82BF7060
    ScriptObject& InputRequest(ScriptMachine& m, EngineState& state, const char16_t* what);

    // Gives a request to a person: their controller passes it on, or it has failed at once. 82C19700
    void GiveOrder(ScriptMachine& m, ScriptObject& pawn, ScriptObject& request);

    // What gives a person orders: their controller, if it is one that takes any (82C1F4A8), or null. And giving it a request: 82C680A0, 82BF7B38
    ScriptObject* TakesOrders(ScriptMachine& m, ScriptObject* pawn);
    void PassOrder(ScriptMachine& m, ScriptObject& controller, ScriptObject& request);

    // Gives a request to the service of a mind that it is for. 82A75D78
    void PassToService(ScriptMachine& m, ScriptObject& mind, ScriptObject& request);
    // A request that a memory keeps something under a name, or forgets what is there. 82C1EC18
    ScriptObject& MemoryRequest(ScriptMachine& m, EngineState& state, ScriptName name, ScriptObject* what);

    // All characters together remember a number under a name. 82C11198
    void RememberForAll(ScriptMachine& m, EngineState& state, const char16_t* name, float value);

    // SHGameAI.ScriptControl_Base: 82CDA870, 82CDA9F0 (returns whether all requests are done), 82CDAB20
    void StartOrders(ScriptMachine& m, EngineState& state, ScriptObject& op);
    void StartOrderForAll(ScriptMachine& m, EngineState& state, ScriptObject& op); // SHGameAI.ScriptControlManager: 82CDACB0
    bool FollowOrders(ScriptMachine& m, ScriptObject& op);
    bool FollowInput(ScriptMachine& m, ScriptObject& op); // 82CDE728: with scripted input it waits for what happens, not for the order
    void EndOrders(ScriptMachine& m, ScriptObject& op);
}

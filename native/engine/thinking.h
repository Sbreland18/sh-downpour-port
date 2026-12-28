#pragma once
// How characters think, once in each frame: what all of them share. The manager of the artificial intelligence has a brain of its own and
// services, for example one that knows who may attack next. The agents stand for the people, things and places that thoughts are about.

#include "fields.h"

namespace Native
{
    // Whether what an agent stands for is still there. Function 300
    bool IsThere(ScriptMachine& m, ScriptObject& agent);

    // Whether two agents stand for the same. 82CBAC18
    bool AreSame(ScriptMachine& m, ScriptObject& a, ScriptObject* b);

    // Function 1416 of a person, 82C18A00: whether somebody is among the enemies that this one's mind remembers
    bool IsEnemyOf(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& other);

    // A thing of a brain has its turn: it begins, goes on or ends. Function 332 of OurGameAI.AIBaseLivingObject, 82A75AA8
    void TakeTurn(ScriptMachine& m, EngineState& state, ScriptObject& thought);
    void Finish(ScriptMachine& m, EngineState& state, ScriptObject& thought); // 82A75708

    // One layer after the other. Function 328 of OurGameAI.AIBrain, 82A79068
    void TickBrain(ScriptMachine& m, EngineState& state, ScriptObject& brain);

    // 82CDA580: the turn of the manager
    void Think(ScriptMachine& m, EngineState& state, ScriptObject& manager);
}

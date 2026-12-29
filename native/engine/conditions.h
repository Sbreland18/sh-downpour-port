#pragma once
// What a character wants to do depends on conditions: an enemy is close, they are hurt, the player runs. A condition (OurGameAI.AIState)
// and a wish (OurGameAI.AIDesire) are things of a brain: they belong to a mind, which knows the services that they ask.

#include "fields.h"

namespace Native
{
    // A wish or condition belongs to no mind any more. Function 312
    void LeaveMind(ScriptMachine& m, ScriptObject& thought);

    // Functions 320, 328 and 324 of a wish or condition; false for other things
    bool BeginJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought);
    bool GoOnJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought);
    bool EndJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought);

    // Whether a condition is as it is asked for: true, or false if it is negated. Function 336, 82A7B7A0
    bool HoldsAsWanted(ScriptMachine& m, EngineState& state, ScriptObject& condition);

    bool IsWanted(ScriptMachine& m, ScriptObject& wish);                   // whether function 348 is more than nothing
    void DoWanted(ScriptMachine& m, EngineState& state, ScriptObject& wish); // its behaviour has its turn. Function 340

    // SHGameAI.SeqAct_AllMonstersCommand and SHGame.SeqEvent_PawnAIState. 82CDF4C0, 82C02208 (whether it is over)
    void CommandAll(ScriptMachine& m, EngineState& state, ScriptObject& op);
    bool WatchMind(ScriptMachine& m, EngineState& state, ScriptObject& op);
}

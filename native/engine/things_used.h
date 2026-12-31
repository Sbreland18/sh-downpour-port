#pragma once
// When somebody begins and ends to use a thing (SHGame.PawnActionInteraction): the thing hears of it, and so does whoever uses it
// (SHGame.SHInteractionInterface). Doors get ready to move, and events of the level's graph happen.

#include "fields.h"

namespace Native
{
    void BeginUse(ScriptMachine& m, EngineState& state, ScriptObject& action);              // OnStart, 82B886E8
    void EndUse(ScriptMachine& m, EngineState& state, ScriptObject& action);                // OnEnd, 82BA2D88

    // Functions 24 and 32 of the interface: one thing (or person) hears of it. `well`: they did it to the end
    void UseBegins(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& use);
    void UseEnds(ScriptMachine& m, EngineState& state, ScriptObject& what, bool well);

    // Those events of a place happen that wait for this about it: of the older kind (SHGame.ActionPoint), 82C12920; and about one way to use a newer one
    // (an SHGame.ActionPoint2Component), 82C12C38. `item`: which of the things from the bag it was
    void TellOldPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& use, uint8_t what, int32_t exit);
    void TellPlace(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& use, uint8_t what, int32_t exit = 1, const int32_t* item = nullptr);

    void RegisterUses(ScriptMachine& machine, EngineState& state);
}

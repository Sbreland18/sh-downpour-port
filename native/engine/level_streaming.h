#pragma once
// The parts of a level that come and go while the game goes on (Engine.LevelStreaming). One that is loaded takes several frames to enter the
// world, a few milliseconds in each.

#include "fields.h"

namespace Native
{
    // 827640A8: each part of the world is loaded, shown, hidden or given back, as it is wanted now
    void UpdateStreaming(ScriptMachine& m, EngineState& state);

    // 82762E58: the loaded level of a part enters the world, or goes on with that. Whether it is there says the part's bIsVisible.
    void AddToWorld(ScriptMachine& m, EngineState& state, ScriptObject& part, const Vector& moved = {});
    void TakeFromWorld(ScriptMachine& m, EngineState& state, ScriptObject& part); // 827638C8; not while another one enters

    // Function 356 of a step of an event graph: it is about to go with its level. A graph tells all that is in it.
    void StepGoes(ScriptMachine& m, EngineState& state, ScriptObject& op);
    void ForgetWays(ScriptMachine& m, EngineState& state, ScriptObject& controller, const ScriptObject& level); // function 1052 of a controller, 82541268: ways through a level that goes
}

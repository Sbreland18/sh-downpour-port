#pragma once
// What the steps SHGameAI.ScriptControlCommand of the level scripts tell a person to do.

#include "engine.h"
#include "machine.h"

namespace Native
{
    // Function 440, 82CDAB98 and 82CDB268: the request that carries it to their mind; nothing if the step names nobody or nothing that is there
    ScriptObject* OrderedCommand(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* person);
}

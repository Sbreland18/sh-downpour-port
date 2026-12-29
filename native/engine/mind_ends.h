#pragma once
// How a mind ends when its person goes, or another mind takes over: all services, layers, behaviours, wishes, conditions and actions stop, take
// back what they asked for, and forget whose they were.

#include "ai_commands.h"

namespace Native
{
    // Function 324 of a part of a mind without setting its status: false if it does nothing else
    bool EndPart(ScriptMachine& m, EngineState& state, ScriptObject& part);

    // Function 300 of a part of a mind, 82A75780: the mind's body is to do something. 82C75840
    void GiveCommand(ScriptMachine& m, ScriptObject& part, ScriptObject* command, CommandStatus status = CommandStatus::New);

    // Function 312, 82A75898: a part has no mind any more. Only some also tell their own parts.
    void LeavePart(ScriptMachine& m, ScriptObject& part);

    void EndMind(ScriptMachine& m, EngineState& state, ScriptObject& mind); // function 332 of a whole one: 82A75D38, 82A7C000, 82CDA650

    void RegisterMindEnds(ScriptMachine& machine, EngineState& state);
}

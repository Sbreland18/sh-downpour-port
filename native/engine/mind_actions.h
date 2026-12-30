#pragma once
// How a mind's commands become actions of its body. The action layer of a brain (OurGameAI.AIActionLayer...) knows which kind of action
// (OurGameAI.AIAction) carries out which command. An action locks the parts of the body that it needs, asks services for what it wants, and says
// in its command whether that went well.

#include "ai_commands.h"

namespace Native
{
    // Function 320 of an action; false for other things. And function 328
    bool BeginAction(ScriptMachine& m, EngineState& state, ScriptObject& action);
    bool GoOnActing(ScriptMachine& m, EngineState& state, ScriptObject& action);
    void TakeActionTurn(ScriptMachine& m, EngineState& state, ScriptObject& action); // function 332, 82A77518

    // The layer: a command for it (functions 336 and 340, 82A7A068 and 82A7A940), and its turn (function 328, 82A7A590)
    void TakeCommand(ScriptMachine& m, ScriptObject& layer, const CommandPlace& command);
    void TickActions(ScriptMachine& m, EngineState& state, ScriptObject& layer);

    // The action for a command, which it lets go. 82A7A138 with function 344
    ScriptObject& MakeAction(ScriptMachine& m, EngineState& state, ScriptObject& layer, const CommandPlace& command);
}

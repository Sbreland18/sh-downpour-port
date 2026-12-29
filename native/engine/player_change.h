#pragma once
// SHGame.SeqAct_ChangePawn: a level script has the player play somebody else from now on, or whoever it was before.

#include "fields.h"

#include <optional>

namespace Native
{
    bool ActivateChangeStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);                                   // 82C00CC0
    std::optional<bool> UpdateChangeStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function); // 82C00C30: whether it is over
    bool DeactivateChangeStep(ScriptMachine& m, ScriptObject& op, uint32_t function);                                                     // 82C00D80
}

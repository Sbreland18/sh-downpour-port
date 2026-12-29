#pragma once
// Films over the whole screen while something is loaded, and the step of level scripts that shows and ends them.

#include "fields.h"

namespace Native
{
    void ShowLoadingScreen(ScriptMachine& m, EngineState& state); // 82A073C0: the one of the chapter, of the map, or any
    bool ActivateLoadingScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}

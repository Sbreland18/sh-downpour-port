#pragma once
// Notes in animations: the moments on their way that they tell the rest of the game about.

#include "fields.h"

namespace Native
{
    // Function 284 of a note of one of the title's kinds, or for the scripts of a level, that `node` comes past. False if it is of another kind.
    bool HearNote(ScriptMachine& m, EngineState& state, ScriptObject& note, ScriptObject& node);

    // 82C6A878: the sounds that notes started end with what their persons do.
    void TickNoteSounds(ScriptMachine& m, EngineState& state, ScriptObject& manager);
}

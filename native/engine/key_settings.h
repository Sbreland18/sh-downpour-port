#pragma once
// How a player's input gets its layers, commands, names of keys and pictures of keys from the settings (Input.ini), when they come into a map.

#include "fields.h"

namespace Native
{
    void MakeInputHelpers(ScriptMachine& m, ScriptObject& input);                          // function 344, 82A46498
    void LoadKeySettings(ScriptMachine& m, EngineState& state, ScriptObject& input);       // 82A465F8
}

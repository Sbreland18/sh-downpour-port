#pragma once
// The hints on the screen that say what the player's keys do at the moment.

#include "engine.h"
#include "fields.h"

namespace Native
{
    // What a layer of the player's input (OurGameInput.InputLayer_Rules) tells SHGame.SHPlayerInput: there is one more thing to press, or none is left.
    void RuleHasCome(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& rule); // function 396, 82C67708
    void RulesHaveGone(ScriptMachine& m, ScriptObject& input, ScriptObject& layer);                  // function 400, 82C67778

    // Function 412, 82C67F78: the hints go to the screen if they have changed and there is a place for them.
    void UpdateHints(ScriptMachine& m, EngineState& state, ScriptObject& input);
}

#pragma once
// The hints on the screen that say what the player's keys do at the moment.

#include "engine.h"
#include "fields.h"

#include <vector>

namespace Native
{
    // What a layer of the player's input (OurGameInput.InputLayer_Rules) tells SHGame.SHPlayerInput: there is one more thing to press, or none is left.
    void RuleHasCome(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& rule); // function 396, 82C67708
    void RulesHaveGone(ScriptMachine& m, ScriptObject& input, ScriptObject& layer);                  // function 400, 82C67778

    // 82C6F028: names of keys, or for things to do ("Set:Name.Suffix"), as the keys that they stand for, as far as these are on a gamepad
    std::vector<ScriptName> GamepadKeysFor(ScriptMachine& m, EngineState& state, ScriptObject& input, const std::vector<ScriptName>& names);

    // A name for a thing to do ("Set:Name.Suffix"), and the keys that it stands for. 82ABC328 and 82A3E990
    struct NamedKeys
    {
        ScriptName name;
        std::u16string suffix;
        std::vector<ScriptName> keys;
        ScriptName With(ScriptMachine& m, ScriptName key) const; // 82C6EF20: a key with this suffix
    };
    NamedKeys KeysNamed(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName name);
    // 82A45A78: the first of these that is a real gamepad's; the first at all if none is
    ScriptName GamepadKeyOf(ScriptMachine& m, const std::vector<ScriptName>& keys);

    // Function 412, 82C67F78: the hints go to the screen if they have changed and there is a place for them.
    void UpdateHints(ScriptMachine& m, EngineState& state, ScriptObject& input);
}

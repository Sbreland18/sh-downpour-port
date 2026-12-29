#pragma once
// The player's input layers and their sets of commands: which keys do what at the moment.

#include "fields.h"

namespace Native
{
    // Functions 1228, 1232, 1236 and 1240 of the player's controller.
    bool SwitchInputLayer(ScriptMachine& m, ScriptObject& controller, ScriptName layer, bool on, ScriptObject* who);                 // 82A43D78
    bool SwitchCommandSet(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptName layer, ScriptName set, bool on, bool at_once);      // 82A43EA8
    ScriptName ActiveCommandSet(ScriptMachine& m, ScriptObject& controller, ScriptName layer);                                       // 82A441B0
    // 82A46358: the keys as the layers want them, if one has changed.
    void RenewInput(ScriptMachine& m, EngineState& state, ScriptObject& input);

    // The keys for what the game offers at the moment (OurGameInput.InputLayer_Rules).
    ScriptObject* LayerOfInput(ScriptMachine& m, ScriptObject* input, ScriptName name);
    void AddRule(ScriptMachine& m, ScriptObject& layer, ScriptObject& rule); // function 368, 82A47968
    void RemoveRules(ScriptMachine& m, ScriptObject& layer);                 // function 384, 82A476F8

    // SeqAct_ActivateInputCommandSet, 82A46A30
    void ActivateCommandSetStep(ScriptMachine& m, EngineState& state, ScriptObject& op);

    void RegisterInputSets(ScriptMachine& machine, EngineState& state);
}

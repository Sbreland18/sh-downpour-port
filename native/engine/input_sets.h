#pragma once
// The player's input layers and their sets of commands: which keys do what at the moment.

#include "fields.h"

#include <functional>

namespace Native
{
    // Functions 1228, 1232, 1236 and 1240 of the player's controller.
    bool SwitchInputLayer(ScriptMachine& m, ScriptObject& controller, ScriptName layer, bool on, ScriptObject* who);                 // 82A43D78
    bool SwitchCommandSet(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptName layer, ScriptName set, bool on, bool at_once);      // 82A43EA8
    ScriptName ActiveCommandSet(ScriptMachine& m, ScriptObject& controller, ScriptName layer);                                       // 82A441B0
    // 82A46358: the keys as the layers want them, if one has changed.
    void RenewInput(ScriptMachine& m, EngineState& state, ScriptObject& input);

    void SwitchLayer(ScriptMachine& m, ScriptObject& layer, bool on, ScriptObject* who); // function 284 of a layer, 82A42CC8
    void InputLayerChanged(ScriptMachine& m, ScriptObject& layer); // 82A422A8
    void RenewInputLayer(ScriptMachine& m, ScriptObject& layer);   // function 312, 82A42300, 82A47370
    Members CommandSetFor(ScriptMachine& m, ScriptObject& layer, ScriptName name); // 82A42AE0: a new one if there is none of that name
    bool HasCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name);
    // Function 304, 82A42E98: a layer gets one more set, unless it has one of that name, and takes it at once if `take` or if it has none so far. `fill`: what is in it
    void AddCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name, bool take, const std::function<void(const Members& set)>& fill);
    void RemoveCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name); // function 308, 82A42F78

    // The keys for what the game offers at the moment (OurGameInput.InputLayer_Rules).
    ScriptObject* LayerOfInput(ScriptMachine& m, ScriptObject* input, ScriptName name);
    void AddRule(ScriptMachine& m, ScriptObject& layer, ScriptObject& rule); // function 368, 82A47968
    void RemoveRules(ScriptMachine& m, ScriptObject& layer);                 // function 384, 82A476F8
    void RestartRules(ScriptMachine& m, ScriptObject& layer);                // function 380, 82A47608

    // SeqAct_ActivateInputCommandSet, 82A46A30
    void ActivateCommandSetStep(ScriptMachine& m, EngineState& state, ScriptObject& op);

    void RegisterInputSets(ScriptMachine& machine, EngineState& state);
}

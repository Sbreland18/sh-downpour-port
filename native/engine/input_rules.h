#pragma once
// Rules of the input layers (OurGameInput.InputRule): what the player has to press for something nearby, or one after the other in a film.

#include "fields.h"
#include "interface_films.h"

#include <functional>

namespace Native
{
    struct RuleInput
    {
        ScriptName alias; // what the key is called
        KeyEvent event = KeyEvent::Axis;
        float amount = 0.0f;
        bool stick = false;
    };
    void StartRule(ScriptMachine& m, ScriptObject& rule, ScriptObject* owner);
    bool HearRules(ScriptMachine& m, ScriptObject& layer, const RuleInput& in);  // whether one of them wanted it
    void TickRules(ScriptMachine& m, ScriptObject& layer, float seconds);        // 82A472A8

    // Calls the function that a variable names, of the object there or of the owner. Whether there is one. `read`: what it made of its parameters
    bool CallNamed(ScriptMachine& m, ScriptObject& owner, const ScriptDelegate& wanted, const std::function<void(const ScriptFunction& f, std::byte* values)>& fill,
                   const std::function<void(const ScriptFunction& f, const std::byte* values)>& read = {}, std::vector<std::byte>* answer = nullptr);
}

#pragma once
// SHGame.Radio: a radio in a level plays its tracks one after the other, blends each into the next, and shows the words of those that speak.

#include "fields.h"

namespace Native
{
    void TurnRadioOn(ScriptMachine& m, EngineState& state, ScriptObject& radio);                // function 940, 82B2E250
    void TurnRadioOff(ScriptMachine& m, EngineState& state, ScriptObject& radio);               // function 944, 82B2E3C8
    void TickLevelRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio, float seconds);   // function 908, 82B2EA68
    void SilenceRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio);               // function 892, 82B2F380
    void GoOnWithRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio, uint8_t was, int32_t track); // in 82B2F3E8: as it was in a saved game
    void RegisterRadios(ScriptMachine& machine, EngineState& state);
}

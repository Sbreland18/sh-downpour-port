#pragma once
// Steps of level scripts that change the weather.

#include "fields.h"

namespace Native
{
    ScriptObject& EffectsOfGame(ScriptMachine& m, EngineState& state); // the game's effects of a whole picture. 82BFEA20

    void SwitchRainOrLightning(ScriptMachine& m, EngineState& state, ScriptObject& op); // 82BFE808: ToggleSceneRain, ToggleSceneLightning

    // ToggleWeatherSystem, which goes from one level of weather to the next: 82C10D20, and 82C10D60, which returns whether it is over
    void SwitchWeatherLevels(ScriptMachine& m, EngineState& state, ScriptObject& op);
    bool PassWeatherLevels(ScriptMachine& m, EngineState& state, ScriptObject& op);
}

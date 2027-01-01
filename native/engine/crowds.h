#pragma once
// Characters that appear on their own around the player, in the streets of the town, and go again when the player is far away. What decides it is a
// service that all minds share (SHGameAI.SHAIGlobalServiceDynamicSpawning); how many come depends on the weather.

#include "fields.h"

namespace Native
{
    // Functions 328 and 332 of the service, 82CF6890 and 82CF6CB8: before the other services, and after them
    void TidyCrowd(ScriptMachine& m, EngineState& state, ScriptObject& service);
    void BringCrowd(ScriptMachine& m, EngineState& state, ScriptObject& service);

    // How bad the weather is, as the minds know it: 82CF6668
    int32_t WeatherInMind(ScriptMachine& m, EngineState& state, ScriptObject& service);

    void RegisterCrowds(ScriptMachine& machine, EngineState& state);
}

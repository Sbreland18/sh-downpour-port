#pragma once
// The engine's services (Engine.SubsystemManager): what outlives a level, such as the saved games, the achievements and the puzzles that were solved.

#include "fields.h"

namespace Native
{
    // 8293B590, the engine's function 288 before event 50 has been told: each service hears that the map changes. One that wants to begin again with every map
    // ends; the services' next turn makes a new one.
    void ServicesBeforeMap(ScriptMachine& m, EngineState& state);
}

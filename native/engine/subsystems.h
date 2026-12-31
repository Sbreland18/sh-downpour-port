#pragma once
// The engine's services (Engine.SubsystemManager): what outlives a level, such as the saved games, the achievements and the puzzles that were solved.

#include "fields.h"

namespace Native
{
    // 8293B590, the engine's function 288 before event 50 has been told: each service hears that the map changes. One that wants to begin again with every map
    // ends; the services' next turn makes a new one.
    void ServicesBeforeMap(ScriptMachine& m, EngineState& state);

    // 8293B298 and 8293B840: the turn of a group of them. One that is not there yet is made and begins; the others have theirs as often as they want it.
    enum : uint8_t { kServicesFirst, kServicesBeforeWorld, kServicesAfterWorld, kServicesAtEnd }; // around the engine's turn, and in it around the world's
    void TickServices(ScriptMachine& m, EngineState& state, float seconds, uint8_t group);
}

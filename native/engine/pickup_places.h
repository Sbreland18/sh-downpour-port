#pragma once
// SHGame.SHPickupFactory: a place in a level where a thing lies for the player to pick up, from the beginning, when a script says so, after some
// time, or only when the game is easy or hard enough.

#include "fields.h"

namespace Native
{
    // 82C354B0: the thing appears, if the place is meant for this `event` (of SHPickupFactory.E_SpawnEvent). `forced`: however hard the game is, and
    // at once where it would wait for the ground.
    void AppearIn(ScriptMachine& m, EngineState& state, ScriptObject& place, uint8_t event, bool forced);

    void EnablePlace(ScriptMachine& m, EngineState& state, ScriptObject& place);  // 82C35710: what it has appears, or the time until then goes on
    void DisablePlace(ScriptMachine& m, EngineState& state, ScriptObject& place); // 82C35818: what lies there goes, and nothing appears

    void LoadPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& data); // 82C36900: as it was in a saved game

    void RegisterPickupPlaces(ScriptMachine& machine, EngineState& state);
}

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

    void ShowMystery(ScriptMachine& m, EngineState& state, ScriptObject& place); // 82C3A7A0: a film on a texture of the level shows what there is to find

    // 82C35248, 82C3B7E8: a new thing of a place or of an SHGame.SHPickupStack, for whoever takes it at once
    ScriptObject* ThingFrom(ScriptMachine& m, EngineState& state, ScriptObject& place);

    // 82CC0BA8: the thing that one could pick up there: that of an SHGame.SHPickup, or a new one of a place or stack. Null for anything else
    ScriptObject* ThingToPickUp(ScriptMachine& m, EngineState& state, ScriptObject& there);

    void LoadPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& data); // 82C36900: as it was in a saved game

    void RegisterPickupPlaces(ScriptMachine& machine, EngineState& state);
}

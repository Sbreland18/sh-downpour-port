#pragma once
// A map takes the place of the one that is played: the old world ends, the new one is read, its game begins, and the players come into it.

#include "fields.h"
#include "map_address.h"

namespace Native
{
    // The first half of 825C2EB8: everybody forgets the world, and the players leave it. Its objects stay until their packages are given back.
    void EndWorld(ScriptMachine& m, EngineState& state, const MapAddress& next);
    void RegisterWorldLoading(ScriptMachine& machine);
}

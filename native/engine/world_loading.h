#pragma once
// A map takes the place of the one that is played: the old world ends, the new one is read, its game begins, and the players come into it.

#include "fields.h"
#include "map_address.h"

#include <functional>

namespace Native
{
    void CancelMapChange(ScriptMachine& m, EngineState& state); // 825C63D0: other levels that were to take the place of these (map_changes.h)
    // The levels that are about to enter the world or to leave it get there. 827640A8 as long as 82764A08 finds one. `requests`: World + 412 meanwhile
    void FinishStreaming(ScriptMachine& m, EngineState& state, int32_t requests = 0, const std::function<void()>& wait = {});

    // The first half of 825C2EB8: everybody forgets the world, and the players leave it. Its objects stay until their packages are given back.
    // Whether a film is over the screen from then on
    bool EndWorld(ScriptMachine& m, EngineState& state, const MapAddress& next);
    // 82B66878: the object that was the game of a map goes for good, after nobody has referred to it any more. Who kept lists for it goes too.
    void GameGoes(ScriptMachine& m, EngineState& state, ScriptObject& game);
    // 82761978: the first level of a new world, which has been read. It is the only one now, and nobody plays in it yet.
    void EnterWorld(ScriptMachine& m, EngineState& state, ScriptObject& world, Level level);
    // 82765658: the object that is the game in this map, if it has none; how it is played says its address. It begins with the others.
    void SetGame(ScriptMachine& m, EngineState& state, const MapAddress& address);
    void BeginWorld(ScriptMachine& m, EngineState& state, const MapAddress& address); // 82765A18: play begins for all that is in its first level
    // 8269CEE0: a player (Engine.LocalPlayer) gets a controller and a body in the map; whether the game lets them in
    bool BringPlayer(ScriptMachine& m, EngineState& state, ScriptObject& player, const MapAddress& address);
    void RegisterWorldLoading(ScriptMachine& machine, EngineState& state);
}

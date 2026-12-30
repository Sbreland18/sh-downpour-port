#pragma once
// The areas of a level that say which parts of the world are there while the player is in them (Engine.LevelStreamingVolume).

#include "engine.h"

namespace Native
{
    // The place from where a player looks for such areas. 82616B90
    Vector PlaceForAreas(ScriptMachine& m, ScriptObject& player);
    // Whether it is in one of them, or near enough
    bool IsInArea(ScriptMachine& m, const EngineState& state, ScriptObject& area, const Vector& place);

    // Decides for every part of the world that has such areas whether it is wanted, and tells the players' machines if that is new. Once for each frame. 8260AFF0
    void AreasDecide(ScriptMachine& m, EngineState& state);
}

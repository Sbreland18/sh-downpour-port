#pragma once
// The engine's own turn in every frame (function 308 of SHGame.SHGameEngine, 82B64680): the devices, what is loaded, the world, the interface, and then
// whatever the scripts have asked for meanwhile: another map, another chapter, or to wait until a part of the level is there.

#include "fields.h"
#include "map_address.h"

namespace Native
{
    void TickEngine(ScriptMachine& m, EngineState& state, float seconds);

    // 82B649F8: at the end of its turn the engine goes to this map. Not while a game is being saved: then it does afterwards.
    void TravelTo(ScriptMachine& m, EngineState& state, const std::u16string& address, Travel how);
    // Function 416, 825C1E40: goes there at once. False if that can't be, and `error` says why.
    bool GoTo(ScriptMachine& m, EngineState& state, MapAddress address, std::u16string& error);

    // 82A02DD8: whether some level is still on its way in. One that is there but not shown yet counts too, unless `loaded_is_enough`.
    bool LevelsAreComing(ScriptMachine& m, EngineState& state, bool loaded_is_enough);
    void WatchForReadiness(ScriptMachine& m, EngineState& state, float seconds); // 82B635B8: the game can begin some time after its levels are there
    void TickInteraction(ScriptMachine& m, EngineState& state, ScriptObject& interaction, float seconds); // function 288 of what the game's window has for the interface
    void SetDetail(ScriptMachine& m, EngineState& state, float seconds);         // 82698288: less is shown while the frames take too long
    // What drawing a frame does to the world besides the picture (82698630, or 8251F4C0 while nothing is drawn): where each player looks from is
    // noted, and the parts of the level come and go. For turn.draw.
    void SeeWorld(ScriptMachine& m, EngineState& state);
    void RegisterEngineTurn(ScriptMachine& machine, EngineState& state);         // the ways to another map
}

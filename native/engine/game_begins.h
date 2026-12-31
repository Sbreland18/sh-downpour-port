#pragma once
// The game's own object (Engine.GameInfo, here SHGame.SHGameInfo) when the map that it belongs to begins, and when that map has gone.

#include "fields.h"

namespace Native
{
    // Functions 484 and 488 of the game's object
    void BeforeGame(ScriptMachine& m, EngineState& state, ScriptObject& game); // 82B66318: whom the player is to be, the common mind, and who keeps lists of what is in the level
    void BeginGame(ScriptMachine& m, EngineState& state, ScriptObject& game);  // 82B667F0
    void BeginMeetings(ScriptMachine& m, EngineState& state);                  // what SHGame.SHPostAsyncTicker does in its function 484, 82B956A0: things that touch each other are watched

    // Function 920, 82A62F00 and 82B69348: whether the game may be played now, or something is still loaded
    void SetReady(ScriptMachine& m, EngineState& state, ScriptObject& game, bool ready);

    void RegisterGameBegins(ScriptMachine& machine, EngineState& state);
}

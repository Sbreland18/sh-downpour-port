#pragma once
// What stands for the platform (OnlineSubsystemLive.OnlineSubsystemLive): who is signed in, and games with others, of which there are none.

#include "fields.h"

namespace Native
{
    void MakePlatform(ScriptMachine& m, EngineState& state);
    void GivePlatformItsTurn(ScriptMachine& m, EngineState& state); // 829E65D8: once in a frame, also while the world waits. What takes the console time is done then (829E2810).
    void RegisterPlatform(ScriptMachine& machine);
}

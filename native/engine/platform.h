#pragma once
// What stands for the platform (OnlineSubsystemLive.OnlineSubsystemLive): who is signed in, and games with others, of which there are none.

#include "fields.h"

namespace Native
{
    void MakePlatform(ScriptMachine& m, EngineState& state);
    void RegisterPlatform(ScriptMachine& machine);
}

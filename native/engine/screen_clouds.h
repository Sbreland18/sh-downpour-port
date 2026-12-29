#pragma once
// SHGame.CloudManager: the pictures that lie over the screen like clouds. Each is a CloudComponent, which goes from one place and strength to the next.

#include "fields.h"

namespace Native
{
    void MoveCloud(ScriptMachine& m, const EngineState& state, ScriptObject& cloud, float strength, const std::array<float, 2>& from, const std::array<float, 2>& to, bool at_once); // 82C40308, 82C402E8

    // Whether there is a game that calls the event Clean of `who` when it ends. 82A077F0
    bool AskToBeCleaned(ScriptMachine& m, const EngineState& state, ScriptObject& who);

    void RegisterScreenClouds(ScriptMachine& machine, EngineState& state);
}

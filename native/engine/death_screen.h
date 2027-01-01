#pragma once
// What comes after the player's death (SHGame.SHDeathScreen): the world slows down while the picture goes dark, and then there is the question how to go on.

#include "fields.h"

namespace Native
{
    void ShowDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject* killer); // 82C13268, 82AEBB20; notes how often the same has killed the player
    void BeginDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen); // 82AECB60, when its film runs
    void TickDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen);  // 82AECCA8
}

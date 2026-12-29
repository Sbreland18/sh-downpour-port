#pragma once
// What the commands of the player's keys do (SHGame.SHPlayerController): a switch is set, or the person's mind hears what the player wants.

#include "fields.h"

namespace Native
{
    void RegisterPlayerCommands(ScriptMachine& machine, EngineState& state);
}

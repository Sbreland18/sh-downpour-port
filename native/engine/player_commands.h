#pragma once
// What the commands of the player's keys do (SHGame.SHPlayerController): a switch is set, or the person's mind hears what the player wants.

#include "fields.h"

namespace Native
{
    // Function 1244 of the player's controller, 82BF7BB8: how much of the game is a film at the moment. 5: all of it
    uint8_t FilmMode(ScriptMachine& m, ScriptObject& controller);

    void RegisterPlayerCommands(ScriptMachine& machine, EngineState& state);
}

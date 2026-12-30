#pragma once
// What the main menu and the pause menu do about games: a new one, one that was saved, or back to the menu. The player is asked first, and
// what they answer comes back later (functions with "Callback").

#include "fields.h"

namespace Native
{
    void RegisterMenuGames(ScriptMachine& machine, EngineState& state);
}

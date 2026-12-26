#pragma once
// The marks on the player's maps: the game's list of what is where (SHGame.SHMapWorker) hears of each component of that kind.

#include "fields.h"

namespace Native
{
    void EnterMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // the end of 82ACDBB8: when the mark enters the world
    void LeaveMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // 82ACDED0: before it leaves
    void RegisterMap(ScriptMachine& machine, EngineState& state);
}

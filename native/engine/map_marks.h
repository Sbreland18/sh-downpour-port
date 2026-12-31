#pragma once
// The marks on the player's maps: the game's list of what is where (SHGame.SHMapWorker) hears of each component of that kind.

#include "fields.h"

namespace Native
{
    void EnterMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // the end of 82ACDBB8: when the mark enters the world
    void LeaveMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // 82ACDED0: before it leaves
    void EnterMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area); // 82ACE6F0: function 128 of an SHGame.SHMapVolume
    void LeaveMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area); // 82ACE808: function 908 of an SHGame.SHMapVolume
    bool IsInside(ScriptMachine& m, ScriptObject& area, const Vector& place); // 82ACE4E0: whether a place is in the brush of a volume
    void SaveMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data); // function 296, 82AD10E0: into an SHGame.SHMapSaveData
    void LoadMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data); // 82AD0960: out of one
    void RegisterMap(ScriptMachine& machine, EngineState& state);
}

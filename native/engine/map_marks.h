#pragma once
// The marks on the player's maps: the game's list of what is where (SHGame.SHMapWorker) hears of each component of that kind.

#include "fields.h"

#include <string>
#include <vector>

namespace Native
{
    void EnterMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // the end of 82ACDBB8: when the mark enters the world
    void LeaveMap(ScriptMachine& m, EngineState& state, ScriptObject& mark); // 82ACDED0: before it leaves
    void EnterMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area); // 82ACE6F0: function 128 of an SHGame.SHMapVolume
    void LeaveMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area); // 82ACE808: function 908 of an SHGame.SHMapVolume
    bool IsInside(ScriptMachine& m, ScriptObject& area, const Vector& place); // 82ACE4E0: whether a place is in the brush of a volume
    void SaveMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data); // function 296, 82AD10E0: into an SHGame.SHMapSaveData
    void LoadMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data); // 82AD0960: out of one
    // 82ACF2A0: the player gets a map that is not there yet. `notify`: the screen says so; `open`: the diary opens there.
    void AddMap(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject* map, bool notify, bool open);
    std::vector<std::u16string> TextsOfMap(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptObject& maps, int32_t which); // 82ACC698: what a page with a map tells its film
    void SortMaps(ScriptMachine& m, ScriptObject& maps);        // 82ACD470: as the settings have them
    int32_t MapAroundPlayer(ScriptMachine& m, ScriptObject& maps); // 82ACD340: the place of the one where the player is now, or 0
    ScriptObject* FilmByName(ScriptMachine& m, EngineState& state, const std::u16string& path); // 82A3C188: also when its package has to be loaded first
    void RegisterMap(ScriptMachine& machine, EngineState& state);
}

#pragma once
// Loading the game (SHGame.SHGameSaveMgr): one file with all parts of a saved game, the order in which they come back while the level is loaded, and
// what is kept of levels that the player leaves and finds again.

#include "loading.h"

#include <span>
#include <vector>

namespace Native
{
    // Function 312, 82C57EF8: false if there is no such file reader, or the game is being saved or loaded. The file comes when it can.
    bool LoadTheGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name);
    bool LoadOwnSave(ScriptMachine& m, EngineState& state, const std::u16string& file); // 82C64DC8: one that who plays asked for; whether it is on its way
    // 82C5CFC0: the bytes of that file. False if it is broken.
    bool TakeSavedGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, std::span<const std::byte> file);
    // The part of 82C567B8 that is about loading: each frame
    void TickLoading(ScriptMachine& m, EngineState& state);
    // 82C585E8: the player gives up, or has gone
    void StopLoading(ScriptMachine& m, EngineState& state, ScriptObject& manager);

    // 82C590C0: what a level says about itself is kept when it goes, and read when it is back
    void LevelComes(ScriptMachine& m, EngineState& state, ScriptObject& level);
    void LevelGoes(ScriptMachine& m, EngineState& state, ScriptObject& level);
    void AllLevelsGo(ScriptMachine& m, EngineState& state);
    void MapGoes(ScriptMachine& m, EngineState& state); // 82C58FE8 with event 50: another map is about to be loaded
    void ForgetThings(ScriptMachine& m, ScriptObject& saves); // function 320 of the registrator, 82C5ECD8: what is to be saved, or was read
    void ForgetSavedLevels(ScriptMachine& m, EngineState& state); // 82C655F8, 82C658F8: a chapter begins that knows nothing of the levels before

    // The steps of TickLoading
    void ReadLevels(ScriptMachine& m, EngineState& state, ScriptObject& manager, SaveReader& in); // 82C5B070: which levels there are, and the map around them
    void AskForLevels(ScriptMachine& m, EngineState& state, ScriptObject& manager);               // 82C5B900
    bool LevelsAreThere(ScriptMachine& m, EngineState& state, ScriptObject& manager);             // 82C5B790
    void ReadGame(ScriptMachine& m, EngineState& state, SaveReader& in);                          // 82C5A770: what belongs to no level
    void ReadGameAgain(ScriptMachine& m, EngineState& state, ScriptObject& manager);              // 82BF7A40: the same from the parts that are still there
    void GoOnAs(ScriptMachine& m, EngineState& state, ScriptObject& game, ScriptObject& details); // 82B68650: how difficult it is, what was counted, and the time
}

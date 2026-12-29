#pragma once
// Saving the game (SHGame.SHGameSaveMgr): whether it may be saved now, what the saved game is called and which older one makes room for it, what the
// list of saved games says about it, and the one file that all its parts go into.

#include "fields.h"

#include <optional>
#include <string>
#include <vector>

namespace Native
{
    // Where a saved game comes from. The first is what level scripts ask for. If there are five already, the oldest makes room for a new one of the
    // first two kinds; those of the last kind stay, and are never in the way.
    enum class SaveKind : uint8_t
    {
        Asked = 0,
        Quick = 1,
        Kept = 2
    };

    ScriptObject* SaveManager(ScriptMachine& m, EngineState& state); // 82A64CB0

    // Function 308, 82C57770: false if the game can't be saved now, or was last saved with the same name
    bool SaveTheGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name, SaveKind kind);
    // 82C5CED8, 82C567B8: the file is there, and the sign on the screen that says so goes after a while
    void TickSaving(ScriptMachine& m, EngineState& state, float seconds);

    // The name that a new saved game gets, or a part of it: 82C57770, 82C653D8. From the time, and a number that counts them.
    std::u16string NewSaveName(EngineState& state);
    // 82C5D6F8: the longer one, with the part of the story
    std::u16string LongSaveName(ScriptMachine& m, const EngineState& state, const std::u16string& name);

    // 82C5A0A0: `details` and all parts that the manager has in its list, with a sum by which it can be seen that the file is whole
    std::vector<std::byte> SavedGameFile(ScriptMachine& m, const EngineState& state, ScriptObject& manager, ScriptObject& details);

    // 82B651C8: the points of the story that this saved game brings, once for each
    void CountProgress(ScriptMachine& m, EngineState& state, ScriptObject& details);

    // SHGame.SeqAct_SHSaveGame
    bool ActivateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
}

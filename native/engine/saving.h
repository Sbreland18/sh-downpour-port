#pragma once
// Saving the game (SHGame.SHGameSaveMgr): whether it may be saved now, what the saved game is called and which older one makes room for it, what the
// list of saved games says about it, and the one file that all its parts go into.

#include "fields.h"

#include <cstddef>
#include <optional>
#include <span>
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

    std::optional<std::u16string> OptionOf(const Members& address, const std::u16string& name); // 8275E410: of an Engine.Object.URL; the name with its "="
    void KeepObject(ScriptMachine& m, ScriptObject* o, bool stays);  // 82C5DE30 and others: one that is referred to from outside of the scripts stays, or no longer
    ScriptObject* SaveManager(ScriptMachine& m, EngineState& state); // 82A64CB0

    ScriptObject* SavedAs(ScriptMachine& m, ScriptObject& manager, const std::u16string& name); // 82C55FD0: what is known of the saved game with this name, or null

    ScriptObject& NewSaveDetails(ScriptMachine& m, ScriptObject& outer); // of a saved game that nothing is known of yet
    std::vector<ScriptObject*> OwnSaves(ScriptMachine& m, EngineState& state);                          // 82C64AF0: what is known of those that who plays asked for
    ScriptObject* OwnSaveNamed(ScriptMachine& m, EngineState& state, const std::u16string& file);       // 82C64BE8, or null
    ScriptObject* NewestSave(ScriptMachine& m, EngineState& state, int32_t branch);                     // 82C64CD8: of one way through the game, or of all with -1; or null
    bool IsSavedBefore(ScriptMachine& m, ScriptObject& one, ScriptObject& other);                       // 82C560C8

    // Function 308, 82C57770: false if the game can't be saved now, or was last saved with the same name
    bool SaveTheGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name, SaveKind kind);
    void ShowActivity(ScriptMachine& m, ScriptObject& screen, ScriptName line, bool shown); // 82AE3F88: the notice that says what goes on (saving, loading) comes or goes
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

    // What loading_game.cpp needs of this
    void ShowSaving(ScriptMachine& m, EngineState& state, bool shown); // 82AE2C48, function 380 of the screen: the sign that says so
    // 82C65490: into the list of parts, and what they are. A part that is there already keeps its place.
    void PutPart(ScriptMachine& m, EngineState& state, ScriptObject& manager, int32_t kind, const std::u16string& name, const std::u16string& name_short, std::span<const std::byte> bytes);
    std::u16string LevelPart(bool values, const std::u16string& package); // 82C64848, 82C64730: what the part of a level is called
    void KeepThings(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& package); // 82C5BC50
    bool KeepValues(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& package); // 82C59488: false if there are none
    void KeepLastDetails(ScriptMachine& m, ScriptObject& manager, ScriptObject& details);                         // 82C5DE30

    // SHGame.SeqAct_SHSaveGame
    bool ActivateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
}

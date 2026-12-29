#pragma once
// The settings of whoever plays first (Engine.OnlineProfileSettings), which the title keeps for its players outside their saved games:
// how it is to be played, and what they have reached and won.

#include "fields.h"

namespace Native
{
    enum class Setting : int32_t
    {
        InvertY = 2,
        Difficulty = 12, // of fights
        TimesStored = 27,
        PuzzleDifficulty = 42,
        InvertX = 44,
        Gamma = 46,
        Subtitles = 47,
        Depth = 49, // whether the screen shows it, and how: 0 for not at all
        Tips = 50,
        Progress = 52,     // the furthest that they came in the story, in percent
        Collectibles = 53, // which of them the player has, a bit for each
        LastSaved = 54,    // the name of the file
        Hints = 55,
        Weapons = 56,      // and which weapons that have to be won
        EyeSeparation = 57,
        Highlights = 59,
    };

    ScriptObject* SettingsOfPlayer(ScriptMachine& m, EngineState& state); // 82A651F0 and what follows its callers: null if nobody plays
    // 82A5A508: a whole number among them; -1 if there is none
    int32_t PlayerSetting(ScriptMachine& m, EngineState& state, int32_t which);
    float PlayerFraction(ScriptMachine& m, ScriptObject* settings, int32_t which); // 82A5A578: the same for a fraction
    // Functions 340 and 344 of the settings, 828FDE30 and 828FDFA0: whether there is such a setting
    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, int32_t value);
    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, float value);
    // Function 320, 828FD790: a text, or what it says if the setting is a number
    bool ChangeSetting(ScriptMachine& m, EngineState& state, ScriptObject& settings, int32_t which, const std::u16string& text);

    // Function 1060 of the game, 82B68228: notes what the player has won, and has the settings stored
    void StoreSettings(ScriptMachine& m, EngineState& state);

    // OnlineSubsystemLive.OnlineSubsystemLive.WriteProfileSettings, 829EC090: who keeps them for the player (EngineState::store_settings) does so at once
    void RegisterPlayerSettings(ScriptMachine& machine, EngineState& state);

    // What SHGame.SHGameInfo has for them (game_settings.cpp)
    void RegisterGameSettings(ScriptMachine& machine, EngineState& state);
    bool HintsWanted(ScriptMachine& m, EngineState& state, ScriptObject& game, bool as_set); // function 1028: none among the hardest puzzles, unless it is asked how it is set

    // OurGameFramework.SeqAct_SetProfileSettingsValue and SeqAct_GetProfileSettingsValue
    bool ActivateSettingStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}

#pragma once
// The settings of whoever plays first (Engine.OnlineProfileSettings), which the title keeps for its players outside their saved games:
// how it is to be played, and what they have reached and won.

#include "fields.h"

namespace Native
{
    enum class Setting : int32_t
    {
        TimesStored = 27,
        Collectibles = 53, // which of them the player has, a bit for each
        Weapons = 56,      // and which weapons that have to be won
    };

    ScriptObject* SettingsOfPlayer(ScriptMachine& m, EngineState& state); // 82A651F0 and what follows its callers: null if nobody plays
    // 82A5A508: a whole number among them; -1 if there is none
    int32_t PlayerSetting(ScriptMachine& m, EngineState& state, int32_t which);
    // Functions 340 and 344 of the settings, 828FDE30 and 828FDFA0: whether there is such a setting
    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, int32_t value);
    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, float value);

    // Function 1060 of the game, 82B68228: notes what the player has won, and has the settings stored
    void StoreSettings(ScriptMachine& m, EngineState& state);

    // OurGameFramework.SeqAct_SetProfileSettingsValue and SeqAct_GetProfileSettingsValue
    bool ActivateSettingStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}

#pragma once
// SHGame.SHPlayerPostProcess: what the player sees when their person is hurt, bleeds, balances, dies and so on.

#include "fields.h"

namespace Native
{
    enum class PlayerPicture : int32_t { Always, Hit, Screamer, Bleeding, Lamp, Balance, Tentacle, Death }; // their places in PlayerPostProcesses

    void SetPictureStrength(ScriptMachine& m, ScriptObject& pictures, PlayerPicture which, float strength);
    void ShowPlayerPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, PlayerPicture which);
    void EndPlayerPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, PlayerPicture which);
    void ShowDeath(ScriptMachine& m, EngineState& state, ScriptObject& pictures, float health); // 82C31910: as long as there is no health left

    void RegisterPlayerPictures(ScriptMachine& machine, EngineState& state);
}

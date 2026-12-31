#pragma once
// Achievements (SHGame.SHAchievements, one of the engine's services): which of them the player has earned, and that the platform is told of it at a moment
// when nothing else is on the screen. What somebody has already is asked of the platform.

#include "engine.h"

namespace Native
{
    ScriptObject* Achievements(ScriptMachine& m, EngineState& state); // 82A52E70: null if there are none

    void BeginAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service); // function 292, 82A512B8
    void TickAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service);  // 288, 82B9AB70
    void EndAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service);   // 296, 82A51358
    // 82A514B0: tells the platform of those that the player has earned; unless it is at once, only when they would see it (function 324, 82B9AC50)
    void GiveEarned(ScriptMachine& m, EngineState& state, ScriptObject& service, bool at_once);
    void WinAchievement(ScriptMachine& m, EngineState& state, ScriptObject& achievement); // 82A510C8
    bool CanGiveAchievements(ScriptMachine& m, EngineState& state);                       // function 308, 82A515C0

    // What players asked the platform for with OnlineSubsystemLive.UnlockAchievement and ReadAchievements is done: those who wait for it hear so
    void FinishAchievements(ScriptMachine& m, EngineState& state, ScriptObject& online);

    void RegisterAchievements(ScriptMachine& machine, EngineState& state);
}

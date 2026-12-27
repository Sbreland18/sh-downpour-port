#pragma once
// What the game counts about how somebody plays: numbers and texts, each with a name (SHGame.GameStats).

#include "fields.h"

namespace Native
{
    ScriptObject* Statistics(ScriptMachine& m, EngineState& state); // 82B960C0; null if there is none

    void CountOne(ScriptMachine& m, EngineState& state, const char16_t* what); // 82B96408: it happened once more

    void SetStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float value);                // 82B962F0
    float AddToStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float more, bool create); // 82B96500; what it is then
    // 82B96720. A name with a * stands for all that fit; several such names have a | between them.
    float NumberOf(ScriptMachine& m, ScriptObject& all, ScriptName name);

    // SeqAct_GetGameStatsValue, _SetGameStatsValue, _IncDecGameStatsValue and _PauseGameStatsCollecting, by the original's function
    bool ActivateStatisticStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);

    void RegisterStatistics(ScriptMachine& machine);
}

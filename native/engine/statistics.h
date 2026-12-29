#pragma once
// What the game counts about how somebody plays: numbers and texts, each with a name (SHGame.GameStats).

#include "fields.h"

namespace Native
{
    ScriptObject* Statistics(ScriptMachine& m, EngineState& state); // 82B960C0; null if there is none

    void CountOne(ScriptMachine& m, EngineState& state, const char16_t* what); // 82B96408: it happened once more
    // 82C1BF78: the same about a person, if those are counted. The class of the person takes the place of a * in the name. `most`: how often at most for each person, or -1.
    void CountPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, const char16_t* what, int32_t more, int32_t most);

    void SetStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float value);                // 82B962F0
    float AddToStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float more, bool create); // 82B96500; what it is then
    // 82B96720. A name with a * stands for all that fit; several such names have a | between them.
    float NumberOf(ScriptMachine& m, ScriptObject& all, ScriptName name);

    bool HasStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name);                      // 82B96178, whatever it is
    int32_t WholeStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name);                 // 82B96628
    void AddToWholeStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, int32_t more); // 82B96408, also where there was none
    void KeepStatistics(ScriptMachine& m, ScriptObject& all, ScriptObject& details);              // 82B96E78: all of them, in what is known of a saved game

    void RecallStatistics(ScriptMachine& m, ScriptObject& all, ScriptObject& details);            // 82B96CA0: and all of them from there

    // SeqAct_GetGameStatsValue, _SetGameStatsValue, _IncDecGameStatsValue and _PauseGameStatsCollecting, by the original's function
    bool ActivateStatisticStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);

    void RegisterStatistics(ScriptMachine& machine);
}

#pragma once
// Small steps of the main menu's and the last levels' scripts: which of the endings the player gets, and what the menu shows.

#include "fields.h"

#include <array>
#include <vector>

namespace Native
{
    // What decides about the ending, 82B9E680 and 82B9E888
    struct Judgement
    {
        std::array<int32_t, 2> decisions{};             // whom the player helped at the ravine and at the end: 10, or -10
        int32_t met = 0, killed = 0, spared = 0;        // enemies
        int32_t killed_share = 0, spared_share = 0;     // in percent
        bool played = false;                            // the games in the monastery
        int32_t Sum() const { return spared_share - killed_share + decisions[0] + decisions[1]; }
        std::vector<int32_t> Endings() const; // for one who gets away and for one who does not; and one that comes before both
    };
    Judgement JudgePlayer(ScriptMachine& m, EngineState& state);

    // SeqAct_DeduceEnding, _FrontendTransitionInfo, _SHMenuDynamicEffects, _ForceMaximumStereoscopy and SeqCond_IsRedeemCodeUnlocked, by the original's functions
    bool ActivateMenuStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}

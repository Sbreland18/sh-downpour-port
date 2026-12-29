#pragma once
// The chapters of the game (SHGame.SeqAct_Chapter, SeqAct_ChapterTravel): what level scripts prepare before the player goes on to the next part of the
// world, the saved game that takes them there, and where they come out.

#include "fields.h"

#include <optional>

namespace Native
{
    // Also SeqAct_ChapterEntryLocation, SeqAct_GetURLParam and SeqAct_SHLoadGame, by the original's functions
    bool ActivateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);

    bool WaitsForParts(ScriptMachine& m, EngineState& state); // 82C00768: whether a part of the world that belongs around the first player is not shown yet
}

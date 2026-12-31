#pragma once
// The chapters of the game (SHGame.SeqAct_Chapter, SeqAct_ChapterTravel): what level scripts prepare before the player goes on to the next part of the
// world, the saved game that takes them there, and where they come out.

#include "fields.h"

#include <optional>
#include <string>

namespace Native
{
    // Also SeqAct_ChapterEntryLocation, SeqAct_GetURLParam and SeqAct_SHLoadGame, by the original's functions
    bool ActivateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);

    // Function 448 of the engine, 82B64B48 and 82A62708: a chapter (its lasting level) takes the place of the present one. False if it can't, and `error` says why.
    bool LoadChapter(ScriptMachine& m, EngineState& state, const std::u16string& chapter, std::u16string& error);
    // 82BFFCD0, after the game has heard of it (82B69460): the level in between belongs to the chapter's world, and the player comes in where they were to enter.
    void ArriveInChapter(ScriptMachine& m, EngineState& state, const std::u16string& chapter);

    double ChapterClock(const EngineState& state); // the seconds that tell how long the way to a chapter takes
    bool WaitsForParts(ScriptMachine& m, EngineState& state); // 82C00768: whether a part of the world that belongs around the first player is not shown yet
}

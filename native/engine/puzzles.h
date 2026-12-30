#pragma once
// Puzzles: steps of the levels (SHGame.SeqAct_Puzzle) that show a film which the player has to solve, while a camera looks at the thing in question
// and moves as it goes on. SHGame.SeqAct_RedeemCode is one of them, for codes that let more things lie around. The step has a screen
// (SHGame.GuiScreen_Puzzle), whose client's film tells it how it goes. What a solved one leaves behind is kept by SHGame.PuzzleManager.

#include "fields.h"

#include <optional>
#include <string>
#include <vector>

namespace Native
{
    // SeqAct_Puzzle, SeqAct_RedeemCode, SeqAct_EnvironmentalPuzzle and SeqAct_Book, by the original's functions 384, 380 and 388; whether it is one of theirs
    bool ActivatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    bool DeactivatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);

    void PuzzleLoaded(ScriptMachine& m, EngineState& state, ScriptObject& op); // function 24, after what all steps do: how it was left
    void PuzzleGoes(ScriptMachine& m, EngineState& state, ScriptObject& op);   // function 356: with its level

    // Of the screen of a puzzle
    void PuzzleFocusChanged(ScriptMachine& m, EngineState& state, ScriptObject& screen, bool had, bool has); // the end of function 296, 82AD55C0
    // 304, 82AD5960: whether the step heard it. Otherwise it is for the screen itself.
    bool PuzzleCommand(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& command, const std::u16string& values);
    std::vector<Members> PuzzleActions(ScriptMachine& m, ScriptObject& screen); // 320, 82AD5860: what its film hints at

    void RegisterPuzzles(ScriptMachine& machine, EngineState& state);
}

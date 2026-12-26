#pragma once
// What the title does once in each frame, besides its actors: its clock, what lies around, what glows because it can be used, and
// where its characters can be hit.

#include "fields.h"

namespace Native
{
    // 82B67330: a frame of the game's own actor (SHGame.SHGameInfo), before and after what is done for every actor
    void BeginGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds);
    void EndGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds, bool ticked);

    void TickTouched(ScriptMachine& m, EngineState& state, float seconds); // 82B16118: what glows because it can be used
    void FinishTurn(ScriptMachine& m, EngineState& state);                 // 82B95880, without what is done for every actor
    void TickAction(ScriptMachine& m, ScriptObject& place, float seconds); // 82B1C8C8: an action (SHGame.ActionPoint2) in use
}

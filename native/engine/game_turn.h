#pragma once
// What the title does once in each frame, besides its actors: its clock, what lies around, what glows because it can be used, and
// where its characters can be hit.

#include "fields.h"

namespace Native
{
    // 82B67330: a frame of the game's own actor (SHGame.SHGameInfo), before and after what is done for every actor
    void BeginGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds);
    // 82B67FF8: function CallConfigChangedDelegates of the game, at once if that is asked for or the world waits, or else at the beginning of its next turn
    void SayThatSettingsChanged(ScriptMachine& m, EngineState& state, ScriptObject& game, bool now);
    void EndGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds, bool ticked);

    void TickTouched(ScriptMachine& m, EngineState& state, float seconds); // 82B16118: what glows because it can be used
    // How something shows that it can be used: as long as it is near, when it is the one that would be used, or as a weapon wears out
    enum class Glow
    {
        Near,
        Chosen,
        WornOut,
    };
    void StartGlow(ScriptMachine& m, ScriptObject& touched, ScriptObject& what, ScriptObject* who, Glow how); // 82B15D10
    void EndGlow(ScriptMachine& m, ScriptObject& touched, const ScriptObject* what, bool at_once);            // 82B16048
    void ForgetWhoTouches(ScriptMachine& m, ScriptObject& touched, ScriptObject& person);                      // 82B15278: nothing glows for them any more
    void NeverGlow(ScriptMachine& m, EngineState& state, ScriptObject& touched, const ScriptObject& what);     // 82B15660: it cannot glow any more
    void FinishTurn(ScriptMachine& m, EngineState& state);                 // 82B95880, without what is done for every actor
    void TickAction(ScriptMachine& m, ScriptObject& place, float seconds); // 82B1C8C8: an action (SHGame.ActionPoint2) in use
}

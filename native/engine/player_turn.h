#pragma once
// A frame of the player's controls (SHGame.SHPlayerController) and of a character's body (SHGame.SHPawn), around what every actor does.

#include "fields.h"

namespace Native
{
    void TickFright(ScriptMachine& m, ScriptObject& controller, float seconds);                             // 82BF87F8: how frightened the player is
    void TickController(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds);     // 82BF7418
    bool TickBody(ScriptMachine& m, EngineState& state, ScriptObject& body, float seconds);                 // 82C13430
    // Functions 448, 456 and what follows them for any actor, and only the last two
    bool TickAsActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // 82606E68
    void RunTimers(ScriptMachine& m, ScriptObject& actor, float seconds);                       // 82607A20
    void TickSpecial(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // function 456

    void TickHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, float seconds); // 82AF1168: what somebody does with the things in the hands goes on

    // 82C1A738, 82C1A808 (functions 1300 and 1304): somebody gets into one of 64 states, with what belongs to it, or out of it.
    bool HasPawnState(ScriptMachine& m, ScriptObject& body, uint32_t which); // 82C1A710
    void SetPawnState(ScriptMachine& m, ScriptObject& body, uint32_t which, bool on, ScriptObject* what); // 82C1A738; for the state of those who lie on the ground:
    void LieDown(ScriptMachine& m, EngineState& state, ScriptObject& body); // which also counts whom the player knocks down

    void TellHeart(ScriptMachine& m, ScriptObject& heart, int32_t damage, int32_t health); // 82C24420: of a wound
    void RegisterPlayerTurns(ScriptMachine& machine, EngineState& state); // what the scripts of a turn ask for
}

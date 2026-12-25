#pragma once
// The levels' films: steps of an event graph that move, show and change things along tracks over time (the original's
// USeqAct_Interp with its UInterpGroup and UInterpTrack).

#include "sequences.h"

namespace Native::Steps
{
    void StartFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);              // function 384: 825D4920
    bool RunFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds); // function 380: 825D4CD0; true once it is over
    void EndFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);                // function 388: 825D4E50

    // 82696928's half for an actor that a film moves: false if none does. `moved` tells whether it is somewhere else now.
    bool MoveByFilm(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, bool& moved);
}
